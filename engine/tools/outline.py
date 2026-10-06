#!/usr/bin/env python3
# ---------------------------------------------------------------------------
# outline.py -- move member-function BODIES out of a class body into a .cpp.
#
# (user 2026-10-04: "go and implement all 5 bullet points" -- the
#  compile-unit split.) The engine was one translation unit: every method of
# ForestApp and World was defined inside its class, in a header, so every edit
# anywhere recompiled all of it. This turns
#
#     struct/class body (or an .inl included INSIDE one):
#         // what it does
#         bool thing(int a, float b = 2.0f) const {
#             ...
#         }
#
# into a declaration that stays where it was, comment and default argument
# included --
#
#         // what it does
#         bool thing(int a, float b = 2.0f) const;
#
# -- and an out-of-class definition appended to a .cpp:
#
#     auto World::thing(int a, float b) const -> bool {
#         ...
#     }
#
# THE TRAILING RETURN TYPE IS DELIBERATE. A return type written inside the
# class can name a nested type (`Hit`, `Slot`) unqualified; out of the class it
# would need `World::Hit`. After `World::thing(`, lookup is in class scope, so
# `-> Hit` means exactly what it meant before -- no type needs to be rewritten.
#
# WHAT STAYS INLINE (left exactly as it was):
#   * bodies shorter than --min-lines (small accessors stay inlinable across
#     translation units -- this is not built with LTCG);
#   * constructors and destructors, conversion operators, templates,
#     constexpr/consteval, friends, deduced `auto` returns;
#   * anything this parser is not sure about. Every skip is reported.
#
# A body inside `#if X` / `#else` at class scope gets its definition wrapped in
# a replay of the same branch (`#if X` + empty + `#else` + body + `#endif`).
#
# It edits text, so the COMPILER is the check -- and the census (tree, rock,
# flower counts) and the regression flags are the check that nothing moved.
# ---------------------------------------------------------------------------
import argparse
import re
import sys

# --- lexer ------------------------------------------------------------------

class Tok:
    __slots__ = ('kind', 's', 'e', 'text')

    def __init__(self, kind, s, e, text):
        self.kind, self.s, self.e, self.text = kind, s, e, text

    def __repr__(self):
        return '%s(%r)' % (self.kind, self.text)


_PUNCT3 = ('...', '<<=', '>>=', '->*', '<=>')
_PUNCT2 = ('::', '->', '++', '--', '<<', '>>', '<=', '>=', '==', '!=', '&&', '||',
           '+=', '-=', '*=', '/=', '%=', '&=', '|=', '^=', '.*', '##')
_ident_re = re.compile(r'[A-Za-z_]\w*')
_num_re = re.compile(r"\.?\d(?:[eEpP][+-]|[\w.']|)*")


