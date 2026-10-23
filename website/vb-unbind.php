<?php
// voxelbit -- FREE A KEY FOR ANOTHER PC (2026-10-19, with "1 key to 1 PC" -- see license.php). For the owner only:
//     https://voxelbit.net/vb-unbind.php?token=<admin_token>&key=VXB-XXXX-XXXX-XXXX-XXXX
// For a buyer who got a new PC or reinstalled Windows (which gives the PC a new id): the key's PC is forgotten, and the
// next PC to start the game with it owns it. Without the right token it says nothing at all: a 404.

define('VB_PAY', 1);
require __DIR__ . '/vb-pay.php';
$c = vb_config();

header('Cache-Control: no-store');
$token = (string)($_GET['token'] ?? '');
$want = (string)($c['admin_token'] ?? '');
if ($want === '' || strlen($want) < 24 || !hash_equals($want, $token)) vb_fail(404, 'not found');

$key = strtoupper(trim((string)($_GET['key'] ?? '')));
if (!preg_match('/^VXB(-[23456789A-HJKMNP-Z]{4}){4}$/', $key)) vb_fail(400, 'give &key=VXB-XXXX-XXXX-XXXX-XXXX');

$was = vb_with_book(function (array &$book) use ($key) {
    if (!isset($book['keys'][$key])) return null;
    $was = (string)($book['keys'][$key]['pc'] ?? '');
    unset($book['keys'][$key]['pc'], $book['keys'][$key]['bound']);
    return $was;
});
if ($was === null) vb_fail(404, 'no such key');

header('Content-Type: text/plain; charset=utf-8');
echo $key . ($was === '' ? " was not on any PC yet -- nothing to free.\n"
                         : " is free again: the next PC to start the game with it owns it.\n");
