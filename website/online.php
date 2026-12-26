<?php
// voxelbit -- PLAYERS ONLINE (2026-10-29, user: "instead of copies downloaded... do # players online, with a lime green
// pixel fading in and out to the left, indicating online").
//   GET https://voxelbit.net/online.php              -> {"count":N}   (the page, every 15 s)
//   GET https://voxelbit.net/online.php?pc=<32 hex>  -> this PC is playing now; {"count":N}
//   GET https://voxelbit.net/online.php?pc=<32 hex>&off=1 -> this PC just quit; {"count":N}
//
// THE GAME SAYS IT IS RUNNING: the installed game asks with its PC id (licensePcId -- a hash of Windows' MachineGuid,
// never the raw id) once its world is up and every 30 s after (onlineTick, engine/src/platform/license.h). A PC is
// online while its last word is under kOnlineS old.
// ...AND OFF THE MOMENT IT QUITS (user 2026-10-29: "how long does it take ... to go back to 0? ... could we speed it
// up?"): the game says &off=1 as it closes (onlineBye) and its entry goes at once. A crash or a lost connection
// still drops off when kOnlineS runs out -- 75 s, two and a half missed asks (it was 150 s on 60 s asks).
//
// NOT A NUMBER ANYONE CAN PUMP: a pc must be 32 hex; a bot's user agent is ignored; and one internet address counts
// at most kPerAddress PCs at once (a household), so a script inventing ids from one connection adds a few, not
// thousands. Addresses are kept as hashes only, and every entry goes once it is kForgetS old.
//
// The tally lives in vb-private/online.json (outside public_html), read and written under a lock.

header('Content-Type: application/json');
header('Cache-Control: no-store');   // live: never cached by Cloudflare

const kOnlineS = 75;      // two and a half missed asks (30 s apart) and a PC is gone
const kForgetS = 600;
const kPerAddress = 3;

$path = dirname(__DIR__) . '/vb-private/online.json';
$f = @fopen($path, 'c+');
if (!$f) { http_response_code(503); echo '{}'; exit; }
$pc = strtolower(trim((string)($_GET['pc'] ?? '')));
$ping = preg_match('/^[0-9a-f]{32}$/', $pc) === 1;
flock($f, $ping ? LOCK_EX : LOCK_SH);
$d = json_decode((string)stream_get_contents($f), true);
if (!is_array($d)) $d = [];
$now = time();

if ($ping) {
    $ua = (string)($_SERVER['HTTP_USER_AGENT'] ?? '');
    $ip = (string)($_SERVER['HTTP_CF_CONNECTING_IP'] ?? ($_SERVER['REMOTE_ADDR'] ?? ''));
    $bot = $ua === '' || preg_match('/bot|crawl|spider|preview|curl|wget|python|headless/i', $ua);
    if ($ip !== '' && !$bot) {
        foreach ($d as $k => $e)   // (the stale ones go first)
            if (!is_array($e) || $now - (int)($e['t'] ?? 0) > kForgetS) unset($d[$k]);
        if (($_GET['off'] ?? '') === '1') unset($d[$pc]);   // (quit: gone now -- see onlineBye)
        else $d[$pc] = ['t' => $now, 'a' => substr(hash('sha256', 'vb-on:' . $ip), 0, 16)];
        ftruncate($f, 0);
        rewind($f);
        fwrite($f, json_encode($d));
        fflush($f);
    }
}
flock($f, LOCK_UN);
fclose($f);

$n = 0;
$per = [];
foreach ($d as $e) {
    if (!is_array($e) || $now - (int)($e['t'] ?? 0) > kOnlineS) continue;
    $a = (string)($e['a'] ?? '');
    $per[$a] = ($per[$a] ?? 0) + 1;
    if ($per[$a] <= kPerAddress) ++$n;
}
$answer = json_encode(['count' => $n]);

// THE LAUNCHER WAS OPENED (2026-12-23): on the account this PC is linked to -- one not opened for three months is deleted, see
// api/idle-lib.php. The count is the answer whatever happens in there (vb-site.php ends a request on an error, with its own)
if ($ping && is_file(__DIR__ . '/api/idle-lib.php')) {
    $level = ob_get_level();
    ob_start();
    register_shutdown_function(function () use ($answer, $level) {
        while (ob_get_level() > $level) ob_end_clean();
        http_response_code(200);
        echo $answer;
    });
    define('VB_SITE', 1);
    require __DIR__ . '/api/vb-site.php';
    require __DIR__ . '/api/idle-lib.php';
    vb_opened($pc);
    exit;
}
echo $answer;
