#!/usr/bin/env python3
"""Generates the game's sound effects (game/audio/*.wav). All sounds are synthesised here
from noise and sine waves: no recordings, no downloads. Deterministic (fixed seed per sound).

    python3 tools/make_sfx.py    (needs numpy)
"""

import struct
import wave
from pathlib import Path

import numpy as np

RATE = 22050
SEED = 1307
OUT = Path(__file__).resolve().parent.parent / "game" / "audio"


def times(seconds):
    return np.arange(int(round(seconds * RATE))) / RATE


def noise(rng, n, lo=0.0, hi=RATE / 2, tilt=0.0):
    """Band-limited noise, peak 1. Built in the frequency domain, so it loops seamlessly.
    tilt > 0 makes it darker (amplitude ~ 1/f^tilt)."""
    f = np.fft.rfftfreq(n, 1.0 / RATE)
    amp = ((f >= lo) & (f <= hi)).astype(float)
    amp[1:] /= (f[1:] / max(lo, 20.0)) ** tilt
    amp[0] = 0.0
    x = np.fft.irfft(amp * np.exp(2j * np.pi * rng.random(f.size)), n)
    return x / np.max(np.abs(x))


def decay(t, tau, attack=0.002):
    return np.minimum(t / attack, 1.0) * np.exp(-t / tau)


def sweep(t, f0, f1, tau):
    """Sine whose pitch falls from f0 to f1."""
    phase = f1 * t + (f0 - f1) * tau * (1.0 - np.exp(-t / tau))
    return np.sin(2 * np.pi * phase)


def add(dst, src, at):
    i = int(at * RATE)
    n = min(src.size, dst.size - i)
    if n > 0:
        dst[i:i + n] += src[:n]


def gun_25(rng):
    """Gatling burst: 30 rounds in 0.55 s, heard as one "brrrt"."""
    out = np.zeros(times(0.95).size)
    t = times(0.09)
    for i in range(30):
        shot = (0.8 * noise(rng, t.size, 150, 4500, 0.4) * decay(t, 0.012, 0.0005)
                + 0.9 * sweep(t, 220, 90, 0.02) * decay(t, 0.02, 0.0005))
        add(out, shot * rng.uniform(0.8, 1.0), i * 0.0185 + rng.uniform(0, 0.0015))
    t = times(0.95)
    out += 0.35 * noise(rng, t.size, 60, 700, 0.7) * np.where(t < 0.55, 1.0, np.exp(-(t - 0.55) / 0.11))
    return out


def gun_40(rng):
    """Bofors: a dry thump with a breech clank."""
    t = times(0.8)
    out = (1.0 * sweep(t, 190, 55, 0.05) * decay(t, 0.12)
           + 0.7 * noise(rng, t.size, 80, 5000, 0.6) * decay(t, 0.035, 0.001)
           + 0.3 * noise(rng, t.size, 40, 500, 0.8) * decay(t, 0.22))
    c = times(0.2)
    clank = sum(np.sin(2 * np.pi * f * c) for f in (740.0, 1130.0, 1690.0)) * decay(c, 0.03)
    add(out, 0.08 * clank, 0.16)
    return out


def gun_105(rng):
    """Howitzer: hard crack, deep boom, long rolling tail."""
    t = times(2.8)
    roll = 1.0 + 0.35 * noise(rng, t.size, 2, 9)
    return (1.2 * sweep(t, 110, 32, 0.12) * decay(t, 0.45, 0.004)
            + 0.9 * noise(rng, t.size, 60, 6000, 0.7) * decay(t, 0.07, 0.001)
            + 0.8 * noise(rng, t.size, 25, 350, 0.9) * decay(t, 0.75, 0.02) * roll)


def impact_25(rng):
    """Sparkle of small shells landing over half a second."""
    out = np.zeros(times(0.8).size)
    t = times(0.14)
    for _ in range(18):
        hit = (noise(rng, t.size, 200, 3500, 0.5) * decay(t, 0.022, 0.001)
               + 0.6 * sweep(t, 160, 70, 0.02) * decay(t, 0.035))
        add(out, hit * rng.uniform(0.4, 1.0), rng.uniform(0.0, 0.55))
    return out


