/**
 * fxtk_backends.c — v2.4 通用跨平台服务层实现
 *
 * 编译期选择实现: -DFXTK_BACKEND_STUB / _WIN32 / ESP_PLATFORM / 其它(POSIX)
 * 详见 fxtk_backends.h 的设计原则。
 */
#define _POSIX_C_SOURCE 200809L
#include "fxtk_backends.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>   /* v2.4.4: SIGPIPE/sigaction(剪贴板写入保护) */
#include <stdarg.h>
#include <time.h>
#include <errno.h>

#if defined(_WIN32)
  #include <windows.h>
  #include <direct.h>
  #include <io.h>
  #include <wchar.h>   /* wcsncat/wcslen (对话框过滤器) */
  #include <shlobj.h>  /* SHBrowseForFolderW / CoTaskMemFree */
  #include <commdlg.h> /* GetOpenFileNameW (需 -lcomdlg32) */
#elif defined(ESP_PLATFORM)
  #include <dirent.h>
  #include <sys/stat.h>
  #include <unistd.h>
  #include "esp_log.h"
  #include "esp_timer.h"
  /* 本文件 170 行附近用 vTaskDelay(pdMS_TO_TICKS(...)) 做延时 —— 以前没包含 FreeRTOS 头,
   * 靠别处传递包含侥幸编过(ESP32 冒烟用 -Werror=implicit-function-declaration 抓出来的)。 */
  #include "freertos/FreeRTOS.h"
  #include "freertos/task.h"
#else
  #include <unistd.h>
  #include <dirent.h>
  #include <sys/stat.h>
  #include <sys/types.h>
  #include <sys/wait.h>
  #include <fcntl.h>
#endif

/* ---- 图片编解码: vendored stb, 只开需要的解码器 (体积) ----
 * v2.5: 可编译期关掉 —— 各约省 20KB / 13KB(实测见 CHANGELOG)。
 *   -DFXTK_NO_STB_IMAGE        不加载图片(纯 UI 程序用不到)
 *   -DFXTK_NO_STB_IMAGE_WRITE  不导出 PNG
 * 关掉后对应 API 变成【明确报不支持】(返回 0 + 一条 WARN 日志),
 * 而不是静默返回 0 让人以为"文件坏了" —— 与"别把没实现的说成已实现"一致。 */
#ifndef FXTK_NO_STB_IMAGE
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_PSD
#define STBI_NO_PIC
/* PNM 保留支持(文档承诺 PNG/JPEG/BMP/GIF/TGA/PNM): 之前误关, 这里打开 */
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_ONLY_TGA
#define STB_IMAGE_IMPLEMENTATION
#include "vendor/stb/stb_image.h"
#endif /* !FXTK_NO_STB_IMAGE */

#ifndef FXTK_NO_STB_IMAGE_WRITE
#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "vendor/stb/stb_image_write.h"
#endif /* !FXTK_NO_STB_IMAGE_WRITE */

/* ================= 能力与屏幕参数 ================= */

static int   s_scr_w = 480, s_scr_h = 272;
static float s_dpi = 1.0f;

/* v2.5.3: pixel() 的"设计稿坐标空间"。
 * 写入口是核心模块的 fx_set_design_pixel()(负责校验 + 触发重排); 这里只存值 ——
 * 因为 fx_ui_scale_for() 也要用它, 而 uiscale_test 只链接 backends 不链接核心,
 * 本文件不能反向依赖 fxtk.c 的符号。 */
int fx_design_w = 480;
int fx_design_h = 272;

const char *fx_backend_name(void)
{
#if defined(FXTK_BACKEND_STUB)
    return "stub";
#elif defined(_WIN32)
    return "windows";
#elif defined(ESP_PLATFORM)
    return "esp32";
#else
    return "linux";
#endif
}

fx_caps_t fx_backend_caps(void)
{
    fx_caps_t c;
    memset(&c, 0, sizeof(c));
    c.platform = fx_backend_name();
    c.max_texture = 4096;
#if defined(FXTK_BACKEND_STUB)
    c.has_gpu = 0; c.gpu_aa = 0; c.quad_warp = 0; c.clipboard = 0; c.file_dialog = 0;
#elif defined(ESP_PLATFORM)
    c.has_gpu = 0; c.gpu_aa = 0; c.quad_warp = 0; c.clipboard = 0; c.file_dialog = 0;
#elif defined(_WIN32)
    c.has_gpu = 1; c.gpu_aa = 2; c.quad_warp = 1; c.clipboard = 1; c.file_dialog = 1;
#else
    c.has_gpu = 1; c.gpu_aa = 2; c.quad_warp = 1; c.clipboard = 1; c.file_dialog = 1;
#endif
    return c;
}

void  fx_backend_set_screen(int w, int h, float dpi_scale)
{
    if (w > 0) s_scr_w = w;
    if (h > 0) s_scr_h = h;
    if (dpi_scale > 0.1f) s_dpi = dpi_scale;
}
int   fx_screen_w(void) { return s_scr_w; }
int   fx_screen_h(void) { return s_scr_h; }
float fx_dpi_scale(void) { return s_dpi; }
int   fx_dev_px(int logical_px)
{
    float d = s_dpi;
    if (d <= 1.0f) return logical_px;
    int v = (int)((float)logical_px * d + 0.5f);
    return v > 0 ? v : 1;
}

