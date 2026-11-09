<?php
// voxelbit social -- THE PLAYERS' OWN CHAT ROOMS ON THE SITE (user 2026-11-02: "can you create me a social media app
// within the voxelbit.net site? can you model it after discord. have the telephone icon go to the social part.")
//
// Servers (rooms anyone can make and invite to), text channels in them, direct messages, who is online. The page is
// social/index.html; this is all it talks to: one JSON API, ?a=<action>. Shared hosting has no sockets, so the page
// POLLS (a=poll, every few seconds while it is open) -- new lines in the open channel, the unread dots, presence.
//
// ACCOUNTS ARE THE SITE'S OWN: a name (a-z 0-9 - ., 2..12 -- the game's /login rule, so one name can be both) and a
// password kept as password_hash(). A login is a random token in an http-only cookie (vb_soc, 60 days); only its
// sha256 is stored. Every POST carries the session's csrf token in X-VB-CSRF.
//
// THE DATA is SQLite at vb-private/social.sqlite, OUTSIDE public_html (the folder beside it, as online.json and the
// Stripe keys are). The first run makes the tables and the official "voxelbit" server everyone joins on sign-up.
// Admins (vb-private/social-config.php 'admins', else ADMINS below) can delete any line and ban.

header('Content-Type: application/json; charset=utf-8');
header('Cache-Control: no-store');   // live: never cached by Cloudflare
header('X-Content-Type-Options: nosniff');

const ADMINS = ['blake'];          // (overridden by vb-private/social-config.php)
const MAX_BODY = 2000;             // a message, characters
const PAGE = 50;                   // messages a page
const ONLINE_S = 45;               // seen this recently: online (the page polls every 3 s while open)
const COOKIE = 'vb_soc';
const COOKIE_DAYS = 60;

function out($data, int $code = 200): void {
    http_response_code($code);
    echo json_encode($data, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES);
    exit;
}
function fail(string $msg, int $code = 400): void { out(['error' => $msg], $code); }

function private_dir(): string {
    $env = getenv('VB_PRIVATE');   // (a local test points this at a scratch folder)
    return $env ? $env : dirname(__DIR__, 2) . '/vb-private';
}

function config(): array {
    static $c = null;
    if ($c === null) {
        $p = private_dir() . '/social-config.php';
        $c = is_file($p) ? (array)require $p : [];
    }
    return $c;
}
function admins(): array { return array_map('strtolower', (array)(config()['admins'] ?? ADMINS)); }

function ip(): string {
    return (string)($_SERVER['HTTP_CF_CONNECTING_IP'] ?? ($_SERVER['REMOTE_ADDR'] ?? ''));
}

// ---------------------------------------------------------------- THE DATABASE
function db(): PDO {
    static $db = null;
    if ($db) return $db;
    if (!in_array('sqlite', PDO::getAvailableDrivers(), true)) fail('this server has no SQLite for PHP (pdo_sqlite)', 500);
    $dir = private_dir();
    if (!is_dir($dir) && !@mkdir($dir, 0700, true)) fail('cannot make the data folder', 500);
    $db = new PDO('sqlite:' . $dir . '/social.sqlite', null, null, [
        PDO::ATTR_ERRMODE => PDO::ERRMODE_EXCEPTION,
        PDO::ATTR_DEFAULT_FETCH_MODE => PDO::FETCH_ASSOC,
        PDO::ATTR_TIMEOUT => 10,
    ]);
    $db->exec('PRAGMA journal_mode=WAL; PRAGMA foreign_keys=ON; PRAGMA busy_timeout=10000;');
    if ((int)$db->query('PRAGMA user_version')->fetchColumn() < 1) setup($db);
    if ((int)$db->query('PRAGMA user_version')->fetchColumn() < 4)   // (4: guests -- a database from before them)
        $db->exec('ALTER TABLE users ADD COLUMN guest INTEGER NOT NULL DEFAULT 0; PRAGMA user_version = 4;');
    if ((int)$db->query('PRAGMA user_version')->fetchColumn() < 5)   // (5: files dropped into a message, 2026-11-07)
        $db->exec('CREATE TABLE IF NOT EXISTS files (id INTEGER PRIMARY KEY, user INTEGER NOT NULL, name TEXT NOT NULL,
                       mime TEXT NOT NULL, size INTEGER NOT NULL, sha TEXT NOT NULL, ext TEXT NOT NULL, created INTEGER NOT NULL);
                   ALTER TABLE messages ADD COLUMN file INTEGER; PRAGMA user_version = 5;');
    return $db;
}

// ------------------------------------------------------------- THE LIVE STREAM
// (user 2026-11-02, the stream on our own server: "OBS sends straight to your relay server, which passes it to a player
// on the site") OBS -> WHIP -> MediaMTX on the relay VPS (C:/voxelbit/cloud/live); the page plays it by WHEP. Whether it
// is live, and how many watch, is MediaMTX's path status -- asked from here, at most every LIVE_CHECK_S whoever polls,
// and kept in vb-private/live.json, so the page talks to this API alone until someone opens #live.
const LIVE_CHECK_S = 10;
// PARKED (user 2026-11-03: "remove the streaming feature for now from the website ... park it until we have better
// internet"): never live -- the voice channel's stage stays dark. false brings it back.
const LIVE_PARKED = true;
function live_status(): array {
    if (LIVE_PARKED) return ['on' => false, 'viewers' => 0, 'whep' => '', 'hls' => ''];
    $whep = (string)(config()['live_whep'] ?? 'https://update.voxelbit.net/live/voxelbit/whep');
    // viewers by low-latency HLS since 2026-11-02 (UDP WebRTC stuttered on home lines): the page prefers this
    $hlsUrl = (string)(config()['live_hls'] ?? 'https://update.voxelbit.net/live/voxelbit/index.m3u8');
    $url = (string)(config()['live_status_url'] ?? 'https://update.voxelbit.net/live-status');
    $path = private_dir() . '/live.json';
    $f = @fopen($path, 'c+');
    if (!$f) return ['on' => false, 'viewers' => 0, 'whep' => $whep, 'hls' => $hlsUrl];
    flock($f, LOCK_EX);
    $c = json_decode((string)stream_get_contents($f), true);
    if (!is_array($c) || time() - (int)($c['t'] ?? 0) >= LIVE_CHECK_S) {
        $ch = curl_init($url);
        curl_setopt_array($ch, [CURLOPT_RETURNTRANSFER => true, CURLOPT_TIMEOUT => 3, CURLOPT_CONNECTTIMEOUT => 2]);
        $body = curl_exec($ch);
        $j = is_string($body) && (int)curl_getinfo($ch, CURLINFO_HTTP_CODE) === 200 ? json_decode($body, true) : null;
        $c = ['t' => time(), 'on' => is_array($j) && !empty($j['ready']),
              'viewers' => is_array($j) && !empty($j['ready']) ? count((array)($j['readers'] ?? [])) : 0];
        ftruncate($f, 0);
        rewind($f);
        fwrite($f, json_encode($c));
        fflush($f);
    }
    flock($f, LOCK_UN);
    fclose($f);
    return ['on' => (bool)$c['on'], 'viewers' => (int)$c['viewers'], 'whep' => $whep, 'hls' => $hlsUrl];
}