def lex(src):
    toks = []
    i, n = 0, len(src)
    line_start = True        # only whitespace so far on this line
    while i < n:
        c = src[i]
        if c == '\n':
            toks.append(Tok('nl', i, i + 1, '\n'))
            i += 1
            line_start = True
            continue
        if c in ' \t\r\f\v':
            j = i
            while j < n and src[j] in ' \t\r\f\v':
                j += 1
            toks.append(Tok('ws', i, j, src[i:j]))
            i = j
            continue
        if c == '\\' and i + 1 < n and src[i + 1] == '\n':
            toks.append(Tok('ws', i, i + 2, src[i:i + 2]))
            i += 2
            continue
        if c == '#' and line_start:
            # a whole directive, with its backslash continuations; a // comment
            # at its end is part of it
            j = i
            while j < n:
                if src[j] == '\n':
                    if src[j - 1] == '\\':
                        j += 1
                        continue
                    break
                if src.startswith('/*', j):
                    k = src.find('*/', j + 2)
                    j = n if k < 0 else k + 2
                    continue
                j += 1
            toks.append(Tok('pp', i, j, src[i:j]))
            i = j
            continue
        line_start = False
        if src.startswith('//', i):
            j = src.find('\n', i)
            j = n if j < 0 else j
            toks.append(Tok('comment', i, j, src[i:j]))
            i = j
            continue
        if src.startswith('/*', i):
            j = src.find('*/', i + 2)
            j = n if j < 0 else j + 2
            toks.append(Tok('comment', i, j, src[i:j]))
            i = j
            continue
        m = re.compile(r'(?:u8|u|U|L)?R"([^()\\ ]{0,16})\(').match(src, i)
        if m:
            close = ')' + m.group(1) + '"'
            j = src.find(close, m.end())
            j = n if j < 0 else j + len(close)
            toks.append(Tok('str', i, j, src[i:j]))
            i = j
            continue
        m = re.compile(r'(?:u8|u|U|L)?(["\'])').match(src, i)
        if m and (m.end() - i == 1 or not _ident_re.match(src, i) or
                  _ident_re.match(src, i).end() == m.end() - 1):
            q = m.group(1)
            j = m.end()
            while j < n and src[j] != q:
                if src[j] == '\\':
                    j += 1
                elif src[j] == '\n':
                    break
                j += 1
            j = min(j + 1, n)
            toks.append(Tok('str' if q == '"' else 'chr', i, j, src[i:j]))
            i = j
            continue
        m = _ident_re.match(src, i)
        if m:
            toks.append(Tok('id', i, m.end(), m.group(0)))
            i = m.end()
            continue
        m = _num_re.match(src, i)
        if m and (c.isdigit() or (c == '.' and i + 1 < n and src[i + 1].isdigit())):
            toks.append(Tok('num', i, m.end(), m.group(0)))
            i = m.end()
            continue
        for p in _PUNCT3 + _PUNCT2:
            if src.startswith(p, i):
                toks.append(Tok('punct', i, i + len(p), p))
                i += len(p)
                break
        else:
            toks.append(Tok('punct', i, i + 1, c))
            i += 1
    return toks


TRIVIA = ('ws', 'nl', 'comment')


def sig(toks, a, b):
    """indices of the significant tokens in [a, b)"""
    return [k for k in range(a, b) if toks[k].kind not in TRIVIA]


def match(toks, i, end=None):
    """index of the bracket closing toks[i] ({ ( [), preprocessor ignored"""
    o = toks[i].text
    c = {'{': '}', '(': ')', '[': ']'}[o]
    d = 0
    end = len(toks) if end is None else end
    for k in range(i, end):
        t = toks[k]
        if t.kind != 'punct':
            continue
        if t.text == o:
            d += 1
        elif t.text == c:
            d -= 1
            if d == 0:
                return k
    raise ValueError('unbalanced %s at offset %d' % (o, toks[i].s))


# --- class-scope parse --------------------------------------------------------

QUALS = {'const', 'volatile', '&', '&&', 'noexcept', 'override', 'final', 'throw'}
SPEC_DROP = {'static', 'inline', 'virtual', 'explicit'}
SPEC_KEEP_INLINE = {'constexpr', 'consteval', 'friend', 'template', '__forceinline',
                    'typedef', 'using'}
TYPE_KW = {'struct', 'class', 'union', 'enum'}


class Func:
    pass


