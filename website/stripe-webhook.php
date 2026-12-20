<?php
// voxelbit -- STRIPE'S CALLS (2026-10-17). Set it up in the Stripe dashboard: Developers -> Webhooks -> Add endpoint
//   https://voxelbit.net/stripe-webhook.php   events: checkout.session.completed, charge.refunded
// and put its signing secret (whsec_...) in the private config. Every call is checked against that secret (Stripe's
// v1 signature: HMAC-SHA256 of "<timestamp>.<body>", within 5 minutes), so nobody else can fake a sale or a refund.
//   checkout.session.completed (paid) -> issue the key + email it (the same key thanks.php shows -- whichever is first)
//   charge.refunded                   -> the key of that payment is revoked: license.php says invalid from then on
//   charge.dispute.created            -> the same, for a chargeback (user 2026-12-18, "is my stripe checkout safe?" ->
//                                        "Yes, fix them": a bank dispute kept the game); charge.dispute.closed, won -> the
//                                        key back, if the dispute was all that took it
//   (ADD BOTH DISPUTE EVENTS to the endpoint in the Stripe dashboard: Developers -> Webhooks -> this endpoint -> events)

define('VB_PAY', 1);
require __DIR__ . '/vb-pay.php';
$c = vb_config();

$body = file_get_contents('php://input');
$sig = (string)($_SERVER['HTTP_STRIPE_SIGNATURE'] ?? '');
$t = null;
$v1 = [];
foreach (explode(',', $sig) as $part) {
    [$k, $v] = array_pad(explode('=', trim($part), 2), 2, '');
    if ($k === 't') $t = (int)$v;
    if ($k === 'v1') $v1[] = $v;
}
$want = hash_hmac('sha256', $t . '.' . $body, $c['stripe_webhook_secret']);
$ok = $t !== null && abs(time() - $t) <= 300;
if ($ok) {
    $match = false;
    foreach ($v1 as $s) $match = $match || hash_equals($want, $s);
    $ok = $match;
}
if (!$ok) vb_fail(400, 'bad signature');

$event = json_decode($body, true);
$type = (string)($event['type'] ?? '');
$obj = $event['data']['object'] ?? [];

if ($type === 'checkout.session.completed') {
    vb_issue_for_session($obj);
} elseif ($type === 'charge.refunded') {
    $pi = (string)($obj['payment_intent'] ?? '');
    if ($pi !== '' && !empty($obj['refunded'])) {   // a FULL refund only (a partial one keeps the game)
        vb_with_book(function (array &$book) use ($pi) {
            foreach ($book['keys'] as $k => $rec)
                if (($rec['payment_intent'] ?? '') === $pi) { $book['keys'][$k]['revoked'] = true; $book['keys'][$k]['revoked_by'] = 'refund'; }
            return null;
        });
    }
} elseif ($type === 'charge.dispute.created' || $type === 'charge.dispute.closed') {
    $pi = (string)($obj['payment_intent'] ?? '');
    $won = $type === 'charge.dispute.closed' && ($obj['status'] ?? '') === 'won';
    if ($pi !== '' && ($type === 'charge.dispute.created' || $won)) {
        vb_with_book(function (array &$book) use ($pi, $won) {
            foreach ($book['keys'] as $k => $rec) {
                if (($rec['payment_intent'] ?? '') !== $pi) continue;
                if (!$won) { $book['keys'][$k]['revoked'] = true; $book['keys'][$k]['revoked_by'] = 'dispute'; }
                elseif (($rec['revoked_by'] ?? '') === 'dispute') { $book['keys'][$k]['revoked'] = false; unset($book['keys'][$k]['revoked_by']); }
            }
            return null;
        });
    }
}

http_response_code(200);
echo 'ok';
