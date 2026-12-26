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
//
// SIGNED (2026-12-14, fix 2): a game that sends &n=<32 hex, random each ask> gets "ts" and "sig" too -- see vb-pay.php
// vb_license_answer. The fields an older game reads are unchanged, so it keeps working.

define('VB_PAY', 1);
require __DIR__ . '/vb-pay.php';
header('Content-Type: application/json');
header('Cache-Control: no-store');   // never cached by Cloudflare -- a refund has to take effect

$key = strtoupper(trim((string)($_GET['key'] ?? '')));
$pc = strtolower(trim((string)($_GET['pc'] ?? '')));
if ($pc !== '' && !preg_match('/^[0-9a-f]{32}$/', $pc)) { echo '{"valid":false}'; exit; }   // (not signed: no game sends it)

// THE GAME IS FREE (user 2026-12-24: "remove the 1 hour free trail ... update it inside the game too. no buy panel anymore, no
// countdown timer"). A game with no key asks with only its pc before it starts its trial: it is handed this one key, the same
// for everybody, and so never shows the trial, its countdown or the buy panel -- the copies already installed too, with no new
// build. The key is in no book, so it is not a sale. To sell the game again: false here (the free key is then invalid and those
// games go back to the trial), VB_CHECKOUT_CLOSED in buy.php, kDownloadIsFree in main.cpp.
const VB_GAME_IS_FREE = true;
const VB_FREE_KEY = 'VXB-FREE-FREE-FREE-FREE';   // (of the key alphabet, or the game would refuse it)
if ($key === VB_FREE_KEY) { echo vb_license_answer($pc, $key, VB_GAME_IS_FREE ? 'valid' : 'invalid'); exit; }

$book = vb_read_book();
if ($key === '' && $pc !== '') {   // (the game waiting on a payment -- see above)
    foreach ($book['keys'] as $k => $rec)
        if (($rec['pc'] ?? '') === $pc && empty($rec['revoked'])) { echo vb_license_answer($pc, (string)$k, 'valid', ['key' => $k]); exit; }
    if (VB_GAME_IS_FREE) { echo vb_license_answer($pc, VB_FREE_KEY, 'valid', ['key' => VB_FREE_KEY]); exit; }
    echo vb_license_answer($pc, '', 'invalid');
    exit;
}
if (!preg_match('/^VXB(-[23456789A-HJKMNP-Z]{4}){4}$/', $key)) { echo vb_license_answer($pc, '', 'invalid'); exit; }
$k = $book['keys'][$key] ?? null;
if (!$k || !empty($k['revoked'])) { echo vb_license_answer($pc, $key, 'invalid'); exit; }
$owner = (string)($k['pc'] ?? '');

if ($pc === '') {   // (an old game: see above)
    echo vb_license_answer('', $key, $owner === '' ? 'valid' : 'taken');
    exit;
}
if ($owner === $pc) { echo vb_license_answer($pc, $key, 'valid'); exit; }
if ($owner !== '') { echo vb_license_answer($pc, $key, 'taken'); exit; }

// UNBOUND: this PC takes it -- asked again under the exclusive lock, so two PCs checking in at once cannot both win
$verdict = vb_with_book(function (array &$book) use ($key, $pc) {
    if (!isset($book['keys'][$key]) || !empty($book['keys'][$key]['revoked'])) return 'invalid';
    $k = &$book['keys'][$key];   // (only once it is known to exist -- a reference to a missing entry would create it)
    $owner = (string)($k['pc'] ?? '');
    if ($owner === '') {
        $k['pc'] = $pc;
        $k['bound'] = gmdate('c');
        return 'valid';
    }
    return $owner === $pc ? 'valid' : 'taken';
});
echo vb_license_answer($pc, $key, $verdict);
