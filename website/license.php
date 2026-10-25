<?php
// voxelbit -- THE GAME'S QUESTION (2026-10-17): is this key a paid, unrefunded copy?
//   GET https://voxelbit.net/license.php?key=VXB-XXXX-XXXX-XXXX-XXXX&pc=<32 hex>
//     -> {"valid":true} / {"valid":false} / {"valid":false,"taken":true}
// Nothing else is said back (not the email, not when) -- a key is all a caller learns about.
//
// ONE KEY, ONE PC (user 2026-10-19: "have 1 key to 1 PC"). `pc` is the game's fingerprint of the computer (a salted
// hash of Windows' MachineGuid -- see licensePcId in engine/src/platform/license.h). The FIRST pc to check a key in
// owns it: its id is written beside the key ("pc", "bound"). The same pc is valid from then on; any other gets
// "taken". vb-unbind.php (owner only) frees a key for a buyer's new or reinstalled PC.
//
// A CHECK WITH NO pc is a game from before this (the installers sold until 10-19 send none): valid only while the key
// is not yet bound, so a buyer still on the old game keeps playing, and the moment they update, that PC owns the key
// and old copies of the game with it stop.
//
// A CHECK WITH ONLY A pc (2026-10-24) is the game waiting for a payment it opened in the browser (buy.php?pc=):
//   GET license.php?pc=<32 hex> -> {"valid":true,"key":"VXB-..."} once a paid, unrefunded key is bound to it, else
//   {"valid":false}. Only the PC's own id (a hash nobody else has) gets its key back, and that key works on no other.

define('VB_PAY', 1);
require __DIR__ . '/vb-pay.php';
header('Content-Type: application/json');
header('Cache-Control: no-store');   // never cached by Cloudflare -- a refund has to take effect

$key = strtoupper(trim((string)($_GET['key'] ?? '')));
$pc = strtolower(trim((string)($_GET['pc'] ?? '')));
if ($pc !== '' && !preg_match('/^[0-9a-f]{32}$/', $pc)) { echo '{"valid":false}'; exit; }

$book = vb_read_book();
if ($key === '' && $pc !== '') {   // (the game waiting on a payment -- see above)
    foreach ($book['keys'] as $k => $rec)
        if (($rec['pc'] ?? '') === $pc && empty($rec['revoked'])) { echo json_encode(['valid' => true, 'key' => $k]); exit; }
    echo '{"valid":false}';
    exit;
}
if (!preg_match('/^VXB(-[23456789A-HJKMNP-Z]{4}){4}$/', $key)) { echo '{"valid":false}'; exit; }
$k = $book['keys'][$key] ?? null;
if (!$k || !empty($k['revoked'])) { echo '{"valid":false}'; exit; }
$owner = (string)($k['pc'] ?? '');

if ($pc === '') {   // (an old game: see above)
    echo $owner === '' ? '{"valid":true}' : '{"valid":false,"taken":true}';
    exit;
}
if ($owner === $pc) { echo '{"valid":true}'; exit; }
if ($owner !== '') { echo '{"valid":false,"taken":true}'; exit; }

// UNBOUND: this PC takes it -- asked again under the exclusive lock, so two PCs checking in at once cannot both win
$answer = vb_with_book(function (array &$book) use ($key, $pc) {
    if (!isset($book['keys'][$key]) || !empty($book['keys'][$key]['revoked'])) return '{"valid":false}';
    $k = &$book['keys'][$key];   // (only once it is known to exist -- a reference to a missing entry would create it)
    $owner = (string)($k['pc'] ?? '');
    if ($owner === '') {
        $k['pc'] = $pc;
        $k['bound'] = gmdate('c');
        return '{"valid":true}';
    }
    return $owner === $pc ? '{"valid":true}' : '{"valid":false,"taken":true}';
});
echo $answer;
