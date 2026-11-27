"""Watch for players' crash reports, automatically -- and have each one diagnosed (user 2026-11-26: "will you know when
he crashes?" -> "I want it automatic" -> "then when you get it can you automatically fix it?" -> "yes", publishing left
to the user). Run every 10 minutes by the Windows scheduled task "voxelbit crash watch" (pyw: no console).

  1. copies every report on the VPS not already in C:/voxelbit/crashes (as tools/crash_fetch.py does);
  2. for each new one: a Windows notification (a toast -- never takes focus from the game) + a line in crashes/watch.log;
  3. then starts ONE headless Claude Code session (the VS Code extension's claude.exe) on the new reports with a fixed
     brief: diagnose, write the fix as a patch + a summary into crashes/fixes/ -- READING the source only, no edits to
     the tree and no builds (11-26: its test build collided with the user's session mid-edit) -- NEVER publish / push /
     commit / delete; it ends with a toast of its own (--say).
     crashes/fixes/.running holds it to one at a time; its whole output goes to crashes/fixes/<stamp>.log.

No window ever opens: every child process is started with CREATE_NO_WINDOW.

    pyw -3 tools/crash_watch.pyw                       the check (what the task runs)
    pyw -3 tools/crash_watch.pyw --toast               a test notification
    pyw -3 tools/crash_watch.pyw --say TITLE BODY      a notification (the diagnosing session's last step)
    pyw -3 tools/crash_watch.pyw --diagnose FILE...    run the diagnosis on reports already here (a test)
    V2_CRASH_AUTOFIX=0                                 fetch + notify only, no diagnosis
"""
import datetime
import glob
import os
import subprocess
import sys
import time

HOST = 'root@23.148.201.93'
KEY = os.path.expanduser('~/.ssh/voxelbit_relay')
SRC = '/srv/crashes'
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DST = os.path.join(ROOT, 'crashes')
FIXES = os.path.join(DST, 'fixes')
LOG = os.path.join(DST, 'watch.log')
LOCK = os.path.join(FIXES, '.running')
NOWIN = 0x08000000  # CREATE_NO_WINDOW
SSH = ['ssh', '-i', KEY, '-o', 'BatchMode=yes', '-o', 'ConnectTimeout=20', HOST]
PROJECT = r'C:\Users\mrwbh\pbrt-v4'   # (the folder the user's Claude Code sessions run in: same memory, same rules)
PYW = r'C:\Users\mrwbh\AppData\Local\Programs\Python\Launcher\pyw.exe'


def log(line):
    os.makedirs(DST, exist_ok=True)
    with open(LOG, 'a', encoding='utf-8') as f:
        f.write('%s  %s\n' % (datetime.datetime.now().strftime('%Y-%m-%d %H:%M:%S'), line))


def toast(title, body):
    def q(s):
        return s.replace("'", "''")
    ps = (
        "[Windows.UI.Notifications.ToastNotificationManager, Windows.UI.Notifications, ContentType = WindowsRuntime] > $null;"
        "$t = [Windows.UI.Notifications.ToastNotificationManager]::GetTemplateContent("
        "[Windows.UI.Notifications.ToastTemplateType]::ToastText02);"
        "$x = $t.GetElementsByTagName('text');"
        "$x.Item(0).AppendChild($t.CreateTextNode('%s')) > $null;"
        "$x.Item(1).AppendChild($t.CreateTextNode('%s')) > $null;"
        "$n = [Windows.UI.Notifications.ToastNotification]::new($t);"
        "[Windows.UI.Notifications.ToastNotificationManager]::CreateToastNotifier("
        "'{1AC14E77-02E7-4E5D-B744-2EB1AE5198B7}\\WindowsPowerShell\\v1.0\\powershell.exe').Show($n)"
    ) % (q(title), q(body))
    subprocess.run(['powershell', '-NoProfile', '-NonInteractive', '-Command', ps], creationflags=NOWIN,
                   capture_output=True, timeout=60)


def summary(text):
    gpu = next((ln.split(None, 1)[1].strip() for ln in text.splitlines() if ln.startswith('gpu ')), 'unknown GPU')
    what = next((ln.strip() for ln in text.splitlines() if ln.strip().startswith(('code', '=== v2'))), '')
    return gpu, what


def claude_exe():
    # the VS Code extension's own (its folder changes with every update: the newest)
    found = glob.glob(os.path.expanduser(r'~\.vscode\extensions\anthropic.claude-code-*\resources\native-binary\claude.exe'))
    return max(found, key=os.path.getmtime) if found else None


