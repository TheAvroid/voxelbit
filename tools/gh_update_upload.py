"""Put the update's pieces on GitHub Releases -- the FREE download host (2026-11-05, user: "I cant afford that" about Bunny
CDN, then "use the github").

  py -3 tools/gh_update_upload.py            every piece the last published manifest names (release-update/manifest.json)
  py -3 tools/gh_update_upload.py --check    only count what is missing; uploads nothing

Repo TheAvroid/voxelbit-downloads (PUBLIC, holds no code -- only the pieces). One release per two-hex prefix, tag
chunks-<ab>, so a piece's URL keeps the update server's layout:
    voxelbit.net/update/chunks/ab/<hash>  ->302->  github.com/TheAvroid/voxelbit-downloads/releases/download/chunks-ab/<hash>
(website/update/.htaccess). Assets are the pieces AS STORED (the same bytes as /srv/update/chunks on the VPS), named by
the hash of their uncompressed bytes -- the launcher checks that hash, so a bad asset can never install.

Restartable: lists what each release already has (name + size) and sends only the rest; a half-sent asset (state not
"uploaded" or the wrong size) is deleted and sent again. GitHub's secondary rate limit is waited out, not fought.
The login is git's own (git credential fill) -- never printed, never on a command line.
Run it AFTER publish_update.py and BEFORE the manifest goes live (vps_update_upload.py sends the manifest last).
"""
import json
import os
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request
from concurrent.futures import ThreadPoolExecutor

OWNER, REPO = 'TheAvroid', 'voxelbit-downloads'
OUT = 'C:/voxelbit/release-update'
STORE = os.path.join(OUT, 'store', 'chunks')
API = 'https://api.github.com'
UP = 'https://uploads.github.com'
THREADS = 4

_tok = None
_lock = threading.Lock()


def token():
    global _tok
    if _tok is None:
        out = subprocess.run(['git', 'credential', 'fill'], input='protocol=https\nhost=github.com\n\n',
                             capture_output=True, text=True, timeout=60).stdout
        _tok = dict(l.split('=', 1) for l in out.splitlines() if '=' in l).get('password', '')
        if not _tok:
            sys.exit('no GitHub login in git (git credential fill gave none)')
    return _tok


def call(method, url, data=None, ctype='application/json', ok=(200, 201, 204, 404, 422)):
    """One GitHub request; waits out rate limits. Returns (status, parsed json or None)."""
    for attempt in range(50):
        body = json.dumps(data).encode() if isinstance(data, (dict, list)) else data
        req = urllib.request.Request(url, data=body, method=method, headers={
            'Authorization': 'token ' + token(), 'User-Agent': 'voxelbit-publisher',
            'Accept': 'application/vnd.github+json', **({'Content-Type': ctype} if body is not None else {})})
        try:
            with urllib.request.urlopen(req, timeout=300) as r:
                raw = r.read()
                return r.status, (json.loads(raw) if raw else None)
        except urllib.error.HTTPError as e:
            raw = e.read()
            if e.code in (403, 429) and (b'rate limit' in raw.lower() or e.headers.get('Retry-After')):
                wait = int(e.headers.get('Retry-After') or 0)
                if not wait and e.headers.get('X-RateLimit-Reset') and e.headers.get('X-RateLimit-Remaining') == '0':
                    wait = max(5, int(e.headers['X-RateLimit-Reset']) - int(time.time()) + 2)
                wait = wait or min(60 * (attempt + 1), 600)
                log('rate limited -- waiting %d s' % wait)
                time.sleep(wait)
                continue
            if e.code in ok:
                try:
                    return e.code, json.loads(raw)
                except ValueError:
                    return e.code, None
            if e.code >= 500:
                time.sleep(5 * (attempt + 1))
                continue
            raise SystemExit('%s %s -> %d %s' % (method, url, e.code, raw[:300]))
        except (urllib.error.URLError, TimeoutError, ConnectionError) as e:
            time.sleep(5 * (attempt + 1))
    raise SystemExit('%s %s: gave up' % (method, url))


def log(s):
    with _lock:
        print(time.strftime('[%H:%M:%S] ') + s, flush=True)