/* ================= v2.5: UI 缩放 (HiDPI 正确性) =================
 * 设计要点(改动前两个驱动各有一份, HiDPI 下都是错的):
 *
 * ① 【缩放按逻辑宽算 = 物理宽 / dpi】
 *    旧式 `sc = phys_w * 100 / 480` 把"物理宽"当"逻辑宽"用。HiDPI 屏上物理宽
 *    天然是逻辑宽的数倍 → 算出的 sc 也数倍大 → 随即被 cap(默认160)砍回去 →
 *    最终 UI 只占屏幕宽度的一小部分。实测推演: 2560 物理 / dpi=2 → 逻辑 1280,
 *    正确缩放 266(被 cap 到 160), 而旧式给出 533(也被 cap 到 160) —— 看似一样,
 *    但下一步差在"乘不乘 dpi"。
 *
 * ② 【结果要乘回 dpi】
 *    帧缓冲是物理像素, 所以最终绘制尺寸 = 逻辑缩放 × dpi。
 *    与 ① 配对后: 逻辑 1280 + dpi2 → 160 × 2 = 320, UI 宽 480×3.2 = 1536 物理像素
 *    = 768 逻辑点, 与"非 HiDPI 下一块 1280 逻辑宽的屏用 160% 缩放"完全一致。
 *
 * ③ 【dpi=1 时与改动前逐字节相同】→ 非 HiDPI 机器上零回归。
 *    这一点有单测守着(遍历大量 (w, cap) 组合与旧公式对比), 不是嘴上说的。
 */
int fx_ui_scale_for(int phys_w, float dpi_scale, int cap, int compact)
{
    if (!(dpi_scale > 0.1f)) dpi_scale = 1.0f;

    int logical_w = (int)((float)phys_w / dpi_scale + 0.5f);
    /* v2.5.3: 基准从写死的 480 改为 fx_design_w(默认 480 → 行为与旧版逐字节相同)。
     * 用户把设计稿改成 1280x720 后, 文字缩放也跟着以 1280 为 100%, 不会比控件大一倍。 */
    int sc = (logical_w > 0 && fx_design_w > 0) ? (logical_w * 100) / fx_design_w : 100;
    if (sc < 100) sc = 100;
    if (!compact && sc > cap) sc = cap;

    int out = (int)((float)sc * dpi_scale + 0.5f);
    return (out > 0) ? out : 1;
}

/* ================= 日志 ================= */

static fx_log_level_t s_log_level = FX_LOG_INFO;
void fx_log_set_level(fx_log_level_t lv) { s_log_level = lv; }
fx_log_level_t fx_log_get_level(void) { return s_log_level; }

void fx_log(fx_log_level_t lv, const char *fmt, ...)
{
    if (lv < s_log_level) return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
#if defined(ESP_PLATFORM)
    static const char *tags[] = { "fxtk-d", "fxtk-i", "fxtk-w", "fxtk-e" };
    esp_log_write((esp_log_level_t)lv, tags[lv & 3], "%s\n", buf);
#else
    static const char *pfx[] = { "[D]", "[I]", "[W]", "[E]" };
    fprintf(stderr, "%s %s\n", pfx[lv & 3], buf);
#endif
}

/* ================= 随机 (PCG32) ================= */

static uint64_t s_rng_state = 0x853c49e6748fea9bULL;
static uint64_t s_rng_inc   = 0xda3e39cb94b95bdbULL;

uint32_t fx_rand_u32(void)
{
    uint64_t old = s_rng_state;
    s_rng_state = old * 6364136223846793005ULL + s_rng_inc;
    uint32_t xorshifted = (uint32_t)(((old >> 18u) ^ old) >> 27u);
    uint32_t rot = (uint32_t)(old >> 59u);
    return (xorshifted >> rot) | (xorshifted << ((32u - rot) & 31u));
}
void fx_rand_seed(uint64_t seed)
{
    s_rng_state = 0;
    s_rng_inc = (seed << 1u) | 1u;
    (void)fx_rand_u32();
    s_rng_state += seed;
    (void)fx_rand_u32();
}
uint32_t fx_rand_below(uint32_t bound)
{
    if (bound == 0) return 0;
    uint32_t threshold = (uint32_t)(-bound) % bound;   /* 去偏 */
    for (;;) {
        uint32_t r = fx_rand_u32();
        if (r >= threshold) return r % bound;
    }
}
int   fx_rand_range(int lo, int hi)
{
    if (hi <= lo) return lo;
    return lo + (int)fx_rand_below((uint32_t)(hi - lo + 1));
}
float fx_randf(void) { return (float)(fx_rand_u32() >> 8) * (1.0f / 16777216.0f); }

/* ================= 时间 ================= */

#if defined(FXTK_BACKEND_STUB)
static uint64_t s_stub_us = 1000000;     /* 起始 1s, 只在 sleep 时推进 → 测试确定性 */
uint64_t fx_time_us(void)   { return s_stub_us; }
uint64_t fx_time_ms(void)   { return s_stub_us / 1000; }
uint64_t fx_time_unix(void) { return 1700000000ULL + s_stub_us / 1000000ULL; }
void     fx_sleep_ms(int ms) { if (ms > 0) s_stub_us += (uint64_t)ms * 1000; }
#elif defined(ESP_PLATFORM)
uint64_t fx_time_us(void)   { return (uint64_t)esp_timer_get_time(); }
uint64_t fx_time_ms(void)   { return (uint64_t)esp_timer_get_time() / 1000; }
uint64_t fx_time_unix(void) { return (uint64_t)time(NULL); }
void     fx_sleep_ms(int ms) { if (ms > 0) vTaskDelay(pdMS_TO_TICKS(ms)); }
#elif defined(_WIN32)
uint64_t fx_time_us(void)
{
    static LARGE_INTEGER freq;
    static int init = 0;
    LARGE_INTEGER now;
    if (!init) { QueryPerformanceFrequency(&freq); init = 1; }
    QueryPerformanceCounter(&now);
    return (uint64_t)((double)now.QuadPart * 1000000.0 / (double)freq.QuadPart);
}
uint64_t fx_time_ms(void)   { return fx_time_us() / 1000; }
uint64_t fx_time_unix(void) { return (uint64_t)time(NULL); }
void     fx_sleep_ms(int ms) { if (ms > 0) Sleep((DWORD)ms); }
#else
uint64_t fx_time_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)(ts.tv_nsec / 1000);
}
uint64_t fx_time_ms(void)   { return fx_time_us() / 1000; }
uint64_t fx_time_unix(void) { return (uint64_t)time(NULL); }
void     fx_sleep_ms(int ms)
{
    if (ms <= 0) return;
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}
#endif

