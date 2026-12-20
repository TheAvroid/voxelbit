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
// SAVED WHOLE OR NOT AT ALL (user 2026-12-18, "is my stripe checkout safe?" -> "Yes, fix them"): it was rewritten in place --
// a server that stopped half-way through a save left it empty or cut short, and the next read took a broken book for an
// empty one and saved that: every buyer's key gone. Now: the lock is a file of its own (licenses.json.lock), the new book
// is written beside it and swapped in by a rename (whole, or the old one stays), a book that cannot be read is never
// written over (500, and a copy kept as licenses.json.unreadable-<time>), and the first save of each day keeps the book as
// it was in backups/licenses-<date>.json (the last 60 days).
function vb_book_empty(): array { return ['keys' => [], 'sessions' => []]; }
function vb_book_load(string $path): array {
    if (!is_file($path)) return vb_book_empty();
    $raw = file_get_contents($path);
    if ($raw === false) vb_fail(500, 'license storage unavailable');
    if (trim($raw) === '') return vb_book_empty();
    $book = json_decode($raw, true);
    if (!is_array($book) || !isset($book['keys']) || !is_array($book['keys'])) {
        @copy($path, $path . '.unreadable-' . gmdate('Ymd-His'));
        error_log('voxelbit: licenses.json could not be read -- left untouched');
        vb_fail(500, 'license storage unavailable');
    }
    $book += ['sessions' => []];
    return $book;
}
function vb_with_book(callable $fn) {
    $path = vb_config()['licenses_file'];
    $lk = fopen($path . '.lock', 'c');
    if (!$lk || !flock($lk, LOCK_EX)) vb_fail(500, 'license storage unavailable');
    try {
        $book = vb_book_load($path);
        $before = json_encode($book);
        $out = $fn($book);   // may change $book (by reference)
        if (json_encode($book) !== $before) {
            if (is_file($path)) {   // (the day's first change: the book as it was, kept)
                $dir = dirname($path) . '/backups';
                if (!is_dir($dir)) @mkdir($dir, 0700, true);
                $day = $dir . '/licenses-' . gmdate('Y-m-d') . '.json';
                if (!is_file($day)) {
                    @copy($path, $day);
                    foreach (glob($dir . '/licenses-*.json') ?: [] as $old)
                        if (filemtime($old) < time() - 60 * 86400) @unlink($old);
                }
            }
            $tmp = $path . '.new-' . bin2hex(random_bytes(4));
            $json = json_encode($book, JSON_PRETTY_PRINT | JSON_UNESCAPED_SLASHES);
            if ($json === false || file_put_contents($tmp, $json, LOCK_EX) !== strlen($json) || !rename($tmp, $path)) {
                @unlink($tmp);
                vb_fail(500, 'license storage unavailable');
            }
        }
        return $out;
    } finally {
        flock($lk, LOCK_UN);
        fclose($lk);
    }
}

// ...READ ONLY (license.php, asked on every game start): the book is only ever swapped in whole, so no lock is needed
function vb_read_book(): array {
    return vb_book_load(vb_config()['licenses_file']);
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
    // BOUGHT FROM THE GAME (buy.php?pc=): the key is that PC's from the start, so the game waiting on license.php?pc=
    // finds it -- see buy.php
    $pc = strtolower((string)($session['client_reference_id'] ?? ''));
    if (!preg_match('/^[0-9a-f]{32}$/', $pc)) $pc = '';
    $ours = vb_session_is_voxelbit($session);
    $fresh = false;
    $key = vb_with_book(function (array &$book) use ($sid, $email, $pi, $pc, $ours, &$fresh) {
        if (isset($book['sessions'][$sid])) return $book['sessions'][$sid];
        if (!$ours) return null;   // (a paid checkout for something else on this Stripe account: no voxelbit key)
        do { $k = vb_new_key(); } while (isset($book['keys'][$k]));
        $book['keys'][$k] = ['email' => $email, 'session' => $sid, 'payment_intent' => $pi,
                             'created' => gmdate('c'), 'revoked' => false];
        if ($pc !== '') { $book['keys'][$k]['pc'] = $pc; $book['keys'][$k]['bound'] = gmdate('c'); }
        $book['sessions'][$sid] = $k;
        $fresh = true;
        return $k;
    });
    if ($fresh && $email !== '') vb_mail_key($email, $key);
    return $key;
}

