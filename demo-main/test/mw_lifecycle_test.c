/* mw_lifecycle_test.c — 多窗口生命周期与槽位管理自检 (需要 X11/Win32 显示环境, 不进默认无头 test)
 *
 * 验证 v2.5.8 多窗口窗口管理契约:
 *   1. 销毁单个非主窗口后 fxtk_win_quit() 仍为 0, 其余窗口 alive 保持 1;
 *   2. 被销毁的槽位可被后续 create 复用且 id 稳定不漂移, 新窗口 alive=1;
 *   3. 对已销毁 id 的 show/move/resize/title/begin/end 调用是安全空操作(不崩);
 *   4. move/resize 生效; 关闭到最后一扇窗口时触发 quit 请求。
 */
#include "fxtk_win.h"
#include "fxtk.h"
#include <stdio.h>

extern void fxtk_mw_register(void);

int main(void)
{
    int ok = 1;
    fxtk_mw_register();
    if (fxtk_win_init() != 0) { printf("MW init failed\n"); return 1; }

    int a = fxtk_win_create(300, 200, 10, 10, "WinA");
    int b = fxtk_win_create(320, 210, 350, 10, "窗口B");
    int c = fxtk_win_create(340, 220, 700, 10, "WinC");
    for (int i = 0; i < 10; i++) fxtk_win_poll();
    if (a < 0 || b < 0 || c < 0 || a == b || b == c) { printf("bad ids %d %d %d\n", a, b, c); return 1; }
    if (!fxtk_win_alive(a) || !fxtk_win_alive(b) || !fxtk_win_alive(c)) { printf("initial alive failed\n"); ok = 0; }

    fxtk_win_destroy(b);
    for (int i = 0; i < 10; i++) fxtk_win_poll();
    printf("after destroy b: alive(a,b,c)=%d,%d,%d quit=%d count=%d\n",
           fxtk_win_alive(a), fxtk_win_alive(b), fxtk_win_alive(c), fxtk_win_quit(), fxtk_win_count());
    if (fxtk_win_alive(b) || !fxtk_win_alive(a) || !fxtk_win_alive(c) || fxtk_win_quit()) ok = 0;

    /* 对已销毁 id 的操作必须安全忽略 */
    fxtk_win_show(b, 1); fxtk_win_move(b, 5, 5); fxtk_win_resize(b, 50, 50); fxtk_win_title(b, "gone");
    fxtk_win_begin(b); fxtk_win_end(b);

    int b2 = fxtk_win_create(330, 215, 350, 20, "窗口B2");
    for (int i = 0; i < 5; i++) fxtk_win_poll();
    printf("reused slot b2=%d (old b=%d), alive=%d\n", b2, b, fxtk_win_alive(b2));
    if (b2 != b || !fxtk_win_alive(b2)) ok = 0;

    fxtk_win_move(c, 120, 77);
    fxtk_win_resize(b2, 410, 260);
    for (int i = 0; i < 10; i++) fxtk_win_poll();
    if (fxtk_win_width(b2) != 410 || fxtk_win_height(b2) != 260) {
        printf("resize mismatch w=%d h=%d\n", fxtk_win_width(b2), fxtk_win_height(b2)); ok = 0;
    }

    fxtk_win_destroy(b2);
    for (int i = 0; i < 5; i++) fxtk_win_poll();
    if (fxtk_win_quit()) { printf("quit too early after closing b2\n"); ok = 0; }
    fxtk_win_destroy(c);
    for (int i = 0; i < 5; i++) fxtk_win_poll();
    if (fxtk_win_quit()) { printf("quit too early while a still alive\n"); ok = 0; }
    fxtk_win_destroy(a);
    for (int i = 0; i < 5; i++) fxtk_win_poll();
    if (!fxtk_win_quit()) { printf("should quit after last window closed\n"); ok = 0; }

    printf("MW lifecycle: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