def parse_scope(src, toks, a, b, class_name):
    """walk class-scope tokens [a, b); yield ('func', Func) / ('skip', why, line)"""
    out = []
    cond = []            # preprocessor conditional frames: list of directive texts
    i = a
    chunk = a
    paren = 0
    while i < b:
        t = toks[i]
        if t.kind == 'pp' and paren == 0:
            d = t.text.lstrip('#').strip()
            word = d.split()[0] if d.split() else ''
            if word in ('if', 'ifdef', 'ifndef'):
                cond.append([t.text.strip()])
            elif word in ('elif', 'else'):
                if cond:
                    cond[-1].append(t.text.strip())
            elif word == 'endif':
                if cond:
                    cond.pop()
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
            chunk = i + 1
        elif x == ':' and paren == 0:
            s = sig(toks, chunk, i)
            if len(s) == 1 and toks[s[0]].text in ('public', 'private', 'protected'):
                chunk = i + 1
        elif x == '{' and paren == 0:
            kind, info = classify(src, toks, chunk, i, class_name)
            j = match(toks, i, b)
            if kind == 'func':
                f = info
                f.body_open, f.body_close = i, j
                f.cond = [list(fr) for fr in cond]
                out.append(('func', f))
                i = j + 1
                chunk = i
                continue
            if kind == 'ctor':
                # an init list may hold member brace-inits before the body
                k = i
                while True:
                    jj = match(toks, k, b)
                    prev = sig(toks, chunk, k)
                    pt = toks[prev[-1]].text if prev else ''
                    if pt in (')', '}', 'noexcept', 'const') or toks[prev[-1]].kind != 'id' and pt != '>':
                        # that WAS the body
                        out.append(('skip', 'constructor', src.count('\n', 0, toks[chunk].s) + 1))
                        i = jj + 1
                        chunk = i
                        break
                    # member brace-init: carry on to the next {
                    k2 = jj + 1
                    while k2 < b and not (toks[k2].kind == 'punct' and toks[k2].text == '{'):
                        k2 += 1
                    k = k2
                continue
            if kind == 'skipfunc':
                out.append(('skip', info, src.count('\n', 0, toks[chunk].s) + 1))
                i = j + 1
                chunk = i
                continue
            # a nested type or a brace-initialised member: jump over the braces,
            # the declaration goes on to its ';'
            i = j + 1
            continue
        i += 1
    return out


def classify(src, toks, a, brace, class_name):
    s = sig(toks, a, brace)
    if not s:
        return 'other', None
    words = [toks[k].text for k in s]
    first = words[0]
    if first in TYPE_KW or (first == 'typedef') or first == 'namespace':
        return 'other', None
    if first == 'template':
        return 'skipfunc', 'template'
    # a top-level '=' before any paren -> data member initialiser
    depth = 0
    for k in s:
        tx = toks[k].text
        if tx in ('(', '['):
            depth += 1
        elif tx in (')', ']'):
            depth -= 1
        elif tx == '=' and depth == 0:
            return 'other', None
    last = toks[s[-1]]
    # the parameter group: try top-level paren groups from the last one back
    groups = []
    depth = 0
    for idx, k in enumerate(s):
        tx = toks[k].text
        if tx == '(':
            if depth == 0:
                groups.append([idx, None])
            depth += 1
        elif tx == ')':
            depth -= 1
            if depth == 0 and groups:
                groups[-1][1] = idx
    if not groups:
        return 'other', None          # brace-init member, e.g. `int x{3}`
    for gi in range(len(groups) - 1, -1, -1):
        o, c = groups[gi]
        if c is None:
            continue
        before = toks[s[o - 1]].text if o > 0 else ''
        if before in ('noexcept', 'decltype', 'alignas', '__declspec', 'throw', 'sizeof'):
            continue
        tail = s[c + 1:]
        ok, trailing, init = scan_tail(toks, tail)
        if init:
            # `Foo(...) : a(1), b{2} {` -- a constructor with an init list
            return 'ctor', None
        if not ok:
            continue
        # the name
        if o == 0:
            return 'other', None
        name_end = o            # exclusive, in s
        # operator forms
        op = None
        for q in range(o - 1, -1, -1):
            if toks[s[q]].text == 'operator':
                op = q
                break
            if toks[s[q]].kind == 'id' and q == o - 1:
                break
        if op is not None:
            name_start = op
        else:
            nm = toks[s[o - 1]]
            if nm.kind != 'id':
                return 'other', None
            name_start = o - 1
        if name_start > 0 and toks[s[name_start - 1]].text == '~':
            return 'skipfunc', 'destructor'
        name = ''.join(toks[s[q]].text if toks[s[q]].text != 'operator' else 'operator '
                       for q in range(name_start, name_end)).replace('operator  ', 'operator ')
        if name == class_name:
            return 'ctor', None
        prefix = s[:name_start]
        pw = [toks[k].text for k in prefix]
        for w in pw:
            if w in SPEC_KEEP_INLINE:
                return 'skipfunc', w
        # strip leading specifiers / attributes
        p = 0
        while p < len(prefix):
            w = toks[prefix[p]].text
            if w in SPEC_DROP:
                p += 1
                continue
            if w == '[' and p + 1 < len(prefix) and toks[prefix[p + 1]].text == '[':
                cl = p
                depth = 0
                while cl < len(prefix):
                    tw = toks[prefix[cl]].text
                    if tw == '[':
                        depth += 1
                    elif tw == ']':
                        depth -= 1
                        if depth == 0:
                            break
                    cl += 1
                p = cl + 1
                continue
            break
        ret = prefix[p:]
        # specifiers may also follow the type's start? (e.g. `int static f()`) -- refuse
        if any(toks[k].text in SPEC_DROP for k in ret):
            return 'skipfunc', 'odd specifier order'
        if not ret:
            if op is not None:
                return 'skipfunc', 'conversion operator'
            return 'ctor', None
        rettext = src[toks[ret[0]].s:toks[ret[-1]].e]
        if trailing is None and rettext.strip() in ('auto', 'decltype(auto)', 'auto&', 'auto &',
                                                    'const auto&', 'const auto &'):
            return 'skipfunc', 'deduced return type'
        f = Func()
        f.name = name
        f.chunk_first = s[0]
        f.spec_tokens = prefix[:p]
        f.ret = rettext if trailing is None else None
        f.trailing = trailing
        f.params = (s[o], s[c])          # token indices of ( and )
        f.tail = tail
        f.static = 'static' in pw
        f.inline_tok = [k for k in prefix[:p] if toks[k].text == 'inline']
        return 'func', f
    return 'other', None