// ONLY VOXELBIT'S OWN CHECKOUT (user 2026-12-18, "is my stripe checkout safe?" -> "Yes, fix them"): any paid Checkout on the
// Stripe account used to get a key -- something else sold there one day would have handed out voxelbit keys. buy.php marks
// its sessions (metadata vb_product=voxelbit) and only those are keys. A session from before the mark (made before
// VB_MARKED_FROM) counts if it was in the config's currency -- those are all buy.php's: nothing else was ever sold.
const VB_MARKED_FROM = 1797736200;   // (a day after this went live, 2026-12-19 evening -- no checkout begun before the mark misses its key)
function vb_session_is_voxelbit(array $session): bool {
    $mark = $session['metadata']['vb_product'] ?? null;
    if ($mark !== null) return (string)$mark === 'voxelbit';   // (marked: by its mark alone)
    return (int)($session['created'] ?? PHP_INT_MAX) < VB_MARKED_FROM
        && strtolower((string)($session['currency'] ?? '')) === strtolower((string)vb_config()['currency']);
}

// HOW MANY CHECKOUTS ONE ADDRESS MAY START (user 2026-12-18, same): every visit to buy.php makes a Stripe Checkout
// session -- a script could make thousands, filling the dashboard and using up Stripe's rate limit. 10 an hour from one
// address is plenty for a real buyer who goes back and forth. The address is hashed; the count lives beside the book.
function vb_buy_allowed(int $max = 10, int $windowS = 3600): bool {
    $path = dirname(vb_config()['licenses_file']) . '/buy-limits.json';
    $who = hash('sha256', 'vb-buy|' . (string)($_SERVER['REMOTE_ADDR'] ?? ''));
    $fh = fopen($path, 'c+');
    if (!$fh) return true;   // (the count unavailable: let the buyer through)
    flock($fh, LOCK_EX);
    $db = json_decode((string)stream_get_contents($fh), true);
    if (!is_array($db)) $db = [];
    $now = time();
    foreach ($db as $k => $hits) { $db[$k] = array_values(array_filter((array)$hits, fn($t) => $t > $now - $windowS)); if (!$db[$k]) unset($db[$k]); }
    $ok = count($db[$who] ?? []) < $max;
    if ($ok) $db[$who][] = $now;
    ftruncate($fh, 0); rewind($fh); fwrite($fh, json_encode($db)); fflush($fh);
    flock($fh, LOCK_UN); fclose($fh);
    return $ok;
}

function vb_mail_key(string $to, string $key): bool {
    $c = vb_config();
    $body = "Thanks for buying voxelbit!\r\n\r\n"
          . "Your license key:  $key\r\n\r\n"
          . "Download the game:  {$c['download_url']}\r\n"
          . "Enter the key when the game asks for it.\r\n\r\n"
          . "Contact:  https://discord.gg/AtW5fWZtSG\r\n\r\n"
          . "Keep this email. Questions or a refund: {$c['support_email']}\r\n";
    return vb_send_mail($to, 'Your voxelbit license key', $body);
}

