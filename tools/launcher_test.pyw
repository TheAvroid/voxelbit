"""SEE THE LAUNCHER FOR YOURSELF (user 2026-10-26: "how can I see the launcher for myself") -- double-click
tools/launcher-test.lnk (pyw.exe runs this: NO console, ever -- user 2026-10-26: "completely hide the terminal 100
percent of the time"; a .bat always opened one).

    * a local stand-in for voxelbit.net/update/ (tools/launcher_testserver.py, 127.0.0.1:8765), in this process,
      serving what tools/publish_update.py last published (release-update/)
    * the launcher (updater/voxelbit.exe) as a player gets it -- no window of its own, the game's loading screen at
      once -- pointed at that server and at a TEST install in %TEMP%/voxelbit-launcher-test, never the real one, never
      the real shortcuts (--no-install)
    * the server gone when the launcher is done (it dies with this process)

--new-customer (tools/launcher-buy-test.lnk -- user 2026-10-26: "can you give me something to test the launcher with the
buy pop up"): the game the launcher starts is run as a NEW CUSTOMER (V2_LICENSE_FORCE=new, as the old tools/buy-test.bat
did -- the game inherits the launcher's environment): your saved key is not read or overwritten and the PC id is a
fresh one, so the buy panel comes up over the world. Buy opens the LIVE Stripe checkout -- a real card is really
charged (a 100%-off promotion code from the Stripe dashboard completes it for free).

The first time it downloads the whole game into the test folder under the loading screen (the bar is the download,
~half a minute from this disk, a tick on each voxel), then starts that copy, whose own loading screen takes over on
the same frame. After that it finds it up to date and goes straight into the game. To see "updating...": publish
something new (py -3 tools/publish_update.py) and open it again. Delete %TEMP%/voxelbit-launcher-test to start over.
"""
import ctypes
import os
import subprocess
import sys
import threading

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
LAUNCHER = os.path.join(ROOT, 'updater', 'voxelbit.exe')
PORT = 8765


def say(text):   # (no console to print to: a message box)
    ctypes.windll.user32.MessageBoxW(None, text, 'launcher test', 0x40)


def main():
    if not os.path.exists(LAUNCHER):
        return say('No updater\\voxelbit.exe -- build it with updater\\build.bat')
    if not os.path.exists(os.path.join(ROOT, 'release-update', 'manifest.json')):
        return say('Nothing published yet -- run  py -3 tools\\publish_update.py')
    import launcher_testserver as ts
    try:
        srv = ts.S(('127.0.0.1', PORT), ts.H)
    except OSError as e:
        return say('Port %d is busy (another launcher test still open?)\n\n%s' % (PORT, e))
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    env = dict(os.environ, VB_UPDATE_URL='http://127.0.0.1:%d/' % PORT,
               VB_INSTALL_DIR=os.path.join(os.environ.get('TEMP', ROOT), 'voxelbit-launcher-test'))
    if '--new-customer' in sys.argv[1:]:
        env['V2_LICENSE_FORCE'] = 'new'
    subprocess.run([LAUNCHER, '--no-install'], env=env)
    srv.shutdown()


if __name__ == '__main__':
    main()
