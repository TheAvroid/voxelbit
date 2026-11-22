import re, sys, urllib.request, urllib.parse
ids = sys.argv[2:]; outdir = sys.argv[1]
for sid in ids:
    page = urllib.request.urlopen(urllib.request.Request('https://freesound.org/s/%s/' % sid, headers={'User-Agent': 'Mozilla/5.0'}), timeout=60).read().decode('utf-8', 'replace')
    lic = 'CC0' if 'creativecommons.org/publicdomain/zero' in page else 'NOT CC0?'
    m = re.search(r'https://cdn\.freesound\.org/previews/\d+/%s_\d+-(?:hq|lq)\.(?:ogg|mp3)' % sid, page)
    if not m: print(sid, 'no preview'); continue
    url = re.sub(r'-lq\.', '-hq.', m.group(0)).replace('.mp3', '.ogg')
    title = re.search(r'<title>([^<]*)</title>', page)
    data = urllib.request.urlopen(urllib.request.Request(url, headers={'User-Agent': 'Mozilla/5.0'}), timeout=120).read()
    open('%s/fs_%s.ogg' % (outdir, sid), 'wb').write(data)
    print(sid, lic, len(data), (title.group(1) if title else '').strip()[:100])
