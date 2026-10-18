<?php
// voxelbit -- THE GAME'S QUESTION (2026-10-17): is this key a paid, unrefunded copy?
//   GET https://voxelbit.net/license.php?key=VXB-XXXX-XXXX-XXXX-XXXX  ->  {"valid":true} / {"valid":false}
// Nothing else is said back (not the email, not when) -- a key is all a caller learns about.

define('VB_PAY', 1);
require __DIR__ . '/vb-pay.php';
header('Content-Type: application/json');
header('Cache-Control: no-store');   // never cached by Cloudflare -- a refund has to take effect

$key = strtoupper(trim((string)($_GET['key'] ?? '')));
if (!preg_match('/^VXB(-[23456789A-HJKMNP-Z]{4}){4}$/', $key)) { echo '{"valid":false}'; exit; }
$book = vb_read_book();
$valid = isset($book['keys'][$key]) && empty($book['keys'][$key]['revoked']);
echo $valid ? '{"valid":true}' : '{"valid":false}';
