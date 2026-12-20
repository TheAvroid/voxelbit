#!/usr/bin/env python3
# ---------------------------------------------------------------------------
# shader_rename.py -- the SHIPPED shaders lose their names.
#
# (user 2026-10-05: "go ahead and rename the shaders" -- "I want to prevent
#  anyone from being able to rip us off".) Falcor compiles Slang when the game
#  loads, so voxelbit's renderer ships as source. package.py already strips the
#  comments (2026-09-29); this replaces every name the shaders DECLARE --
#  functions, structs, fields, locals, constants, macros -- with a meaningless
#  one, so what a player can open reads like `float3 c7(Q2 a, float3 b)`.
#  Only the stage copy is touched; the repository keeps every name.
#
# WHAT IS NEVER RENAMED, because something outside these files depends on it:
#   * every identifier that appears inside a C++ string literal in engine/src
#     -- the names C++ binds by (var["gFogVol"], entry points, defines);
#   * every global shader parameter (resources, cbuffer fields, globals);
#   * every name in the headers we do not own: nrcsdk/, sharc/, and Falcor's
#     own shader headers (Utils/...);
#   * every name tested by the preprocessor (#if X / defined(X)) -- they come
#     from the program's defines;
#   * swizzle-shaped names (x, xyz, rgba ...), `main`, and SV_ semantics.
# A name it fails to recognise as declared is simply left as it was: missing a
# rename is harmless, renaming the wrong thing is a compile error -- and
# package.py compiles every entry shader with slangc before and after.
#
# Usage: shader_rename.py <shader dir> <engine src dir> <extra keep dir>...
# ---------------------------------------------------------------------------
import os
import re
import sys

IDENT = re.compile(r'[A-Za-z_]\w*')
SWIZZLE = re.compile(r'^([xyzw]{1,4}|[rgba]{1,4}|[stpq]{1,4})$')

BUILTIN_TYPES = set('''
void bool int uint dword half float double min16float min10float min16int min12int min16uint
int64_t uint64_t int16_t uint16_t float16_t float32_t float64_t
vector matrix SamplerState SamplerComparisonState Texture1D Texture2D Texture3D TextureCube
Texture2DArray RWTexture1D RWTexture2D RWTexture3D RWTexture2DArray Buffer RWBuffer
StructuredBuffer RWStructuredBuffer ByteAddressBuffer RWByteAddressBuffer
RaytracingAccelerationStructure RayDesc RayQuery ConstantBuffer ParameterBlock
AppendStructuredBuffer ConsumeStructuredBuffer
'''.split())
for base in ('bool', 'int', 'uint', 'half', 'float', 'double', 'float16_t', 'int16_t', 'uint16_t',
             'int64_t', 'uint64_t', 'min16float'):
    for n in '1234':
        BUILTIN_TYPES.add(base + n)
        for m in '1234':
            BUILTIN_TYPES.add(base + n + 'x' + m)

QUALIFIERS = set('''static const inline in out inout uniform groupshared precise nointerpolation
linear centroid noperspective volatile row_major column_major export extern'''.split())


def strings_and_code(src):
    """split into (is_string, text) runs; double-quoted strings only"""
    out, i, n = [], 0, len(src)
    start = 0
    while i < n:
        if src[i] == '"':
            if i > start:
                out.append((False, src[start:i]))
            j = i + 1
            while j < n and src[j] != '"' and src[j] != '\n':
                j += 2 if src[j] == '\\' else 1
            out.append((True, src[i:j + 1]))
            i = start = j + 1
        else:
            i += 1
    if start < n:
        out.append((False, src[start:]))
    return out


def code_only(src):
    return ''.join(t for s, t in strings_and_code(src) if not s)


def cpp_string_names(src_dir):
    """every C++ string literal that IS one identifier -- var["gFogVol"],
    csEntry("sharcUpdateMain"), defs.add("V2_SHARC_QUERY", ...), setTexture("x")
    -- which is how C++ names anything in a shader. Words inside longer strings
    (log messages) are not names and do not count."""
    keep = set()
    lit = re.compile(r'"([A-Za-z_]\w*)"')
    for dp, _, fn in os.walk(src_dir):
        for f in fn:
            if f.endswith(('.h', '.cpp', '.inl', '.hpp')):
                with open(os.path.join(dp, f), encoding='utf-8', errors='replace') as fh:
                    keep.update(lit.findall(fh.read()))
    return keep


