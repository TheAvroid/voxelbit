<?php
// voxelbit -- PUBLISH A PLAYER'S MOD (2026-10-19, user: "anything they type, the ai takes, and goes into some central
// database (github) then can open up my game, see what they pushed, and play it instantly").
//
//   POST https://voxelbit.net/vibe-publish.php   body: {"license","handle","title","prompt","code"}   (JSON)
//   -> {"ok":true,"id":"<handle>/<slug>","sha":"<commit>"}   or   {"ok":false,"error":"..."}
//
// THE GITHUB TOKEN LIVES ONLY HERE (vb-private config: github_token, a fine-grained token with Contents read/write on
// TheAvroid/voxelbit). The mods go on that repo's `mods` branch (see vibe-lib.php); players read them through
// mods-list.php and mods-get.php, never GitHub. The game never holds the token -- anything inside an exe can be
// pulled out, and this one opens the whole private repo.
//
// WHO MAY PUBLISH: a paid, unrefunded licence key (the same book license.php reads). The key itself never reaches
// GitHub: the repo only ever sees the player's chosen handle. vibers.json (beside licenses.json) maps a sha256 of
// the key to its handle (first come, first served; one handle per key) and counts publishes per day.
//
// WHAT LANDS ON THE BRANCH: mods/<handle>/<slug>/mod.lua + mod.json, and the entry in index.json (newest first) with
// the commit sha of mod.lua -- the game downloads by that sha, so what it runs is exactly what was published.
// Publishing the same title again updates that mod. Pull one with vibe-takedown.php (or delete it on github.com).

define('VB_PAY', 1);
require __DIR__ . '/vb-pay.php';
require_once __DIR__ . '/vibe-lib.php';
header('Content-Type: application/json');
header('Cache-Control: no-store');

const VB_MAX_CODE = 65536;
const VB_MAX_PER_DAY = 20;

function vb_out(array $a, int $code = 200): void {
    http_response_code($code);
    echo json_encode($a, JSON_UNESCAPED_SLASHES);
    exit;
}
function vb_no(string $why, int $code = 400): void { vb_out(['ok' => false, 'error' => $why], $code); }

// -- vibers.json: handles and daily counts, beside the licence book, under one lock --
function vb_with_vibers(callable $fn) {
    $path = dirname(vb_config()['licenses_file']) . '/vibers.json';
    $fh = fopen($path, 'c+');
    if (!$fh) vb_no('storage unavailable', 500);
    flock($fh, LOCK_EX);
    $v = json_decode((string)stream_get_contents($fh), true);
    if (!is_array($v)) $v = ['handles' => [], 'byKey' => [], 'days' => []];
    $out = $fn($v);
    ftruncate($fh, 0);
    rewind($fh);
    fwrite($fh, json_encode($v, JSON_PRETTY_PRINT | JSON_UNESCAPED_SLASHES));
    fflush($fh);
    flock($fh, LOCK_UN);
    fclose($fh);
    return $out;
}

if ($_SERVER['REQUEST_METHOD'] !== 'POST') vb_no('POST only', 405);
if (empty(vb_config()['github_token'])) vb_no('publishing is not set up yet', 503);
$in = json_decode((string)file_get_contents('php://input'), true);
if (!is_array($in)) vb_no('bad request');

$key = strtoupper(trim((string)($in['license'] ?? '')));
$handle = strtolower(trim((string)($in['handle'] ?? '')));
$title = trim(preg_replace('/\s+/', ' ', (string)($in['title'] ?? '')));
$prompt = trim((string)($in['prompt'] ?? ''));
$code = (string)($in['code'] ?? '');

if (!preg_match('/^VXB(-[23456789A-HJKMNP-Z]{4}){4}$/', $key)) vb_no('publishing needs the licence key you bought the game with');
$book = vb_read_book();
if (!isset($book['keys'][$key]) || !empty($book['keys'][$key]['revoked'])) vb_no('that licence key is not valid', 403);
if (!preg_match('/^[a-z0-9_-]{3,20}$/', $handle)) vb_no('pick a name: 3-20 letters, numbers, - or _ (/vibe name <name>)');
if (!preg_match('//u', $code) || !preg_match('//u', $title) || !preg_match('//u', (string)($in['prompt'] ?? ''))) vb_no('the text is not valid UTF-8');
if (!preg_match('/^.{1,60}$/us', $title)) vb_no('the mod needs a title of 1-60 characters');   // (preg, not mb_: no mbstring needed)
$prompt = (string)preg_replace('/^(.{0,4000}).*$/us', '$1', $prompt);
if ($code === '' || strlen($code) > VB_MAX_CODE) vb_no('the mod must be 1-64 KB of Lua');

$slug = trim(preg_replace('/[^a-z0-9]+/', '-', strtolower($title)), '-');
if ($slug === '') $slug = 'mod';
$slug = substr($slug, 0, 40);
$id = $handle . '/' . $slug;

// the handle and the day's count, decided under the lock
$keyHash = hash('sha256', $key);
$verdict = vb_with_vibers(function (array &$v) use ($keyHash, $handle) {
    $mine = $v['byKey'][$keyHash] ?? null;
    if ($mine !== null && $mine !== $handle) return 'your name is ' . $mine . ' -- publish as that (/vibe name ' . $mine . ')';
    if ($mine === null) {
        if (isset($v['handles'][$handle])) return 'the name ' . $handle . ' is taken';
        $v['handles'][$handle] = $keyHash;
        $v['byKey'][$keyHash] = $handle;
    }
    $day = gmdate('Y-m-d');
    $n = $v['days'][$day][$keyHash] ?? 0;
    if ($n >= VB_MAX_PER_DAY) return 'that is ' . VB_MAX_PER_DAY . ' publishes today -- try again tomorrow';
    foreach (array_keys($v['days']) as $d) if ($d < gmdate('Y-m-d', time() - 3 * 86400)) unset($v['days'][$d]);
    $v['days'][$day][$keyHash] = $n + 1;
    return '';
});
if ($verdict !== '') vb_no($verdict, 403);

$now = gmdate('c');
$meta = ['id' => $id, 'title' => $title, 'author' => $handle, 'prompt' => $prompt, 'api' => 1, 'updated' => $now];
$sha = vb_put_file('mods/' . $id . '/mod.lua', $code, 'mod: ' . $id);
if ($sha === null) vb_no('GitHub did not take the mod -- try again in a minute', 502);
vb_put_file('mods/' . $id . '/mod.json', json_encode($meta, JSON_PRETTY_PRINT | JSON_UNESCAPED_SLASHES | JSON_UNESCAPED_UNICODE) . "\n", 'mod: ' . $id . ' (meta)');
$ok = vb_update_index(function (array $index) use ($meta, $sha, $now) {
    $created = $now;
    $mods = [];
    foreach ($index['mods'] as $m) {
        if (($m['id'] ?? '') === $meta['id']) { $created = $m['created'] ?? $now; continue; }
        $mods[] = $m;
    }
    array_unshift($mods, $meta + ['created' => $created, 'sha' => $sha]);
    $index['mods'] = array_slice($mods, 0, 2000);
    $index['api'] = 1;
    return $index;
}, 'index: ' . $meta['id']);
if (!$ok) vb_no('the mod is up but the list did not update -- publish again', 502);
vb_out(['ok' => true, 'id' => $id, 'sha' => $sha]);
