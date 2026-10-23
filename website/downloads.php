<?php
// voxelbit -- THE DOWNLOAD COUNT (2026-10-23, user: "change the text underneath to say '(#) copies downloaded'").
//   GET  https://voxelbit.net/downloads.php -> {"count":N}
//   POST https://voxelbit.net/downloads.php -> one more download (the page sends it when a download link is clicked)
//            -> {"count":N}
//
// THE LINKS STAY THE INSTALLER ITSELF (voxelbit.exe?v=..), not a counting redirect: the page then works opened as a
// local file too, and a download never waits on PHP. So N counts CLICKS on the download links, and nothing from bots.
// ONCE PER PLAYER, FOREVER (user 2026-10-23: "they can download it as much as they want, but it only counts once per
// player"): a player, as far as a web page can tell, is an internet address -- kept as a hash, never the address
// itself, and never forgotten (it was once a day, address + browser). The page also stops asking once its browser
// has been counted (vb-dl-counted). Two people behind one address count once: it undercounts, it never inflates.
//
// The tally lives in vb-private/downloads.json (outside public_html), read and written under a lock.

header('Content-Type: application/json');
header('Cache-Control: no-store');   // live: never cached by Cloudflare

// THE DOWNLOADS BEFORE THIS COUNTER EXISTED, added to every answer (user 2026-10-23: "only one person has a key. add
// him to the copies downloaded") -- the one buyer, who downloaded from his key email before the button counted
const kBefore = 1;
// ...AND TWO TAKEN OFF (user 2026-10-23: "remove 2 copies from the current count") -- the owner's own test clicks, a
// phone among them, counted before the Windows-only rule. The owner's own PC download after them STAYS ("you can
// leave my copy in"). Every address stays in downloads.json as seen, so none of them counts again.
const kRemoved = 2;
$path = dirname(__DIR__) . '/vb-private/downloads.json';
$f = @fopen($path, 'c+');
if (!$f) { http_response_code(503); echo '{}'; exit; }
$post = ($_SERVER['REQUEST_METHOD'] ?? 'GET') === 'POST';
flock($f, $post ? LOCK_EX : LOCK_SH);
$d = json_decode((string)stream_get_contents($f), true);
if (!is_array($d) || !isset($d['n'])) $d = ['n' => 0, 'seen' => []];
if (!isset($d['seen']) || !is_array($d['seen'])) $d['seen'] = [];

if ($post) {
    $ua = (string)($_SERVER['HTTP_USER_AGENT'] ?? '');
    $ip = (string)($_SERVER['HTTP_CF_CONNECTING_IP'] ?? ($_SERVER['REMOTE_ADDR'] ?? ''));
    $now = time();
    $h = substr(hash('sha256', 'vb-dl:' . $ip), 0, 16);
    $bot = $ua === '' || preg_match('/bot|crawl|spider|preview|curl|wget|python|headless/i', $ua);
    // ONLY A WINDOWS PC COUNTS (user 2026-10-23: "I went on my phone and downloaded it. the phone cant download it,
    // but it still counted towards it. fix this across all devices"): the game runs on Windows alone -- a phone, a
    // tablet, a Mac, Linux, ChromeOS or an Xbox clicking download is not a player. (The page asks the same first.)
    $pc = preg_match('/Windows NT/i', $ua) && !preg_match('/Mobile|Phone|Android|Xbox|iPhone|iPad/i', $ua);
    if ($ip !== '' && !$bot && $pc && !isset($d['seen'][$h])) {
        $d['seen'][$h] = $now;
        $d['n'] = (int)$d['n'] + 1;
    }
    ftruncate($f, 0);
    rewind($f);
    fwrite($f, json_encode($d));
    fflush($f);
}
flock($f, LOCK_UN);
fclose($f);
echo json_encode(['count' => max(0, (int)$d['n'] - kRemoved) + kBefore]);
