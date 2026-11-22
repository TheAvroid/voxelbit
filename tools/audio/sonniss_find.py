import re, sys, urllib.request, json, os
sys.path.insert(0, r'C:/voxelbit/tools')
import rzip
base = 'https://ftpmirror.your.org/pub/misc/'
dirs = ['sonniss/', 'sonniss2016/', 'sonniss2017/', 'sonniss2018/', 'sonniss2019/', 'sonniss2020/']
idx_path = os.path.join(os.path.dirname(__file__), 'sonniss_index.json')
idx = json.load(open(idx_path)) if os.path.exists(idx_path) else {}
for d in dirs:
    try:
        html = urllib.request.urlopen(base + d, timeout=60).read().decode('utf-8', 'replace')
    except Exception as e:
        print('dir', d, 'failed', e); continue
    for z in sorted(set(re.findall(r'href="([^"]+\.zip)"', html))):
        url = base + d + z
        if url in idx: continue
        try:
            idx[url] = [name for (name, *rest) in rzip.central(url)]
            print('indexed', d + z, len(idx[url]), flush=True)
        except Exception as e:
            print('zip', url, 'failed', e, flush=True)
        json.dump(idx, open(idx_path, 'w'))
pat = re.compile(sys.argv[1] if len(sys.argv) > 1 else r'squirrel|chipmunk|rodent|chatter|marmot|chipmonk', re.I)
hits = [(u, n) for u, names in idx.items() for n in names if pat.search(n)]
print('zips', len(idx), 'files', sum(len(v) for v in idx.values()), 'hits', len(hits))
for u, n in hits: print(u.replace(base, ''), '|', n)
