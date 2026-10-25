<?php
// voxelbit -- THE BUY BUTTON'S TARGET (2026-10-17, user: "link stripe to the buy button and setup payment between
// the player and us"). Makes a Stripe Checkout session for one copy at the configured price and sends the browser to
// Stripe's own page: the card never touches this server (no PCI scope), Stripe takes card / Apple Pay / Google Pay.
// After paying, Stripe sends them to thanks.php with the session id.
//
// FROM THE GAME (user 2026-10-24: "they can download the game, the game make sure it works on the players machine.
// then it has a stripe prompt within the game"): the game's buy button opens buy.php?pc=<32 hex> (licensePcId).
// The id rides on the session as client_reference_id, vb_issue_for_session binds the new key to that PC, and the
// game -- asking license.php?pc= every few seconds while it waits -- is handed the key and unlocks by itself.

define('VB_PAY', 1);
require __DIR__ . '/vb-pay.php';
$c = vb_config();
$pc = strtolower(trim((string)($_GET['pc'] ?? '')));
if (!preg_match('/^[0-9a-f]{32}$/', $pc)) $pc = '';   // (the site's own button sends none)

$session = vb_stripe('POST', 'checkout/sessions', [
    'mode' => 'payment',
    'line_items' => [[
        'quantity' => 1,
        'price_data' => [
            'currency' => $c['currency'],
            'unit_amount' => $c['price_cents'],
            'product_data' => ['name' => $c['product_name']],
        ],
    ]],
    // ?order=, NOT ?session_id= -- forestracks' ModSecurity answers 406 Not Acceptable to any "session_id=" in a query
    // string (a session-fixation rule), so every buyer would have landed on an error page (found 2026-10-17)
    'success_url' => $c['site_url'] . '/thanks.php?order={CHECKOUT_SESSION_ID}',
    'cancel_url' => $c['site_url'] . '/',
    'customer_creation' => 'if_required',
    'allow_promotion_codes' => 'true',
] + ($pc !== '' ? ['client_reference_id' => $pc] : []));

if (empty($session['url'])) vb_fail(502, 'could not start the checkout -- please try again');
header('Cache-Control: no-store');
header('Location: ' . $session['url'], true, 303);