function setup(PDO $db): void {
    $db->exec(<<<SQL
    BEGIN;
    CREATE TABLE IF NOT EXISTS users (
        id INTEGER PRIMARY KEY, name TEXT NOT NULL UNIQUE, pass TEXT NOT NULL, color INTEGER NOT NULL DEFAULT 0,
        about TEXT NOT NULL DEFAULT '', created INTEGER NOT NULL, seen INTEGER NOT NULL DEFAULT 0,
        banned INTEGER NOT NULL DEFAULT 0, guest INTEGER NOT NULL DEFAULT 0);
    CREATE TABLE IF NOT EXISTS sessions (
        token TEXT PRIMARY KEY, user INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE, csrf TEXT NOT NULL,
        created INTEGER NOT NULL);
    CREATE TABLE IF NOT EXISTS servers (
        id INTEGER PRIMARY KEY, name TEXT NOT NULL, owner INTEGER, invite TEXT NOT NULL UNIQUE, color INTEGER NOT NULL,
        official INTEGER NOT NULL DEFAULT 0, created INTEGER NOT NULL);
    CREATE TABLE IF NOT EXISTS members (
        server INTEGER NOT NULL REFERENCES servers(id) ON DELETE CASCADE,
        user INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE, joined INTEGER NOT NULL,
        PRIMARY KEY (server, user));
    CREATE TABLE IF NOT EXISTS channels (
        id INTEGER PRIMARY KEY, server INTEGER REFERENCES servers(id) ON DELETE CASCADE, name TEXT NOT NULL,
        topic TEXT NOT NULL DEFAULT '', locked INTEGER NOT NULL DEFAULT 0, pos INTEGER NOT NULL DEFAULT 0,
        dm_a INTEGER, dm_b INTEGER, created INTEGER NOT NULL,
        icon TEXT NOT NULL DEFAULT '', kind TEXT NOT NULL DEFAULT 'text');
    CREATE UNIQUE INDEX IF NOT EXISTS channels_dm ON channels(dm_a, dm_b) WHERE dm_a IS NOT NULL;
    CREATE TABLE IF NOT EXISTS messages (
        id INTEGER PRIMARY KEY, channel INTEGER NOT NULL REFERENCES channels(id) ON DELETE CASCADE,
        user INTEGER NOT NULL REFERENCES users(id), body TEXT NOT NULL, created INTEGER NOT NULL, edited INTEGER);
    CREATE INDEX IF NOT EXISTS messages_channel ON messages(channel, id);
    CREATE TABLE IF NOT EXISTS reads (
        user INTEGER NOT NULL, channel INTEGER NOT NULL, last INTEGER NOT NULL, PRIMARY KEY (user, channel));
    CREATE TABLE IF NOT EXISTS hits (k TEXT NOT NULL, t INTEGER NOT NULL);
    CREATE INDEX IF NOT EXISTS hits_k ON hits(k, t);
    COMMIT;
    SQL);
    // THE OFFICIAL SERVER: everyone is in it from sign-up. Its channels as the user drew them (2026-11-02: "recreate these
    // channel names with emojis"); updates and roadmap are the admins' to write, voice holds the live stream for now
    $now = time();
    $db->prepare('INSERT INTO servers (name, owner, invite, color, official, created) VALUES (?, NULL, ?, ?, 1, ?)')
       ->execute(['voxelbit', 'voxelbit', 0, $now]);
    $sid = (int)$db->lastInsertId();
    $chans = [['updates', '📌', 'announce', 1, 'news from the woods'], ['welcomes', '👋', 'text', 0, 'new here? say hi'],
              ['roadmap', '🗺️', 'text', 1, "what's coming to voxelbit"], ['showcase', '🍎', 'text', 0, 'show what you found or built'],
              ['public', '🌎', 'text', 0, 'anything voxelbit'], ['voice', '🎤', 'voice', 0, 'watch voxelbit live and talk about it']];
    $ins = $db->prepare('INSERT INTO channels (server, name, icon, kind, locked, topic, pos, created) VALUES (?, ?, ?, ?, ?, ?, ?, ?)');
    foreach ($chans as $i => [$n, $e, $k, $l, $t]) $ins->execute([$sid, $n, $e, $k, $l, $t, $i, $now]);
    $db->exec('PRAGMA user_version = 4');
}

// ------------------------------------------------------------- RATE LIMITS
// at most $max hits on $key within $per seconds (true: allowed, and this one counted)
function allow(string $key, int $max, int $per): bool {
    $db = db();
    $now = time();
    if (mt_rand(0, 50) === 0) $db->prepare('DELETE FROM hits WHERE t < ?')->execute([$now - 86400]);
    $q = $db->prepare('SELECT COUNT(*) FROM hits WHERE k = ? AND t > ?');
    $q->execute([$key, $now - $per]);
    if ((int)$q->fetchColumn() >= $max) return false;
    $db->prepare('INSERT INTO hits (k, t) VALUES (?, ?)')->execute([$key, $now]);
    return true;
}

