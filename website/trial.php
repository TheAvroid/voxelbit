<?php
// voxelbit -- THE FREE HOUR, KEPT ON THE SERVER TOO (2026-12-14, user: "pursue the rest of the fixes" -- the trial reset).
//   GET https://voxelbit.net/trial.php?pc=<32 hex>&tid=<32 hex or empty>&used=<seconds>&n=<32 hex>
//     -> {"used":<seconds>,"ts":<server time>,"sig":"<128 hex>"}
// The game says how much of its free hour this PC has played; the server keeps the LARGEST it has heard for the pc and
// for the tid (a second id from the PC's firmware -- license.h trialHwId -- so a changed MachineGuid does not start a
// new hour), and answers with the largest of all. Signed like license.php (vb-pay.php vb_sign): "vb-trial-1", n, pc,
// tid, used, ts. So deleting the PC's own trial file and registry value no longer resets the hour: the next start asks
// here and gets it back. Book: vb-private/trials.json { "p": {pc: seconds}, "h": {tid: seconds} } -- no email, no IP.

define('VB_PAY', 1);
require __DIR__ . '/vb-pay.php';
header('Content-Type: application/json');
header('Cache-Control: no-store');

$pc = strtolower(trim((string)($_GET['pc'] ?? '')));
$tid = strtolower(trim((string)($_GET['tid'] ?? '')));
$n = vb_nonce();
if (!preg_match('/^[0-9a-f]{32}$/', $pc) || ($tid !== '' && !preg_match('/^[0-9a-f]{32}$/', $tid)) || $n === '') {
    http_response_code(400);
    echo '{}';
    exit;
}
$said = max(0, min(1000000, (int)($_GET['used'] ?? 0)));

$path = dirname(__DIR__) . '/vb-private/trials.json';
$fh = fopen($path, 'c+');
if (!$fh) { http_response_code(500); echo '{}'; exit; }
flock($fh, LOCK_EX);
$book = json_decode((string)stream_get_contents($fh), true);
if (!is_array($book)) $book = [];
$book += ['p' => [], 'h' => []];
$used = max($said, (int)($book['p'][$pc] ?? 0), $tid !== '' ? (int)($book['h'][$tid] ?? 0) : 0);
$book['p'][$pc] = $used;
if ($tid !== '') $book['h'][$tid] = $used;
ftruncate($fh, 0);
rewind($fh);
fwrite($fh, json_encode($book, JSON_UNESCAPED_SLASHES));
fflush($fh);
flock($fh, LOCK_UN);
fclose($fh);

$ts = time();
echo json_encode(['used' => $used, 'ts' => $ts, 'sig' => vb_sign("vb-trial-1\n$n\n$pc\n$tid\n$used\n$ts")]);
