<?php
// voxelbit -- THE BUY BUTTON'S TARGET (2026-10-17, user: "link stripe to the buy button and setup payment between
// the player and us"). Makes a Stripe Checkout session for one copy at the configured price and sends the browser to
// Stripe's own page: the card never touches this server (no PCI scope), Stripe takes card / Apple Pay / Google Pay.
// After paying, Stripe sends them to thanks.php with the session id.

define('VB_PAY', 1);
require __DIR__ . '/vb-pay.php';
$c = vb_config();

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
]);

if (empty($session['url'])) vb_fail(502, 'could not start the checkout -- please try again');
header('Cache-Control: no-store');
header('Location: ' . $session['url'], true, 303);