def scan_tail(toks, tail):
    """what follows the parameter list: qualifiers / noexcept(...) / -> type.
    returns (ok, trailing-return-text-or-None, is_ctor_init_list)"""
    q = 0
    trailing = None
    while q < len(tail):
        t = toks[tail[q]]
        if t.text == ':' and t.kind == 'punct':
            return False, None, True
        if t.text in QUALS:
            if t.text in ('noexcept', 'throw') and q + 1 < len(tail) and toks[tail[q + 1]].text == '(':
                d = 0
                while q < len(tail):
                    tx = toks[tail[q]].text
                    if tx == '(':
                        d += 1
                    elif tx == ')':
                        d -= 1
                        if d == 0:
                            break
                    q += 1
            q += 1
            continue
        if t.text == '->':
            rest = tail[q + 1:]
            # override / final may follow the trailing type
            while rest and toks[rest[-1]].text in ('override', 'final'):
                rest = rest[:-1]
            if not rest:
                return False, None, False
            trailing = (rest[0], rest[-1])
            return True, trailing, False
        return False, None, False
    return True, None, False


# --- rewriting ----------------------------------------------------------------

def strip_defaults(src, toks, po, pc):
    """the parameter list text (inside the parens) without default arguments"""
    parts = []
    depth = 0
    seg_start = po + 1
    eq_at = None
    segs = []
    k = po + 1
    while k < pc:
        t = toks[k]
        if t.kind == 'punct':
            if t.text in ('(', '[', '{'):
                depth += 1
            elif t.text in (')', ']', '}'):
                depth -= 1
            elif t.text == '<' and eq_at is None:
                depth += 1
            elif t.text == '>' and eq_at is None and depth > 0:
                depth -= 1
            elif t.text == '>>' and eq_at is None and depth > 1:
                depth -= 2
            elif t.text == '=' and depth == 0 and eq_at is None:
                eq_at = k
            elif t.text == ',' and depth == 0:
                segs.append((seg_start, k, eq_at))
                seg_start = k + 1
                eq_at = None
        k += 1
    segs.append((seg_start, pc, eq_at))
    for (a, b, eq) in segs:
        if eq is None:
            parts.append(src[toks[a].s:toks[b].s] if a < b else '')
        else:
            # keep what is before the '=', minus trailing blanks
            parts.append(src[toks[a].s:toks[eq].s].rstrip())
    return ','.join(parts)