def ensure_repo():
    st, _ = call('GET', '%s/repos/%s/%s' % (API, OWNER, REPO))
    if st == 404:
        st, j = call('POST', API + '/user/repos', {
            'name': REPO, 'private': False, 'auto_init': True, 'has_issues': False, 'has_wiki': False,
            'has_projects': False,
            'description': 'voxelbit game download pieces (served to the voxelbit launcher). No source code here.'})
        if st != 201:
            sys.exit('could not create the repo: %s' % j)
        log('created github.com/%s/%s (public)' % (OWNER, REPO))
        time.sleep(3)


def releases():
    out, page = {}, 1
    while True:
        st, j = call('GET', '%s/repos/%s/%s/releases?per_page=100&page=%d' % (API, OWNER, REPO, page))
        if not j:
            return out
        for r in j:
            out[r['tag_name']] = r
        page += 1


def release(tag, have):
    if tag in have:
        return have[tag]
    st, j = call('POST', '%s/repos/%s/%s/releases' % (API, OWNER, REPO),
                 {'tag_name': tag, 'name': tag, 'body': 'voxelbit update pieces %s*' % tag[7:], 'make_latest': 'false'})
    if st == 422:   # (made a moment ago by another run)
        st, j = call('GET', '%s/repos/%s/%s/releases/tags/%s' % (API, OWNER, REPO, tag))
    have[tag] = j
    return j


def assets(rel):
    out, page = {}, 1
    while True:
        st, j = call('GET', '%s/repos/%s/%s/releases/%d/assets?per_page=100&page=%d' % (API, OWNER, REPO, rel['id'], page))
        if not j:
            return out
        for a in j:
            out[a['name']] = a
        page += 1


def main():
    check = '--check' in sys.argv
    man = json.load(open(os.path.join(OUT, 'manifest.json'), encoding='utf-8'))
    want = {}
    for e in man['files'] + [man['launcher']]:
        for h, _, _ in e['c']:
            want[h] = os.path.getsize(os.path.join(STORE, h[:2], h))
    log('manifest %s: %d pieces, %.2f GB' % (man['version'], len(want), sum(want.values()) / 1e9))
    ensure_repo()
    have = releases()
    by_tag = {}
    for h in want:
        by_tag.setdefault('chunks-' + h[:2], []).append(h)
    todo, bad = [], 0
    for tag in sorted(by_tag):
        rel = have.get(tag)
        got = assets(rel) if rel else {}
        for h in by_tag[tag]:
            a = got.get(h)
            if a and a['state'] == 'uploaded' and a['size'] == want[h]:
                continue
            if a:   # half-sent or wrong: away with it
                bad += 1
                if not check:
                    call('DELETE', '%s/repos/%s/%s/releases/assets/%d' % (API, OWNER, REPO, a['id']))
            todo.append((tag, h))
    total = sum(want[h] for _, h in todo)
    log('%d pieces missing (%.2f GB)%s' % (len(todo), total / 1e9, ', %d half-sent removed' % bad if bad else ''))
    if check or not todo:
        return 0 if not todo else 1
    for tag in sorted({t for t, _ in todo}):
        release(tag, have)
    sent = [0, 0]
    t0 = time.time()

    def put(item):
        tag, h = item
        data = open(os.path.join(STORE, h[:2], h), 'rb').read()
        rel = have[tag]
        st, j = call('POST', '%s/repos/%s/%s/releases/%d/assets?name=%s' % (UP, OWNER, REPO, rel['id'], h), data,
                     ctype='application/octet-stream')
        if st == 422:   # (already there -- an earlier try that answered late)
            return
        if st != 201 or j.get('size') != len(data):
            raise SystemExit('upload of %s failed: %s %s' % (h, st, j))
        with _lock:
            sent[0] += 1
            sent[1] += len(data)
            if sent[0] % 25 == 0 or sent[0] == len(todo):
                el = time.time() - t0
                rate = sent[1] / el if el else 0
                left = (total - sent[1]) / rate if rate else 0
                print(time.strftime('[%H:%M:%S] ') + '%d/%d pieces, %.2f/%.2f GB, %.1f MB/s, ~%d min left' % (
                    sent[0], len(todo), sent[1] / 1e9, total / 1e9, rate / 1e6, left / 60), flush=True)

    with ThreadPoolExecutor(THREADS) as ex:
        for f in [ex.submit(put, it) for it in todo]:
            f.result()
    log('done')
    return 0


if __name__ == '__main__':
    sys.exit(main())