def all_names(dirs):
    keep = set()
    for d in dirs:
        for dp, _, fn in os.walk(d):
            for f in fn:
                if f.endswith(('.slang', '.slangh', '.hlsl', '.hlsli', '.h')):
                    with open(os.path.join(dp, f), encoding='utf-8', errors='replace') as fh:
                        keep.update(IDENT.findall(code_only(fh.read())))
    return keep


def scope_kinds(code):
    """for every offset: 'file' (file scope), 'member' (inside a struct or
    cbuffer body), or 'local' (inside a function body or a parameter list)"""
    kinds = []
    stack = []        # 'struct' | 'code'
    paren = 0
    last_stmt = 0     # start of the text that precedes the next '{'
    for i, c in enumerate(code):
        if c == '{':
            head = code[last_stmt:i]
            stack.append('struct' if re.search(r'\b(struct|cbuffer|class|interface|enum)\b[^;{}()]*$', head)
                         else 'code')
            last_stmt = i + 1
        elif c == '}':
            if stack:
                stack.pop()
            last_stmt = i + 1
        elif c == ';':
            last_stmt = i + 1
        elif c == '(':
            paren += 1
        elif c == ')':
            paren = max(0, paren - 1)
        if 'code' in stack or paren > 0:
            kinds.append('local')
        elif stack:
            kinds.append('member')
        else:
            kinds.append('file')
    return kinds


def declarations(code, types):
    """(exported, local, params): names this file declares at file or struct
    scope, names it declares inside functions, and global shader parameters"""
    exported, local, params = set(), set(), set()
    structs = set(re.findall(r'\bstruct\s+([A-Za-z_]\w*)', code))
    exported |= structs
    types = types | structs
    for m in re.finditer(r'^\s*#\s*define\s+([A-Za-z_]\w*)', code, re.M):
        exported.add(m.group(1))
    for m in re.finditer(r'\bcbuffer\s+([A-Za-z_]\w*)\s*\{', code):
        params.add(m.group(1))
        j = code.find('}', m.end())
        for d in re.finditer(r'([A-Za-z_]\w*)\s*(?:\[[^\]]*\])?\s*;', code[m.end():j]):
            params.add(d.group(1))
    kinds = scope_kinds(code)
    # A LOOKAHEAD, so the matches overlap: in `const float3 toL` the pair
    # (const, float3) must not swallow (float3, toL).
    tpat = re.compile(r'\b([A-Za-z_]\w*)(?=(\s*<[^<>;{}()]*>)?\s+([A-Za-z_]\w*))')
    for m in tpat.finditer(code):
        t, name = m.group(1), m.group(3)
        if t not in types or name in QUALIFIERS or name in types:
            continue
        kind = kinds[m.start(3)]
        is_func = code[m.end(3):].lstrip().startswith('(')
        if kind == 'local':
            local.add(name)
        elif kind == 'member':
            exported.add(name)
        elif is_func:
            exported.add(name)
        else:
            line_start = code.rfind('\n', 0, m.start()) + 1
            if 'static' in code[line_start:m.start()].split():
                exported.add(name)        # a constant
            else:
                params.add(name)          # a shader parameter: C++ binds it
    return exported, local, params


def declared_functions(code, types):
    """names this file defines or declares AS functions, at any scope"""
    out = set()
    tpat = re.compile(r'\b([A-Za-z_]\w*)(?=(\s*<[^<>;{}()]*>)?\s+([A-Za-z_]\w*)\s*\()')
    for m in tpat.finditer(code):
        if m.group(1) in types:
            out.add(m.group(3))
    return out


def base36(n):
    s = ''
    while True:
        s = '0123456789abcdefghijklmnopqrstuvwxyz'[n % 36] + s
        n //= 36
        if n == 0:
            return s


# FILES LEFT EXACTLY AS THEY ARE. These compile only on the preview D3D12 stack
# (cooperative vectors, dx/linalg.h) that package.py cannot compile-check, so
# they are not rewritten, and nothing they name in a shared include is renamed.
KEEP_FILES = ('NeuralProbe.cs.slang', 'NrcTrain.cs.slang', 'Nrc.slang')


