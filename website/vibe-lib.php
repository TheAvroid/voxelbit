<?php
// voxelbit -- THE MOD STORE'S HELPERS, shared by vibe-publish.php, vibe-takedown.php, mods-list.php and mods-get.php
// (2026-10-19). Only definitions; loaded on its own from a URL it does nothing. GitHub's REST API over curl, with the
// token from the vb-private config.
//
// WHERE THE MODS LIVE (user 2026-10-19: "what if I want everything in the same repo?"): the `mods` BRANCH of the
// game's own PRIVATE repo, TheAvroid/voxelbit -- an orphan branch (no shared history with main) holding only
// index.json, README.md and mods/. Because the repo is private, players never talk to GitHub: mods-list.php and
// mods-get.php read it for them. Config: github_repo (default TheAvroid/voxelbit), github_branch (default mods).
// THE TOKEN CAN READ THE WHOLE REPO -- GitHub cannot scope a token to a branch -- so it lives only in vb-private, and
// a ruleset on main (no direct pushes) keeps it from writing anywhere but this branch.

if (!defined('VB_PAY')) { http_response_code(404); exit; }

// ONE GITHUB REST CALL -> [status, decoded body]
function vb_github(string $method, string $path, ?array $body = null): array {
    $c = vb_config();
    $ch = curl_init(rtrim($c['github_api'] ?? 'https://api.github.com', '/') . '/' . $path);   // (github_api: a local fake, for tests)
    $hdr = ['Accept: application/vnd.github+json', 'X-GitHub-Api-Version: 2022-11-28', 'User-Agent: voxelbit-mods',
            'Authorization: Bearer ' . $c['github_token']];
    if ($body !== null) $hdr[] = 'Content-Type: application/json';
    curl_setopt_array($ch, [CURLOPT_RETURNTRANSFER => true, CURLOPT_TIMEOUT => 25, CURLOPT_CUSTOMREQUEST => $method,
                            CURLOPT_HTTPHEADER => $hdr]);
    if ($body !== null) curl_setopt($ch, CURLOPT_POSTFIELDS, json_encode($body, JSON_UNESCAPED_SLASHES));
    $raw = curl_exec($ch);
    $code = (int)curl_getinfo($ch, CURLINFO_HTTP_CODE);
    $json = is_string($raw) ? json_decode($raw, true) : null;
    if ($code >= 400 && $code !== 404 && $code !== 409 && $code !== 422)
        error_log('voxelbit github ' . $method . ' ' . $path . ' -> ' . $code . ' ' . substr((string)$raw, 0, 300));
    return [$code, is_array($json) ? $json : []];
}

function vb_repo(): string { return vb_config()['github_repo'] ?? 'TheAvroid/voxelbit'; }
function vb_branch(): string { return vb_config()['github_branch'] ?? 'mods'; }

// PUT one file (create or replace) -> the new commit's sha, or null
function vb_put_file(string $path, string $content, string $message): ?string {
    for ($try = 0; $try < 3; ++$try) {
        [$code, $cur] = vb_github('GET', 'repos/' . vb_repo() . '/contents/' . $path . '?ref=' . vb_branch());
        $body = ['message' => $message, 'content' => base64_encode($content), 'branch' => vb_branch()];
        if ($code === 200 && isset($cur['sha'])) $body['sha'] = $cur['sha'];
        [$code, $res] = vb_github('PUT', 'repos/' . vb_repo() . '/contents/' . $path, $body);
        if ($code === 200 || $code === 201) return $res['commit']['sha'] ?? null;
        if ($code !== 409 && $code !== 422) return null;   // 409/422 = someone else wrote it between our GET and PUT
        usleep(300000);
    }
    return null;
}

// read-modify-write index.json, retried when another publish got there first
function vb_update_index(callable $change, string $message): bool {
    for ($try = 0; $try < 5; ++$try) {
        [$code, $cur] = vb_github('GET', 'repos/' . vb_repo() . '/contents/index.json?ref=' . vb_branch());
        $index = ['api' => 1, 'mods' => []];
        if ($code === 200) {
            $dec = json_decode(base64_decode((string)($cur['content'] ?? '')), true);
            if (is_array($dec) && isset($dec['mods']) && is_array($dec['mods'])) $index = $dec;
        }
        $index = $change($index);
        $body = ['message' => $message, 'branch' => vb_branch(),
                 'content' => base64_encode(json_encode($index, JSON_PRETTY_PRINT | JSON_UNESCAPED_SLASHES | JSON_UNESCAPED_UNICODE) . "\n")];
        if ($code === 200 && isset($cur['sha'])) $body['sha'] = $cur['sha'];
        [$code, ] = vb_github('PUT', 'repos/' . vb_repo() . '/contents/index.json', $body);
        if ($code === 200 || $code === 201) return true;
        if ($code !== 409 && $code !== 422) return false;
        usleep(300000 + random_int(0, 400000));
    }
    return false;
}

// DELETE one file if it is there
function vb_delete_file(string $path, string $message): bool {
    [$code, $cur] = vb_github('GET', 'repos/' . vb_repo() . '/contents/' . $path . '?ref=' . vb_branch());
    if ($code !== 200 || !isset($cur['sha'])) return false;
    [$code, ] = vb_github('DELETE', 'repos/' . vb_repo() . '/contents/' . $path, ['message' => $message, 'sha' => $cur['sha'], 'branch' => vb_branch()]);
    return $code === 200;
}

// READ one file as raw bytes at a ref (a branch or a commit) -> [status, body]
function vb_github_raw(string $path, string $ref): array {
    $c = vb_config();
    $ch = curl_init(rtrim($c['github_api'] ?? 'https://api.github.com', '/') . '/repos/' . vb_repo() . '/contents/' . $path . '?ref=' . rawurlencode($ref));
    curl_setopt_array($ch, [CURLOPT_RETURNTRANSFER => true, CURLOPT_TIMEOUT => 20,
                            CURLOPT_HTTPHEADER => ['Accept: application/vnd.github.raw+json', 'X-GitHub-Api-Version: 2022-11-28',
                                                   'User-Agent: voxelbit-mods', 'Authorization: Bearer ' . $c['github_token']]]);
    $raw = curl_exec($ch);
    return [(int)curl_getinfo($ch, CURLINFO_HTTP_CODE), is_string($raw) ? $raw : ''];
}

// the current index, newest first ([] when none yet)
function vb_read_index(): array {
    [$code, $raw] = vb_github_raw('index.json', vb_branch());
    $dec = $code === 200 ? json_decode($raw, true) : null;
    return is_array($dec) && isset($dec['mods']) && is_array($dec['mods']) ? $dec : ['api' => 1, 'mods' => []];
}