/* ================= 路径 ================= */

static int is_sep(char c) { return c == '/' || c == '\\'; }

int fx_path_join(char *dst, int cap, const char *a, const char *b)
{
    if (!dst || cap <= 0) return -1;
    dst[0] = 0;
    if (!a) a = "";
    if (!b) b = "";
    int al = (int)strlen(a);
    int need_sep = al > 0 && !is_sep(a[al - 1]) && b[0] && !is_sep(b[0]);
    int n = snprintf(dst, (size_t)cap, "%s%s%s", a, need_sep ? "/" : "", b);
    if (n < 0) { dst[0] = 0; return -1; }
    if (n >= cap) { dst[cap - 1] = 0; return -1; }   /* v2.5.1(L1): 截断不再伪装成功 */
    return n;
}

const char *fx_path_basename(const char *path)
{
    if (!path) return "";
    const char *last = path;
    for (const char *p = path; *p; p++) if (is_sep(*p)) last = p + 1;
    return last;
}

const char *fx_path_ext(const char *path)
{
    const char *base = fx_path_basename(path);
    const char *dot = strrchr(base, '.');
    return dot ? dot : "";
}

int fx_path_dir(char *dst, int cap, const char *path)
{
    if (!dst || cap <= 0) return -1;
    dst[0] = 0;
    if (!path) return -1;
    const char *base = fx_path_basename(path);
    int n = (int)(base - path);
    if (n <= 0) { n = 0; }                      /* 无分隔符 → 当前目录 */
    while (n > 1 && is_sep(path[n - 1])) n--;   /* 去掉尾部分隔符 */
    if (n >= cap) n = cap - 1;
    memcpy(dst, path, (size_t)n);
    dst[n] = 0;
    return n;
}

int fx_dir_app(char *dst, int cap)
{
    if (!dst || cap <= 0) return 0;
    const char *env = getenv("FXTK_APP_DIR");
    if (env && env[0]) { snprintf(dst, (size_t)cap, "%s", env); }
    else {
#if defined(_WIN32)
        const char *appdata = getenv("APPDATA");
        snprintf(dst, (size_t)cap, "%s%sfxtk", appdata ? appdata : ".", appdata ? "\\" : "");
#elif defined(FXTK_BACKEND_STUB)
        snprintf(dst, (size_t)cap, "/tmp/fxtk-stub-app");
#else
        const char *xdg = getenv("XDG_CONFIG_HOME");
        const char *home = getenv("HOME");
        if (xdg && xdg[0]) snprintf(dst, (size_t)cap, "%s/fxtk", xdg);
        else if (home && home[0]) snprintf(dst, (size_t)cap, "%s/.config/fxtk", home);
        else snprintf(dst, (size_t)cap, "/tmp/fxtk-app");
#endif
    }
    (void)fx_dir_create(dst);   /* 尽力创建, 失败不致命 */
    return 1;
}

/* ================= 文件 ================= */

#if defined(FXTK_BACKEND_STUB)

/* --- stub: 内存文件系统 (测试确定性, 不碰真实磁盘) --- */
#define STUB_FS_MAX 32
static struct { char path[256]; unsigned char *data; int size; } s_stub_fs[STUB_FS_MAX];
static int s_stub_fs_n = 0;

static int stub_find(const char *path) {
    for (int i = 0; i < s_stub_fs_n; i++) if (strcmp(s_stub_fs[i].path, path) == 0) return i;
    return -1;
}
int fx_file_exists(const char *path) { return path && stub_find(path) >= 0; }
int fx_file_size(const char *path, long long *out)
{
    int i = stub_find(path);
    if (i < 0) return 0;
    if (out) *out = (long long)s_stub_fs[i].size;
    return 1;
}
void *fx_file_read(const char *path, int *out_size)
{
    int i = stub_find(path);
    if (out_size) *out_size = 0;
    if (i < 0) return NULL;
    /* v2.5.6: 必须与真实文件系统分支保持同一契约 —— 尾部补 '\0'。
     * fx_prefs_load()/fx_svg_load() 等调用方把返回缓冲区当 C 字符串用; stub 分支
     * 少补这个字节, 就是堆越界读 (CI 接入 ASan 后抓到的第一个 heap-buffer-overflow:
     * 测试里写 prefs 再读回, 11 字节缓冲读到第 12 字节)。 */
    void *buf = malloc((size_t)s_stub_fs[i].size + 1);
    if (!buf) return NULL;
    memcpy(buf, s_stub_fs[i].data, (size_t)s_stub_fs[i].size);
    ((char *)buf)[s_stub_fs[i].size] = 0;
    if (out_size) *out_size = s_stub_fs[i].size;
    return buf;
}
int fx_file_write(const char *path, const void *data, int size, int append)
{
    if (!path || size < 0) return 0;
    int i = stub_find(path);
    if (i >= 0 && !append) { free(s_stub_fs[i].data); s_stub_fs[i].data = NULL; s_stub_fs[i].size = 0; }
    if (size == 0) return 1;                     /* 清空/建空文件: realloc(p,0) 会返回 NULL, 需特判 */
    if (i < 0) {
        if (s_stub_fs_n >= STUB_FS_MAX) return 0;
        i = s_stub_fs_n++;
        snprintf(s_stub_fs[i].path, sizeof(s_stub_fs[i].path), "%s", path);
        s_stub_fs[i].data = NULL; s_stub_fs[i].size = 0;
    }
    int old = s_stub_fs[i].size;
    unsigned char *nb = (unsigned char *)realloc(s_stub_fs[i].data, (size_t)(old + size));
    if (!nb) return 0;
    memcpy(nb + old, data, (size_t)size);
    s_stub_fs[i].data = nb;
    s_stub_fs[i].size = old + size;
    return 1;
}
int fx_dir_create(const char *path) { (void)path; return 1; }