def rename_dir(shader_dir, src_dir, extra_keep_dirs, skip_subdirs=('nrcsdk', 'sharc')):
    files = [os.path.join(shader_dir, f) for f in sorted(os.listdir(shader_dir))
             if f.endswith(('.slang', '.slangh')) and os.path.isfile(os.path.join(shader_dir, f))]
    texts = {p: open(p, encoding='utf-8').read() for p in files}
    code = {p: code_only(t) for p, t in texts.items()}
    held = {p for p in files if os.path.basename(p) in KEEP_FILES}

    keep = set()
    keep |= cpp_string_names(src_dir)
    keep |= {'main'}
    every_ident = set()
    structs_all = set()
    for p, c in code.items():
        every_ident.update(IDENT.findall(c))
        structs_all.update(re.findall(r'\bstruct\s+([A-Za-z_]\w*)', c))

    # THE HEADERS WE DO NOT OWN (NVIDIA's SHaRC and NRC). What they declare at
    # file or struct scope stays -- our code calls it, and a rename of ours that
    # collided with it would shadow it. Their locals and parameters are theirs.
    # Every name of OURS they mention stays too (below): a config macro we
    # #define before including them is read by name.
    ext_texts = []
    for d in [os.path.join(shader_dir, s) for s in skip_subdirs] + list(extra_keep_dirs):
        for dp, _, fn in os.walk(d):
            for f in fn:
                if f.endswith(('.slang', '.slangh', '.hlsl', '.hlsli', '.h')):
                    with open(os.path.join(dp, f), encoding='utf-8', errors='replace') as fh:
                        ext_texts.append(code_only(fh.read()))
    ext_idents = set()
    for c in ext_texts:
        ext_idents.update(IDENT.findall(c))
        structs_all.update(re.findall(r'\bstruct\s+([A-Za-z_]\w*)', c))
    types = BUILTIN_TYPES | structs_all
    for c in ext_texts:
        exported, _, params = declarations(c, types)
        keep |= exported | params
        for m in re.finditer(r'^\s*#\s*(?:if|ifdef|ifndef|elif)\b(.*)$', c, re.M):
            keep.update(IDENT.findall(m.group(1)))

    exported_all, candidates = set(), set()
    per_file = {}
    for p, c in code.items():
        exported, local, params = declarations(c, types)
        per_file[p] = (exported, local)
        exported_all |= exported
        keep |= params
        # names the preprocessor tests come from the program's defines
        for m in re.finditer(r'^\s*#\s*(?:if|ifdef|ifndef|elif)\b(.*)$', c, re.M):
            keep.update(IDENT.findall(m.group(1)))
        # entry points stay
        for m in re.finditer(r'\[\s*numthreads[^\]]*\]\s*(?:\[[^\]]*\]\s*)*[A-Za-z_]\w*\s+([A-Za-z_]\w*)\s*\(', c):
            keep.add(m.group(1))
        if p not in held:
            candidates |= exported | local
    # The held files are not rewritten: everything they declare stays, and so
    # does every file- or struct-scope name of the others that they USE. Their
    # locals are their own, so the same word as a local elsewhere is free.
    for p in held:
        keep |= per_file[p][0]
        keep |= set(IDENT.findall(code[p])) & exported_all
    keep |= ext_idents & exported_all
    # A NAME CALLED LIKE A FUNCTION THAT NOBODY HERE DECLARES AS ONE is a
    # built-in (sign, lerp, SampleLevel ...) or an SDK function. Found the hard
    # way: a local `const float sign` in Vecmath renamed every sign() call too.
    funcs = set()
    for c in list(code.values()) + ext_texts:
        funcs |= declared_functions(c, types)
    for c in code.values():
        for m in re.finditer(r'\b([A-Za-z_]\w*)\s*\(', c):
            n = m.group(1)
            if n not in funcs and n not in types:
                keep.add(n)

    rename = sorted(n for n in candidates
                    if n not in keep and n not in BUILTIN_TYPES and n not in QUALIFIERS
                    and not SWIZZLE.match(n) and not n.startswith('SV_') and not n.startswith('__'))
    taken = every_ident | keep | BUILTIN_TYPES
    mapping = {}
    k = 0
    for n in rename:
        while True:
            new = 'q' + base36(k)
            k += 1
            if new not in taken:
                break
        mapping[n] = new
    if not mapping:
        return mapping
    sub = re.compile(r'\b(' + '|'.join(re.escape(n) for n in sorted(mapping, key=len, reverse=True)) + r')\b')
    for p, t in texts.items():
        if p in held:
            continue
        out = []
        for is_str, run in strings_and_code(t):
            out.append(run if is_str else sub.sub(lambda m: mapping[m.group(1)], run))
        with open(p, 'w', encoding='utf-8', newline='') as fh:
            fh.write(''.join(out))
    return mapping


