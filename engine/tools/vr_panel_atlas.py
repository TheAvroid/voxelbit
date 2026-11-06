# THE VR SHOWCASE'S FRONT PANEL (vr.bat): the page's LED panel (halo-pt.html panelFrame), every frame of a stretch of
# the gameplay footage, baked into one atlas the engine's trace shader reads (gPanelTex -- Trace.cs.slang panelGlow,
# which filters it, so the panel is a smooth image rather than hard cells that shimmer against the render).
# Same mapping as the page: the grid spans the glass x -0.97..0.97, y -0.31..0.31 (CW x CH cells), a squircle edge with
# a soft rim, the frame's u, v as the page lays them out. Each frame is first scaled down with Lanczos to exactly the
# cells it covers, so every cell is an average of its pixels, not one picked pixel.
# (2026-11-06: "its noisy/blurry still" -- now from the website's 1920x1000 / 60 fps bg17-60.mp4, the clip the page's
#  480x250 footage.mp4 was cut from; 400 x 128 cells, was 298 x 95.)
# Run: py -3 engine/tools/vr_panel_atlas.py C:/voxelbit/website/bg17-60.mp4 game/assets/vr_panel.png
#      (keep CW, CH, COLS and FPS in step with panelGlow's kPanelCw / kPanelCh and publishDeckVr's panelCols / frame rate)
import subprocess, sys
import numpy as np
from PIL import Image

FFMPEG = r"C:\Users\mrwbh\AppData\Local\Microsoft\WinGet\Packages\Gyan.FFmpeg_Microsoft.Winget.Source_8wekyb3d8bbwe\ffmpeg-8.1.2-full_build\bin\ffmpeg.exe"
src, out = sys.argv[1], sys.argv[2]
START, SECS, FPS, COLS = 55.0, 20.0, 15, 40
CW = 400
pitch = 1.94 / CW
CH = round(0.62 / pitch)
# the frame scaled so one pixel is one cell: x -0.86..0.86 is its whole width, y -0.25..0.25 is 0.557 of its height
W = round(1.72 / pitch)
H = round((0.5 / pitch) / (2 * 0.2785))
raw = subprocess.run([FFMPEG, "-v", "error", "-ss", str(START), "-t", str(SECS), "-i", src,
                      "-vf", f"fps={FPS},scale={W}:{H}:flags=lanczos", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"],
                     capture_output=True, check=True).stdout
frames = np.frombuffer(raw, np.uint8).reshape(-1, H, W, 3)
n = len(frames)
i = np.arange(CW)[None, :]
j = np.arange(CH)[:, None]
x = -0.97 + (i + 0.5) * pitch
y = 0.31 - (j + 0.5) * pitch
edge = (np.abs(x) / 0.86) ** 2.6 + (np.abs(y) / 0.25) ** 2.6
u = 0.5 + x / 0.86 * 0.5
v = 0.5 - y / 0.25 * 0.2785
px = np.clip(np.floor(u * W).astype(int), 0, W - 1) * np.ones_like(y, dtype=int)
py = np.clip(np.floor(v * H).astype(int), 0, H - 1) * np.ones_like(x, dtype=int)
rim = 1.0 - np.clip((edge - 0.7) / 0.3, 0.0, 1.0)
rim[edge > 1.0] = 0.0
rows = (n + COLS - 1) // COLS
atlas = np.zeros((rows * CH, COLS * CW, 3), np.uint8)
for k, f in enumerate(frames):
    led = (f[py, px].astype(np.float32) * rim[..., None]).astype(np.uint8)
    r, c = divmod(k, COLS)
    atlas[r * CH:(r + 1) * CH, c * CW:(c + 1) * CW] = led
Image.fromarray(atlas).save(out, optimize=True)
print(f"{n} frames at {FPS} fps from {W}x{H}, grid {CW} x {CH}, atlas {COLS} x {rows} = {atlas.shape[1]} x {atlas.shape[0]}")
