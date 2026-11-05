#!/usr/bin/env python3
"""play.py -- PLAY THE GAME ON A RENTED GPU (2026-11-04: "the rented vast machine should play just like the local").

The box runs the game headless with --remote-input (onstart.sh: PLAY=1). This is the other end, on the player's PC:
a window with the game's video (SRT, NVENC ultra-low-latency, decoded by ffmpeg) and its sound, and every key, click,
wheel and mouse movement sent back over TCP (the wire: engine/src/platform/remoteinput.h). When the game takes the
mouse (a click into it, as locally), the pointer is locked here too and the motion goes as relative mouse look; Esc in
the game frees it again. F12 frees it here whatever the game says.

    python3 play.py <host> [--video-port 9000] [--input-port 9001] [--key KEY] [--width 1600]
    python3 play.py <host> --test 20      (no window: scripted input, frames counted -- what the checks run)

Needs ffmpeg on the PATH. The first run makes a small virtual environment (~/.voxelbit-play) with glfw and PyOpenGL.
"""
import os, socket, struct, subprocess, sys, threading, time

ARGS = sys.argv[1:]
def opt(name, default=None):
    return ARGS[ARGS.index(name) + 1] if name in ARGS else default

HOST = next((a for a in ARGS if not a.startswith('--') and (ARGS.index(a) == 0 or not ARGS[ARGS.index(a) - 1].startswith('--'))), None)
if not HOST:
    print(__doc__)
    sys.exit(2)
VPORT = int(opt('--video-port', '9000'))
IPORT = int(opt('--input-port', '9001'))
KEY = (opt('--key', os.environ.get('V2_REMOTE_KEY', '')) or '').encode()[:32]
TEST = float(opt('--test', '0'))
LATENCY_MS = int(opt('--latency', '60'))   # SRT's resend window: what the line may need to recover a lost packet

# -- the libraries, in their own environment the first time (the system Python refuses pip) --------------------------
if not TEST:
    try:
        import glfw
        from OpenGL import GL
    except ImportError:
        venv = os.path.expanduser('~/.voxelbit-play')
        py = os.path.join(venv, 'Scripts' if os.name == 'nt' else 'bin', 'python')
        if sys.executable != py:
            if not os.path.exists(py):
                print('play: setting up', venv, '(glfw, PyOpenGL) ...')
                subprocess.check_call([sys.executable, '-m', 'venv', venv])
                subprocess.check_call([py, '-m', 'pip', 'install', '-q', 'glfw', 'PyOpenGL'])
            os.execv(py, [py] + sys.argv)
        raise

# -- the input channel: hello + key, then the welcome (the video's size and rate) ------------------------------------
KEY_DOWN, KEY_UP, MOUSE_REL, BTN_DOWN, BTN_UP, WHEEL, MOUSE_ABS, CHAR, HELLO, KEY_REPEAT = 1, 2, 3, 4, 5, 6, 7, 8, 9, 10
t0 = time.time()
while True:   # (the game opens its input port with its first frame, a minute or more into a cold start)
    try:
        sock = socket.create_connection((HOST, IPORT), timeout=20)
        sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        sock.sendall(struct.pack('<BBHii', 9, 0, 0, 0, 0) + KEY.ljust(32, b'\0'))   # (hello + key)
        b = b''
        while len(b) < 16:
            c = sock.recv(16 - len(b))
            if not c:
                raise ConnectionError('closed before the welcome (wrong key?)')
            b += c
        t, W, H, FPS = struct.unpack('<B3xiii', b)
        break
    except OSError as e:   # (refused, reset -- a game starting or stopping -- or closed: try again)
        if time.time() - t0 > float(opt('--wait', '600')):
            sys.exit('play: no game at %s:%d (%s)' % (HOST, IPORT, e))
        time.sleep(2)
send_lock = threading.Lock()
def send(t, code=0, a=0, b=0, flags=0):
    with send_lock:
        sock.sendall(struct.pack('<BBHii', t, flags & 0xFF, code & 0xFFFF, int(a), int(b)))