def impact_40(rng):
    t = times(1.1)
    return (0.9 * sweep(t, 130, 42, 0.07) * decay(t, 0.18, 0.003)
            + 0.8 * noise(rng, t.size, 70, 3000, 0.7) * decay(t, 0.09, 0.002)
            + 0.4 * noise(rng, t.size, 40, 400, 0.9) * decay(t, 0.35, 0.02))


def impact_105(rng):
    """Big explosion with falling debris and a long rumble."""
    t = times(3.0)
    out = (1.1 * sweep(t, 85, 28, 0.15) * decay(t, 0.55, 0.006)
           + 0.9 * noise(rng, t.size, 40, 2500, 0.8) * decay(t, 0.22, 0.003)
           + 0.8 * noise(rng, t.size, 22, 220, 0.8) * decay(t, 0.9, 0.04)
           * (1.0 + 0.4 * noise(rng, t.size, 2, 8)))
    d = times(0.05)
    for _ in range(25):
        grain = noise(rng, d.size, 600, 3000) * decay(d, 0.008, 0.001)
        add(out, grain * rng.uniform(0.04, 0.14), rng.uniform(0.25, 1.4))
    return out


def click(rng):
    """Optics detent."""
    t = times(0.06)
    return (noise(rng, t.size, 1500, 7000) * decay(t, 0.004, 0.0005)
            + 0.6 * np.sin(2 * np.pi * 2100 * t) * decay(t, 0.008, 0.0005))


def engine(rng):
    """Four turboprops, seamless 4 s loop. Every frequency is a multiple of 1/4 Hz (and the
    noise is periodic), so the end meets the start. Slight detune gives the slow beating."""
    seconds = 4.0
    t = times(seconds)
    out = np.zeros(t.size)
    for blade_hz in (68.0, 68.25, 67.5, 68.75):
        for k, amp in enumerate((1.0, 0.7, 0.4, 0.25, 0.15, 0.08), start=1):
            out += amp * np.sin(2 * np.pi * blade_hz * k * t + rng.uniform(0, 2 * np.pi))
    out /= np.max(np.abs(out))
    throb = 1.0 + 0.12 * np.sin(2 * np.pi * 17.0 * t)
    return (out * throb
            + 0.45 * noise(rng, t.size, 40, 900, 0.8)
            + 0.08 * noise(rng, t.size, 900, 4000, 0.3)
            + 0.025 * np.sin(2 * np.pi * 1850.0 * t))


# name -> (generator, peak, loops). Peaks set the mix between the sounds.
SOUNDS = {
    "gun_25": (gun_25, 0.75, False),
    "gun_40": (gun_40, 0.85, False),
    "gun_105": (gun_105, 0.95, False),
    "impact_25": (impact_25, 0.6, False),
    "impact_40": (impact_40, 0.75, False),
    "impact_105": (impact_105, 0.95, False),
    "click": (click, 0.4, False),
    "engine": (engine, 0.5, True),
}


def write(path, samples, loops):
    pcm = np.round(samples * 32767).astype("<i2")
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(pcm.tobytes())
    if not loops:
        return
    # `wave` cannot write loop points: append a "smpl" chunk (one forward loop over the
    # whole file) and fix the RIFF size. Godot's WAV importer picks it up.
    smpl = struct.pack("<9I", 0, 0, 10**9 // RATE, 60, 0, 0, 0, 1, 0)
    smpl += struct.pack("<6I", 0, 0, 0, pcm.size - 1, 0, 0)
    data = bytearray(path.read_bytes())
    data += b"smpl" + struct.pack("<I", len(smpl)) + smpl
    data[4:8] = struct.pack("<I", len(data) - 8)
    path.write_bytes(data)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    for i, (name, (make, peak, loops)) in enumerate(SOUNDS.items()):
        x = make(np.random.default_rng(SEED + i))
        if not loops:  # short fade-out: a cut tail clicks
            fade = min(int(0.02 * RATE), x.size // 4)
            x[-fade:] *= np.linspace(1.0, 0.0, fade)
        x *= peak / np.max(np.abs(x))
        write(OUT / f"{name}.wav", x, loops)
        rms = 20 * np.log10(np.sqrt(np.mean(x**2)))
        print(f"{name:11s} {x.size / RATE:5.2f} s  peak {peak:.2f}  rms {rms:6.1f} dBFS")


if __name__ == "__main__":
    main()
