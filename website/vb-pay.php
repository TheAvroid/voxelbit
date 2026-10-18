<?php
// voxelbit -- THE PAYMENT HELPERS shared by buy.php, thanks.php, stripe-webhook.php and license.php (2026-10-17).
// Only definitions: loaded on its own from a URL it does nothing. No Stripe SDK -- the four calls this needs are
// plain HTTPS form posts, and shared hosting has curl.

if (!defined('VB_PAY')) { http_response_code(404); exit; }

function vb_config(): array {
    static $c = null;
    if ($c === null) {
        $path = dirname(__DIR__) . '/vb-private/voxelbit-stripe.php';
        if (!is_file($path)) vb_fail(500, 'payments are not set up yet');
        $c = require $path;
    }
    return $c;
}

function vb_fail(int $code, string $msg): void {
    http_response_code($code);
    header('Content-Type: text/plain; charset=utf-8');
    echo $msg;
    exit;
}

// ONE STRIPE CALL: method + path (e.g. 'POST', 'checkout/sessions') + form fields (nested arrays as Stripe expects)
function vb_stripe(string $method, string $path, array $fields = []): array {
    $ch = curl_init('https://api.stripe.com/v1/' . $path . ($method === 'GET' && $fields ? '?' . http_build_query($fields) : ''));
    curl_setopt_array($ch, [
        CURLOPT_RETURNTRANSFER => true,
        CURLOPT_USERPWD        => vb_config()['stripe_secret_key'] . ':',
        CURLOPT_TIMEOUT        => 20,
        CURLOPT_CUSTOMREQUEST  => $method,
    ]);
    if ($method === 'POST') curl_setopt($ch, CURLOPT_POSTFIELDS, http_build_query($fields));
    $body = curl_exec($ch);
    $code = (int)curl_getinfo($ch, CURLINFO_HTTP_CODE);
    // (no curl_close: a no-op since PHP 8.0 and DEPRECATED in 8.5 -- its notice, printed before the Location header,
    //  broke the redirect to Stripe in the local test)
    $json = is_string($body) ? json_decode($body, true) : null;
    if ($code < 200 || $code >= 300 || !is_array($json)) {
        error_log('voxelbit stripe ' . $method . ' ' . $path . ' -> ' . $code . ' ' . substr((string)$body, 0, 300));
        vb_fail(502, 'the payment service did not answer -- please try again in a minute');
    }
    return $json;
}

// -- THE LICENSE BOOK: licenses.json beside the config, outside public_html. Every read-modify-write holds a lock. --
//    { "keys": { "VXB-...": {email, session, payment_intent, created, revoked} }, "sessions": { "cs_...": "VXB-..." } }
function vb_with_book(callable $fn) {
    $path = vb_config()['licenses_file'];
    $fh = fopen($path, 'c+');
    if (!$fh) vb_fail(500, 'license storage unavailable');
    flock($fh, LOCK_EX);
    $raw = stream_get_contents($fh);
    $book = $raw ? json_decode($raw, true) : null;
    if (!is_array($book)) $book = ['keys' => [], 'sessions' => []];
    $out = $fn($book);   // may change $book (by reference)
    ftruncate($fh, 0);
    rewind($fh);
    fwrite($fh, json_encode($book, JSON_PRETTY_PRINT | JSON_UNESCAPED_SLASHES));
    fflush($fh);
    flock($fh, LOCK_UN);
    fclose($fh);
    return $out;
}

// ...READ ONLY (license.php, asked on every game start): a shared lock, nothing written back
function vb_read_book(): array {
    $path = vb_config()['licenses_file'];
    if (!is_file($path)) return ['keys' => [], 'sessions' => []];
    $fh = fopen($path, 'r');
    if (!$fh) return ['keys' => [], 'sessions' => []];
    flock($fh, LOCK_SH);
    $book = json_decode((string)stream_get_contents($fh), true);
    flock($fh, LOCK_UN);
    fclose($fh);
    return is_array($book) ? $book : ['keys' => [], 'sessions' => []];
}

// VXB-XXXX-XXXX-XXXX-XXXX: 16 symbols from the 31 that cannot be misread (no 0/O, 1/I/L), ~79 random bits
function vb_new_key(): string {
    $abc = '23456789ABCDEFGHJKMNPQRSTUVWXYZ';
    $b = random_bytes(16);
    $s = '';
    for ($i = 0; $i < 16; ++$i) $s .= $abc[ord($b[$i]) % strlen($abc)];
    return 'VXB-' . implode('-', str_split($s, 4));
}

// THE ONE PLACE A KEY IS MADE: for a PAID checkout session, once -- the webhook and the thanks page both call it,
// whichever comes first issues the key and the other gets the same one back
function vb_issue_for_session(array $session): ?string {
    if (($session['payment_status'] ?? '') !== 'paid') return null;
    $sid = (string)$session['id'];
    $email = (string)($session['customer_details']['email'] ?? '');
    $pi = (string)($session['payment_intent'] ?? '');
    $fresh = false;
    $key = vb_with_book(function (array &$book) use ($sid, $email, $pi, &$fresh) {
        if (isset($book['sessions'][$sid])) return $book['sessions'][$sid];
        do { $k = vb_new_key(); } while (isset($book['keys'][$k]));
        $book['keys'][$k] = ['email' => $email, 'session' => $sid, 'payment_intent' => $pi,
                             'created' => gmdate('c'), 'revoked' => false];
        $book['sessions'][$sid] = $k;
        $fresh = true;
        return $k;
    });
    if ($fresh && $email !== '') vb_mail_key($email, $key);
    return $key;
}

function vb_mail_key(string $to, string $key): void {
    $c = vb_config();
    $body = "Thanks for buying voxelbit!\r\n\r\n"
          . "Your license key:  $key\r\n\r\n"
          . "Download the game:  {$c['download_url']}\r\n"
          . "Enter the key when the game asks for it.\r\n\r\n"
          . "Keep this email. Questions or a refund: {$c['support_email']}\r\n";
    @mail($to, 'Your voxelbit license key', $body,
          "From: {$c['mail_from']}\r\nReply-To: {$c['support_email']}\r\nContent-Type: text/plain; charset=utf-8");
}

function vb_h(string $s): string { return htmlspecialchars($s, ENT_QUOTES, 'UTF-8'); }