// -- THE KEY EMAIL, ACTUALLY DELIVERED (2026-10-18: a buyer "didnt get an email back when purchasing") -------------------
// voxelbit.net's DNS says it sends NO mail -- SPF "v=spf1 -all", DMARC p=reject (strict), an empty DKIM key, no MX --
// so every key sent "from" noreply@voxelbit.net through PHP's mail() was rejected by the buyer's provider, and the @
// in front of mail() hid it. A mail has to leave from an address something is allowed to send for: set the SMTP
// settings in vb-private/voxelbit-stripe.php (a real mailbox's server -- a Gmail app password, a mail service) and
// it goes through that; unset, the old mail() is still tried, with an envelope sender. EVERY attempt, sent or not,
// is one line in vb-private/mail.log -- a missing email is now something to look up.
function vb_send_mail(string $to, string $subject, string $body): bool {
    $c = vb_config();
    $err = '';
    $how = 'mail()';
    if (!empty($c['smtp_host'])) {
        $how = 'smtp ' . $c['smtp_host'];
        $ok = vb_smtp_send($c, $to, $subject, $body, $err);
    } else {
        $from = (string)($c['mail_from'] ?? '');
        $addr = preg_match('/<([^>]+)>/', $from, $m) ? $m[1] : $from;
        $ok = mail($to, $subject, $body,
                   "From: $from\r\nReply-To: {$c['support_email']}\r\nContent-Type: text/plain; charset=utf-8",
                   $addr !== '' ? '-f' . $addr : '');
        if (!$ok) $err = (string)(error_get_last()['message'] ?? 'mail() returned false');
    }
    vb_mail_log(($ok ? 'SENT ' : 'FAILED ') . $to . ' via ' . $how . ($err !== '' ? ' -- ' . $err : ''));
    return $ok;
}

function vb_mail_log(string $line): void {
    $path = dirname(__DIR__) . '/vb-private/mail.log';
    @file_put_contents($path, gmdate('c') . ' ' . preg_replace('/[\r\n]+/', ' ', $line) . "\n", FILE_APPEND | LOCK_EX);
}

// A minimal SMTP client: SSL on 465, or STARTTLS on 587; AUTH LOGIN; one recipient, plain UTF-8 text.
function vb_smtp_send(array $c, string $to, string $subject, string $body, string &$err): bool {
    $host = (string)$c['smtp_host'];
    $port = (int)($c['smtp_port'] ?? 465);
    $user = (string)($c['smtp_user'] ?? '');
    $pass = (string)($c['smtp_pass'] ?? '');
    $from = (string)($c['smtp_from'] ?? $user);              // the mailbox's own address: what SPF/DKIM allow
    $name = (string)($c['smtp_from_name'] ?? 'voxelbit');
    $verify = (bool)($c['smtp_verify'] ?? true);   // (false only for a local test against a self-signed server)
    $ctx = stream_context_create(['ssl' => ['verify_peer' => $verify, 'verify_peer_name' => $verify, 'allow_self_signed' => !$verify,
                                            'peer_name' => $host]]);
    $fp = @stream_socket_client(($port === 465 ? 'ssl://' : 'tcp://') . "$host:$port", $errno, $errstr, 20,
                                STREAM_CLIENT_CONNECT, $ctx);
    if (!$fp) { $err = "connect: $errstr ($errno)"; return false; }
    stream_set_timeout($fp, 20);
    $read = function () use ($fp): string {
        $all = '';
        while (($line = fgets($fp, 2048)) !== false) {
            $all .= $line;
            if (strlen($line) < 4 || $line[3] !== '-') break;   // the last line of a reply has a space at [3]
        }
        return $all;
    };
    $say = function (string $cmd, array $want) use ($fp, $read, &$err): bool {
        if ($cmd !== '') fwrite($fp, $cmd . "\r\n");
        $r = $read();
        if (!in_array((int)substr($r, 0, 3), $want, true)) {
            // the command as it may be logged: its verb only -- never the login's encoded name or password, never the message
            $verb = strtoupper((string)strtok($cmd, ' :'));
            $shown = $cmd === '' ? '(greeting)'
                   : (in_array($verb, ['EHLO', 'STARTTLS', 'AUTH', 'MAIL', 'RCPT', 'DATA'], true) ? $verb : '(login or message)');
            $err = 'smtp "' . $shown . '" -> ' . trim($r);
            return false;
        }
        return true;
    };
    $ok = $say('', [220]) && $say('EHLO voxelbit.net', [250]);
    if ($ok && $port !== 465) {
        $ok = $say('STARTTLS', [220]) &&
              stream_socket_enable_crypto($fp, true, STREAM_CRYPTO_METHOD_TLS_CLIENT) &&
              $say('EHLO voxelbit.net', [250]);
        if (!$ok && $err === '') $err = 'starttls failed';
    }
    $ok = $ok && $say('AUTH LOGIN', [334]) && $say(base64_encode($user), [334]) && $say(base64_encode($pass), [235]);
    $ok = $ok && $say("MAIL FROM:<$from>", [250]) && $say("RCPT TO:<$to>", [250, 251]) && $say('DATA', [354]);
    if ($ok) {
        $id = bin2hex(random_bytes(8)) . '@voxelbit.net';
        $msg = 'From: ' . '=?UTF-8?B?' . base64_encode($name) . '?=' . " <$from>\r\n"
             . "To: <$to>\r\n"
             . 'Reply-To: ' . (string)$c['support_email'] . "\r\n"
             . 'Subject: =?UTF-8?B?' . base64_encode($subject) . "?=\r\n"
             . 'Date: ' . date('r') . "\r\n"
             . "Message-ID: <$id>\r\n"
             . "MIME-Version: 1.0\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Transfer-Encoding: 8bit\r\n\r\n"
             . preg_replace('/^\./m', '..', str_replace(["\r\n", "\n"], ["\n", "\r\n"], $body));   // dot-stuffed
        $ok = $say($msg . "\r\n.", [250]);
    }
    @fwrite($fp, "QUIT\r\n");
    fclose($fp);
    return $ok;
}

