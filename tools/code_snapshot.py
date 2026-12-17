"""code_snapshot.py -- the developer site's Code page data (developer.html #/developers/code), read from git.

Writes media/code-data.js (window.VB_CODE = {...}): main's whole file tree with sizes, the latest commit to touch each file
and folder, main's commits, every branch (its last commit, ahead/behind main), the tags, the languages by size, and the
README. Only what is COMMITTED on each branch is read -- nothing from the working folder, and no file's contents but the
README's. Authors by name only, never their email.

Run it again after committing, from anywhere:
    python code_snapshot.py [path to the repo, default C:/voxelbit]
Or, as the repository's GitHub workflow does on every push (.github/workflows/site-code.yml -> voxelbit.net/api/code.php):
    python tools/code_snapshot.py . --out code-data.json        (plain JSON there; the page beside this script is not touched)
"""
import json, os, subprocess, sys
from datetime import datetime, timezone

ARGS = [a for a in sys.argv[1:]]
OUT_JSON = None
if '--out' in ARGS:
    i = ARGS.index('--out'); OUT_JSON = ARGS[i + 1]; del ARGS[i:i + 2]
REPO = ARGS[0] if ARGS else 'C:/voxelbit'
MAIN = 'main'
OUT = OUT_JSON or os.path.join(os.path.dirname(os.path.abspath(__file__)), 'media', 'code-data.js')


def git(*args):
    return subprocess.run(['git', '-C', REPO, *args], check=True, capture_output=True).stdout.decode('utf-8', 'replace')


# -- WHAT GITHUB HAS (user 2026-12-17: "why are there so many branches on the website? on github there are only a few"): the
# branches and tags are the ones on the public repository (origin), asked of GitHub itself -- never this PC's own backup/... and
# saved/... branches or its local tags. (The old way listed refs/heads: 65 branches where GitHub had 3.)
remote = {}
for line in subprocess.run(['git', '-C', REPO, 'ls-remote', 'origin'], check=True, capture_output=True,
                           env={**os.environ, 'GIT_TERMINAL_PROMPT': '0'}).stdout.decode('utf-8', 'replace').splitlines():
    sha, ref = line.split('\t', 1)
    remote[ref] = sha
gh_branches = {r[len('refs/heads/'):]: sha for r, sha in remote.items() if r.startswith('refs/heads/')}
gh_tags = {r[len('refs/tags/'):]: sha for r, sha in remote.items() if r.startswith('refs/tags/') and not r.endswith('^{}')}
if MAIN not in gh_branches:
    sys.exit(f'GitHub has no {MAIN} branch -- nothing written')
MAIN_REF = gh_branches[MAIN]   # (main as GitHub has it: a commit not pushed yet is not shown)


# -- main's commits, newest first, and the files each one touched
SEP, END = '\x1f', '\x1e'
log = git('log', MAIN_REF, '--name-only', '--no-renames', f'--format={END}%h{SEP}%H{SEP}%an{SEP}%at{SEP}%s')
commits, touched = [], []
for block in log.split(END)[1:]:
    head, _, files = block.partition('\n')
    h, full, author, at, subject = head.split(SEP, 4)
    commits.append({'h': h, 'a': author, 't': int(at), 's': subject})
    touched.append([f for f in files.split('\n') if f.strip()])

main_count = len(commits)   # (main's own; the branches' commits are added after these)

# -- the tree on main: path -> size, and each path's (and folder's) latest commit
tree_lines = git('ls-tree', '-r', '--long', MAIN_REF).splitlines()
files = {}
for line in tree_lines:
    meta, path = line.split('\t', 1)
    parts = meta.split()
    size = parts[3]
    files[path] = int(size) if size.isdigit() else 0
last = {}   # path or folder -> commit index
for ci, fs in enumerate(touched):   # newest first: the first one seen is the latest
    for f in fs:
        if f not in files:
            continue
        p = f
        while True:
            if p not in last:
                last[p] = ci
            if '/' not in p:
                break
            p = p.rsplit('/', 1)[0]

# nested: folder = {"name": {...} | [size, commit index]}
root = {}
for path, size in files.items():
    node, bits = root, path.split('/')
    for b in bits[:-1]:
        node = node.setdefault(b, {})
    node[bits[-1]] = [size, last.get(path, -1)]
dirs_last = {p: i for p, i in last.items() if p not in files}

# -- languages by size (GitHub's bar): by extension, the code ones
LANG = {'.cpp': 'C++', '.h': 'C++', '.hpp': 'C++', '.cc': 'C++', '.c': 'C', '.slang': 'Slang', '.hlsl': 'HLSL', '.hlsli': 'HLSL',
        '.py': 'Python', '.js': 'JavaScript', '.html': 'HTML', '.css': 'CSS', '.bat': 'Batchfile', '.cmd': 'Batchfile',
        '.ps1': 'PowerShell', '.cmake': 'CMake', '.java': 'Java', '.kt': 'Kotlin', '.rs': 'Rust', '.go': 'Go', '.sh': 'Shell',
        '.glsl': 'GLSL', '.cs': 'C#', '.ts': 'TypeScript', '.lua': 'Lua'}