// ------------------------------------------------------------- WHO IS ASKING
function me(): ?array {
    static $me = false;
    if ($me !== false) return $me;
    $me = null;
    $tok = (string)($_COOKIE[COOKIE] ?? '');
    if (!preg_match('/^[0-9a-f]{64}$/', $tok)) return null;
    $q = db()->prepare('SELECT u.*, s.csrf, s.token FROM sessions s JOIN users u ON u.id = s.user WHERE s.token = ?');
    $q->execute([hash('sha256', $tok)]);
    $row = $q->fetch();
    if (!$row || $row['banned']) return null;
    $row['admin'] = in_array($row['name'], admins(), true);
    $me = $row;
    return $me;
}

function need_me(): array {
    $m = me();
    if (!$m) fail('log in first', 401);
    return $m;
}

function start_session(int $uid): void {
    $tok = bin2hex(random_bytes(32));
    db()->prepare('INSERT INTO sessions (token, user, csrf, created) VALUES (?, ?, ?, ?)')
        ->execute([hash('sha256', $tok), $uid, bin2hex(random_bytes(16)), time()]);
    setcookie(COOKIE, $tok, ['expires' => time() + COOKIE_DAYS * 86400, 'path' => '/social/', 'secure' => is_https(),
                             'httponly' => true, 'samesite' => 'Lax']);
}

function is_https(): bool {
    return (!empty($_SERVER['HTTPS']) && $_SERVER['HTTPS'] !== 'off') || ($_SERVER['HTTP_X_FORWARDED_PROTO'] ?? '') === 'https'
        || ($_SERVER['HTTP_CF_VISITOR'] ?? '') === '{"scheme":"https"}';
}

function user_out(array $u): array {
    return ['id' => (int)$u['id'], 'name' => $u['name'], 'color' => (int)$u['color'], 'about' => (string)$u['about'],
            'online' => time() - (int)$u['seen'] < ONLINE_S, 'admin' => in_array($u['name'], admins(), true),
            'guest' => !empty($u['guest'])];
}

// the channel, if this user may read it (a server's they are in, or their DM); else fail
function channel_for(array $me, int $cid): array {
    $q = db()->prepare('SELECT * FROM channels WHERE id = ?');
    $q->execute([$cid]);
    $c = $q->fetch();
    if (!$c) fail('no such channel', 404);
    if ($c['dm_a'] !== null) {
        if ((int)$c['dm_a'] !== (int)$me['id'] && (int)$c['dm_b'] !== (int)$me['id']) fail('not your conversation', 403);
    } else {
        $m = db()->prepare('SELECT 1 FROM members WHERE server = ? AND user = ?');
        $m->execute([$c['server'], $me['id']]);
        if (!$m->fetchColumn()) fail('you are not in that server', 403);
    }
    return $c;
}

function server_owner(array $me, int $sid): array {
    $q = db()->prepare('SELECT * FROM servers WHERE id = ?');
    $q->execute([$sid]);
    $s = $q->fetch();
    if (!$s) fail('no such server', 404);
    if (!$me['admin'] && (int)$s['owner'] !== (int)$me['id']) fail('only the server\'s owner can do that', 403);
    return $s;
}

function clean_name(string $s): string { return strtolower(trim($s)); }
function valid_name(string $n): bool { return (bool)preg_match('/^[a-z0-9.\-]{2,12}$/', $n); }
function clean_text(string $s, int $max): string {
    $s = str_replace(["\r\n", "\r"], "\n", $s);
    $s = preg_replace('/[\x00-\x08\x0B-\x1F\x7F]/u', '', $s) ?? '';
    $s = trim($s);
    return mb_substr($s, 0, $max);
}
function channel_name(string $s): string {
    $s = strtolower(trim($s));
    $s = preg_replace('/\s+/', '-', $s);
    $s = preg_replace('/[^a-z0-9\-_]/', '', $s);
    return substr(trim($s, '-'), 0, 24);
}
// a channel's emoji: one, as typed (an emoji is up to a few code points); no letters or digits
function channel_icon(string $s): string {
    $s = trim($s);
    if ($s === '' || preg_match('/[\p{L}\p{N}\s<>&"\']/u', $s)) return '';
    return mb_substr($s, 0, 4);
}
function invite_code(): string {
    $a = 'abcdefghjkmnpqrstuvwxyz23456789';
    $s = '';
    for ($i = 0; $i < 8; ++$i) $s .= $a[random_int(0, strlen($a) - 1)];
    return $s;
}

function message_out(array $m): array {
    $f = null;
    if (!empty($m['file'])) {
        $q = db()->prepare('SELECT id, name, mime, size FROM files WHERE id = ?');
        $q->execute([(int)$m['file']]);
        if ($r = $q->fetch()) $f = ['id' => (int)$r['id'], 'name' => $r['name'], 'mime' => $r['mime'], 'size' => (int)$r['size']];
    }
    return ['id' => (int)$m['id'], 'channel' => (int)$m['channel'], 'user' => (int)$m['user'], 'body' => $m['body'],
            'created' => (int)$m['created'], 'edited' => $m['edited'] === null ? null : (int)$m['edited'], 'file' => $f];
}

// ------------------------------------------------------------- FILES IN MESSAGES (2026-11-07, user: "let me drag in
// files into the social screen. it should put the video into the message. then the user can press enter" -- "a png or a
// mp4 file for example"). Images and videos only, checked by their first bytes, not their names. Kept OUTSIDE the web
// root (private_dir()/social-files, named by sha256) and served by a=file to signed-in pages, with byte ranges so a
// video seeks. Sent in 4 MB pieces (upload_start / upload_chunk / upload_done) so a host's post size limit never caps
// a video.
const MAX_FILE = 100 * 1024 * 1024;   // 100 MB
const CHUNK = 4 * 1024 * 1024;
const FILE_TYPES = ['png' => 'image/png', 'jpg' => 'image/jpeg', 'jpeg' => 'image/jpeg', 'gif' => 'image/gif',
                    'webp' => 'image/webp', 'mp4' => 'video/mp4', 'm4v' => 'video/mp4', 'mov' => 'video/mp4',
                    'webm' => 'video/webm'];

function files_dir(): string {
    $d = private_dir() . '/social-files';
    if (!is_dir($d . '/tmp') && !@mkdir($d . '/tmp', 0700, true)) fail('cannot make the files folder', 500);
    return $d;
}

