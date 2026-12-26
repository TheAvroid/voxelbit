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

// THE $10 CHECKOUT IS CLOSED (user 2026-11-05: "yes" to "make buy.php refuse new $10 checkouts until the arcade packs
// exist"). The sandbox has been free since 2026-11-01 (the game's buy panel is off -- main.cpp), so a $10 key unlocks
// nothing: no new Stripe session is made, this page says the game is free instead. thanks.php, the webhook and
// license.php stay up for the people who already bought. Set to false to open the checkout again.
// OPEN AGAIN 2026-11-05 (user: "make the game cost $10" -- 10 free minutes in the game, then the buy panel's
// $10 checkout; price_cents in vb-private/voxelbit-stripe.php).
// CLOSED AGAIN 2026-11-06 (user: "update the game on the servers to require no buy panel. it is free now" + "no
// stripe"): the download is free, no barrier -- the game's buy panel and trial are off (main.cpp kDownloadIsFree).
// OPEN AGAIN 2026-11-07 (user: "the player can play for 10 minutes before the buy screen pops up, where then they use
// stripe to pay 10 dollars"): the game's trial + buy panel are back (main.cpp kDownloadIsFree false); $10 checkout.
// CLOSED AGAIN 2026-12-24 (user: "remove the 1 hour free trail and make it say free to play ... no buy panel anymore"):
// the game is free -- license.php unlocks every copy (VB_GAME_IS_FREE), main.cpp kDownloadIsFree is true.
const VB_CHECKOUT_CLOSED = true;
if (VB_CHECKOUT_CLOSED) {
    header('Cache-Control: no-store');
    ?><!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>voxelbit -- free to play</title>
<link rel="icon" href="favicon.ico">
<style>
@font-face { font-family: 'px3'; src: url('3x3-pixel.otf') format('opentype'); font-display: block; }
:root { --gold: #f6c453; --ink: #e9edf2; }
body { margin: 0; min-height: 100vh; display: grid; place-items: center; background: #07090c; color: var(--ink);
       font: 16px/1.6 'px3', Consolas, monospace; text-align: center; padding: 16px; box-sizing: border-box; }
main { max-width: 640px; }
h1 { color: var(--gold); font-size: 28px; letter-spacing: 0.08em; margin: 0 0 18px; }
a.btn { display: inline-block; margin: 8px 6px; padding: 12px 26px; border-radius: 999px; color: #241a05;
        text-decoration: none; background: linear-gradient(180deg, #ffe9a6 0%, var(--gold) 46%, #e0a72e 100%); }
p { color: #b9c2cf; }
</style>
</head>
<body>
<main>
  <h1>voxelbit is free now</h1>
  <p>there is nothing to buy -- the sandbox is free to play. just download it.</p>
  <p><a class="btn" href="<?= vb_h($c['download_url']) ?>" download="voxelbit.exe">download voxelbit</a>
     <a class="btn" href="./">back</a></p>
</main>
</body>
</html>
<?php
    exit;
}

// (HOW MANY CHECKOUTS ONE ADDRESS MAY START -- see vb_buy_allowed in vb-pay.php)
if (!vb_buy_allowed()) {
    header('Cache-Control: no-store'); header('Retry-After: 900');
    vb_fail(429, 'too many checkouts from here -- please try again in a little while');
}

$pc =strtolower(trim((string)($_GET['pc'] ?? '')));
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
    'metadata' => ['vb_product' => 'voxelbit'],   // (ONLY VOXELBIT'S OWN CHECKOUT -- see vb_session_is_voxelbit in vb-pay.php)
] + ($pc !== '' ? ['client_reference_id' => $pc] : []));

if (empty($session['url'])) vb_fail(502, 'could not start the checkout -- please try again');
header('Cache-Control: no-store');
header('Location: ' . $session['url'], true, 303);
