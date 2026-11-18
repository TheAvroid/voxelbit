<?php
// voxelbit -- THE PURCHASER COUNT (2026-10-19, user: "can you place a live purchaser counter underneath the buy button
// in grey?" -> "can you setup something with stripe for a live count" -> "also remove my 1$ purchase from the count,
// that was me"): GET https://voxelbit.net/count.php -> {"count":N}.
//
// N IS STRIPE'S, NOT THE LICENSE BOOK'S: the account's charges that succeeded, are not refunded, and paid the FULL
// price (config price_cents, $10) or more -- so the owner's $1 live test, run with price_cents 100, is not a sale, and
// a refund takes one off. Nothing about any charge is said back but the number.
//
// ASKED OF STRIPE AT MOST ONCE A MINUTE: every open page asks every 30 s, so the answer is kept in
// vb-private/count-cache.json (outside public_html) and handed out until it is kPeriod old; one request at a time
// refreshes it (a lock), the rest are given the last number. If Stripe does not answer, the last number stands.

define('VB_PAY', 1);
require __DIR__ . '/vb-pay.php';
header('Content-Type: application/json');
header('Cache-Control: no-store');   // live: never cached by Cloudflare

const kPeriod = 60;   // seconds a count is good for
$cachePath = dirname(__DIR__) . '/vb-private/count-cache.json';

function vb_count_read(string $path): ?array {
    $j = is_file($path) ? json_decode((string)@file_get_contents($path), true) : null;
    return is_array($j) && isset($j['n'], $j['t']) ? $j : null;
}

$cached = vb_count_read($cachePath);
if ($cached && time() - (int)$cached['t'] < kPeriod) { echo json_encode(['count' => (int)$cached['n']]); exit; }

// STALE: ANSWER AT ONCE, REFRESH AFTER (2026-10-19, user: "the 1 copy sold takes a second to load") -- the visitor
// gets the last number now and the Stripe walk below runs after the reply has gone, so nobody waits on Stripe
// (measured 2026-10-19: 5.6 s stale vs 0.2 s fresh). Only the very first count ever, with no cache yet, still waits.
$finish = function_exists('fastcgi_finish_request') ? 'fastcgi_finish_request'
        : (function_exists('litespeed_finish_request') ? 'litespeed_finish_request' : null);
if ($cached) {
    $out = json_encode(['count' => (int)$cached['n']]);
    ignore_user_abort(true);
    set_time_limit(120);
    if ($finish) { echo $out; $finish(); }   // (anything echoed below now goes nowhere -- harmless)
    else {   // mod_php: a sized reply flushed and closed does the same
        header('Content-Length: ' . strlen($out));
        header('Connection: close');
        echo $out;
        while (ob_get_level() > 0) ob_end_flush();
        flush();
        ob_start(function () { return ''; });   // swallow what the refresh below echoes
    }
}

// one refresher at a time -- the others take the last number (or wait, the first time there is none)
$lock = @fopen($cachePath . '.lock', 'c');
if ($lock && !flock($lock, $cached ? (LOCK_EX | LOCK_NB) : LOCK_EX)) {
    if ($cached) echo json_encode(['count' => (int)$cached['n']]);
    else { http_response_code(503); echo '{}'; }
    exit;
}
$cached = vb_count_read($cachePath);   // (another request may have just refreshed it)
if ($cached && time() - (int)$cached['t'] < kPeriod) { echo json_encode(['count' => (int)$cached['n']]); exit; }

// EVERY CHARGE, a hundred a page -- Stripe's own HTTPS call here, not vb_stripe, so a failure keeps the last number
// instead of answering 502
$c = vb_config();
$price = 1000;   // THE LOWEST PRICE A COPY EVER SOLD AT ($10), not the current one -- at $25 (2026-11-17) the $10 sales still count
$currency = strtolower((string)($c['currency'] ?? 'usd'));
$n = 0;
$after = '';
$ok = true;
for ($page = 0; $page < 200; ++$page) {   // (20,000 charges -- a ceiling, not a limit anyone will meet soon)
    $q = ['limit' => 100];
    if ($after !== '') $q['starting_after'] = $after;
    $ch = curl_init('https://api.stripe.com/v1/charges?' . http_build_query($q));
    curl_setopt_array($ch, [CURLOPT_RETURNTRANSFER => true, CURLOPT_USERPWD => $c['stripe_secret_key'] . ':', CURLOPT_TIMEOUT => 15]);
    $body = curl_exec($ch);
    $code = (int)curl_getinfo($ch, CURLINFO_HTTP_CODE);
    $j = is_string($body) ? json_decode($body, true) : null;
    if ($code !== 200 || !is_array($j) || !isset($j['data']) || !is_array($j['data'])) {
        error_log('voxelbit count: stripe charges -> ' . $code . ' ' . substr((string)$body, 0, 200));
        $ok = false;
        break;
    }
    foreach ($j['data'] as $ch1) {
        if (($ch1['status'] ?? '') !== 'succeeded' || empty($ch1['paid']) || !empty($ch1['refunded'])) continue;
        if (strtolower((string)($ch1['currency'] ?? '')) !== $currency) continue;
        if ((int)($ch1['amount'] ?? 0) < $price) continue;   // a test at a lower price is not a sale
        ++$n;
    }
    if (empty($j['has_more']) || !$j['data']) break;
    $after = (string)end($j['data'])['id'];
}

if (!$ok) {   // Stripe did not answer: the last number, or nothing
    if ($cached) echo json_encode(['count' => (int)$cached['n']]);
    else { http_response_code(503); echo '{}'; }
    exit;
}
@file_put_contents($cachePath, json_encode(['n' => $n, 't' => time()]), LOCK_EX);
echo json_encode(['count' => $n]);