// what the first bytes say it is -- or '' (not an image/video we take)
function sniff(string $path): string {
    $h = (string)@file_get_contents($path, false, null, 0, 16);
    if (strncmp($h, "\x89PNG\r\n\x1a\n", 8) === 0) return 'png';
    if (strncmp($h, "\xFF\xD8\xFF", 3) === 0) return 'jpg';
    if (strncmp($h, 'GIF87a', 6) === 0 || strncmp($h, 'GIF89a', 6) === 0) return 'gif';
    if (strncmp($h, 'RIFF', 4) === 0 && substr($h, 8, 4) === 'WEBP') return 'webp';
    if (substr($h, 4, 4) === 'ftyp') return 'mp4';   // mp4 / m4v / mov (H.264 in a QuickTime box plays as mp4)
    if (strncmp($h, "\x1A\x45\xDF\xA3", 4) === 0) return 'webm';
    return '';
}
function file_mime(string $kind): string { return FILE_TYPES[$kind] ?? 'application/octet-stream'; }

// the users behind these messages, once each
function users_of(array $msgs): array {
    $ids = array_values(array_unique(array_map(fn($m) => (int)$m['user'], $msgs)));
    if (!$ids) return [];
    $q = db()->prepare('SELECT * FROM users WHERE id IN (' . implode(',', array_fill(0, count($ids), '?')) . ')');
    $q->execute($ids);
    return array_map('user_out', $q->fetchAll());
}

