"""Robotic synth woman voice: SAPI Zira -> channel vocoder over a supersaw chord.

Usage:  py -3.13 robot_voice.py "Welcome to VoxelBit" out.wav [--root 220]
"""
import subprocess, sys, os, tempfile, argparse
import numpy as np
from scipy.io import wavfile
from scipy.signal import butter, sosfilt, sosfiltfilt

SR = 44100

def speak(text, path, rate=-1):
    ps = (
        "Add-Type -AssemblyName System.Speech;"
        "$s=New-Object System.Speech.Synthesis.SpeechSynthesizer;"
        "$s.SelectVoice('Microsoft Zira Desktop');"
        f"$s.Rate={rate};"
        "$f=New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo(44100,"
        "[System.Speech.AudioFormat.AudioBitsPerSample]::Sixteen,"
        "[System.Speech.AudioFormat.AudioChannel]::Mono);"
        f"$s.SetOutputToWaveFile('{path}',$f);"
        f"$s.Speak('{text.replace(chr(39), chr(39)*2)}');$s.Dispose()"
    )
    subprocess.run(["powershell", "-NoProfile", "-Command", ps], check=True)

def saw(freq, n, phase=0.0):
    t = np.arange(n) / SR
    p = (freq * t + phase) % 1.0
    return 2.0 * p - 1.0

def carrier(n, root):
    # Am-ish stacked chord, each voice a 3-saw supersaw, slight vibrato
    rng = np.random.default_rng(7)
    vib = 1.0 + 0.004 * np.sin(2 * np.pi * 5.2 * np.arange(n) / SR)
    out = np.zeros(n)
    for ratio, g in [(1.0, 1.0), (1.5, 0.6), (2.0, 0.7), (3.0, 0.25)]:
        for det in (-0.006, 0.0, 0.006):
            f = root * ratio * (1 + det)
            # integrate vibrato into phase
            ph = np.cumsum(f * vib) / SR + rng.random()
            out += g * (2.0 * (ph % 1.0) - 1.0)
    out += 0.08 * rng.standard_normal(n)  # breath for consonants
    return out / np.max(np.abs(out))

def bands(lo=90, hi=9000, count=28):
    edges = np.geomspace(lo, hi, count + 1)
    return list(zip(edges[:-1], edges[1:]))

def vocode(mod, car):
    env_lp = butter(2, 60, "low", fs=SR, output="sos")
    out = np.zeros_like(mod)
    for lo, hi in bands():
        sos = butter(4, [lo, hi], "band", fs=SR, output="sos")
        m = sosfilt(sos, mod)
        env = sosfiltfilt(env_lp, np.abs(m))
        env = np.maximum(env, 0)
        out += sosfilt(sos, car) * env
    return out

def bitcrush(x, bits=10, hold=2):
    x = np.repeat(x[::hold], hold)[: len(x)]
    q = 2 ** (bits - 1)
    return np.round(x * q) / q

def reverb(x, mix=0.18):
    y = x.copy()
    for d, g in [(0.029, 0.5), (0.037, 0.45), (0.051, 0.35), (0.083, 0.25), (0.13, 0.15)]:
        k = int(d * SR)
        y[k:] += g * x[:-k]
    return (1 - mix) * x + mix * y

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("text")
    ap.add_argument("out")
    ap.add_argument("--root", type=float, default=220.0, help="carrier root Hz (220 = A3)")
    a = ap.parse_args()

    tmp = os.path.join(tempfile.gettempdir(), "robot_voice_src.wav")
    speak(a.text, tmp)
    sr, x = wavfile.read(tmp)
    os.remove(tmp)
    x = x.astype(np.float64) / 32768.0
    if x.ndim > 1:
        x = x.mean(axis=1)
    pad = int(0.6 * SR)
    x = np.concatenate([np.zeros(int(0.1 * SR)), x, np.zeros(pad)])

    # pre-emphasis so the vocoder bands keep the consonants crisp
    x = np.append(x[0], x[1:] - 0.9 * x[:-1])

    car = carrier(len(x), a.root)
    v = vocode(x, car)
    v /= np.max(np.abs(v)) + 1e-9

    # sibilance back in (s / t / x in "voxelbit") from the source above 5 kHz
    hp = sosfilt(butter(4, 5000, "high", fs=SR, output="sos"), x)
    hp /= np.max(np.abs(hp)) + 1e-9
    y = v + 0.22 * hp

    y = bitcrush(y / np.max(np.abs(y)), bits=11, hold=2)
    y = sosfilt(butter(2, 11000, "low", fs=SR, output="sos"), y)
    y = reverb(y)
    y = y / np.max(np.abs(y)) * 0.89  # -1 dBFS
    wavfile.write(a.out, SR, (y * 32767).astype(np.int16))
    print("wrote", a.out, f"{len(y)/SR:.2f}s")

if __name__ == "__main__":
    main()
