# itch_free.py -- download every file of a FREE ("name your own price", $0) itch.io asset page, the way the page's own
# "No thanks, just take me to the downloads" link does: download_url (csrf) -> the download page -> each upload's CDN url.
#   py -3 itch_free.py <page url> <out dir>
import http.cookiejar, json, os, re, sys, urllib.parse, urllib.request

page, out = sys.argv[1].rstrip('/'), sys.argv[2]
os.makedirs(out, exist_ok=True)
cj = http.cookiejar.CookieJar()
op = urllib.request.build_opener(urllib.request.HTTPCookieProcessor(cj))
op.addheaders = [('User-Agent', 'Mozilla/5.0'), ('X-Requested-With', 'XMLHttpRequest')]

def get(u):
    return op.open(u, timeout=60).read().decode('utf-8', 'replace')

def post(u, data):
    return op.open(urllib.request.Request(u, data=urllib.parse.urlencode(data).encode()), timeout=60).read().decode()

html = get(page)
csrf = re.search(r'name="csrf_token" value="([^"]+)"', html) or re.search(r'csrf_token["\']?\s*[:=]\s*["\']([^"\']+)', html)
csrf = csrf.group(1)
dl = json.loads(post(page + '/download_url', {'csrf_token': csrf}))['url']
print('dl', dl)
dpage = get(dl)
key = re.search(r'/download/([^/?#]+)', dl).group(1)
csrf2 = re.search(r'name="csrf_token" value="([^"]+)"', dpage) or re.search(r'csrf_token["\']?\s*[:=]\s*["\']([^"\']+)', dpage)
csrf2 = csrf2.group(1) if csrf2 else csrf
ups = re.findall(r'data-upload_id="(\d+)"', dpage)
names = re.findall(r'<strong[^>]*class="name"[^>]*>([^<]+)<', dpage) or re.findall(r'class="name" title="([^"]+)"', dpage)
print('uploads', ups, names)
for i, up in enumerate(dict.fromkeys(ups)):
    r = json.loads(post(page + '/file/' + up + '?source=view_game&as_props=1&after_download_lightbox=true', {'csrf_token': csrf}))
    if 'url' not in r: print('reply', r); sys.exit(1)
    url = r['url']
    name = names[i] if i < len(names) else up + '.bin'
    name = re.sub(r'[\\/:*?"<>|]', '_', name)
    data = op.open(url, timeout=300).read()
    open(os.path.join(out, name), 'wb').write(data)
    print('got', name, len(data))
