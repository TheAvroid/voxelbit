<?php
// voxelbit -- THE PUBLISHED MODS, FOR THE GAME (2026-10-19): /mods asks this.
//   GET https://voxelbit.net/mods-list.php  ->  {"api":1,"mods":[{id,title,author,prompt,created,updated,sha}, ...]}
// The mods live on the `mods` branch of the PRIVATE game repo (see vibe-lib.php), so the game cannot read GitHub
// itself; this reads index.json with the server's token and passes it on. Never cached: a takedown must take effect.

define('VB_PAY', 1);
require __DIR__ . '/vb-pay.php';
require_once __DIR__ . '/vibe-lib.php';
header('Content-Type: application/json; charset=utf-8');
header('Cache-Control: no-store');

if (empty(vb_config()['github_token'])) { http_response_code(503); echo '{"api":1,"mods":[],"error":"mods are not set up yet"}'; exit; }
echo json_encode(vb_read_index(), JSON_UNESCAPED_SLASHES | JSON_UNESCAPED_UNICODE);