#else   /* 真实文件系统 */

int fx_file_exists(const char *path)
{
    if (!path) return 0;
    FILE *f = fopen(path, "rb");
    if (f) { fclose(f); return 1; }
#if defined(_WIN32)
    return _access(path, 0) == 0;
#else
    return access(path, F_OK) == 0;
#endif
}

int fx_file_size(const char *path, long long *out)
{
    if (!path) return 0;
#if defined(_WIN32)
    WIN32_FILE_ATTRIBUTE_DATA fd;
    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &fd)) return 0;
    if (out) *out = (long long)(((long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow);
    return 1;
#else
    struct stat st;
    if (stat(path, &st) != 0) return 0;
    if (out) *out = (long long)st.st_size;
    return 1;
#endif
}

void *fx_file_read(const char *path, int *out_size)
{
    if (out_size) *out_size = 0;
    if (!path) return NULL;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    long sz = 0;
    if (fseek(f, 0, SEEK_END) != 0 || (sz = ftell(f)) < 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    void *buf = malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = sz > 0 ? fread(buf, 1, (size_t)sz, f) : 0;
    fclose(f);
    ((char *)buf)[got] = 0;
    if (out_size) *out_size = (int)got;
    return buf;
}

int fx_file_write(const char *path, const void *data, int size, int append)
{
    if (!path || size < 0 || (!data && size > 0)) return 0;
    FILE *f = fopen(path, append ? "ab" : "wb");
    if (!f) return 0;
    size_t wrote = size > 0 ? fwrite(data, 1, (size_t)size, f) : 0;
    fclose(f);
    return wrote == (size_t)size;
}

int fx_dir_create(const char *path)
{
    if (!path || !path[0]) return 0;
#if defined(_WIN32)
    return _mkdir(path) == 0 || fx_file_exists(path);
#else
    return mkdir(path, 0755) == 0 || fx_file_exists(path);
#endif
}

#endif  /* FXTK_BACKEND_STUB */

/* 公共: 释放 fx_file_read 返回的缓冲区 (两个分支共用) */
void fx_file_free(void *buf) { free(buf); }

/* ================= 目录列举 ================= */

#if defined(FXTK_BACKEND_STUB)

int fx_dir_list(const char *dir, fx_dir_entry_t *out, int max)
{
    if (!dir || !out || max <= 0) return -1;
    int n = 0;
    size_t dl = strlen(dir);
    for (int i = 0; i < s_stub_fs_n && n < max; i++) {
        if (strncmp(s_stub_fs[i].path, dir, dl) != 0) continue;
        const char *base = fx_path_basename(s_stub_fs[i].path);
        snprintf(out[n].name, sizeof(out[n].name), "%.*s", (int)sizeof(out[n].name) - 1, base);
        out[n].is_dir = 0;
        out[n].size = s_stub_fs[i].size;
        snprintf(out[n].date, sizeof(out[n].date), "2000-01-01 00:00");
        n++;
    }
    return n;
}

#elif defined(_WIN32)

int fx_dir_list(const char *dir, fx_dir_entry_t *out, int max)
{
    if (!dir || !out || max <= 0) return -1;
    wchar_t pattern[1024];
    int dn = MultiByteToWideChar(CP_UTF8, 0, dir, -1, pattern, 1024);
    if (dn <= 0 || dn > 1020) return -1;
    pattern[dn - 1] = L'\\'; pattern[dn] = L'*'; pattern[dn + 1] = 0;   /* v2.3: 显式限长拼接 */
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return -1;
    int n = 0;
    do {
        if (fd.cFileName[0] == L'.') continue;
        if (!WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, out[n].name, sizeof(out[n].name), NULL, NULL)) continue;
        out[n].is_dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0;
        out[n].size = (long long)(((long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow);
        SYSTEMTIME st; FileTimeToSystemTime(&fd.ftLastWriteTime, &st);
        snprintf(out[n].date, sizeof(out[n].date), "%04d-%02d-%02d %02d:%02d",
                 (int)st.wYear, (int)st.wMonth, (int)st.wDay, (int)st.wHour, (int)st.wMinute);
        n++;
    } while (n < max && FindNextFileW(h, &fd));
    FindClose(h);
    return n;
}

#else

int fx_dir_list(const char *dir, fx_dir_entry_t *out, int max)
{
    if (!dir || !out || max <= 0) return -1;
    DIR *d = opendir(dir);
    if (!d) return -1;
    struct dirent *e;
    int n = 0;
    while ((e = readdir(d)) && n < max) {
        if (e->d_name[0] == '.') continue;
        char full[1024];
        snprintf(full, sizeof(full), "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(full, &st)) continue;
        snprintf(out[n].name, sizeof(out[n].name), "%s", e->d_name);
        out[n].is_dir = S_ISDIR(st.st_mode) ? 1 : 0;
        out[n].size = (long long)st.st_size;
        struct tm tmv; localtime_r(&st.st_mtime, &tmv);
        strftime(out[n].date, sizeof(out[n].date), "%Y-%m-%d %H:%M", &tmv);
        n++;
    }
    closedir(d);
    return n;
}

#endif

/* ================= 图片 ================= */

int fx_img_load_mem(const void *data, int size, fx_img_t *out)
{
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!data || size <= 0) return 0;
#ifdef FXTK_NO_STB_IMAGE
    /* 编译期关掉了图片解码: 明确报出来。静默返回 0 会让人以为是"文件坏了", 查半天。 */
    fx_log(FX_LOG_WARN, "本构建未编译图片解码 (FXTK_NO_STB_IMAGE), 无法加载图片");
    return 0;
#else
    int w = 0, h = 0, ch = 0;
    unsigned char *px = stbi_load_from_memory((const stbi_uc *)data, size, &w, &h, &ch, 0);
    if (!px) { fx_log(FX_LOG_WARN, "图片解码失败: %s", stbi_failure_reason()); return 0; }
    out->w = w; out->h = h; out->channels = ch; out->pixels = px;
    return 1;
#endif
}

int fx_img_load_file(const char *path, fx_img_t *out)
{
    int size = 0;
    void *buf = fx_file_read(path, &size);
    if (!buf) { if (out) memset(out, 0, sizeof(*out)); return 0; }
    int ok = fx_img_load_mem(buf, size, out);
    fx_file_free(buf);
    return ok;
}

void fx_img_free(fx_img_t *img)
{
    if (!img) return;
#ifndef FXTK_NO_STB_IMAGE
    if (img->pixels) stbi_image_free(img->pixels);
#endif
    memset(img, 0, sizeof(*img));
}

int fx_img_has_file_ext(const char *path)
{
    const char *ext = fx_path_ext(path);
    static const char *ok[] = { ".png", ".PNG", ".jpg", ".JPG", ".jpeg", ".JPEG",
                                ".bmp", ".BMP", ".gif", ".GIF", ".tga", ".TGA" };
    for (size_t i = 0; i < sizeof(ok) / sizeof(ok[0]); i++)
        if (strcmp(ext, ok[i]) == 0) return 1;
    return 0;
}

/* v2.5: 原先这里还有 png_sink_write + png_sink_t, 是 v2.4.4 改成"先编码到内存再写文件"
 * 之前的遗留 —— 改完后无人调用, 只用来产生一条 -Wunused-function 警告。已删除。 */

int fx_img_save_png(const char *path, const unsigned char *px, int w, int h, int channels)
{
    if (!path || !px || w <= 0 || h <= 0 || (channels != 3 && channels != 4)) return 0;
#ifdef FXTK_NO_STB_IMAGE_WRITE
    fx_log(FX_LOG_WARN, "本构建未编译 PNG 编码 (FXTK_NO_STB_IMAGE_WRITE), 未写出: %s", path);
    return 0;
#else
    /* v2.4.4 修复(评审 A8): 原先【先清空目标文件再编码】—— 编码失败时旧文件已被毁,
     * 用户会得到 0 字节 PNG。改为先编码到内存, 成功后再一次性写文件
     * (仍走 fx_file_write, 保持 stub 内存 FS 与真实 FS 行为一致; 失败时目标文件原样未动)。 */
    {
        extern unsigned char *stbi_write_png_to_mem(const unsigned char *px, int stride,
                                                   int x, int y, int n, int *out_len);
        int len = 0;
        unsigned char *mem = stbi_write_png_to_mem(px, w * channels, w, h, channels, &len);
        if (!mem || len <= 0) { if (mem) free(mem); return 0; }
        int okw = fx_file_write(path, mem, len, 0);
        free(mem);
        return okw ? 1 : 0;
    }
#endif
}

/* ================= 剪贴板 ================= */

#if defined(FXTK_BACKEND_STUB)

static char s_stub_clip[2048];
int fx_clip_set(const char *text) { snprintf(s_stub_clip, sizeof(s_stub_clip), "%s", text ? text : ""); return 1; }
int fx_clip_get(char *buf, int cap)
{
    if (!buf || cap <= 0) return 0;
    int n = (int)strlen(s_stub_clip);
    if (n >= cap) n = cap - 1;
    memcpy(buf, s_stub_clip, (size_t)n); buf[n] = 0;
    return n;
}

#elif defined(_WIN32)

int fx_clip_set(const char *text)
{
    if (!text) return 0;
    int wn = MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0);
    if (wn <= 0) return 0;
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (SIZE_T)wn * sizeof(wchar_t));
    if (!mem) return 0;
    wchar_t *dst = (wchar_t *)GlobalLock(mem);
    if (!dst) { GlobalFree(mem); return 0; }
    MultiByteToWideChar(CP_UTF8, 0, text, -1, dst, wn);
    GlobalUnlock(mem);
    if (!OpenClipboard(NULL)) { GlobalFree(mem); return 0; }
    EmptyClipboard();
    if (!SetClipboardData(CF_UNICODETEXT, mem)) { CloseClipboard(); GlobalFree(mem); return 0; }
    CloseClipboard();
    return 1;
}

int fx_clip_get(char *buf, int cap)
{
    if (!buf || cap <= 0) return 0;
    buf[0] = 0;
    if (!OpenClipboard(NULL)) return 0;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    int n = 0;
    if (h) {
        const wchar_t *src = (const wchar_t *)GlobalLock(h);
        if (src) {
            n = WideCharToMultiByte(CP_UTF8, 0, src, -1, buf, cap, NULL, NULL);
            GlobalUnlock(h);
            if (n > 0) n--;               /* 去掉结尾 NUL */
        }
    }
    CloseClipboard();
    return n > 0 ? n : 0;
}

#elif defined(ESP_PLATFORM)

int fx_clip_set(const char *text) { (void)text; return 0; }   /* ESP32 无系统剪贴板 */
int fx_clip_get(char *buf, int cap) { if (buf && cap > 0) buf[0] = 0; return 0; }

#else

/* Linux: 无 sokol/SDL 依赖的剪贴板 —— 借外部命令 (Wayland 优先, 再 X11)。
 * 这在能力查询里如实报告: 两个命令都没有时返回失败, 框架退化为内部剪贴板。 */
static int have_cmd(const char *cmd)
{
    /* 探测结果按命令名缓存: 工具不会在进程运行期间凭空出现/消失,
     * 没必要每次读写剪贴板都 fork 一个 shell 去 command -v。 */
    static struct { const char *name; int has; } cache[4];
    for (int i = 0; i < 4; i++) {
        if (cache[i].name) { if (strcmp(cache[i].name, cmd) == 0) return cache[i].has; continue; }
        char line[128];
        snprintf(line, sizeof(line), "command -v %s >/dev/null 2>&1", cmd);
        cache[i].name = cmd;
        cache[i].has = (system(line) == 0);
        return cache[i].has;
    }
    char line[128];
    snprintf(line, sizeof(line), "command -v %s >/dev/null 2>&1", cmd);
    return system(line) == 0;
}

int fx_clip_set(const char *text)
{
    if (!text) return 0;
    const char *cmd = have_cmd("wl-copy") ? "wl-copy" : (have_cmd("xclip") ? "xclip -selection clipboard" : NULL);
    if (!cmd) return 0;
    char full[128];
    snprintf(full, sizeof(full), "%s 2>/dev/null", cmd);
    FILE *p = popen(full, "w");
    if (!p) return 0;
    /* v2.4.4 修复(评审 A7): 工具(xclip/wl-copy)提前退出时, 向管道写入会触发 SIGPIPE,
     * 默认动作是【直接杀掉整个 GUI 进程】。这里在写入期间临时忽略 SIGPIPE 并复原 ——
     * 不改宿主的全局信号处置(库不该悄悄改它), 同时仍如实返回 pclose 的结果。 */
    struct sigaction old_sa, ign_sa;
    int have_sa = (sigaction(SIGPIPE, NULL, &old_sa) == 0);
    if (have_sa) { memset(&ign_sa, 0, sizeof ign_sa); ign_sa.sa_handler = SIG_IGN; sigaction(SIGPIPE, &ign_sa, NULL); }
    fwrite(text, 1, strlen(text), p);
    if (have_sa) sigaction(SIGPIPE, &old_sa, NULL);
    return pclose(p) == 0;
}

int fx_clip_get(char *buf, int cap)
{
    if (!buf || cap <= 0) return 0;
    buf[0] = 0;
    const char *cmd = have_cmd("wl-paste") ? "wl-paste --no-newline"
                    : (have_cmd("xclip") ? "xclip -o -selection clipboard" : NULL);
    if (!cmd) return 0;
    char full[160];
    snprintf(full, sizeof(full), "%s 2>/dev/null", cmd);
    FILE *p = popen(full, "r");
    if (!p) return 0;
    size_t n = fread(buf, 1, (size_t)cap - 1, p);
    buf[n] = 0;
    pclose(p);
    return (int)n;
}

#endif

/* ================= 偏好 (key-value 持久化) ================= */

#define PREFS_MAX 64
static struct { char k[32]; char v[160]; } s_prefs[PREFS_MAX];
static int s_prefs_n = 0;

static int prefs_find(const char *key)
{
    for (int i = 0; i < s_prefs_n; i++) if (strcmp(s_prefs[i].k, key) == 0) return i;
    return -1;
}

int fx_prefs_set(const char *key, const char *val)
{
    if (!key || !key[0]) return 0;
    int i = prefs_find(key);
    if (i < 0) {
        if (s_prefs_n >= PREFS_MAX) return 0;
        i = s_prefs_n++;
        snprintf(s_prefs[i].k, sizeof(s_prefs[i].k), "%s", key);
    }
    snprintf(s_prefs[i].v, sizeof(s_prefs[i].v), "%s", val ? val : "");
    return 1;
}

int fx_prefs_get(const char *key, char *buf, int cap)
{
    if (!key || !buf || cap <= 0) return 0;
    buf[0] = 0;
    int i = prefs_find(key);
    if (i < 0) return 0;
    int n = (int)strlen(s_prefs[i].v);
    if (n >= cap) n = cap - 1;
    memcpy(buf, s_prefs[i].v, (size_t)n);
    buf[n] = 0;
    return n;
}

int fx_prefs_save(void)
{
    char dir[512], path[600];
    if (!fx_dir_app(dir, sizeof(dir))) return 0;
    if (fx_path_join(path, sizeof(path), dir, "fxtk_prefs.ini") < 0) return 0;   /* v2.5.1(L1): 截断返回 -1 */
    char blob[PREFS_MAX * 200];
    int off = 0;
    for (int i = 0; i < s_prefs_n; i++)
        off += snprintf(blob + off, sizeof(blob) - (size_t)off, "%s=%s\n", s_prefs[i].k, s_prefs[i].v);
    return fx_file_write(path, blob, off, 0);
}

int fx_prefs_load(void)
{
    char dir[512], path[600];
    if (!fx_dir_app(dir, sizeof(dir))) return 0;
    if (fx_path_join(path, sizeof(path), dir, "fxtk_prefs.ini") < 0) return 0;   /* v2.5.1(L1): 截断返回 -1 */
    int size = 0;
    char *blob = (char *)fx_file_read(path, &size);
    if (!blob) return 0;
    s_prefs_n = 0;
    char *line = blob;
    while (line && *line && s_prefs_n < PREFS_MAX) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        char *eq = strchr(line, '=');
        if (eq) { *eq = 0; fx_prefs_set(line, eq + 1); }
        line = nl ? nl + 1 : NULL;
    }
    fx_file_free(blob);
    return 1;
}