BRIEF = r'''You were started AUTOMATICALLY by C:\voxelbit\tools\crash_watch.pyw (no human is watching this session) because
new player crash reports arrived for the voxelbit game: {reports} (in C:\voxelbit\crashes). The user asked for this
("when you get it can you automatically fix it?" -> "yes"), on the condition that PUBLISHING STAYS THEIRS.

Do this:
1. Read each report. Read your memory first (MEMORY.md is loaded) -- especially player-crash-reports-vps,
   amd-fixes-go-in-the-exe and auto-update-launcher: what was published, what was already tried.
2. Find the cause in C:\voxelbit\engine\src (and Falcor under engine\external\falcor if the stack is there).
3. If you can fix it: write the fix as a unified diff to C:\voxelbit\crashes\fixes\{stem}.patch (against the CURRENT
   working tree -- `git -C C:\voxelbit diff` style paths), and a short plain-English summary to
   C:\voxelbit\crashes\fixes\{stem}.md: the crash, the cause, the fix, how sure you are, and what would confirm it.
   If you cannot fix it from the report alone, still write the .md saying why and what is needed (e.g. the player's .dmp).
4. DO NOT TOUCH THE WORKING TREE AND DO NOT BUILD. Another Claude session is usually editing these same files right
   now (11-26: this step applied a patch to main.cpp and built while the user's session was mid-edit in it -- the two
   collided and the build failed on half of each). READ the source only; the patch and the .md are the whole output. The
   user's own session applies and tests it.
5. Finish by running: "{pyw}" -3 "C:\voxelbit\tools\crash_watch.pyw" --say "voxelbit crash: fix ready" "<one line>"
   (or "voxelbit crash: needs you" when there is no fix).

NEVER: edit any file outside C:\voxelbit\crashes\fixes, run any build, publish (tools/publish_update.py,
vps_update_upload.py), git apply/commit/push/stash/checkout/reset, delete any file, kill any process, start the game, or
touch the website. Keep everything in C:\voxelbit\crashes\fixes. Be brief.'''


def diagnose(reports):
    if os.environ.get('V2_CRASH_AUTOFIX') == '0' or not reports:
        return
    os.makedirs(FIXES, exist_ok=True)
    if os.path.exists(LOCK) and time.time() - os.path.getmtime(LOCK) < 3 * 3600:
        log('diagnosis already running -- %s waits for the next' % ', '.join(reports))
        return
    exe = claude_exe()
    if not exe:
        log('no claude.exe found (VS Code extension) -- no diagnosis')
        return
    stem = datetime.datetime.now().strftime('%Y%m%d-%H%M%S')
    with open(LOCK, 'w') as f:
        f.write(stem)
    prompt = BRIEF.format(reports=', '.join(reports), stem=stem, pyw=PYW)
    log('diagnosing %s -> crashes/fixes/%s.*' % (', '.join(reports), stem))
    try:
        # (no hooks: the autobuild Stop hook would build + warm shaders after every turn -- under the player's game)
        settings = os.path.join(FIXES, '.settings.json')
        with open(settings, 'w') as f:
            f.write('{"disableAllHooks": true}')
        # (the long-lived key from `claude setup-token`, given to this session only -- the user's own sign-in is untouched)
        env = dict(os.environ)
        tok = os.path.join(DST, 'crash-watch-token.txt')   # (crashes/ is gitignored: never pushed)
        if os.path.exists(tok):
            with open(tok, encoding='utf-8-sig') as f:
                key = f.read().strip()
            if key:
                env['CLAUDE_CODE_OAUTH_TOKEN'] = key
        with open(os.path.join(FIXES, stem + '.log'), 'w', encoding='utf-8') as out:
            subprocess.run([exe, '-p', prompt, '--settings', settings,
                            '--permission-mode', 'acceptEdits', '--add-dir', r'C:\voxelbit',
                            # (Write only for its own files -- the brief; Edit taken away so the tree is out of reach)
                            '--allowedTools', 'Read,Grep,Glob,Write,Bash,PowerShell'],
                           cwd=PROJECT, env=env, stdout=out, stderr=subprocess.STDOUT, creationflags=NOWIN, timeout=2 * 3600)
        log('diagnosis %s done' % stem)
    except Exception as e:
        log('diagnosis %s failed: %r' % (stem, e))
        toast('voxelbit crash: diagnosis failed', 'see crashes/fixes/%s.log' % stem)
    finally:
        try:
            os.remove(LOCK)
        except OSError:
            pass


def main():
    if '--toast' in sys.argv:
        toast('voxelbit crash report', 'test notification -- the crash watch is working')
        return
    if '--say' in sys.argv:
        i = sys.argv.index('--say')
        args = sys.argv[i + 1:] + ['', '']
        toast(args[0] or 'voxelbit', args[1])
        return
    if '--diagnose' in sys.argv:
        diagnose(sys.argv[sys.argv.index('--diagnose') + 1:])
        return
    r = subprocess.run(SSH + ['ls -1 %s' % SRC], capture_output=True, text=True, creationflags=NOWIN, timeout=120)
    if r.returncode:
        log('ssh failed: ' + r.stderr.strip()[:200])
        return
    os.makedirs(DST, exist_ok=True)
    remote = sorted(n for n in r.stdout.split() if n.endswith('.txt'))
    new = [n for n in remote if not os.path.exists(os.path.join(DST, n))]
    got = []
    for n in new:
        r = subprocess.run(SSH + ['cat %s/%s' % (SRC, n)], capture_output=True, creationflags=NOWIN, timeout=120)
        if r.returncode:
            log('%s: could not read it' % n)
            continue
        with open(os.path.join(DST, n), 'wb') as f:
            f.write(r.stdout)
        gpu, what = summary(r.stdout.decode('utf-8', 'replace'))
        log('NEW %s  %s  %s' % (n, gpu, what))
        toast('voxelbit crash report -- %s' % gpu, (what or n)[:180])
        got.append(n)
    diagnose(got)


if __name__ == '__main__':
    try:
        main()
    except Exception as e:  # (never a window, never a traceback box: it is said in the log)
        log('watch failed: %r' % (e,))