def tail_text(src, toks, tail):
    """qualifiers after the parameter list, minus override/final and any trailing return"""
    words = []
    q = 0
    while q < len(tail):
        t = toks[tail[q]]
        if t.text == '->':
            break
        if t.text in ('override', 'final'):
            q += 1
            continue
        if t.text in ('noexcept', 'throw') and q + 1 < len(tail) and toks[tail[q + 1]].text == '(':
            a = q
            d = 0
            while q < len(tail):
                tx = toks[tail[q]].text
                if tx == '(':
                    d += 1
                elif tx == ')':
                    d -= 1
                    if d == 0:
                        break
                q += 1
            words.append(src[toks[tail[a]].s:toks[tail[q]].e])
            q += 1
            continue
        words.append(t.text)
        q += 1
    return ' '.join(words)


def line_of(src, off):
    return src.count('\n', 0, off) + 1


def indent_of(src, off):
    ls = src.rfind('\n', 0, off) + 1
    m = re.match(r'[ \t]*', src[ls:off])
    return m.group(0) if m else ''


def dedent_body(src, toks, a, b, ind):
    """src[a:b] with `ind` removed from the start of each line -- except lines
    that begin inside a string literal (raw strings span lines)"""
    text = src[a:b]
    if not ind:
        return text
    protected = []
    for t in toks:
        if t.kind in ('str',) and t.e > a and t.s < b and '\n' in t.text:
            protected.append((t.s, t.e))
    res = []
    pos = a
    for idx, line in enumerate(text.split('\n')):
        orig = line
        if idx > 0:
            inside = any(s < pos < e for s, e in protected)
            if not inside and line.startswith(ind):
                line = line[len(ind):]
        res.append(line)
        pos += len(orig) + 1
    return '\n'.join(res)


_BUILTIN = {'void', 'bool', 'char', 'int', 'float', 'double', 'unsigned', 'signed', 'long',
            'short', 'const', 'size_t', 'int8_t', 'int16_t', 'int32_t', 'int64_t', 'uint8_t',
            'uint16_t', 'uint32_t', 'uint64_t', 'ptrdiff_t', 'uintptr_t', 'wchar_t'}


def simple_type(ret):
    """a return type that means the same written before `Class::` -- builtins
    and fully std::-qualified names only; anything else could be a nested type"""
    t = re.sub(r'\s+', '', ret.strip())
    words = list(re.finditer(r'[A-Za-z_]\w*', t))
    if not words:
        return False
    for m in words:
        w = m.group(0)
        if w in _BUILTIN or w == 'std':
            continue
        if t[max(0, m.start() - 5):m.start()] == 'std::':
            continue
        return False
    return True


def replay_cond(cond):
    """#if/#elif/#else lines that re-enter the same branch; and the closers"""
    open_lines = []
    close_lines = []
    for fr in cond:
        if len(fr) == 1:
            open_lines.append(fr[0])
        else:
            # earlier branches stay empty; the last one is ours
            open_lines.extend(fr)
        close_lines.append('#endif')
    return open_lines, close_lines


