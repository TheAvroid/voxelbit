<?php
// voxelbit -- PAYMENT SETTINGS (2026-10-17). THE SECRETS LIVE HERE AND NOWHERE ELSE.
//
// UPLOAD THIS OUTSIDE public_html, renamed to voxelbit-stripe.php:
//     /domains/voxelbit.net/vb-private/voxelbit-stripe.php
// (a folder BESIDE public_html, so no URL can ever reach it). NOT private_html -- on DirectAdmin that is often the
// https copy of public_html. The scripts in public_html look for it at ../vb-private/voxelbit-stripe.php.
//
// TEST MODE FIRST: sk_test_... keys charge nothing (card 4242 4242 4242 4242, any future date, any CVC). Swap in the
// sk_live_... key and the live webhook secret only when the whole loop has been tried.

return [
    // Stripe dashboard -> Developers -> API keys -> Secret key
    'stripe_secret_key'     => 'sk_test_REPLACE_ME',
    // Stripe dashboard -> Developers -> Webhooks -> your endpoint (https://voxelbit.net/stripe-webhook.php) -> Signing secret
    // events: checkout.session.completed, charge.refunded
    'stripe_webhook_secret' => 'whsec_REPLACE_ME',

    'price_cents'  => 1000,          // $10.00
    'currency'     => 'usd',
    'product_name' => 'voxelbit',
    'site_url'     => 'https://voxelbit.net',
    // what a buyer downloads -- the same installer the old download button pointed at (bump ?v= with every release)
    'download_url' => 'https://voxelbit.net/voxelbit.exe?v=11',

    // the license book: one JSON file, beside this one (outside public_html)
    'licenses_file' => __DIR__ . '/licenses.json',

    // the email a buyer gets with their key (shared hosting mail can land in spam -- the thanks page shows the key too)
    'mail_from'    => 'voxelbit <noreply@voxelbit.net>',
    // WHERE REPLIES GO -- it must be an address that RECEIVES mail. voxelbit.net has no MX record, so support@voxelbit.net
    // bounces everything; put a real inbox here (the same mailbox as below works)
    'support_email' => 'support@voxelbit.net',

    // -- SENDING THROUGH A REAL MAILBOX (2026-10-18) -- REQUIRED for the key email to arrive ----------------------------
    // voxelbit.net's DNS forbids all mail from it (SPF "-all", DMARC reject), so mail() "from" @voxelbit.net is rejected
    // by every provider. Fill these in with a mailbox that may send: e.g. a Gmail account with 2-step verification on
    // and an App Password (Google account -> Security -> App passwords): host smtp.gmail.com, port 465, user and from =
    // the Gmail address, pass = the 16-letter app password. Every send is logged to vb-private/mail.log.
    'smtp_host'      => '',            // '' = not set: the old mail() is tried (and logged)
    'smtp_port'      => 465,           // 465 SSL, or 587 STARTTLS
    'smtp_user'      => '',
    'smtp_pass'      => '',
    'smtp_from'      => '',            // the address mail is sent FROM -- the mailbox's own (defaults to smtp_user)
    'smtp_from_name' => 'voxelbit',

    // THE OWNER'S RESEND (vb-resend.php?token=...&email=...): a long random string, 24+ characters -- '' turns it off
    'admin_token'    => '',
];