// everything the side bars show: my servers and their channels, my DMs, and what is unread
function state(array $me): array {
    $db = db();
    $uid = (int)$me['id'];
    $q = $db->prepare('SELECT s.* FROM servers s JOIN members m ON m.server = s.id WHERE m.user = ?
                       ORDER BY s.official DESC, m.joined');
    $q->execute([$uid]);
    $servers = [];
    foreach ($q->fetchAll() as $s) {
        $c = $db->prepare('SELECT ch.id, ch.name, ch.topic, ch.locked, ch.icon, ch.kind,
                                  (SELECT MAX(id) FROM messages WHERE channel = ch.id) AS last,
                                  (SELECT last FROM reads WHERE user = ? AND channel = ch.id) AS seen
                           FROM channels ch WHERE ch.server = ? ORDER BY ch.pos, ch.id');
        $c->execute([$uid, $s['id']]);
        $chans = array_map(fn($r) => ['id' => (int)$r['id'], 'name' => $r['name'], 'topic' => $r['topic'],
                                      'locked' => (bool)$r['locked'], 'icon' => $r['icon'], 'kind' => $r['kind'],
                                      'unread' => (int)$r['last'] > (int)$r['seen']], $c->fetchAll());
        $servers[] = ['id' => (int)$s['id'], 'name' => $s['name'], 'color' => (int)$s['color'],
                      'official' => (bool)$s['official'], 'owner' => $s['owner'] === null ? null : (int)$s['owner'],
                      'invite' => $s['invite'], 'channels' => $chans];
    }
    $d = $db->prepare('SELECT ch.id, u.id AS uid, u.name, u.color, u.seen, u.about,
                              (SELECT MAX(id) FROM messages WHERE channel = ch.id) AS last,
                              (SELECT last FROM reads WHERE user = ? AND channel = ch.id) AS seenmsg,
                              (SELECT COUNT(*) FROM messages WHERE channel = ch.id
                                 AND id > COALESCE((SELECT last FROM reads WHERE user = ? AND channel = ch.id), 0)
                                 AND user != ?) AS unread
                       FROM channels ch JOIN users u ON u.id = CASE WHEN ch.dm_a = ? THEN ch.dm_b ELSE ch.dm_a END
                       WHERE ch.dm_a = ? OR ch.dm_b = ? ORDER BY last DESC');
    $d->execute([$uid, $uid, $uid, $uid, $uid, $uid]);
    $dms = [];
    foreach ($d->fetchAll() as $r) {
        if ($r['last'] === null) continue;   // (opened, nothing said yet: not listed)
        $dms[] = ['channel' => (int)$r['id'], 'unread' => (int)$r['unread'],
                  'user' => user_out(['id' => $r['uid'], 'name' => $r['name'], 'color' => $r['color'], 'seen' => $r['seen'],
                                      'about' => $r['about']])];
    }
    return ['servers' => $servers, 'dms' => $dms, 'live' => live_status()];
}

// the newest page (before: older than that id), or with $after (>= 0) every line after that id
function messages_page(int $cid, int $after = -1, int $before = 0): array {
    $db = db();
    if ($after >= 0) {
        $q = $db->prepare('SELECT * FROM messages WHERE channel = ? AND id > ? ORDER BY id LIMIT 200');
        $q->execute([$cid, $after]);
        $rows = $q->fetchAll();
    } else {
        // (no "? = 0 OR ..." here: PDO binds as TEXT, and SQLite's '0' is not 0)
        $q = $db->prepare('SELECT * FROM messages WHERE channel = ?' . ($before > 0 ? ' AND id < ?' : '') . ' ORDER BY id DESC LIMIT ' . PAGE);
        $q->execute($before > 0 ? [$cid, $before] : [$cid]);
        $rows = array_reverse($q->fetchAll());
    }
    return ['messages' => array_map('message_out', $rows), 'users' => users_of($rows), 'more' => $after < 0 && count($rows) === PAGE];
}

function mark_read(int $uid, int $cid, int $last): void {
    if ($last <= 0) return;
    db()->prepare('INSERT INTO reads (user, channel, last) VALUES (?, ?, ?)
                   ON CONFLICT(user, channel) DO UPDATE SET last = MAX(last, excluded.last)')->execute([$uid, $cid, $last]);
}

// ================================================================== ACTIONS
$a = (string)($_GET['a'] ?? '');
$post = $_SERVER['REQUEST_METHOD'] === 'POST';
$in = [];
if ($post) {
    // (a file piece is raw bytes, not JSON -- never decoded)
    $in = $a === 'upload_chunk' ? [] : json_decode((string)file_get_contents('php://input'), true);
    if (!is_array($in)) $in = [];
    // a logged-in POST must carry the session's csrf (login/register have no session yet)
    if (!in_array($a, ['login', 'register', 'guest'], true)) {
        $m = need_me();
        if (!hash_equals((string)$m['csrf'], (string)($_SERVER['HTTP_X_VB_CSRF'] ?? ''))) fail('stale page -- reload', 403);
    }
}

try {
    switch ($a) {
    case 'me': {
        $m = me();
        if (!$m) out(['user' => null]);
        db()->prepare('UPDATE users SET seen = ? WHERE id = ?')->execute([time(), $m['id']]);
        out(['user' => user_out($m), 'csrf' => $m['csrf']] + state($m));
    }

    // NO LOG-IN BARRIER (user 2026-11-02: "can you just remove the log in barrier. it should just open the social
    // network"): a visitor with no session is made a guest -- an account named guest<4 digits>, no password of its own,
    // kept by the cookie. They can rename it, and set a password to keep it / use it elsewhere (then it is no guest).
    case 'guest': {
        if (!$post) fail('POST');
        if (me()) out(['ok' => true]);
        if (!allow('guest:' . ip(), 30, 3600)) fail('too many new visitors from here -- try later', 429);
        $db = db();
        $q = $db->prepare('SELECT 1 FROM users WHERE name = ?');
        for ($i = 0; $i < 40; ++$i) {
            $name = 'guest' . random_int(1000, 99999);
            $q->execute([$name]);
            if (!$q->fetchColumn()) break;
        }
        $now = time();
        $db->beginTransaction();
        $db->prepare('INSERT INTO users (name, pass, color, created, seen, guest) VALUES (?, ?, ?, ?, ?, 1)')
           ->execute([$name, password_hash(bin2hex(random_bytes(24)), PASSWORD_DEFAULT), random_int(0, 7), $now, $now]);
        $uid = (int)$db->lastInsertId();
        $db->prepare('INSERT OR IGNORE INTO members (server, user, joined) SELECT id, ?, ? FROM servers WHERE official = 1')
           ->execute([$uid, $now]);
        $db->commit();
        start_session($uid);
        out(['ok' => true]);
    }

    case 'rename': {
        $m = need_me();
        $name = clean_name((string)($in['name'] ?? ''));
        if ($name === $m['name']) out(['ok' => true]);
        if (!valid_name($name)) fail('a name is 2 to 12 of a-z 0-9 - .');
        if (preg_match('/^guest\d/', $name)) fail('pick a name that isn\'t guest-something');
        if (!allow('rename:' . $m['id'], 10, 3600)) fail('too many renames -- try later', 429);
        $q = db()->prepare('SELECT 1 FROM users WHERE name = ?');
        $q->execute([$name]);
        if ($q->fetchColumn()) fail('that name is taken', 409);
        db()->prepare('UPDATE users SET name = ? WHERE id = ?')->execute([$name, $m['id']]);
        out(['ok' => true]);
    }

    case 'register': {
        if (!$post) fail('POST');
        $name = clean_name((string)($in['name'] ?? ''));
        $pass = (string)($in['password'] ?? '');
        if (!valid_name($name)) fail('a name is 2 to 12 of a-z 0-9 - .');
        if (strlen($pass) < 6) fail('the password needs 6 characters at least');
        if (strlen($pass) > 200) fail('that password is too long');
        if (!allow('reg:' . ip(), 10, 3600)) fail('too many new accounts from here -- try later', 429);
        $db = db();
        $q = $db->prepare('SELECT 1 FROM users WHERE name = ?');
        $q->execute([$name]);
        if ($q->fetchColumn()) fail('that name is taken', 409);
        $now = time();
        $db->beginTransaction();
        $db->prepare('INSERT INTO users (name, pass, color, created, seen) VALUES (?, ?, ?, ?, ?)')
           ->execute([$name, password_hash($pass, PASSWORD_DEFAULT), random_int(0, 7), $now, $now]);
        $uid = (int)$db->lastInsertId();
        $db->prepare('INSERT OR IGNORE INTO members (server, user, joined) SELECT id, ?, ? FROM servers WHERE official = 1')
           ->execute([$uid, $now]);
        $db->commit();
        start_session($uid);
        out(['ok' => true]);
    }

    case 'login': {
        if (!$post) fail('POST');
        $name = clean_name((string)($in['name'] ?? ''));
        $pass = (string)($in['password'] ?? '');
        if (!allow('login:' . ip(), 10, 600)) fail('too many tries -- wait a few minutes', 429);
        $q = db()->prepare('SELECT * FROM users WHERE name = ?');
        $q->execute([$name]);
        $u = $q->fetch();
        if (!$u || !password_verify($pass, $u['pass'])) fail('wrong name or password', 401);
        if ($u['banned']) fail('this account is banned', 403);
        if (password_needs_rehash($u['pass'], PASSWORD_DEFAULT))
            db()->prepare('UPDATE users SET pass = ? WHERE id = ?')->execute([password_hash($pass, PASSWORD_DEFAULT), $u['id']]);
        start_session((int)$u['id']);
        out(['ok' => true]);
    }

    case 'logout': {
        $m = need_me();
        db()->prepare('DELETE FROM sessions WHERE token = ?')->execute([$m['token']]);
        setcookie(COOKIE, '', ['expires' => 1, 'path' => '/social/', 'secure' => is_https(), 'httponly' => true, 'samesite' => 'Lax']);
        out(['ok' => true]);
    }

    case 'messages': {
        $m = need_me();
        $c = channel_for($m, (int)($_GET['channel'] ?? 0));
        $page = messages_page((int)$c['id'], -1, (int)($_GET['before'] ?? 0));
        if (!(int)($_GET['before'] ?? 0) && $page['messages']) mark_read((int)$m['id'], (int)$c['id'], end($page['messages'])['id']);
        out($page);
    }

    // THE PAGE'S HEARTBEAT: I am here; anything new in the open channel; the bars' unread dots
    case 'poll': {
        $m = need_me();
        db()->prepare('UPDATE users SET seen = ? WHERE id = ?')->execute([time(), $m['id']]);
        $res = state($m);
        $cid = (int)($_GET['channel'] ?? 0);
        if ($cid > 0) {
            $c = channel_for($m, $cid);
            $page = messages_page((int)$c['id'], max(0, (int)($_GET['after'] ?? 0)));
            if ($page['messages']) mark_read((int)$m['id'], (int)$c['id'], end($page['messages'])['id']);
            // lines edited or deleted lately, so every open page sees it (the newest 200 looked at)
            $e = db()->prepare('SELECT id, body, edited FROM messages WHERE channel = ? AND edited > ? ORDER BY id DESC LIMIT 200');
            $e->execute([$c['id'], time() - 30]);
            $res += $page + ['edits' => array_map(fn($r) => ['id' => (int)$r['id'], 'body' => $r['body'],
                                                             'edited' => (int)$r['edited']], $e->fetchAll())];
            $since = (int)($_GET['oldest'] ?? 0);
            if ($since > 0) {   // deleted: ids the page shows that are no longer there
                $have = db()->prepare('SELECT id FROM messages WHERE channel = ? AND id >= ?');
                $have->execute([$c['id'], $since]);
                $res['ids'] = array_map('intval', $have->fetchAll(PDO::FETCH_COLUMN));
            }
        }
        out($res);
    }

    case 'send': {
        $m = need_me();
        $c = channel_for($m, (int)($in['channel'] ?? 0));
        $body = clean_text((string)($in['body'] ?? ''), MAX_BODY);
        // a dropped file rides along (yours, uploaded this session); a message may then be the file alone
        $fid = (int)($in['file'] ?? 0);
        if ($fid > 0) {
            $q = db()->prepare('SELECT id FROM files WHERE id = ? AND user = ?');
            $q->execute([$fid, $m['id']]);
            if (!$q->fetchColumn()) fail('that file is not yours to send');
        }
        if ($body === '' && $fid <= 0) fail('say something');
        if ($c['locked'] && !$m['admin']) {
            $s = db()->prepare('SELECT owner FROM servers WHERE id = ?');
            $s->execute([$c['server']]);
            if ((int)$s->fetchColumn() !== (int)$m['id']) fail('only the server\'s owner posts here', 403);
        }
        if (!allow('send:' . $m['id'], 6, 6) || !allow('send60:' . $m['id'], 40, 60)) fail('slow down a little', 429);
        $db = db();
        $db->prepare('INSERT INTO messages (channel, user, body, created, file) VALUES (?, ?, ?, ?, ?)')
           ->execute([$c['id'], $m['id'], $body, time(), $fid > 0 ? $fid : null]);
        $id = (int)$db->lastInsertId();
        mark_read((int)$m['id'], (int)$c['id'], $id);
        out(['id' => $id]);
    }

    case 'edit': {
        $m = need_me();
        $q = db()->prepare('SELECT * FROM messages WHERE id = ?');
        $q->execute([(int)($in['id'] ?? 0)]);
        $msg = $q->fetch();
        if (!$msg || (int)$msg['user'] !== (int)$m['id']) fail('not your message', 403);
        $body = clean_text((string)($in['body'] ?? ''), MAX_BODY);
        if ($body === '' && empty($msg['file'])) fail('say something');   // (a file's message may lose its words)
        db()->prepare('UPDATE messages SET body = ?, edited = ? WHERE id = ?')->execute([$body, time(), $msg['id']]);
        out(['ok' => true]);
    }

    case 'delete': {
        $m = need_me();
        $q = db()->prepare('SELECT m.*, c.server FROM messages m JOIN channels c ON c.id = m.channel WHERE m.id = ?');
        $q->execute([(int)($in['id'] ?? 0)]);
        $msg = $q->fetch();
        if (!$msg) fail('no such message', 404);
        $mine = (int)$msg['user'] === (int)$m['id'];
        if (!$mine && !$m['admin']) {
            $s = db()->prepare('SELECT owner FROM servers WHERE id = ?');
            $s->execute([$msg['server']]);
            if ($msg['server'] === null || (int)$s->fetchColumn() !== (int)$m['id']) fail('not your message', 403);
        }
        db()->prepare('DELETE FROM messages WHERE id = ?')->execute([$msg['id']]);
        out(['ok' => true]);
    }

    // -- A FILE, IN PIECES (see FILE_TYPES) ---------------------------------------------------------------------------
    case 'upload_start': {
        $m = need_me();
        if (!allow('upload:' . $m['id'], 20, 3600)) fail('that is a lot of files -- try again in a while', 429);
        $name = clean_text(basename((string)($in['name'] ?? 'file')), 120);
        $size = (int)($in['size'] ?? 0);
        $ext = strtolower(pathinfo($name, PATHINFO_EXTENSION));
        if (!isset(FILE_TYPES[$ext])) fail('only images (png, jpg, gif, webp) and videos (mp4, webm, mov)');
        if ($size <= 0) fail('that file is empty');
        if ($size > MAX_FILE) fail('too big -- ' . (MAX_FILE >> 20) . ' MB at most');
        $tok = bin2hex(random_bytes(16));
        $dir = files_dir();
        file_put_contents($dir . "/tmp/$tok.part", '');
        file_put_contents($dir . "/tmp/$tok.json", json_encode(['user' => (int)$m['id'], 'name' => $name, 'size' => $size,
                                                               'started' => time()]));
        out(['upload' => $tok, 'chunk' => CHUNK]);
    }
    case 'upload_chunk': {
        $m = need_me();
        $tok = (string)($_GET['u'] ?? '');
        if (!preg_match('/^[0-9a-f]{32}$/', $tok)) fail('bad upload');
        $dir = files_dir();
        $meta = json_decode((string)@file_get_contents($dir . "/tmp/$tok.json"), true);
        if (!$meta || (int)$meta['user'] !== (int)$m['id']) fail('no such upload', 404);
        $part = $dir . "/tmp/$tok.part";
        clearstatcache(true, $part);
        $have = (int)@filesize($part);
        if ((int)($_GET['off'] ?? -1) !== $have) out(['have' => $have], 409);   // (out of step: the page resumes here)
        $data = (string)file_get_contents('php://input', false, null, 0, CHUNK + 1);
        if ($data === '' || strlen($data) > CHUNK) fail('bad piece');
        if ($have + strlen($data) > (int)$meta['size']) fail('more than the file said it was');
        file_put_contents($part, $data, FILE_APPEND | LOCK_EX);
        out(['have' => $have + strlen($data)]);
    }
    case 'upload_done': {
        $m = need_me();
        $tok = (string)($in['upload'] ?? '');
        if (!preg_match('/^[0-9a-f]{32}$/', $tok)) fail('bad upload');
        $dir = files_dir();
        $meta = json_decode((string)@file_get_contents($dir . "/tmp/$tok.json"), true);
        if (!$meta || (int)$meta['user'] !== (int)$m['id']) fail('no such upload', 404);
        $part = $dir . "/tmp/$tok.part";
        clearstatcache(true, $part);
        if ((int)@filesize($part) !== (int)$meta['size']) fail('the file did not arrive whole -- drop it again');
        $kind = sniff($part);
        $ext = strtolower(pathinfo((string)$meta['name'], PATHINFO_EXTENSION));
        $want = FILE_TYPES[$ext] ?? '';
        if ($kind === '' || file_mime($kind) !== $want) {
            @unlink($part); @unlink($dir . "/tmp/$tok.json");
            fail('that is not really an image or video');
        }
        $sha = hash_file('sha256', $part);
        $final = $dir . "/$sha.$kind";
        if (is_file($final)) @unlink($part); else rename($part, $final);   // (the same bytes twice: kept once)
        @unlink($dir . "/tmp/$tok.json");
        db()->prepare('INSERT INTO files (user, name, mime, size, sha, ext, created) VALUES (?, ?, ?, ?, ?, ?, ?)')
            ->execute([$m['id'], $meta['name'], file_mime($kind), (int)$meta['size'], $sha, $kind, time()]);
        $id = (int)db()->lastInsertId();
        // (pieces abandoned over a day ago go)
        foreach (glob($dir . '/tmp/*') ?: [] as $old) if (filemtime($old) < time() - 86400) @unlink($old);
        out(['file' => ['id' => $id, 'name' => $meta['name'], 'mime' => file_mime($kind), 'size' => (int)$meta['size']]]);
    }
    // A FILE, SERVED -- to signed-in pages only, with byte ranges (a video seeks; a browser asks for pieces)
    case 'file': {
        need_me();
        $q = db()->prepare('SELECT * FROM files WHERE id = ?');
        $q->execute([(int)($_GET['id'] ?? 0)]);
        $f = $q->fetch();
        $path = $f ? files_dir() . '/' . $f['sha'] . '.' . $f['ext'] : '';
        if (!$f || !is_file($path)) fail('no such file', 404);
        $size = filesize($path);
        $from = 0; $to = $size - 1;
        if (preg_match('/^bytes=(\d*)-(\d*)$/', (string)($_SERVER['HTTP_RANGE'] ?? ''), $r)) {
            if ($r[1] === '' && $r[2] !== '') { $from = max(0, $size - (int)$r[2]); }
            else { $from = (int)$r[1]; if ($r[2] !== '') $to = min($to, (int)$r[2]); }
            if ($from > $to || $from >= $size) { header("Content-Range: bytes */$size"); http_response_code(416); exit; }
            http_response_code(206);
            header("Content-Range: bytes $from-$to/$size");
        }
        header('Content-Type: ' . $f['mime']);
        header('Content-Length: ' . ($to - $from + 1));
        header('Accept-Ranges: bytes');
        header('Cache-Control: private, max-age=31536000, immutable');
        header('X-Content-Type-Options: nosniff');
        header('Content-Disposition: inline; filename="' . str_replace(['"', "\r", "\n"], '', $f['name']) . '"');
        $h = fopen($path, 'rb');
        fseek($h, $from);
        $left = $to - $from + 1;
        while ($left > 0 && !feof($h)) {
            $buf = fread($h, min(1 << 16, $left));
            echo $buf;
            $left -= strlen($buf);
        }
        fclose($h);
        exit;
    }

    case 'members': {
        $m = need_me();
        $sid = (int)($_GET['server'] ?? 0);
        $chk = db()->prepare('SELECT 1 FROM members WHERE server = ? AND user = ?');
        $chk->execute([$sid, $m['id']]);
        if (!$chk->fetchColumn()) fail('you are not in that server', 403);
        $q = db()->prepare('SELECT u.* FROM users u JOIN members m ON m.user = u.id WHERE m.server = ? AND u.banned = 0
                            ORDER BY u.seen DESC LIMIT 500');
        $q->execute([$sid]);
        out(['members' => array_map('user_out', $q->fetchAll())]);
    }

    case 'user': {
        need_me();
        $q = db()->prepare('SELECT * FROM users WHERE name = ? AND banned = 0');
        $q->execute([clean_name((string)($_GET['name'] ?? ''))]);
        $u = $q->fetch();
        if (!$u) fail('no one by that name', 404);
        out(['user' => user_out($u) + ['created' => (int)$u['created']]]);
    }

    case 'server_create': {
        $m = need_me();
        $name = clean_text((string)($in['name'] ?? ''), 32);
        if (mb_strlen($name) < 2) fail('give it a name (2 characters at least)');
        if (!allow('srv:' . $m['id'], 5, 86400)) fail('five new servers a day at most', 429);
        $db = db();
        $now = time();
        $db->beginTransaction();
        do { $inv = invite_code(); $q = $db->prepare('SELECT 1 FROM servers WHERE invite = ?'); $q->execute([$inv]); } while ($q->fetchColumn());
        $db->prepare('INSERT INTO servers (name, owner, invite, color, created) VALUES (?, ?, ?, ?, ?)')
           ->execute([$name, $m['id'], $inv, random_int(0, 7), $now]);
        $sid = (int)$db->lastInsertId();
        $db->prepare('INSERT INTO members (server, user, joined) VALUES (?, ?, ?)')->execute([$sid, $m['id'], $now]);
        $db->prepare('INSERT INTO channels (server, name, topic, pos, created) VALUES (?, ?, ?, 0, ?)')
           ->execute([$sid, 'general', '', $now]);
        $db->commit();
        out(['server' => $sid]);
    }

    case 'server_join': {
        $m = need_me();
        $inv = strtolower(trim((string)($in['invite'] ?? '')));
        $inv = preg_replace('~^.*[?&#/]join[=/]~', '', $inv);   // (a whole invite link pasted)
        if (!allow('join:' . $m['id'], 20, 3600)) fail('too many tries -- wait a little', 429);
        $q = db()->prepare('SELECT id FROM servers WHERE invite = ?');
        $q->execute([$inv]);
        $sid = (int)$q->fetchColumn();
        if (!$sid) fail('no server has that invite', 404);
        db()->prepare('INSERT OR IGNORE INTO members (server, user, joined) VALUES (?, ?, ?)')->execute([$sid, $m['id'], time()]);
        out(['server' => $sid]);
    }

    case 'server_leave': {
        $m = need_me();
        $q = db()->prepare('SELECT * FROM servers WHERE id = ?');
        $q->execute([(int)($in['server'] ?? 0)]);
        $s = $q->fetch();
        if (!$s) fail('no such server', 404);
        if ($s['official']) fail('everyone stays in the voxelbit server');
        if ((int)$s['owner'] === (int)$m['id']) fail('you own it -- delete it instead');
        db()->prepare('DELETE FROM members WHERE server = ? AND user = ?')->execute([$s['id'], $m['id']]);
        out(['ok' => true]);
    }

    case 'server_delete': {
        $m = need_me();
        $s = server_owner($m, (int)($in['server'] ?? 0));
        if ($s['official']) fail('the voxelbit server stays');
        db()->prepare('DELETE FROM servers WHERE id = ?')->execute([$s['id']]);
        out(['ok' => true]);
    }

    case 'server_invite': {   // a fresh code (the old link stops working)
        $m = need_me();
        $s = server_owner($m, (int)($in['server'] ?? 0));
        if ($s['official']) fail('the voxelbit server\'s invite is always "voxelbit"');
        $inv = invite_code();
        db()->prepare('UPDATE servers SET invite = ? WHERE id = ?')->execute([$inv, $s['id']]);
        out(['invite' => $inv]);
    }

    case 'channel_create': {
        $m = need_me();
        $s = server_owner($m, (int)($in['server'] ?? 0));
        $name = channel_name((string)($in['name'] ?? ''));
        if ($name === '') fail('a channel name is a-z 0-9 - _');
        $n = db()->prepare('SELECT COUNT(*) FROM channels WHERE server = ?');
        $n->execute([$s['id']]);
        if ((int)$n->fetchColumn() >= 50) fail('50 channels a server at most');
        db()->prepare('INSERT INTO channels (server, name, icon, topic, pos, created) VALUES (?, ?, ?, ?, (SELECT COALESCE(MAX(pos), 0) + 1 FROM channels WHERE server = ?), ?)')
            ->execute([$s['id'], $name, channel_icon((string)($in['icon'] ?? '')), clean_text((string)($in['topic'] ?? ''), 120), $s['id'], time()]);
        out(['channel' => (int)db()->lastInsertId()]);
    }

    case 'channel_delete': {
        $m = need_me();
        $q = db()->prepare('SELECT * FROM channels WHERE id = ? AND server IS NOT NULL');
        $q->execute([(int)($in['channel'] ?? 0)]);
        $c = $q->fetch();
        if (!$c) fail('no such channel', 404);
        server_owner($m, (int)$c['server']);
        $n = db()->prepare('SELECT COUNT(*) FROM channels WHERE server = ?');
        $n->execute([$c['server']]);
        if ((int)$n->fetchColumn() <= 1) fail('a server keeps one channel at least');
        db()->prepare('DELETE FROM channels WHERE id = ?')->execute([$c['id']]);
        out(['ok' => true]);
    }

    case 'dm_open': {
        $m = need_me();
        $q = db()->prepare('SELECT id FROM users WHERE name = ? AND banned = 0');
        $q->execute([clean_name((string)($in['name'] ?? ''))]);
        $other = (int)$q->fetchColumn();
        if (!$other) fail('no one by that name', 404);
        if ($other === (int)$m['id']) fail('that\'s you');
        [$x, $y] = [min($other, (int)$m['id']), max($other, (int)$m['id'])];
        db()->prepare('INSERT OR IGNORE INTO channels (server, name, dm_a, dm_b, created) VALUES (NULL, ?, ?, ?, ?)')
            ->execute(['dm', $x, $y, time()]);
        $c = db()->prepare('SELECT id FROM channels WHERE dm_a = ? AND dm_b = ?');
        $c->execute([$x, $y]);
        out(['channel' => (int)$c->fetchColumn()]);
    }

    case 'profile': {
        $m = need_me();
        $color = max(0, min(7, (int)($in['color'] ?? $m['color'])));
        $about = clean_text((string)($in['about'] ?? $m['about']), 190);
        db()->prepare('UPDATE users SET color = ?, about = ? WHERE id = ?')->execute([$color, $about, $m['id']]);
        out(['ok' => true]);
    }

    case 'password': {
        $m = need_me();
        // (a guest has no password of its own to give: its first one is set without, and keeps the account)
        if (!$m['guest'] && !password_verify((string)($in['old'] ?? ''), $m['pass'])) fail('the current password is wrong', 403);
        $new = (string)($in['new'] ?? '');
        if (strlen($new) < 6 || strlen($new) > 200) fail('the new password needs 6 characters at least');
        db()->prepare('UPDATE users SET pass = ?, guest = 0 WHERE id = ?')->execute([password_hash($new, PASSWORD_DEFAULT), $m['id']]);
        db()->prepare('DELETE FROM sessions WHERE user = ? AND token != ?')->execute([$m['id'], $m['token']]);   // (signed out elsewhere)
        out(['ok' => true]);
    }

    case 'ban': {   // admins: the account can't log in, its sessions end, its lines go
        $m = need_me();
        if (!$m['admin']) fail('admins only', 403);
        $q = db()->prepare('SELECT id, name FROM users WHERE name = ?');
        $q->execute([clean_name((string)($in['name'] ?? ''))]);
        $u = $q->fetch();
        if (!$u) fail('no one by that name', 404);
        if (in_array($u['name'], admins(), true)) fail('not an admin');
        $db = db();
        $db->prepare('UPDATE users SET banned = 1 WHERE id = ?')->execute([$u['id']]);
        $db->prepare('DELETE FROM sessions WHERE user = ?')->execute([$u['id']]);
        if (!empty($in['wipe'])) $db->prepare('DELETE FROM messages WHERE user = ?')->execute([$u['id']]);
        out(['ok' => true]);
    }

    default:
        fail('unknown action', 404);
    }
} catch (PDOException $e) {
    error_log('social: ' . $e->getMessage());
    fail('the server had a problem -- try again', 500);
}