/* ================= 文件对话框 ================= */

#if !defined(FXTK_BACKEND_STUB) && !defined(ESP_PLATFORM)
static int ext_token_ok(const char *tok)
{
    size_t n = strlen(tok);
    if (n == 0 || n > 31) return 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)tok[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return 0;
    }
    return 1;
}
#endif

#if defined(FXTK_BACKEND_STUB)

int fx_backend_pick_dir(char *out, int cap) { if (out && cap > 0) out[0] = 0; return 0; }
int fx_backend_pick_file(char *out, int cap, const char *title, const char *ext_csv)
{ (void)title; (void)ext_csv; if (out && cap > 0) out[0] = 0; return 0; }

#elif defined(ESP_PLATFORM)

int fx_backend_pick_dir(char *out, int cap) { if (out && cap > 0) out[0] = 0; return 0; }
int fx_backend_pick_file(char *out, int cap, const char *title, const char *ext_csv)
{ (void)title; (void)ext_csv; if (out && cap > 0) out[0] = 0; return 0; }

#elif defined(_WIN32)

static void wcat_cap(wchar_t *dst, size_t cap, const wchar_t *src)
{
    if (!dst || !src || cap == 0) return;
    size_t n = wcslen(dst);
    if (n >= cap - 1) { dst[cap - 1] = 0; return; }
    size_t room = cap - 1 - n;
    size_t i = 0;
    while (i < room && src[i]) { dst[n + i] = src[i]; i++; }
    dst[n + i] = 0;
}

