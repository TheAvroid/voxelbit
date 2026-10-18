<?php
// voxelbit -- RESEND A BUYER'S KEY (2026-10-18: a buyer "didnt get an email back when purchasing"). For the owner only:
//     https://voxelbit.net/vb-resend.php?token=<admin_token>&email=<the buyer's email>
// Every key bought with that email (not revoked) is emailed to it again, through vb_send_mail -- so the SMTP settings in
// vb-private/voxelbit-stripe.php must be filled in for it to arrive. The answer says how many keys were found and whether
// the mail went (see vb-private/mail.log for why not). Without the right token it says nothing at all: a 404.

define('VB_PAY', 1);
require __DIR__ . '/vb-pay.php';
$c = vb_config();

header('Cache-Control: no-store');
$token = (string)($_GET['token'] ?? '');
$want = (string)($c['admin_token'] ?? '');
if ($want === '' || strlen($want) < 24 || !hash_equals($want, $token)) vb_fail(404, 'not found');

$email = strtolower(trim((string)($_GET['email'] ?? '')));
if (!filter_var($email, FILTER_VALIDATE_EMAIL)) vb_fail(400, 'give &email=<the buyer\'s address>');

$book = vb_read_book();
$found = [];
foreach (($book['keys'] ?? []) as $key => $k)
    if (strtolower((string)($k['email'] ?? '')) === $email && empty($k['revoked'])) $found[] = $key;
if (!$found) vb_fail(404, 'no key bought with ' . $email);

$sent = 0;
foreach ($found as $key)
    if (vb_mail_key($email, $key)) ++$sent;

header('Content-Type: text/plain; charset=utf-8');
echo count($found) . ' key(s) for ' . $email . ': ' . implode(', ', $found) . "\n"
   . ($sent === count($found) ? "emailed again.\n" : 'emailed ' . $sent . ' of ' . count($found) . " -- see vb-private/mail.log\n");