function vb_h(string $s): string { return htmlspecialchars($s, ENT_QUOTES, 'UTF-8'); }

// -- SIGNED ANSWERS (2026-12-14, user: "pursue the rest of the fixes" -- fix 2) -----------------------------------------
// license.php's and trial.php's answers carry an ECDSA P-256 signature over a few lines of text, made with
// vb-private/license-sign.pem (outside public_html; never in git). The game carries the public half (license.h
// kLicensePub) and believes only a signed answer, with the random `n` it sent in it -- so a faked or replayed reply
// (a hosts-file server, a proxy) unlocks nothing. 128 hex: r then s, 32 bytes each.
function vb_nonce(): string {
    $n = strtolower((string)($_GET['n'] ?? ''));
    return preg_match('/^[0-9a-f]{32}$/', $n) ? $n : '';
}
function vb_sign(string $msg): string {
    static $key = null;
    if ($key === null) $key = openssl_pkey_get_private('file://' . dirname(__DIR__) . '/vb-private/license-sign.pem');
    if (!$key || !openssl_sign($msg, $der, $key, OPENSSL_ALGO_SHA256)) return '';
    // DER SEQUENCE { INTEGER r, INTEGER s } -> r || s, each left-padded to 32 bytes
    $p = 2 + (ord($der[1]) & 0x80 ? (ord($der[1]) & 0x7f) : 0);
    $out = '';
    for ($i = 0; $i < 2; ++$i) {
        $len = ord($der[$p + 1]);
        $v = ltrim(substr($der, $p + 2, $len), "\0");
        $out .= str_pad($v, 32, "\0", STR_PAD_LEFT);
        $p += 2 + $len;
    }
    return bin2hex($out);
}
// THE LICENCE ANSWER, SIGNED: "vb-license-1", the game's n, its pc, the key ("" when none), valid|invalid|taken, the
// server's time. The game keeps a valid one as its offline proof (the time inside is the server's, not the PC's clock).
function vb_license_answer(string $pc, string $key, string $verdict, array $extra = []): string {
    $out = $extra + ['valid' => $verdict === 'valid'];
    if ($verdict === 'taken') $out['taken'] = true;
    $n = vb_nonce();
    if ($n !== '') {
        $ts = time();
        $out['ts'] = $ts;
        $out['sig'] = vb_sign("vb-license-1\n$n\n$pc\n$key\n$verdict\n$ts");
    }
    return json_encode($out);
}