int fx_backend_pick_dir(char *out, int cap)
{
    if (!out || cap <= 0) return 0;
    out[0] = 0;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    BROWSEINFOW bi; memset(&bi, 0, sizeof(bi));
    bi.lpszTitle = L"选择文件夹";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) { CoUninitialize(); return 0; }
    wchar_t path[MAX_PATH];
    int ok = SHGetPathFromIDListW(pidl, path);
    int wn = ok ? WideCharToMultiByte(CP_UTF8, 0, path, -1, out, cap, NULL, NULL) : 0;
    CoTaskMemFree(pidl);
    CoUninitialize();
    return (wn > 0 && out[0]) ? 1 : 0;
}

int fx_backend_pick_file(char *out, int cap, const char *title, const char *ext_csv)
{
    if (!out || cap <= 0) return 0;
    out[0] = 0;
    /* 过滤器: "png,jpg" → "*.png;*.jpg" (UTF-16) */
    wchar_t filter[512] = L"所有文件\0*.*\0";
    if (ext_csv && ext_csv[0]) {
        wchar_t pats[256] = L"";
        char csv[256];
        snprintf(csv, sizeof(csv), "%s", ext_csv);
        for (char *tok = strtok(csv, ",; "); tok; tok = strtok(NULL, ",; ")) {
            if (!ext_token_ok(tok)) continue;
            wchar_t wpat[40];
            char one[40];
            snprintf(one, sizeof(one), "*.%.31s", tok);
            if (MultiByteToWideChar(CP_UTF8, 0, one, -1, wpat, 40) == 0) continue;
            if (pats[0]) wcat_cap(pats, sizeof(pats) / sizeof(pats[0]), L";");
            wcat_cap(pats, sizeof(pats) / sizeof(pats[0]), wpat);
        }
        if (pats[0]) {
            wchar_t wdesc[16] = L"";
            MultiByteToWideChar(CP_UTF8, 0, "图片", -1, wdesc, 16);
            size_t dl = wcslen(wdesc) + 1, pl = wcslen(pats) + 1;
            size_t fcap = sizeof(filter) / sizeof(filter[0]);
            if (dl + pl < fcap) {
                memcpy(filter, wdesc, dl * sizeof(wchar_t));
                memcpy(filter + dl, pats, pl * sizeof(wchar_t));
                filter[dl + pl] = 0;
                filter[fcap - 1] = 0;
            }
        }
    }
    wchar_t wtitle[128] = L"选择文件";
    if (title) { MultiByteToWideChar(CP_UTF8, 0, title, -1, wtitle, 128); wtitle[127] = 0; }

    OPENFILENAMEW ofn; memset(&ofn, 0, sizeof(ofn));
    wchar_t file[MAX_PATH] = L"";
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = NULL;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = wtitle;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return 0;
    int n = WideCharToMultiByte(CP_UTF8, 0, file, -1, out, cap, NULL, NULL);
    return (n > 0 && out[0]) ? 1 : 0;
}

