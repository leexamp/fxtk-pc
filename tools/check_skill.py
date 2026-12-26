#!/usr/bin/env python3
"""fxtk skill 防幻觉检查:

1. SKILL.md 里出现的每个 fx_*/fxtk_* 标识符都必须在公开头文件中真实存在
   (唯独 nonexistent-apis 注释里列出的反例除外, 且反例必须确实不存在);
2. SKILL.md 行内代码里固定参数个数的调用 `name(a, b, ...)` 参数个数必须与头文件声明一致;
3. SKILL.md 里提到的 FX_XXX 常量/枚举值必须在公开头文件里出现过;
4. skills/fxtk-gui/*.c 参考代码里调用的 fx_*/fxtk_* 也必须真实声明。
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKILL_DIR = os.path.join(ROOT, 'skills', 'fxtk-gui')
HEADERS = [
    'components/fxtk/fxtk.h', 'components/fxtk/fxtk_desktop.h', 'components/fxtk/fxtk_image.h',
    'components/fxtk/fxtk_effects.h', 'components/fxtk/fxtk_backends.h', 'components/fxtk/fxtk_fs.h',
    'components/fxtk/fxtk_wm.h', 'drivers/fxtk_app.h',
]
IDENT_RE = re.compile(r'\b(?:fx|fxtk)_[A-Za-z0-9_]+(?<!_)\b(?![.\\])')


def strip_comments(s):
    s = re.sub(r'/\*.*?\*/', '', s, flags=re.S)
    return re.sub(r'//[^\n]*', '', s)


def split_args(s):
    parts, buf, depth = [], [], 0
    in_str = None
    for ch in s:
        if in_str:
            buf.append(ch)
            if ch == in_str:
                in_str = None
            continue
        if ch in ('"', "'"):
            in_str = ch
            buf.append(ch)
        elif ch in '([{':
            depth += 1
            buf.append(ch)
        elif ch in ')]}':
            depth -= 1
            buf.append(ch)
        elif ch == ',' and depth == 0:
            parts.append(''.join(buf).strip())
            buf = []
        else:
            buf.append(ch)
    tail = ''.join(buf).strip()
    if tail or parts:
        parts.append(tail)
    return parts


def main():
    funcs = {}          # name -> set of fixed arities (variadic excluded from arity set)
    variadic = set()
    all_ident = set()
    all_const = set()

    for rel in HEADERS:
        raw = open(os.path.join(ROOT, rel), encoding='utf-8').read()
        code = strip_comments(raw)
        for m in re.finditer(r'#define\s+((?:fx|fxtk)_[A-Za-z0-9_]+)(?:\(([^)]*)\))?', code):
            name, params = m.group(1), m.group(2)
            all_ident.add(name)
            if params is not None:
                ps = split_args(params) if params.strip() else []
                if any('...' in p for p in ps):
                    variadic.add(name)
                else:
                    funcs.setdefault(name, set()).add(len(ps))
        all_ident.update(re.findall(r'\b(?:fx|fxtk)_[A-Za-z0-9_]+\b', code))
        for m in re.finditer(r'\b((?:fx|fxtk)_[A-Za-z0-9_]+)\s*\(([^;{}()]*(?:\([^()]*\)[^;{}()]*)*)\)', code):
            name, params = m.group(1), m.group(2)
            all_ident.add(name)
            ps = [] if params.strip() in ('', 'void') else split_args(params)
            if any('...' in p for p in ps):
                variadic.add(name)
            else:
                funcs.setdefault(name, set()).add(len(ps))
        all_const.update(re.findall(r'\bFX_[A-Z][A-Z0-9_]+\b', code))

    errors = []
    md_path = os.path.join(SKILL_DIR, 'SKILL.md')
    md = open(md_path, encoding='utf-8').read()

    m = re.search(r'<!--\s*nonexistent-apis:\s*([^>]+?)-->', md)
    if not m:
        errors.append('SKILL.md 缺少 <!-- nonexistent-apis: ... --> 反例声明注释')
        fakes = set()
    else:
        fakes = set(re.findall(r'(?:fx|fxtk)_[A-Za-z0-9_]+', m.group(1)))

    for f in sorted(fakes):
        if f in all_ident:
            errors.append('反例 %s 其实已在公开头文件声明, 不能列为不存在 API' % f)

    md_scan = md[:m.start()] + md[m.end():] if m else md
    for tok in sorted(set(IDENT_RE.findall(md_scan))):
        if tok not in all_ident and tok not in fakes:
            errors.append('SKILL.md 提到未声明的符号: %s' % tok)
    for f in sorted(fakes):
        if f not in md:
            errors.append('nonexistent-apis 注释里的 %s 未在正文反例表出现' % f)

    for tok in sorted(set(re.findall(r'`\s*(FX_[A-Z][A-Z0-9_]+)\s*`', md))):
        if tok not in all_const:
            errors.append('SKILL.md 提到未定义的 FX_ 常量/枚举: %s' % tok)

    for cm in re.finditer(r'`([^`\n]+)`', md):
        expr = cm.group(1).strip()
        fm = re.match(r'^((?:fx|fxtk)_[A-Za-z0-9_]+)\((.*)\)$', expr)
        if not fm:
            continue
        name, inner = fm.group(1), fm.group(2)
        if name in fakes or name not in all_ident or name in variadic or '...' in inner:
            continue
        nargs = len(split_args(inner)) if inner.strip() else 0
        if not inner.strip():
            continue
        allowed = funcs.get(name, set())
        if allowed and nargs not in allowed:
            errors.append('SKILL.md 调用参数个数不符: `%s` (应为 %s 个参数, 写了 %d 个)' % (expr, sorted(allowed), nargs))

    for fn in sorted(os.listdir(SKILL_DIR)):
        if not fn.endswith('.c'):
            continue
        src = strip_comments(open(os.path.join(SKILL_DIR, fn), encoding='utf-8').read())
        for tok in sorted(set(IDENT_RE.findall(src))):
            if tok not in all_ident:
                errors.append('%s 引用了未声明符号 %s' % (fn, tok))

    if errors:
        print('[skill] FAIL:')
        for e in errors:
            print('  -', e)
        return 1
    print('[skill] OK: API/常量符号真实存在 + 调用参数个数一致 + 参考代码符号有效')
    return 0


if __name__ == '__main__':
    sys.exit(main())
