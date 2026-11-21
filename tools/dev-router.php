<?php
// ---------------------------------------------------------------------------
// dev-router.php -- the LOCAL test server's router (php -S ... -t website tools/dev-router.php; social-dev.bat). Never
// uploaded: it lives in tools/, not website/.
//
// (user 2026-11-07: "I cant adjust the video scurhbbing. it just goes back to the start of the video") -- PHP's built-in
// server answers every request for a video with the whole file (200, no byte ranges), so a browser cannot seek in it and
// the scrub snapped back to 0. voxelbit.net's host answers ranges (206), so the live site was fine. This serves the
// site's videos with Range support; everything else (pages, .php, images) goes to the built-in server as before.
// ---------------------------------------------------------------------------
$path = rawurldecode(parse_url($_SERVER['REQUEST_URI'], PHP_URL_PATH) ?? '/');
$root = realpath($_SERVER['DOCUMENT_ROOT']);
$file = realpath($root . $path);
if (!$file || strncmp($file, $root, strlen($root)) !== 0 || !is_file($file)) return false;
$types = ['mp4' => 'video/mp4', 'm4v' => 'video/mp4', 'mov' => 'video/mp4', 'webm' => 'video/webm'];
$ext = strtolower(pathinfo($file, PATHINFO_EXTENSION));
if (!isset($types[$ext])) return false;

$size = filesize($file);
$start = 0;
$end = $size - 1;
header('Accept-Ranges: bytes');
header('Content-Type: ' . $types[$ext]);
// (A PIECE AT A TIME: the built-in server takes one request at a time, so a whole video streamed to one tag held up every
//  other request -- the page's other videos sat at 0 s. An open-ended range gets 2 MB; the browser asks for the rest.)
$piece = 2 * 1024 * 1024;
if (isset($_SERVER['HTTP_RANGE']) && preg_match('/bytes=(\d*)-(\d*)/', $_SERVER['HTTP_RANGE'], $m)) {
    if ($m[1] === '') {
        $start = max(0, $size - (int)$m[2]);
    } else {
        $start = (int)$m[1];
        $end = $m[2] !== '' ? min($end, (int)$m[2]) : min($end, $start + $piece - 1);
    }
    if ($start > $end || $start >= $size) {
        http_response_code(416);
        header("Content-Range: bytes */$size");
        return true;
    }
    http_response_code(206);
    header("Content-Range: bytes $start-$end/$size");
}
header('Content-Length: ' . ($end - $start + 1));
if ($_SERVER['REQUEST_METHOD'] === 'HEAD') return true;
$fh = fopen($file, 'rb');
fseek($fh, $start);
$left = $end - $start + 1;
while ($left > 0 && !feof($fh)) {
    $chunk = fread($fh, min(1 << 20, $left));
    if ($chunk === false || $chunk === '') break;
    echo $chunk;
    $left -= strlen($chunk);
    flush();
}
fclose($fh);
return true;