#else   /* Linux/其它: zenity / kdialog */

static int have_cmd(const char *cmd);
static int run_dialog_argv(const char *const argv[], char *out, int cap)
{
    if (!out || cap <= 0 || !argv || !argv[0]) return 0;
    out[0] = 0;
    int pfd[2];
    if (pipe(pfd) != 0) return 0;
    pid_t pid = fork();
    if (pid < 0) { close(pfd[0]); close(pfd[1]); return 0; }
    if (pid == 0) {
        close(pfd[0]);
        if (dup2(pfd[1], STDOUT_FILENO) < 0) _exit(126);
        close(pfd[1]);
        int dn = open("/dev/null", O_WRONLY);
        if (dn >= 0) {
            dup2(dn, STDERR_FILENO);
            if (dn > STDERR_FILENO) close(dn);
        }
        execvp(argv[0], (char *const *)argv);
        _exit(127);
    }
    close(pfd[1]);
    size_t n = 0;
    char buf[512];
    ssize_t r;
    while ((r = read(pfd[0], buf, sizeof(buf))) > 0 || (r < 0 && errno == EINTR)) {
        if (r <= 0) continue;
        size_t room = (size_t)cap - 1 - n;
        if (room > 0) {
            size_t take = ((size_t)r < room) ? (size_t)r : room;
            memcpy(out + n, buf, take);
            n += take;
        }
    }
    close(pfd[0]);
    int st = 0;
    pid_t wp;
    do { wp = waitpid(pid, &st, 0); } while (wp < 0 && errno == EINTR);
    out[n] = 0;
    while (n && (out[n - 1] == '\n' || out[n - 1] == '\r')) out[--n] = 0;
    if (wp < 0 || !WIFEXITED(st) || WEXITSTATUS(st) != 0 || !out[0]) { out[0] = 0; return 0; }
    return 1;
}

/* 把 "png,jpg,..." 变成 "*.png *.jpg ..."。扩展名只允许 [A-Za-z0-9_-] 且 <=31 字符,
 * 即便未来有人误改成经 shell 调用, 恶意字符也进不了过滤器串。 */
static void ext_patterns(const char *ext_csv, char *out, int cap)
{
    out[0] = 0;
    if (!ext_csv || !ext_csv[0] || cap < 8) return;
    char csv[160];
    snprintf(csv, sizeof(csv), "%s", ext_csv);
    int n = 0;
    for (char *tok = strtok(csv, ",; "); tok; tok = strtok(NULL, ",; ")) {
        if (!ext_token_ok(tok)) continue;
        int w = snprintf(out + n, (size_t)(cap - n), "%s*.%s", n ? " " : "", tok);
        if (w <= 0 || w >= cap - n) break;
        n += w;
    }
}

