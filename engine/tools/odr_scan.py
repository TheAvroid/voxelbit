#!/usr/bin/env python3
# ---------------------------------------------------------------------------
# odr_scan.py -- what in a header changes meaning when it is in MORE THAN ONE
# translation unit.
#
# The engine was one translation unit, so a header could say
#     static int gCount = 0;            // ONE counter
#     static Foo &cache() { static Foo f; return f; }   // ONE cache
# and mean one of each. Compiled into several .cpp files, each gets its OWN
# copy, silently -- the build is clean and the program is wrong. And a plain
#     int gCount = 0;   /   void helper() { ... }
# defined in a header becomes a duplicate-symbol link error.
#
# Reports, at namespace scope of every header under src/:
#   STATIC-VAR   mutable `static` variable          -> make it `inline`
#   STATIC-FN    `static` function holding a mutable `static` local -> `inline`
#   ANON-NS      anything in an anonymous namespace (same problem as static)
#   NONINLINE    non-inline, non-template function or variable definition
#                (a link error later, cheaper to fix now)
# ---------------------------------------------------------------------------
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from outline import lex, sig, match, TRIVIA  # noqa: E402


def scan(path, report):
    src = open(path, encoding='utf-8', errors='replace').read()
    toks = lex(src)
    n = len(toks)

    def line(k):
        return src.count('\n', 0, toks[k].s) + 1

    def walk(a, b, anon):
        i = a
        chunk = a
        paren = 0
        while i < b:
            t = toks[i]
            if t.kind == 'pp':
                chunk = i + 1
                i += 1
                continue
            if t.kind != 'punct':
                i += 1
                continue
            x = t.text
            if x in '([':
                paren += 1
            elif x in ')]':
                paren -= 1
            elif x == ';' and paren == 0:
                decl(chunk, i, None, anon)
                chunk = i + 1
            elif x == '{' and paren == 0:
                s = sig(toks, chunk, i)
                w = [toks[k].text for k in s]
                j = match(toks, i, b)
                if w[:1] == ['namespace']:
                    walk(i + 1, j, anon or len(w) == 1)
                    i = j + 1
                    chunk = i
                    continue
                if w[:2] == ['extern', '"C"'] or (w and w[0] == 'extern' and len(w) == 2):
                    walk(i + 1, j, anon)
                    i = j + 1
                    chunk = i
                    continue
                kind = decl(chunk, i, j, anon)
                if kind == 'fn':
                    i = j + 1
                    chunk = i
                    continue
                i = j + 1      # type body / initialiser: the declaration goes on to ';'
                continue
            i += 1

    def decl(a, brace, close, anon):
        s = sig(toks, a, brace)
        if not s:
            return None
        w = [toks[k].text for k in s]
        if w[0] in ('struct', 'class', 'union', 'enum', 'typedef', 'using', 'template',
                    'friend', 'static_assert') or w[0].startswith('FALCOR'):
            if w[0] == 'template':
                return 'fn' if close is not None and is_fn(s) else None
            # `struct X { } gX;` would be a variable -- rare, ignore
            return None
        if w[0] == 'extern' and close is None:
            return None
        fn = is_fn(s)
        if fn and close is None:
            return None      # a declaration
        if fn:
            body = src[toks[brace].s:toks[close].e]
            if 'static' in w[:3] or anon:
                if has_mutable_static_local(brace, close):
                    report.append((path, line(s[0]), 'STATIC-FN' if not anon else 'ANON-NS',
                                   name_of(s)))
            elif 'inline' not in w and 'constexpr' not in w and not anon:
                report.append((path, line(s[0]), 'NONINLINE', name_of(s)))
            return 'fn'
        # a variable
        if 'constexpr' in w or ('const' in w and 'static' in w and '*' not in w) :
            return None
        if anon:
            report.append((path, line(s[0]), 'ANON-NS', ' '.join(w[:6])))
            return None
        if 'static' in w and 'inline' not in w:
            report.append((path, line(s[0]), 'STATIC-VAR', ' '.join(w[:8])))
            return None
        if 'inline' not in w and 'static' not in w and 'const' not in w and 'extern' not in w:
            report.append((path, line(s[0]), 'NONINLINE-VAR', ' '.join(w[:8])))
        return None

    def is_fn(s):
        # a top-level paren group followed by qualifiers / nothing, no '=' before it
        depth = 0
        seen_paren = False
        for k in s:
            tx = toks[k].text
            if tx == '=' and depth == 0 and not seen_paren:
                return False
            if tx == '(':
                if depth == 0:
                    seen_paren = True
                depth += 1
            elif tx == ')':
                depth -= 1
        return seen_paren and not any(toks[k].text == '=' for k in s[-2:])

    def name_of(s):
        for q in range(len(s)):
            if toks[s[q]].text == '(' and q > 0:
                return toks[s[q - 1]].text
        return '?'

    def has_mutable_static_local(a, b):
        for k in range(a, b):
            if toks[k].kind == 'id' and toks[k].text == 'static':
                nxt = [toks[q].text for q in sig(toks, k + 1, min(b, k + 6))]
                if 'constexpr' in nxt[:2] or (nxt[:1] == ['const'] and 'char' in nxt[:3]):
                    continue
                return True
        return False

    walk(0, n, False)


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else 'src'
    report = []
    for dp, dn, fn in os.walk(root):
        for f in fn:
            if f.endswith('.h'):
                try:
                    scan(os.path.join(dp, f), report)
                except Exception as e:  # noqa: BLE001
                    print('?? %s: %s' % (os.path.join(dp, f), e))
    for p, ln, kind, what in sorted(report):
        print('%-14s %s:%d  %s' % (kind, p.replace('\\', '/'), ln, what))
    print('# %d findings' % len(report))


if __name__ == '__main__':
    main()