def outline(src, a_off, b_off, class_name, qual, min_lines, only=None, keep=None):
    """returns (new_src, defs_text, report)"""
    toks = lex(src)
    a = next(k for k, t in enumerate(toks) if t.s >= a_off)
    b = next((k for k, t in enumerate(toks) if t.s >= b_off), len(toks))
    items = parse_scope(src, toks, a, b, class_name)
    edits = []          # (start_off, end_off, replacement)
    defs = []
    report = {'moved': [], 'small': [], 'skipped': []}
    for it in items:
        if it[0] == 'skip':
            report['skipped'].append((it[1], it[2]))
            continue
        f = it[1]
        body_s = toks[f.body_open].s
        body_e = toks[f.body_close].e
        nlines = src.count('\n', body_s, body_e) + 1
        ln = line_of(src, toks[f.chunk_first].s)
        if keep and f.name in keep:
            report['small'].append((f.name, ln, nlines))
            continue
        if (only and f.name not in only) or (not only and nlines < min_lines):
            report['small'].append((f.name, ln, nlines))
            continue
        # --- the declaration that stays
        decl_s = toks[f.chunk_first].s
        # end of the signature = last significant token before the body
        k = f.body_open - 1
        while toks[k].kind in TRIVIA:
            k -= 1
        sig_e = toks[k].e
        decl = src[decl_s:sig_e]
        for it_k in f.inline_tok:
            # drop the word `inline` (and one following blank) from the declaration
            rel = toks[it_k].s - decl_s
            decl = decl[:rel] + decl[rel + 6:].lstrip(' ')
            break
        edits.append((decl_s, body_e, decl + ';'))
        # --- the definition that moves
        ind = indent_of(src, decl_s)
        params = strip_defaults(src, toks, f.params[0], f.params[1])
        quals = tail_text(src, toks, f.tail)
        if f.trailing is not None:
            ret = src[toks[f.trailing[0]].s:toks[f.trailing[1]].e]
        else:
            ret = f.ret
        callconv = ''
        if f.trailing is None:
            m = re.search(r'\s+(CALLBACK|WINAPI|APIENTRY|__stdcall|__cdecl|__vectorcall|__fastcall)$', ret)
            if m:
                # a calling convention belongs before the name, never in a trailing type
                callconv, ret = m.group(1), ret[:m.start()]
        if callconv:
            head = '%s %s %s::%s(%s)%s ' % (ret, callconv, qual, f.name, params,
                                           (' ' + quals) if quals else '')
        elif f.trailing is None and simple_type(ret):
            head = '%s%s%s::%s(%s)%s ' % (ret, '' if ret.endswith(('*', '&')) else ' ', qual,
                                          f.name, params, (' ' + quals) if quals else '')
        else:
            head = 'auto %s::%s(%s)%s -> %s ' % (qual, f.name, params,
                                                (' ' + quals) if quals else '', ret)
        body = dedent_body(src, toks, body_s, body_e, ind)
        o, c = replay_cond(f.cond)
        text = ''
        if o:
            text += '\n'.join(o) + '\n'
        text += head + body + '\n'
        if c:
            text += '\n'.join(c) + '\n'
        defs.append(text)
        report['moved'].append((f.name, ln, nlines))
        report.setdefault('defs', []).append((ln, f.name, text))
    # apply edits back to front
    out = src
    for s, e, r in sorted(edits, reverse=True):
        out = out[:s] + r + out[e:]
    return out, '\n'.join(defs), report


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('file')
    ap.add_argument('--class-name', required=True)
    ap.add_argument('--qual', help='qualifier for definitions, default = class name')
    ap.add_argument('--start', help='regex: class body starts after the first match')
    ap.add_argument('--end', help='regex: class body ends at the first match after start')
    ap.add_argument('--min-lines', type=int, default=10)
    ap.add_argument('--cpp', help='append definitions to this file')
    ap.add_argument('--write', action='store_true', help='rewrite the input file')
    ap.add_argument('--keep', default='', help='comma list of function names to leave inline')
    args = ap.parse_args()
    src = open(args.file, encoding='utf-8', newline='').read()
    a, b = 0, len(src)
    if args.start:
        m = re.search(args.start, src, re.M)
        a = m.end()
    if args.end:
        m = re.compile(args.end, re.M).search(src, a)
        b = m.start()
    keep = set(x for x in args.keep.split(',') if x)
    new, defs, rep = outline(src, a, b, args.class_name, args.qual or args.class_name,
                             args.min_lines, keep=keep)
    for name, ln, n in rep['moved']:
        print('moved   %-40s line %6d  %5d lines' % (name, ln, n))
    for why, ln in rep['skipped']:
        print('skipped %-40s line %6d' % (why, ln))
    print('# %d moved (%d lines), %d small kept, %d skipped' % (
        len(rep['moved']), sum(n for _, _, n in rep['moved']), len(rep['small']),
        len(rep['skipped'])))
    if args.write:
        open(args.file, 'w', encoding='utf-8', newline='').write(new)
    if args.cpp:
        with open(args.cpp, 'a', encoding='utf-8', newline='') as f:
            f.write(defs)


if __name__ == '__main__':
    main()