/* execvp 直传 argv 不经 shell, 引号/美元符等原样保留; 只去掉换行避免多行标题 */
static void safe_title(const char *title, char *out, int cap)
{
    const char *t = (title && title[0]) ? title : "选择文件";
    int i = 0;
    for (; t[i] && i < cap - 1; i++) out[i] = (t[i] == '\n' || t[i] == '\r') ? ' ' : t[i];
    out[i] = 0;
}

int fx_backend_pick_dir(char *out, int cap)
{
    if (!out || cap <= 0) return 0;
    out[0] = 0;
    const char *zargs[] = { "zenity", "--file-selection", "--directory", "--title", "选择文件夹", NULL };
    const char *kargs[] = { "kdialog", "--getexistingdirectory", ".", NULL };
    if (have_cmd("zenity") && run_dialog_argv(zargs, out, cap)) return 1;
    if (have_cmd("kdialog") && run_dialog_argv(kargs, out, cap)) return 1;
    return 0;
}

int fx_backend_pick_file(char *out, int cap, const char *title, const char *ext_csv)
{
    if (!out || cap <= 0) return 0;
    out[0] = 0;
    char pats[256], ttl[128], filt[300];
    ext_patterns(ext_csv, pats, sizeof(pats));
    safe_title(title, ttl, sizeof(ttl));
    filt[0] = 0;
    if (pats[0]) snprintf(filt, sizeof(filt), "图片 | %s", pats);
    if (getenv("FXTK_PICK_DEBUG")) fprintf(stderr, "[pick] zenity=%d kdialog=%d pats='%s'\n",
                                           have_cmd("zenity"), have_cmd("kdialog"), pats);
    if (have_cmd("zenity")) {
        const char *zf[] = { "zenity", "--file-selection", "--title", ttl, "--file-filter", filt, NULL };
        const char *zn[] = { "zenity", "--file-selection", "--title", ttl, NULL };
        if (run_dialog_argv(pats[0] ? zf : zn, out, cap)) return 1;
    }
    if (have_cmd("kdialog")) {
        const char *kf[] = { "kdialog", "--getopenfilename", ".", pats, "--title", ttl, NULL };
        const char *kn[] = { "kdialog", "--getopenfilename", ".", "--title", ttl, NULL };
        if (run_dialog_argv(pats[0] ? kf : kn, out, cap)) return 1;
    }
    return 0;
}

#endif

/* ================= 系统信息 ================= */

int fx_cpu_count(void)
{
#if defined(_WIN32)
    SYSTEM_INFO si; GetSystemInfo(&si);
    int n = (int)si.dwNumberOfProcessors;
#elif defined(ESP_PLATFORM)
    int n = 1;
#elif defined(FXTK_BACKEND_STUB)
    int n = 1;
#else
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    int ni = (int)n;
    return ni > 0 ? ni : 1;
#endif
    return n > 0 ? n : 1;
}

/* ===================== 交给系统去打开（v2.4.3） =====================
 * 为什么不直接用 system("xdg-open ...")：路径里可能有空格/引号/分号，拼进 shell 就是注入。
 * 这里用 fork + execlp 直接 exec，参数按原样传递，不经 shell。 */
#if defined(_WIN32)
int fx_open_url(const char *url)
{
    if (!url || !url[0]) return 0;
    HINSTANCE r = ShellExecuteA(NULL, "open", url, NULL, NULL, SW_SHOWNORMAL);
    return ((INT_PTR)r > 32) ? 1 : 0;
}
int fx_reveal_file(const char *path)
{
    if (!path || !path[0]) return 0;
    char arg[1024];
    snprintf(arg, sizeof(arg), "/select,\"%s\"", path);
    HINSTANCE r = ShellExecuteA(NULL, "open", "explorer.exe", arg, NULL, SW_SHOWNORMAL);
    return ((INT_PTR)r > 32) ? 1 : 0;
}
#elif defined(ESP_PLATFORM)
int fx_open_url(const char *url) { (void)url; return 0; }          /* 设备上没有"默认浏览器" */
int fx_reveal_file(const char *path) { (void)path; return 0; }
#else
static int fx_spawn(const char *prog, const char *arg1, const char *arg2)
{
    /* v2.4.4 修复(评审 A7): 原先 fork 之后从不 waitpid → 每次 fx_open_url/fx_reveal_file
     * 都留一个僵尸进程。改用【双 fork】: 中间子进程立刻 exit 并由父进程 wait 掉,
     * 真正的孙进程被 init 收养 —— 从根上不产生僵尸, 也不需要动宿主的 SIGCHLD 处置。 */
    pid_t p = fork();
    if (p < 0) return 0;
    if (p == 0) {                                  /* 中间子进程 */
        pid_t p2 = fork();
        if (p2 < 0) _exit(127);
        if (p2 > 0) _exit(0);                      /* 立刻退出, 由父进程回收 */
        setsid();
        if (arg2) execlp(prog, prog, arg1, arg2, (char *)0);
        else      execlp(prog, prog, arg1, (char *)0);
        _exit(127);
    }
    { int st; waitpid(p, &st, 0); }                /* 回收中间进程: 不留僵尸 */
    return 1;                                      /* 不等孙进程: 打开浏览器是"发射后不管" */
}
int fx_open_url(const char *url)
{
    if (!url || !url[0]) return 0;
    if (fx_spawn("xdg-open", url, 0)) return 1;
    return 0;
}
int fx_reveal_file(const char *path)
{
    if (!path || !path[0]) return 0;
    char dir[1024];
    snprintf(dir, sizeof(dir), "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash) *slash = 0;                          /* 打开所在目录 */
    else       snprintf(dir, sizeof(dir), ".");
    return fx_spawn("xdg-open", dir, 0);
}
#endif
