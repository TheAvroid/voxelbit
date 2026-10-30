<?php
// voxelbit -- ONE MOD'S SOURCE, FOR THE GAME (2026-10-19): /mods play asks this.
//   GET https://voxelbit.net/mods-get.php?id=<handle>/<slug>&v=<commit sha>  ->  the mod.lua, as text
//
// THIS READS A PRIVATE REPO WITH A TOKEN THAT SEES ALL OF IT, so it hands out exactly one kind of file: the id must
// be <handle>/<slug> (nothing else can form a path), and the id + commit must be an entry in the CURRENT index.
// Anything else -- another path, a commit of main, a mod since taken down -- is a 404. (The parameter is `v`, not
// `sha`: forestracks' ModSecurity 406s on some parameter names, as it did on session_id.)

define('VB_PAY', 1);
require __DIR__ . '/vb-pay.php';
require_once __DIR__ . '/vibe-lib.php';
header('Cache-Control: no-store');

$id = (string)($_GET['id'] ?? '');
$sha = strtolower((string)($_GET['v'] ?? ''));
if (!preg_match('#^[a-z0-9_-]{3,20}/[a-z0-9-]{1,40}$#', $id) || !preg_match('/^[0-9a-f]{40}$/', $sha)) vb_fail(404, 'no such mod');
if (empty(vb_config()['github_token'])) vb_fail(503, 'mods are not set up yet');

$listed = false;
foreach (vb_read_index()['mods'] as $m)
    if (($m['id'] ?? '') === $id && ($m['sha'] ?? '') === $sha) { $listed = true; break; }
if (!$listed) vb_fail(404, 'no such mod (taken down, or replaced by a newer version -- /mods)');

[$code, $src] = vb_github_raw('mods/' . $id . '/mod.lua', $sha);
if ($code !== 200) vb_fail(502, 'GitHub did not answer -- try again');
header('Content-Type: text/plain; charset=utf-8');
echo $src;