# ---------------------------------------------------------------------------
# THE GATE: every entry point that compiled before the rename must compile
# after it. slangc is the Vulkan SDK's (the same 2026.13 line as the engine's
# Slang); Trace.cs.slang is compiled under each define set tracer.cpp uses.
# ---------------------------------------------------------------------------
SLANGC = os.environ.get('V2_SLANGC', r'C:\VulkanSDK\1.4.357.0\Bin\slangc.exe')
ENTRY = re.compile(r'\[\s*numthreads[^\]]*\]\s*(?:\[[^\]]*\]\s*)*[A-Za-z_]\w*\s+([A-Za-z_]\w*)\s*\(')
TRACE_RUNS = [('main', ['V2_SHARC_QUERY', 'V2_SHARC_VOXEL_KEY']),
              ('main', ['V2_SHARC_QUERY']),
              ('main', ['V2_SHARC_QUERY', 'V2_SHARC_VOXEL_KEY', 'V2_NRCSDK']),
              ('main', ['V2_SHARC_QUERY', 'V2_NRCSDK', 'V2_NRCSDK_UPDATE']),
              ('sharcUpdateMain', ['V2_SHARC_UPDATE', 'V2_SHARC_VOXEL_KEY']),
              ('sharcUpdateMain', ['V2_SHARC_UPDATE'])]


# IN PARALLEL (user 2026-12-19: "can you find ways to speed up our workflow?"): the ~2,600 slangc runs went one at a time
# into one output file -- ~7 minutes whenever a shader changed. Each run now has its own output and GATE_THREADS run at
# once; the plain and the renamed sets go through the same pool. The same commands, the same pass / fail per entry point
GATE_THREADS = max(1, min(32, (os.cpu_count() or 4)))


def _jobs(d, entries_from, falcor_dir, tmp_out, tag):
    jobs = []
    for f in sorted(os.listdir(d)):
        if not (f.endswith('.cs.slang') or f.endswith('.ps.slang')):
            continue
        stage = 'compute' if f.endswith('.cs.slang') else 'fragment'
        if f == 'Trace.cs.slang':
            runs = TRACE_RUNS
        else:
            src = open(os.path.join(entries_from, f), encoding='utf-8').read()
            runs = [(e, []) for e in (ENTRY.findall(src) or ['main'])]
        for e, defs in runs:
            out = '%s.%s.%d.dxil' % (tmp_out, tag, len(jobs))
            cmd = [SLANGC, '-target', 'dxil', '-profile', 'sm_6_6', '-stage', stage, '-entry', e,
                   '-I', d, '-I', falcor_dir] + ['-D' + x + '=1' for x in defs] + \
                  [os.path.join(d, f), '-o', out]
            jobs.append(((f, e, tuple(defs)), cmd))
    return jobs


def _run(cmd):
    import subprocess
    r = subprocess.run(cmd, capture_output=True, text=True)
    msg = [l for l in (r.stderr + r.stdout).split('\n') if 'error' in l][:2]
    return (r.returncode == 0, msg)


def _run_all(job_lists):
    from concurrent.futures import ThreadPoolExecutor
    flat = [(i, k, cmd) for i, jl in enumerate(job_lists) for k, cmd in jl]
    with ThreadPoolExecutor(GATE_THREADS) as pool:
        done = list(pool.map(lambda j: _run(j[2]), flat))
    res = [{} for _ in job_lists]
    for (i, k, _), r in zip(flat, done):
        res[i][k] = r
    return res


def compile_report(d, entries_from, falcor_dir, tmp_out):
    return _run_all([_jobs(d, entries_from, falcor_dir, tmp_out, 'r')])[0]


def verify(plain_dir, renamed_dir, falcor_dir, tmp_out):
    """the entry points that compiled before the rename and do not after"""
    if not os.path.exists(SLANGC):
        return None
    a, b = _run_all([_jobs(plain_dir, plain_dir, falcor_dir, tmp_out, 'a'),
                     _jobs(renamed_dir, plain_dir, falcor_dir, tmp_out, 'b')])
    return [(k, b[k][1]) for k in a if a[k][0] and not b[k][0]]


if __name__ == '__main__':
    m = rename_dir(sys.argv[1], sys.argv[2], sys.argv[3:])
    print('shader_rename: %d names renamed' % len(m))
