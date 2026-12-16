<?php
/* save.php -- the face review pages' collector (scripts/worldgen/face_review.py copies it beside index.html).
 *
 *   POST {"by": "name", "choices": {"<player uuid>": {"face": 0-3, "file": "SPAIN", "club": "...", "name": "..."}}}
 *        -> stored in store/choices.json (the latest choice for a player wins), each one logged in store/log.jsonl
 *   GET  ?file=SPAIN  -> the choices of one country  {"<uuid>": {"face", "by", "at", ...}}
 *   GET  ?all=1       -> every choice (Claude reads this to apply them to the World data)
 *
 * Needs PHP 7+ and a writable folder "store" beside it (made on first use). The folder is closed to
 * direct reads by its own .htaccess. */
header('Content-Type: application/json; charset=utf-8');
header('Cache-Control: no-store');
$dir = __DIR__ . '/store';
if (!is_dir($dir)) { @mkdir($dir, 0755); @file_put_contents("$dir/.htaccess", "<IfModule mod_authz_core.c>\nRequire all denied\n</IfModule>\n<IfModule !mod_authz_core.c>\nDeny from all\n</IfModule>\n"); }
$db = "$dir/choices.json";

function fail($code, $msg) { http_response_code($code); echo json_encode(['error' => $msg]); exit; }
function clean($s, $n) {
    $s = preg_replace('/[\x00-\x1f<>]/u', '', (string)$s);
    return function_exists('mb_substr') ? mb_substr($s, 0, $n) : substr($s, 0, $n);
}

if ($_SERVER['REQUEST_METHOD'] === 'GET') {
    $all = is_file($db) ? (json_decode(file_get_contents($db), true) ?: []) : [];
    if (isset($_GET['all'])) { echo json_encode($all); exit; }
    $file = preg_replace('/[^A-Z_]/', '', (string)($_GET['file'] ?? ''));
    echo json_encode((object)array_filter($all, function ($c) use ($file) { return ($c['file'] ?? '') === $file; }));
    exit;
}
if ($_SERVER['REQUEST_METHOD'] !== 'POST') fail(405, 'GET or POST');

$body = file_get_contents('php://input', false, null, 0, 200000);
$in = json_decode($body, true);
if (!is_array($in) || !isset($in['choices']) || !is_array($in['choices'])) fail(400, 'no choices');
$by = clean($in['by'] ?? '', 30);
if ($by === '') fail(400, 'no name');
if (count($in['choices']) > 2000) fail(413, 'too many');

$fh = fopen($db, 'c+');
if (!$fh || !flock($fh, LOCK_EX)) fail(500, 'store not writable');
$all = json_decode(stream_get_contents($fh), true) ?: [];
$now = round(microtime(true) * 1000);
$log = '';
$n = 0;
foreach ($in['choices'] as $uuid => $c) {
    if (!preg_match('/^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/', $uuid)) continue;
    if ($c === null) {                                   /* a choice taken back */
        if (isset($all[$uuid]) && $all[$uuid]['by'] === $by) { unset($all[$uuid]); $n++; }
        $log .= json_encode(['uuid' => $uuid, 'undo' => 1, 'by' => $by, 'at' => $now]) . "\n";
        continue;
    }
    $face = $c['face'] ?? -1;
    if (!is_int($face) || $face < 0 || $face > 3) continue;
    $rec = ['face' => $face, 'by' => $by, 'at' => $now,
            'file' => preg_replace('/[^A-Z_]/', '', (string)($c['file'] ?? '')),
            'club' => clean($c['club'] ?? '', 40), 'name' => clean($c['name'] ?? '', 40),
            'was' => is_int($c['was'] ?? null) ? $c['was'] : null];
    $all[$uuid] = $rec;
    $log .= json_encode(['uuid' => $uuid] + $rec) . "\n";
    $n++;
}
ftruncate($fh, 0); rewind($fh);
fwrite($fh, json_encode($all));
fflush($fh); flock($fh, LOCK_UN); fclose($fh);
if ($log !== '') file_put_contents("$dir/log.jsonl", $log, FILE_APPEND | LOCK_EX);
echo json_encode(['saved' => $n]);
