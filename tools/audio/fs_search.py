import re, sys, urllib.request, urllib.parse, html, json
def search(q, pages=2):
    out = []
    for pg in range(1, pages + 1):
        url = 'https://freesound.org/search/?' + urllib.parse.urlencode({'q': q, 'f': 'license:"Creative Commons 0"', 's': 'Rating desc', 'page': pg})
        t = urllib.request.urlopen(urllib.request.Request(url, headers={'User-Agent': 'Mozilla/5.0'}), timeout=60).read().decode('utf-8', 'replace')
        for blk in t.split('data-score=')[1:]:
            g = lambda k: (re.search(k + r'="([^"]*)"', blk) or [None, ''])[1]
            out.append({'id': g('data-sound-id'), 'user': g('data-username'), 'score': ('"' + blk)[1:].split('"')[1] if blk.startswith('"') else blk.split('"')[1],
                        'title': html.unescape(g('data-title')), 'dur': g('data-duration'), 'sr': g('data-samplerate'),
                        'ogg': g('data-ogg').replace('-lq.ogg', '-hq.ogg')})
    return out
seen = set()
for q in sys.argv[1:]:
    print('==', q)
    for r in search(q):
        if r['id'] in seen or not r['id']: continue
        seen.add(r['id'])
        print('%-7s %4s %6.1fs %6s  %-18s %s' % (r['id'], r['score'], float(r['dur'] or 0), r['sr'].split('.')[0], r['user'][:18], r['title'][:90]))
    json.dump(sorted(seen), open('fs_seen.json', 'w'))