def recv16():
    b = b''
    while len(b) < 16:
        c = sock.recv(16 - len(b))
        if not c:
            raise ConnectionError('the game closed the input channel (wrong key?)')
        b += c
    return struct.unpack('<B3xiii', b)
sock.settimeout(None)
print('play: connected to %s -- the game sends %dx%d at %d fps' % (HOST, W, H, FPS), flush=True)

looking = [False]
def server_loop():
    try:
        while True:
            t, a, b, c = recv16()
            if t == 2:
                looking[0] = bool(a)
    except Exception:
        pass
threading.Thread(target=server_loop, daemon=True).start()

# -- the video (and sound): ffmpeg decodes the SRT stream; the newest frame wins ---------------------------------------
url = 'srt://%s:%d?mode=caller&latency=%d&transtype=live' % (HOST, VPORT, LATENCY_MS * 1000)
cmd = ['ffmpeg', '-hide_banner', '-loglevel', 'error', '-fflags', 'nobuffer', '-flags', 'low_delay', '-probesize', '32768',
       '-analyzeduration', '0', '-i', url,
       '-map', '0:v:0', '-fps_mode', 'passthrough', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-vf', 'scale=%d:%d' % (W, H), 'pipe:1']
if not TEST and sys.platform.startswith('linux') and '--no-sound' not in ARGS:
    cmd += ['-map', '0:a:0?', '-f', 'pulse', '-buffer_duration', '40', 'voxelbit']
ff = None
FRAME = W * H * 3
latest = [None]
frames = [0]
first_at = [None]
t_start = time.time()
def video_loop():
    # ffmpeg, again if the stream is not up yet or drops (the game's encoder listens only once it runs, and starts
    # again after a drop)
    global ff
    buf = bytearray(FRAME)
    view = memoryview(buf)
    while True:
        ff = subprocess.Popen(cmd, stdout=subprocess.PIPE, bufsize=0)
        while True:
            got = 0
            while got < FRAME:
                n = ff.stdout.readinto(view[got:])
                if not n:
                    break
                got += n
            if got < FRAME:
                break
            latest[0] = bytes(buf)
            frames[0] += 1
            if first_at[0] is None:
                first_at[0] = time.time()
        ff.wait()
        if stopping[0]:
            return
        time.sleep(0.5)
stopping = [False]
threading.Thread(target=video_loop, daemon=True).start()

# -- THE TEST: no window -- a click into the game, W held, a turn, then a count of what came back ----------------------
if TEST:
    time.sleep(2.0)
    send(MOUSE_ABS, 0, 32767, 32767)
    send(BTN_DOWN, 0); time.sleep(0.05); send(BTN_UP, 0)          # the click that takes the mouse
    time.sleep(1.0)
    print('play: the game says the mouse is %s' % ('taken (looking)' if looking[0] else 'free'), flush=True)
    send(KEY_DOWN, ord('W'))                                       # walk
    for _ in range(40):                                            # ...and turn right, 600 px over 2 s
        send(MOUSE_REL, 0, 15, 0)
        time.sleep(0.05)
    send(KEY_UP, ord('W'))
    while time.time() - t_start < TEST:
        time.sleep(0.25)
    dt = time.time() - (first_at[0] or time.time())
    print('play: %d frames in %.1f s after the first (%.1f a second; the game sends %d); first frame %.2f s after start'
          % (frames[0], dt, frames[0] / dt if dt > 0 else 0, FPS, (first_at[0] or t_start) - t_start), flush=True)
    stopping[0] = True
    if ff: ff.kill()
    sock.close()
    sys.exit(0 if frames[0] > 0 else 1)

# -- THE WINDOW ----------------------------------------------------------------------------------------------------
if not glfw.init():
    sys.exit('play: no GLFW')
ww = int(opt('--width', '1600'))
win = glfw.create_window(ww, int(ww * H / W), 'voxelbit (remote: %s)' % HOST, None, None)
glfw.make_context_current(win)
glfw.swap_interval(1)
tex = GL.glGenTextures(1)
GL.glBindTexture(GL.GL_TEXTURE_2D, tex)
GL.glTexParameteri(GL.GL_TEXTURE_2D, GL.GL_TEXTURE_MIN_FILTER, GL.GL_LINEAR)
GL.glTexParameteri(GL.GL_TEXTURE_2D, GL.GL_TEXTURE_MAG_FILTER, GL.GL_LINEAR)
GL.glPixelStorei(GL.GL_UNPACK_ALIGNMENT, 1)
GL.glTexImage2D(GL.GL_TEXTURE_2D, 0, GL.GL_RGB8, W, H, 0, GL.GL_RGB, GL.GL_UNSIGNED_BYTE, None)
GL.glEnable(GL.GL_TEXTURE_2D)

local_free = [False]   # F12: the pointer back here whatever the game says
locked = [False]
last = [None]
rect = [0, 0, 1, 1]    # where the picture is in the window (letterboxed)

def on_key(w, key, scancode, action, mods):
    if key == glfw.KEY_F12 and action == glfw.PRESS:
        local_free[0] = not local_free[0]
        return
    if key < 0:
        return
    send({glfw.PRESS: KEY_DOWN, glfw.RELEASE: KEY_UP, glfw.REPEAT: KEY_REPEAT}[action], key, flags=mods)
def on_char(w, cp):
    send(CHAR, 0, cp)
def on_button(w, button, action, mods):
    if local_free[0] and action == glfw.PRESS:
        local_free[0] = False
    send(BTN_DOWN if action == glfw.PRESS else BTN_UP, button, flags=mods)
def on_scroll(w, dx, dy):
    send(WHEEL, 0, dx * 100, dy * 100)
def on_cursor(w, x, y):
    if locked[0]:
        if last[0] is not None:
            dx, dy = x - last[0][0], y - last[0][1]
            if dx or dy:
                send(MOUSE_REL, 0, round(dx), round(dy))
        last[0] = (x, y)
    else:
        fx = (x - rect[0]) / max(1, rect[2]); fy = (y - rect[1]) / max(1, rect[3])
        send(MOUSE_ABS, 0, min(max(fx, 0), 1) * 65535, min(max(fy, 0), 1) * 65535)
glfw.set_key_callback(win, on_key)
glfw.set_char_callback(win, on_char)
glfw.set_mouse_button_callback(win, on_button)
glfw.set_scroll_callback(win, on_scroll)
glfw.set_cursor_pos_callback(win, on_cursor)

shown = None
while not glfw.window_should_close(win):
    want = looking[0] and not local_free[0] and glfw.get_window_attrib(win, glfw.FOCUSED)
    if want != locked[0]:
        locked[0] = want
        last[0] = None
        glfw.set_input_mode(win, glfw.CURSOR, glfw.CURSOR_DISABLED if want else glfw.CURSOR_NORMAL)
        if want and glfw.raw_mouse_motion_supported():
            glfw.set_input_mode(win, glfw.RAW_MOUSE_MOTION, glfw.TRUE)
    f = latest[0]
    if f is not None and f is not shown:
        GL.glTexSubImage2D(GL.GL_TEXTURE_2D, 0, 0, 0, W, H, GL.GL_RGB, GL.GL_UNSIGNED_BYTE, f)
        shown = f
    fw, fh = glfw.get_framebuffer_size(win)
    s = min(fw / W, fh / H)
    pw, ph = W * s, H * s
    cw, ch = glfw.get_window_size(win)
    k = cw / max(1, fw)
    rect[:] = [(fw - pw) / 2 * k, (fh - ph) / 2 * k, pw * k, ph * k]
    GL.glViewport(int((fw - pw) / 2), int((fh - ph) / 2), int(pw), int(ph))
    GL.glClearColor(0, 0, 0, 1)
    GL.glClear(GL.GL_COLOR_BUFFER_BIT)
    GL.glBegin(GL.GL_QUADS)
    for u, v, x, y in ((0, 1, -1, -1), (1, 1, 1, -1), (1, 0, 1, 1), (0, 0, -1, 1)):
        GL.glTexCoord2f(u, v); GL.glVertex2f(x, y)
    GL.glEnd()
    glfw.swap_buffers(win)
    glfw.poll_events()
stopping[0] = True
if ff: ff.kill()
sock.close()
glfw.terminate()
