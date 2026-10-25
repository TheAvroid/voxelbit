<?php
// voxelbit -- AFTER PAYING (2026-10-17). Stripe sends the buyer here with ?order=cs_... The session is asked of
// STRIPE (never trusted from the URL alone): paid -> the license key (issued here if the webhook has not yet, the same
// key either way -- vb_issue_for_session) and the download. Also emailed.

define('VB_PAY', 1);
require __DIR__ . '/vb-pay.php';
$c = vb_config();
header('Cache-Control: no-store');

$sid = (string)($_GET['order'] ?? '');   // (?order=, not ?session_id= -- the host's ModSecurity blocks that name; see buy.php)
if (!preg_match('/^cs_(test|live)_[A-Za-z0-9]+$/', $sid)) vb_fail(400, 'missing or invalid checkout session');
$session = vb_stripe('GET', 'checkout/sessions/' . rawurlencode($sid));
$key = vb_issue_for_session($session);
$email = (string)($session['customer_details']['email'] ?? '');
?><!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>voxelbit -- thank you</title>
<link rel="icon" href="favicon.ico">
<style>
@font-face { font-family: 'px3'; src: url('3x3-pixel.otf') format('opentype'); font-display: block; }
:root { --gold: #f6c453; --ink: #e9edf2; }
body { margin: 0; min-height: 100vh; display: grid; place-items: center; background: #07090c; color: var(--ink);
       font: 16px/1.6 'px3', Consolas, monospace; text-align: center; padding: 16px; box-sizing: border-box; }
main { max-width: 640px; }
h1 { color: var(--gold); font-size: 28px; letter-spacing: 0.08em; margin: 0 0 18px; }
.key { display: inline-block; margin: 14px 0 22px; padding: 14px 20px; font-size: 22px; letter-spacing: 0.12em;
       color: #241a05; background: linear-gradient(180deg, #ffe9a6 0%, var(--gold) 46%, #e0a72e 100%);
       border-radius: 10px; user-select: all; }
a.btn { display: inline-block; padding: 12px 26px; border-radius: 999px; color: #241a05; text-decoration: none;
        background: linear-gradient(180deg, #ffe9a6 0%, var(--gold) 46%, #e0a72e 100%); }
p { color: #b9c2cf; }
</style>
</head>
<body>
<main>
<?php if ($key !== null): ?>
  <h1>thank you</h1>
  <p>your license key</p>
  <div class="key"><?= vb_h($key) ?></div>
  <p><a class="btn" href="<?= vb_h($c['download_url']) ?>" download="voxelbit.exe">download voxelbit</a></p>
  <p>bought from the game? it unlocks by itself -- go back to it. otherwise enter the key when the game asks.<?= $email !== '' ? ' we also emailed it to ' . vb_h($email) . '.' : '' ?></p>
  <p>keep it somewhere safe. questions or a refund: <?= vb_h($c['support_email']) ?></p>
  <!-- (2026-10-19) the home page's $10 button reads "purchased" in this browser from now on -- see index.html -->
  <script>try { localStorage.setItem('vb-purchased', '1'); } catch (e) {}</script>
<?php else: ?>
  <h1>almost there</h1>
  <p>your payment has not gone through yet. if you were charged, refresh this page in a minute --
     or write to <?= vb_h($c['support_email']) ?>.</p>
<?php endif; ?>
</main>
</body>
</html>
