<?php
// voxelbit -- PULL A PLAYER'S MOD (2026-10-19): the owner's one-step removal.
//   GET https://voxelbit.net/vibe-takedown.php?token=<admin_token>&id=<handle>/<slug>
// Takes it out of index.json (the game will not run a mod the index does not list, even one it has seen before) and
// deletes its files from the `mods` branch. Its history stays in git. Deleting the folder on that branch on
// github.com and the entry in index.json by hand does the same.

define('VB_PAY', 1);
require __DIR__ . '/vb-pay.php';
require_once __DIR__ . '/vibe-lib.php';
header('Content-Type: text/plain; charset=utf-8');
header('Cache-Control: no-store');

$c = vb_config();
$token = (string)($_GET['token'] ?? '');
if (strlen($c['admin_token'] ?? '') < 24 || !hash_equals($c['admin_token'], $token)) vb_fail(403, 'no');
$id = strtolower((string)($_GET['id'] ?? ''));
if (!preg_match('#^[a-z0-9_-]{3,20}/[a-z0-9-]{1,40}$#', $id)) vb_fail(400, 'id is <handle>/<slug>');

$found = false;
$ok = vb_update_index(function (array $index) use ($id, &$found) {
    $index['mods'] = array_values(array_filter($index['mods'], function ($m) use ($id, &$found) {
        if (($m['id'] ?? '') === $id) { $found = true; return false; }
        return true;
    }));
    return $index;
}, 'takedown: ' . $id);
if (!$ok) vb_fail(502, 'GitHub did not take the change');
foreach (['mod.lua', 'mod.json'] as $f) vb_delete_file('mods/' . $id . '/' . $f, 'takedown: ' . $id);
echo $found ? "removed $id\n" : "$id was not listed (files deleted if any)\n";