langs = {}
for path, size in files.items():
    name = path.rsplit('/', 1)[-1]
    ext = '.cmake' if name == 'CMakeLists.txt' else os.path.splitext(name)[1].lower()
    if ext in LANG:
        langs[LANG[ext]] = langs.get(LANG[ext], 0) + size

# -- branches: each one's tip, and how far it is from main
branches = []
for name, sha in gh_branches.items():
    try:
        h, author, at, subject = git('log', '-1', sha, f'--format=%h{SEP}%an{SEP}%ct{SEP}%s').strip().split(SEP, 3)
    except subprocess.CalledProcessError:   # (a commit GitHub has and this PC hasn't fetched)
        print(f'  skipped branch {name}: its commit is not on this PC -- git fetch, then run again')
        continue
    if name == MAIN:
        ahead = behind = 0
    else:
        try:
            behind, ahead = (int(x) for x in git('rev-list', '--left-right', '--count', f'{MAIN_REF}...{sha}').split())
        except subprocess.CalledProcessError:
            ahead = behind = -1
    branches.append({'n': name, 'h': h, 'a': author, 't': int(at or 0), 's': subject, 'ahead': ahead, 'behind': behind})
branches.sort(key=lambda b: (b['n'] != MAIN, -b['t']))

# each branch's latest commits (main: all of them), as places in one shared list -- most are main's own
BRANCH_LOG = 25
at_hash = {c['h']: i for i, c in enumerate(commits)}
for b in branches:
    if b['n'] == MAIN:
        b['c'] = list(range(len(commits)))
        continue
    idx = []
    for line in git('log', f'-{BRANCH_LOG}', gh_branches[b['n']], f'--format=%h{SEP}%an{SEP}%at{SEP}%s').splitlines():
        h, author, at, subject = line.split(SEP, 3)
        if h not in at_hash:
            at_hash[h] = len(commits)
            commits.append({'h': h, 'a': author, 't': int(at), 's': subject})
        idx.append(at_hash[h])
    b['c'] = idx

tags = []
for name, sha in gh_tags.items():
    try:
        h, at = git('log', '-1', sha, f'--format=%h{SEP}%ct').strip().split(SEP, 1)
    except subprocess.CalledProcessError:
        continue
    tags.append({'n': name, 'h': h, 't': int(at or 0)})
tags.sort(key=lambda t: -t['t'])

try:
    readme = git('show', f'{MAIN_REF}:README.md')
except subprocess.CalledProcessError:
    readme = ''

data = {
    'repo': 'voxelbit', 'main': MAIN, 'made': int(datetime.now(timezone.utc).timestamp()),
    'commits': commits, 'tree': root, 'dirs': dirs_last, 'files': len(files),
    'branches': branches, 'tags': tags, 'langs': sorted(langs.items(), key=lambda kv: -kv[1]),
    'authors': sorted({c['a'] for c in commits[:main_count]}), 'readme': readme,   # (main's, as GitHub counts contributors)
}
# the names the page shows, in place of the ones git recorded (user 2026-12-16: "change my avroid name to blake")
NAMES = {'avroid': 'Blake', 'northpine': 'Blake', 'northpine studio': 'Blake'}
def shown(n):
    return NAMES.get((n or '').strip().lower(), n)
for group in (data['commits'], data['branches'], data['tags']):
    for c in group:
        if 'a' in c:
            c['a'] = shown(c['a'])
data['authors'] = sorted({shown(a) for a in data['authors']})

# the page asks for media/code-data.js?v=<this run>: Cloudflare keeps a .js four hours, so a new run gets a new address
PAGE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'developer.html')
if os.path.exists(PAGE) and not OUT_JSON:
    import re
    with open(PAGE, encoding='utf-8') as f:
        page = f.read()
    page2 = re.sub(r"media/code-data\.js\?v=[0-9a-z]+", f"media/code-data.js?v={data['made']}", page)
    if page2 != page:
        with open(PAGE, 'w', encoding='utf-8', newline='') as f:
            f.write(page2)
os.makedirs(os.path.dirname(os.path.abspath(OUT)), exist_ok=True)
if OUT_JSON:
    with open(OUT, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(data, f, separators=(',', ':'), ensure_ascii=False)
    print(f'{OUT}: {len(files)} files, {len(commits)} commits, {len(branches)} branches, {len(tags)} tags')
    sys.exit(0)
with open(OUT, 'w', encoding='utf-8', newline='\n') as f:
    f.write('/* made by code_snapshot.py -- run it again after committing */\n')
    f.write('window.VB_CODE = ' + json.dumps(data, separators=(',', ':'), ensure_ascii=False) + ';\n')
print(f'{OUT}: {len(files)} files, {len(commits)} commits, {len(branches)} branches, {len(tags)} tags, '
      f'{os.path.getsize(OUT) // 1024} KB')
