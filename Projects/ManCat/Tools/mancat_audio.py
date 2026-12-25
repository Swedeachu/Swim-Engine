"""Man Cat's sounds and music, synthesised from scratch (numpy + scipy, no samples).

Writes Assets/Audio/ManCat/*.wav: 48 kHz, 16-bit. Effects are mono; the loops (rain, city,
wind, glide, the arena beds and both pieces of music) are stereo and seamless: everything
rendered past the loop point (reverb tails, ringing notes) is folded back onto the start.

The music is original: a slow, dark orchestral piece in D minor for the city at night, and
a driving 140 bpm fight score (string ostinato, taiko and brass) for the brawls.

    python scripts/audio/mancat_audio.py            (everything)
    python scripts/audio/mancat_audio.py punch zap  (only names starting with these)
"""

import os
import sys

import numpy as np
from scipy import signal
from scipy.io import wavfile

RATE = 48000
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "Assets", "Audio", "ManCat")
rng = np.random.default_rng(1977)


# --- Building blocks ------------------------------------------------------------------------------

def t_axis(seconds):
    return np.arange(int(seconds * RATE)) / RATE


def noise(seconds):
    return rng.standard_normal(int(seconds * RATE))


def brown(seconds):
    n = np.cumsum(noise(seconds))
    n = signal.sosfilt(signal.butter(1, 20, "hp", fs=RATE, output="sos"), n)
    return n / (np.abs(n).max() + 1e-9)


def pink(seconds):
    white = noise(seconds)
    b = [0.049922035, -0.095993537, 0.050612699, -0.004408786]
    a = [1, -2.494956002, 2.017265875, -0.522189400]
    return signal.lfilter(b, a, white) * 4.0


def bp(x, lo, hi, order=2):
    hi = min(hi, RATE * 0.49)
    return signal.sosfilt(signal.butter(order, [lo, hi], "bandpass", fs=RATE, output="sos"), x)


def lp(x, f, order=2):
    return signal.sosfilt(signal.butter(order, min(f, RATE * 0.49), "low", fs=RATE, output="sos"), x)


def hp(x, f, order=2):
    return signal.sosfilt(signal.butter(order, f, "high", fs=RATE, output="sos"), x)


def sweep_bp(x, f0, f1, q=4.0, curve=1.0, steps=64):
    """A band-pass whose centre glides from f0 to f1 (block-wise, crossfaded)."""
    out = np.zeros_like(x)
    n = len(x)
    block = max(1, n // steps)
    window = np.hanning(block * 2)

    for i in range(0, n, block):
        frac = (i / max(1, n - 1)) ** curve
        fc = f0 * (f1 / f0) ** frac
        lo = max(20.0, fc / (1 + 1 / q))
        hi = min(RATE * 0.45, fc * (1 + 1 / q))
        a = max(0, i - block // 2)
        b = min(n, i + block + block // 2)
        seg = bp(x[a:b], lo, hi)
        w = np.hanning(len(seg)) if len(seg) > 2 else np.ones(len(seg))
        out[a:b] += seg * w

    return out * 1.0


def env_adsr(n, a, d, s, r, total=None):
    a, d, r = int(a * RATE), int(d * RATE), int(r * RATE)
    total = n if total is None else total
    e = np.zeros(total)
    sustain = max(0, n - a - d)
    curve = np.concatenate([np.linspace(0, 1, max(a, 1)), np.linspace(1, s, max(d, 1)), np.full(sustain, s)])[:n]
    e[: len(curve)] = curve
    tail = np.linspace(curve[-1] if len(curve) else 0, 0, max(r, 1))
    e[len(curve): len(curve) + len(tail)] = tail[: max(0, total - len(curve))]
    return e


def exp_env(seconds, decay, attack=0.002):
    t = t_axis(seconds)
    e = np.exp(-t / decay)
    a = int(attack * RATE)
    if a > 1:
        e[:a] *= np.linspace(0, 1, a)
    return e


def sine_glide(seconds, f0, f1, curve=3.0):
    t = t_axis(seconds)
    f = f1 + (f0 - f1) * np.exp(-t * curve / max(seconds, 1e-3))
    return np.sin(2 * np.pi * np.cumsum(f) / RATE)


def saw(freq, seconds, detune=0.0, phase=None):
    t = t_axis(seconds)
    f = freq * (1 + detune)
    p = rng.random() if phase is None else phase
    return 2 * ((t * f + p) % 1.0) - 1


def soft(x, drive=1.5):
    return np.tanh(x * drive) / np.tanh(drive)


def pad_to(x, n):
    return np.pad(x, (0, max(0, n - len(x))))[:n]


def mix(*parts):
    n = max(len(p) for p in parts)
    out = np.zeros(n)
    for p in parts:
        out[: len(p)] += p
    return out


def at(x, seconds, total):
    out = np.zeros(total)
    i = int(seconds * RATE)
    if i < total:
        out[i: i + len(x)] = x[: total - i]
    return out


def reverb_ir(seconds, decay, bright=6000.0, stereo=True):
    n = int(seconds * RATE)
    t = np.arange(n) / RATE
    chans = []
    for _ in range(2 if stereo else 1):
        ir = rng.standard_normal(n) * np.exp(-t / decay)
        ir = lp(ir, bright, 1)
        ir[: int(0.012 * RATE)] *= np.linspace(0, 1, int(0.012 * RATE))
        chans.append(ir / np.sqrt(np.sum(ir ** 2)))
    return chans


def reverb(x, seconds=2.0, decay=0.6, wet=0.3, bright=6000.0):
    """Mono in, stereo out (two decorrelated tails)."""
    irs = reverb_ir(seconds, decay, bright)
    out = []
    for ir in irs:
        w = signal.fftconvolve(x, ir)[: len(x) + len(ir)]
        dry = pad_to(x, len(w))
        out.append(dry * (1 - wet) + w * wet)
    return np.stack(out, axis=1)


def normalize(x, peak_db=-1.0):
    peak = np.abs(x).max() + 1e-12
    return x * (10 ** (peak_db / 20) / peak)


def fade(x, a=0.003, r=0.02):
    a, r = int(a * RATE), int(r * RATE)
    x = x.copy()
    if a > 1:
        x[:a] *= np.linspace(0, 1, a)[:, None] if x.ndim == 2 else np.linspace(0, 1, a)
    if r > 1:
        x[-r:] *= np.linspace(1, 0, r)[:, None] if x.ndim == 2 else np.linspace(1, 0, r)
    return x


def write(name, x, peak_db=-1.0, trim=True):
    if trim:
        # Trim silence at the end of one-shots.
        mono = np.abs(x) if x.ndim == 1 else np.abs(x).max(axis=1)
        idx = np.nonzero(mono > np.abs(mono).max() * 0.0015)[0]
        if len(idx):
            x = x[: min(len(x), idx[-1] + int(0.02 * RATE))]
        x = fade(x, 0.0005, 0.015)
    x = normalize(x, peak_db)
    data = np.clip(x * 32767, -32768, 32767).astype(np.int16)
    os.makedirs(OUT, exist_ok=True)
    wavfile.write(os.path.join(OUT, name + ".wav"), RATE, data)
    print("wrote", name, f"{len(x) / RATE:.2f}s", "stereo" if x.ndim == 2 else "mono")


def fold_loop(stereo, seconds):
    """Folds whatever runs past the loop point back onto the start (seamless)."""
    n = int(seconds * RATE)
    out = stereo[:n].copy()
    tail = stereo[n:]
    while len(tail):
        k = min(n, len(tail))
        out[:k] += tail[:k]
        tail = tail[k:]
    return out


def write_loop(name, stereo, seconds, peak_db=-2.0):
    x = fold_loop(stereo, seconds)
    write(name, x, peak_db, trim=False)


def write_bed(name, stereo, seconds, peak_db=-2.0):
    """Loops a continuous bed (noise, wind, rain) with an equal-power crossfade: the audio past
    the loop point fades into the start, so the seam continues the bed rather than doubling it."""
    n = int(seconds * RATE)
    extra = len(stereo) - n
    out = stereo[:n].copy()
    if extra > 0:
        f = min(extra, n // 2)
        ramp = np.linspace(0, np.pi / 2, f)[:, None]
        out[:f] = stereo[:f] * np.sin(ramp) + stereo[n: n + f] * np.cos(ramp)
    write(name, out, peak_db, trim=False)


def pan(x, position):
    """position -1 left .. +1 right, equal power."""
    a = (position + 1) * np.pi / 4
    return np.stack([x * np.cos(a), x * np.sin(a)], axis=1)


# --- Hits ---------------------------------------------------------------------------------------

def thump(seconds, f0, f1, decay):
    return sine_glide(seconds, f0, f1, 9.0) * exp_env(seconds, decay, 0.0008)


def punch(v, heavy=1.0):
    d = 0.35
    body = thump(d, 160 + 30 * v, 52 + 6 * v, 0.07 * heavy)
    smack = bp(noise(d), 380, 2600) * exp_env(d, 0.018)
    slap = hp(noise(d), 3500) * exp_env(d, 0.004)
    cloth = bp(noise(d), 900, 5000) * exp_env(d, 0.05) * 0.18
    x = body * 1.2 * heavy + smack * 0.8 + slap * 0.5 + cloth
    return soft(x, 2.2)


def crunch(seconds=0.3, density=60):
    """Bone and gristle: a burst of tiny clicks."""
    n = int(seconds * RATE)
    x = np.zeros(n)
    for _ in range(density):
        i = int(rng.random() ** 2 * n * 0.6)
        k = rng.integers(20, 160)
        x[i: i + k] += rng.standard_normal(min(k, n - i)) * np.exp(-np.arange(min(k, n - i)) / 25) * rng.uniform(0.3, 1)
    return bp(x, 800, 7000)


def whoosh(seconds, f0, f1, q=2.5, peak=0.55):
    n = noise(seconds)
    x = sweep_bp(n, f0, f1, q)
    t = t_axis(seconds)
    e = np.exp(-((t / seconds - peak) ** 2) / 0.05)
    return x * e


def metal_ring(seconds, base, partials=(1.0, 2.76, 5.40, 8.93), decay=0.25):
    t = t_axis(seconds)
    x = np.zeros_like(t)
    for i, p in enumerate(partials):
        x += np.sin(2 * np.pi * base * p * t + rng.random() * 6) * np.exp(-t / (decay / (1 + i * 0.6))) / (1 + i)
    return x


def wood_knock(seconds, f=420):
    t = t_axis(seconds)
    modes = [f, f * 2.3, f * 3.9]
    x = sum(np.sin(2 * np.pi * m * t) * np.exp(-t / (0.04 / (1 + j))) for j, m in enumerate(modes))
    return x + bp(noise(seconds), 300, 3000) * exp_env(seconds, 0.02)


def splash(seconds=0.6, size=1.0):
    n = int(seconds * RATE)
    x = hp(noise(seconds), 1200) * exp_env(seconds, 0.12 * size, 0.004)
    drops = np.zeros(n)
    for _ in range(int(40 * size)):
        i = int(rng.random() * n * 0.7)
        f = rng.uniform(1500, 5000)
        k = int(0.02 * RATE)
        tt = np.arange(min(k, n - i)) / RATE
        drops[i: i + len(tt)] += np.sin(2 * np.pi * (f + 6000 * tt) * tt) * np.exp(-tt / 0.006) * rng.uniform(0.2, 0.7)
    return x * 0.6 + drops * 0.5


def crackle(seconds, rate=400, sharp=1.0):
    """Electric crackle: random sharp impulses through a bright filter."""
    n = int(seconds * RATE)
    x = np.zeros(n)
    count = int(rate * seconds)
    for _ in range(count):
        i = rng.integers(0, n)
        k = rng.integers(8, 120)
        seg = rng.standard_normal(min(k, n - i)) * rng.uniform(0.2, 1.0)
        x[i: i + len(seg)] += seg * np.exp(-np.arange(len(seg)) / (10 * sharp))
    return hp(x, 1800)


def buzz(seconds, f=60.0, harm=24):
    t = t_axis(seconds)
    jitter = 1 + 0.03 * lp(noise(seconds), 30)
    ph = 2 * np.pi * np.cumsum(f * jitter) / RATE
    x = sum(np.sin(ph * h) / h ** 0.7 for h in range(1, harm))
    return x


def formant_voice(seconds, f0_curve, formants, breath=0.15):
    """A glottal pulse train shaped by formant band-passes (meows, grunts)."""
    t = t_axis(seconds)
    f0 = f0_curve(t)
    ph = np.cumsum(f0) / RATE
    pulses = (np.diff(np.floor(ph), prepend=0) > 0).astype(float)
    pulses = lp(pulses, 4000) + breath * noise(seconds) * 0.05
    out = np.zeros_like(t)
    for fc, bw, g in formants:
        fc_arr = fc(t) if callable(fc) else np.full_like(t, fc)
        # Formant glide: blockwise filter.
        block = 960
        for i in range(0, len(t), block):
            c = float(np.mean(fc_arr[i: i + block]))
            out[i: i + block] += bp(pulses[max(0, i - 400): i + block], max(60, c - bw / 2), c + bw / 2)[-len(t[i: i + block]):] * g
    return out


# --- The effects ----------------------------------------------------------------------------------

def sfx():
    for v in range(1, 5):
        write(f"punch_{v}", mix(punch(v, 1.0), crunch(0.2, 8) * 0.2))
        k = mix(punch(v + 2, 1.35), whoosh(0.35, 400, 1800, 3, 0.2) * 0.15)
        write(f"kick_{v}", soft(k * 1.1, 1.8))

    for v in range(1, 4):
        boom = thump(1.2, 90, 32, 0.25)
        crack = hp(noise(0.3), 2500) * exp_env(0.3, 0.008)
        # No ringing partial (it rang like a bell on every rhythm strike): a thicker crack.
        snapback = bp(noise(0.25), 1200, 5000) * exp_env(0.25, 0.03) * 0.35
        x = mix(punch(v + 1, 1.5) * 1.2, boom * 0.9, crack * 0.8, snapback, crunch(0.25, 40) * 0.5)
        write(f"crit_{v}", soft(x, 1.6))

        snap = mix(whoosh(0.18, 600, 3500, 3, 0.7) * 0.6, at(punch(v, 1.1), 0.12, int(0.6 * RATE)), at(crunch(0.25, 70) * 0.6, 0.14, int(0.6 * RATE)))
        write(f"counter_{v}", snap)

        bat = mix(whoosh(0.5, 180, 900, 2.2, 0.6) * 1.0)
        write(f"bat_swing_{v}", bat)
        write(f"bat_hit_{v}", soft(mix(wood_knock(0.5, 380 + 40 * v) * 0.9, punch(v, 1.2)), 1.8))
        write(f"block_{v}", mix(thump(0.3, 130, 70, 0.05) * 0.9, bp(noise(0.3), 400, 2500) * exp_env(0.3, 0.03) * 0.6, wood_knock(0.3, 600) * 0.25))
        cs = mix(wood_knock(0.6, 300 + 60 * v) * 0.9, crunch(0.6, 140) * 1.2, thump(0.5, 110, 50, 0.08) * 0.8)
        rattle = np.zeros(int(1.2 * RATE))
        for _ in range(16):
            rattle += at(wood_knock(0.15, rng.uniform(600, 1400)) * rng.uniform(0.05, 0.3), rng.uniform(0.15, 0.9), len(rattle))
        write(f"chair_smash_{v}", mix(cs, rattle))
        write(f"ice_shatter_{v}", ice_shatter(v))
        write(f"caterang_hit_{v}", mix(metal_ring(0.5, 1800 + 300 * v, decay=0.08) * 0.6, punch(v, 0.8) * 0.8))
        write(f"takedown_{v}", soft(mix(punch(v, 1.6) * 1.1, thump(1.4, 70, 28, 0.35), crunch(0.4, 120) * 0.9,
                                         hp(noise(0.2), 3000) * exp_env(0.2, 0.01) * 0.6), 1.7))
        write(f"zap_{v}", zap(v))
        write(f"knockout_{v}", knockout(v))
        write(f"gel_stick_{v}", gel_stick(v))
        write(f"gel_boom_{v}", gel_boom(v), -0.5)

    for v in range(1, 5):
        write(f"whoosh_{v}", whoosh(0.28 + 0.05 * v, 350 + 80 * v, 2400 + 300 * v, 2.5, 0.55))
        bf = mix(thump(0.6, 95, 40, 0.09) * 1.0, bp(noise(0.6), 200, 1500) * exp_env(0.6, 0.06) * 0.6, splash(0.6, 0.6) * 0.35,
                 at(thump(0.3, 120, 60, 0.03) * 0.4, 0.09, int(0.6 * RATE)))
        write(f"bodyfall_{v}", bf)
        write(f"grunt_{v}", grunt(v))
        step = mix(thump(0.25, 140, 80, 0.02) * 0.7, splash(0.25, 0.25) * 0.9)
        write(f"step_{v}", step)

    for v in range(1, 3):
        write(f"land_{v}", mix(thump(0.6, 110, 40, 0.1) * 1.0, splash(0.7, 1.0) * 0.8, bp(noise(0.5), 300, 2000) * exp_env(0.5, 0.05) * 0.4))
        write(f"meow_{v}", meow(v))

    for v in range(1, 4):
        write(f"cape_flap_{v}", cape_flap(v))
        write(f"thunder_{v}", thunder(v), -1.5)

    write("chair_throw", tumble(0.9))
    write("grapple_fire", grapple_fire())
    write("grapple_reel", grapple_reel())
    write("grapple_boost", grapple_boost())
    write("gel_arm", gel_arm())
    write("glide_open", glide_open())
    write("gust", gust())
    write("caterang", caterang())
    write("claw_fire", claw_fire())
    write("claw_yank", claw_yank())
    write("spray", spray())
    write("ice_burst", ice_burst())
    write("special", special())
    write("slowmo", slowmo())
    write("arena_clear", arena_clear())
    write("hiss", hiss())
    write("vision_on", vision(True))
    write("vision_off", vision(False))
    write("ui_tick", ui_tick())
    write("splash", mix(splash(1.2, 2.0), thump(0.6, 80, 40, 0.15)))
    write("stun", stun())
    write("alert", alert())


def ice_shatter(v):
    d = 1.0
    x = np.zeros(int(d * RATE))
    for _ in range(60):
        f = rng.uniform(2500, 9000)
        s = at(np.sin(2 * np.pi * f * t_axis(0.25)) * exp_env(0.25, rng.uniform(0.02, 0.09)), rng.random() ** 2 * 0.4, len(x))
        x += s * rng.uniform(0.1, 0.5)
    crack = hp(noise(d), 3000) * exp_env(d, 0.05)
    return mix(x, crack * 0.7, thump(0.4, 200, 90, 0.03) * 0.5)


def zap(v):
    d = 0.7 + 0.1 * v
    t = t_axis(d)
    e = np.exp(-t / (0.25 + 0.05 * v))
    e[: int(0.004 * RATE)] *= np.linspace(0, 1, int(0.004 * RATE))
    hum = buzz(d, 90 + 25 * v) * 0.35
    hum = bp(hum, 200, 6000)
    # The current stutters on and off.
    gate = (lp(noise(d), 25) > -0.3).astype(float)
    gate = lp(gate, 200)
    x = (hum * gate + crackle(d, 600, 0.8) * 1.4) * e
    snap = hp(noise(0.05), 4000) * exp_env(0.05, 0.004)
    return soft(mix(x, snap * 1.2), 2.0)


def grunt(v):
    d = 0.35 + 0.05 * v
    base = 95 + 15 * v
    voice = formant_voice(d, lambda t: base * (1.15 - 0.4 * t / d), [(520, 120, 1.0), (1150, 160, 0.6), (2500, 300, 0.25)], 0.6)
    return mix(voice * env_adsr(len(voice), 0.01, 0.08, 0.6, 0.15, len(voice)), bp(noise(d), 300, 3000) * exp_env(d, 0.1) * 0.05)


def meow(v):
    d = 0.7 + 0.1 * v
    peak = 0.35

    def f0(t):
        x = t / d
        return 520 + 260 * np.sin(np.pi * np.clip(x * 1.1, 0, 1)) - 120 * x + 10 * v

    def f1(t):
        x = t / d
        return 700 + 900 * np.sin(np.pi * np.clip(x / peak * 0.5, 0, 1))

    def f2(t):
        x = t / d
        return 1800 + 900 * np.sin(np.pi * np.clip(x / peak * 0.5, 0, 1))

    voice = formant_voice(d, f0, [(f1, 220, 1.0), (f2, 300, 0.7), (3600, 500, 0.25)], 0.4)
    e = env_adsr(len(voice), 0.06, 0.2, 0.8, 0.3, len(voice))
    return lp(voice * e, 6000)


def hiss():
    d = 1.0
    x = bp(noise(d), 2500, 9000) + bp(noise(d), 4500, 6500) * 0.8
    return x * env_adsr(len(x), 0.04, 0.2, 0.7, 0.4, len(x))


def cape_flap(v):
    d = 0.45 + 0.08 * v
    t = t_axis(d)
    rate = 16 + 6 * v
    am = 0.5 + 0.5 * np.sin(2 * np.pi * rate * t * (1 - 0.3 * t / d)) ** 3
    x = bp(noise(d), 500, 4200) * am
    snap = bp(noise(d), 1200, 6000) * exp_env(d, 0.01) * 1.4
    return mix(x * env_adsr(len(x), 0.01, 0.15, 0.6, 0.25, len(x)), snap, thump(d, 140, 60, 0.04) * 0.3)


def tumble(d):
    t = t_axis(d)
    am = 0.4 + 0.6 * np.abs(np.sin(2 * np.pi * 7 * t))
    return whoosh(d, 250, 1200, 2.0, 0.4) * am


def grapple_fire():
    # A short, soft pneumatic thump and the line hissing away: no whistle, no ratchet.
    d = 0.45
    n = int(d * RATE)
    thunk = mix(thump(0.22, 150, 60, 0.035) * 1.0, lp(noise(0.08), 1800) * exp_env(0.08, 0.01) * 0.5)
    t = t_axis(0.35)
    line = sweep_bp(noise(0.35), 1400, 600, 3, 1.0) * np.exp(-t / 0.1) * 0.35
    return lp(mix(thunk, at(line, 0.02, n)), 4000)


def grapple_reel():
    # The pull: a low rush of air, nothing tonal.
    d = 0.9
    t = t_axis(d)
    air = lp(pink(d), 700) * np.sin(np.pi * t / d) ** 2 * 0.5
    return air


def knockout(v):
    # A thug out cold: the finishing blow lands hard (a heavy punch with a bony crack on
    # it), a sub drop falls away under it, and the body slams and rattles down. No ring, no
    # tone: weight, so it reads over the fight score.
    d = 1.6
    n = int(d * RATE)
    blow = punch(v, 1.7) * 1.1
    crack = mix(hp(noise(0.08), 2600) * exp_env(0.08, 0.006) * 0.8, crunch(0.12, 140) * 0.35)
    drop = sine_glide(1.1, 78 - 5 * v, 26, 2.2) * exp_env(1.1, 0.42, 0.003) * 1.3
    slam = mix(thump(0.9, 85 - 6 * v, 30, 0.22) * 1.2, lp(noise(0.4), 900) * exp_env(0.4, 0.07) * 0.6)
    rattle = crunch(0.35, 50 + 20 * v) * 0.45
    return soft(mix(at(blow, 0.0, n), at(crack, 0.004, n), at(lp(drop, 220), 0.01, n), at(slam, 0.16, n), at(rattle, 0.2, n)), 1.7)


def gel_stick(v):
    # Explosive gel splatting onto the ground: a wet slap.
    d = 0.4
    t = t_axis(d)
    slap = lp(noise(d), 1400 + 200 * v) * np.exp(-t / 0.05) * 0.9
    squelch = bp(noise(d), 300, 900) * np.exp(-((t - 0.06) / 0.05) ** 2) * 0.5
    return slap + squelch


def gel_arm():
    # The detonator arming: two short rising beeps.
    n = int(0.3 * RATE)
    beep = lambda f: np.sin(2 * np.pi * f * t_axis(0.06)) * env_adsr(int(0.06 * RATE), 0.003, 0.01, 0.8, 0.02) * 0.4
    return mix(at(beep(1320), 0.0, n), at(beep(1760), 0.11, n))


def gel_boom(v):
    # The gel going off: a sharp crack, a deep blast and debris pattering down.
    d = 2.4
    n = int(d * RATE)
    crack = hp(noise(0.08), 1500) * exp_env(0.08, 0.006) * 1.4
    blast = mix(thump(1.6, 90, 22, 0.45) * 1.8, lp(brown(1.8), 500) * exp_env(1.8, 0.4) * 1.2)
    debris = np.zeros(n)
    for _ in range(26):
        debris += at(wood_knock(0.08, rng.uniform(500, 1800)) * rng.uniform(0.04, 0.18), rng.uniform(0.25, 1.6), n)
    return soft(reverb(mix(crack, blast, debris), 1.8, 0.7, 0.3)[:n], 1.8)


def grapple_boost():
    # The boost kicking in: a turbine spooling up fast, a deep percussive punch as it fires,
    # then the air ripping past.
    d = 1.6
    n = int(d * RATE)
    t = t_axis(0.45)
    spool_f = 300 * (12 ** (t / 0.45))
    spool = np.sin(2 * np.pi * np.cumsum(spool_f) / RATE) * (t / 0.45) ** 1.5 * 0.35
    spool += sweep_bp(noise(0.45), 400, 5000, 5, 1.5) * (t / 0.45) ** 2 * 0.8
    kick = mix(thump(0.8, 120, 30, 0.18) * 1.6, hp(noise(0.08), 1500) * exp_env(0.08, 0.01) * 1.0, crunch(0.2, 20) * 0.2)
    rush = whoosh(1.1, 300, 2200, 1.8, 0.25) * 1.1
    return soft(mix(spool, at(kick, 0.42, n), at(rush, 0.42, n)), 1.4)


def glide_open():
    # The cape snaps open into wings: a sharp crack of cloth and a heavy whoomp of air.
    d = 1.0
    crack = bp(noise(0.2), 900, 6000) * exp_env(0.2, 0.012) * 1.6
    flutter = cape_flap(2) * 0.6
    whoomp = mix(thump(0.6, 70, 38, 0.2) * 1.2, lp(noise(0.6), 400) * exp_env(0.6, 0.12) * 0.8)
    air = whoosh(0.9, 250, 900, 1.5, 0.3) * 0.6
    return mix(crack, at(whoomp, 0.02, int(d * RATE)), flutter, air)


def gust():
    d = 3.2
    t = t_axis(d)
    roar = lp(brown(d), 500) * 1.2
    howl = sweep_bp(noise(d), 300, 900, 10, 1.0) * 0.9 + sweep_bp(noise(d), 700, 1400, 12, 0.6) * 0.5
    e = np.sin(np.pi * np.clip(t / d, 0, 1)) ** 1.5
    return mix((roar + howl) * e, cape_flap(3) * 0.4)


def caterang():
    d = 0.8
    t = t_axis(d)
    am = 0.5 + 0.5 * np.sin(2 * np.pi * (35 + 25 * t) * t)
    spin = sweep_bp(noise(d), 1200, 3000, 4) * am
    launch = mix(bp(noise(0.06), 1500, 7000) * exp_env(0.06, 0.008), metal_ring(0.2, 2200, decay=0.03) * 0.3)
    return mix(launch, spin * np.exp(-t / 0.5) * 0.9)


def claw_fire():
    d = 0.6
    clack = mix(wood_knock(0.1, 1500) * 0.4, metal_ring(0.2, 1300, decay=0.04) * 0.6, thump(0.15, 260, 100, 0.03) * 0.8)
    zip_ = sweep_bp(noise(0.5), 2000, 7000, 6, 0.5) * exp_env(0.5, 0.25) * 0.8
    return mix(clack, at(zip_, 0.02, int(d * RATE)))


def claw_yank():
    d = 0.8
    t = t_axis(0.5)
    twang = np.sin(2 * np.pi * (220 + 30 * np.exp(-t * 20)) * t) * np.exp(-t / 0.12) * 0.6
    twang += np.sin(2 * np.pi * 440 * t) * np.exp(-t / 0.08) * 0.3
    pull = whoosh(0.6, 200, 1400, 2, 0.5) * 1.0
    return mix(twang, at(pull, 0.03, int(d * RATE)), at(thump(0.3, 120, 60, 0.05) * 0.6, 0.0, int(d * RATE)))


def spray():
    d = 1.6
    burst = hp(noise(d), 1500) * env_adsr(int(d * RATE), 0.01, 0.2, 0.55, 0.9, int(d * RATE))
    puff = lp(noise(0.4), 600) * exp_env(0.4, 0.1)
    click = metal_ring(0.1, 3000, decay=0.02) * 0.4
    return mix(click, at(burst * 0.8 + bp(noise(d), 3000, 7000) * 0.2 * burst, 0.03, int(d * RATE)), at(puff, 0.03, int(d * RATE)))


def ice_burst():
    d = 1.6
    pop = mix(thump(0.4, 180, 60, 0.06) * 1.0, hp(noise(0.1), 2000) * exp_env(0.1, 0.01))
    frost = hp(noise(d), 4000) * exp_env(d, 0.4) * 0.5
    crystals = ice_shatter(2) * 0.6
    t = t_axis(d)
    shimmer = sum(np.sin(2 * np.pi * f * t) * np.exp(-t / 0.6) for f in (2349, 3136, 3951)) * 0.05
    return mix(pop, frost, crystals, shimmer)


def special():
    d = 2.4
    n = int(d * RATE)
    t = t_axis(0.8)
    riser = sweep_bp(noise(0.8), 200, 6000, 3, 1.4) * (t / 0.8) ** 2 * 0.9
    riser += np.sin(2 * np.pi * np.cumsum(80 * 6 ** (t / 0.8)) / RATE) * (t / 0.8) ** 2 * 0.3
    hit = mix(thump(1.6, 110, 26, 0.5) * 1.6, punch(3, 1.5), hp(noise(0.3), 2500) * exp_env(0.3, 0.02) * 0.5)
    x = mix(riser, at(hit, 0.8, n))
    return reverb(x, 2.5, 0.6, 0.25).mean(axis=1)


def slowmo():
    d = 1.6
    t = t_axis(d)
    drop = np.sin(2 * np.pi * np.cumsum(220 * np.exp(-t * 2.4) + 40) / RATE) * np.exp(-t / 0.8) * 0.6
    rev = sweep_bp(noise(0.6), 3000, 300, 3)[::-1] * np.linspace(0, 1, int(0.6 * RATE)) ** 2
    return mix(rev * 0.6, at(drop + lp(noise(d), 300) * np.exp(-t / 0.5) * 0.4, 0.5, int(2.2 * RATE)))


def brassy(freq, seconds, bright=1.0, attack=0.06):
    voices = sum(saw(freq, seconds, d) for d in (-0.004, 0.0, 0.005))
    t = t_axis(seconds)
    cutoff_env = 400 + 2600 * bright * np.minimum(1, t / max(attack * 2, 1e-3)) * np.exp(-t / (seconds * 0.9))
    out = np.zeros_like(voices)
    block = 1200
    for i in range(0, len(voices), block):
        out[i: i + block] = lp(voices[max(0, i - 2000): i + block], float(np.mean(cutoff_env[i: i + block])))[-len(voices[i: i + block]):]
    return out * env_adsr(len(out), attack, 0.2, 0.75, min(0.4, seconds * 0.4), len(out))


def note(name):
    names = {"C": -9, "C#": -8, "Db": -8, "D": -7, "D#": -6, "Eb": -6, "E": -5, "F": -4, "F#": -3, "Gb": -3, "G": -2, "G#": -1, "Ab": -1, "A": 0, "A#": 1,
             "Bb": 1, "B": 2}
    pitch, octave = name[:-1], int(name[-1])
    return 440.0 * 2 ** ((names[pitch] + (octave - 4) * 12) / 12)


def arena_clear():
    d = 4.0
    n = int(d * RATE)
    chord1 = sum(brassy(note(x), 1.4, 0.7, 0.08) for x in ("D3", "F3", "A3", "D4"))
    chord2 = sum(brassy(note(x), 2.6, 0.9, 0.1) for x in ("D3", "F#3", "A3", "D4", "A4"))
    timp = thump(1.5, 90, 55, 0.4)
    x = mix(chord1 * 0.25, at(chord2 * 0.25, 1.1, n), at(timp, 1.1, n) * 0.6, timp * 0.4)
    st = reverb(x, 3.0, 0.9, 0.35)
    return st.mean(axis=1)


def vision(on):
    d = 0.9
    t = t_axis(d)
    f = (400 * 4 ** (t / d)) if on else (1600 * 0.25 ** (t / d))
    tone = np.sin(2 * np.pi * np.cumsum(f) / RATE) * 0.3 + np.sin(2 * np.pi * np.cumsum(f * 1.5) / RATE) * 0.15
    shimmer = sweep_bp(noise(d), 2000 if on else 6000, 6000 if on else 2000, 8) * 0.4
    e = env_adsr(len(t), 0.02, 0.2, 0.6, 0.5, len(t))
    x = mix((tone + shimmer) * e, thump(0.4, 90, 45, 0.1) * (0.6 if on else 0.3))
    return reverb(x, 1.5, 0.4, 0.3).mean(axis=1)


def ui_tick():
    d = 0.12
    return mix(metal_ring(d, 2400, decay=0.015) * 0.6, hp(noise(d), 3000) * exp_env(d, 0.004) * 0.6)


def stun():
    d = 1.1
    t = t_axis(d)
    # The cape snaps round and the thug reels: cloth, air and a dull knock (no chime).
    knock = lp(thump(0.5, 120, 60, 0.1), 600) * 0.5
    return mix(cape_flap(2) * 0.8, whoosh(0.4, 500, 2500, 2.5, 0.4) * 0.6, at(knock, 0.08, int(1.3 * RATE)))


def alert():
    d = 2.2
    n = int(d * RATE)
    stab = sum(brassy(note(x), 1.4, 1.0, 0.03) for x in ("D2", "D3", "Eb3", "A3"))
    drum = mix(thump(1.0, 80, 40, 0.3), bp(noise(0.3), 100, 800) * exp_env(0.3, 0.05) * 0.4)
    x = mix(stab * 0.3, drum * 0.8)
    return reverb(x, 2.0, 0.6, 0.3).mean(axis=1)


def thunder(v):
    d = 7.0
    t = t_axis(d)
    rumble = lp(brown(d), 160 + 30 * v, 2) * 1.6
    crack = hp(noise(d), 800) * np.exp(-t / 0.15) * 0.6
    rolls = np.zeros_like(t)
    for _ in range(6 + v):
        c = rng.uniform(0.2, 4.5)
        rolls += np.exp(-((t - c) ** 2) / rng.uniform(0.05, 0.4)) * rng.uniform(0.3, 1.0)
    env = np.clip(np.exp(-t / 2.4) * (0.4 + rolls), 0, 2)
    env[: int(0.05 * RATE)] *= np.linspace(0, 1, int(0.05 * RATE))
    return lp(rumble * env + crack * (v % 2), 3000)


# --- Loops ----------------------------------------------------------------------------------------

def stereo_noise_bed(seconds, shape):
    return np.stack([shape(seconds), shape(seconds)], axis=1)


def rain_loop():
    d = 30.0
    pad = d + 1.0
    hiss_l = bp(pink(pad), 800, 12000) * 0.25
    hiss_r = bp(pink(pad), 800, 12000) * 0.25
    patter = np.zeros((int(pad * RATE), 2))
    for _ in range(int(pad * 220)):
        i = rng.integers(0, len(patter) - 400)
        f = rng.uniform(2000, 7000)
        k = 200
        tt = np.arange(k) / RATE
        drop = np.sin(2 * np.pi * f * tt) * np.exp(-tt / 0.0015) * rng.uniform(0.05, 0.4)
        p = rng.uniform(-1, 1)
        patter[i: i + k, 0] += drop * np.cos((p + 1) * np.pi / 4)
        patter[i: i + k, 1] += drop * np.sin((p + 1) * np.pi / 4)
    low = lp(brown(pad), 300) * 0.25
    bed = np.stack([hiss_l + low, hiss_r + low], axis=1) + patter
    write_bed("rain_loop", bed, d, -4.0)


def city_loop():
    d = 40.0
    pad = d + 2.0
    n = int(pad * RATE)
    traffic = np.stack([lp(brown(pad), 220) * 0.6, lp(brown(pad), 220) * 0.6], axis=1)
    hum = np.sin(2 * np.pi * 50 * t_axis(pad)) * 0.02 + np.sin(2 * np.pi * 100 * t_axis(pad)) * 0.01
    bed = traffic + hum[:, None]
    # A distant siren wailing once, far off.
    sd = 9.0
    t = t_axis(sd)
    siren = np.sin(2 * np.pi * np.cumsum(700 + 220 * np.sin(2 * np.pi * 0.35 * t)) / RATE)
    siren = lp(siren * np.sin(np.pi * t / sd) ** 2 * 0.08, 1800)
    bed += pan(at(siren, 11.0, n), -0.6)
    # Far car horns, a dog, a door.
    for c in (4.0, 23.0, 31.0):
        horn = lp(sum(saw(f, 0.5) for f in (392, 466)) * env_adsr(int(0.5 * RATE), 0.02, 0.1, 0.8, 0.2), 1500) * 0.03
        bed += pan(at(horn, c, n), rng.uniform(-0.8, 0.8))
    write_bed("city_loop", reverb(bed.mean(axis=1), 2.5, 0.8, 0.4)[: n] * 0.7 + bed * 0.3, d, -6.0)


def wind_loop():
    d = 24.0
    pad = d + 1.0
    t = t_axis(pad)
    swell = 0.6 + 0.4 * np.sin(2 * np.pi * t / 8.0) * np.sin(2 * np.pi * t / 5.3)
    left = (lp(brown(pad), 600) + sweep_bp(noise(pad), 300, 700, 12, 1.0) * 0.4) * swell
    right = (lp(brown(pad), 600) + sweep_bp(noise(pad), 700, 300, 12, 1.0) * 0.4) * swell
    write_bed("wind_loop", np.stack([left, right], axis=1), d, -5.0)


def slow_drift(seconds, rate, depth, seed_shift=0.0):
    """A smooth random wander around 1 (no audible period): low-passed noise."""
    n = lp(noise(seconds + 1.0), rate, 2)[: int(seconds * RATE)]
    n = n / (np.abs(n).max() + 1e-9)
    return 1.0 + depth * n


def glide_loop():
    # Air rushing past at speed, like wind round a helmet: a deep, soft body, a broad smooth
    # rush (no swept band, no tone, nothing that phases or beats), a breath of air on top,
    # all drifting in slow natural gusts. Each ear its own air. The game raises the pitch with
    # speed, so it brightens on a dive.
    d = 12.0
    pad = d + 1.0

    def side():
        gust = slow_drift(pad, 0.7, 0.28)
        body = lp(brown(pad), 240, 2)
        rush = lp(hp(pink(pad), 160, 1), 1400, 2) * 0.5
        air = lp(hp(pink(pad), 1600, 1), 4200, 1) * 0.1 * slow_drift(pad, 1.3, 0.3)
        return (body + rush) * gust + air

    write_bed("glide_loop", np.stack([side(), side()], axis=1), d, -6.0)


def arena_loops():
    d = 30.0
    pad = d + 3.0
    n = int(pad * RATE)
    t = t_axis(pad)

    # The plaza: rain on stone and the clock tower's slow tick far off (no bell: it rang
    # over the fights).
    tick = np.zeros(n)
    for s in np.arange(0, pad, 1.0):
        tick += at(wood_knock(0.06, 1800) * 0.12, s, n)
    patter = lp(hp(pink(pad), 900), 6000) * 0.05 * slow_drift(pad, 0.4, 0.3)
    plaza = reverb(tick + patter, 3.0, 1.0, 0.45)[:n]
    write_bed("arena_plaza_loop", plaza, d, -8.0)

    # The docks: water slapping the pilings, a foghorn, creaking ropes.
    slap = np.zeros(n)
    for s in np.arange(0, pad, 1.7):
        slap += at(lp(noise(0.5), 700) * exp_env(0.5, 0.12) * rng.uniform(0.3, 0.7), s + rng.uniform(0, 0.6), n)
    horn = np.zeros(n)
    hd = 4.0
    horn_tone = lp(sum(saw(f, hd, dd) for f in (82.4, 123.5) for dd in (-0.003, 0.003)), 500) * env_adsr(int(hd * RATE), 0.4, 0.5, 0.8, 1.2) * 0.12
    horn += at(horn_tone, 9.0, n)
    creak = np.zeros(n)
    for s in (6.5, 17.0, 27.0):
        ct = t_axis(1.2)
        creak += at(bp(np.sign(np.sin(2 * np.pi * np.cumsum(30 + 40 * ct) / RATE)), 300, 1500) * np.sin(np.pi * ct / 1.2) * 0.08, s, n)
    docks = reverb(slap + horn + creak, 3.5, 1.2, 0.5)[:n]
    write_bed("arena_docks_loop", docks, d, -8.0)

    # The rooftop: strong wind, the hum of an air conditioner, a helicopter far away.
    hvac = (np.sin(2 * np.pi * 60 * t) * 0.3 + np.sin(2 * np.pi * 120 * t) * 0.15 + lp(noise(pad), 400) * 0.2) * 0.3
    rotor = lp(noise(pad), 900) * (0.5 + 0.5 * np.sin(2 * np.pi * 11 * t) ** 8) * (0.3 + 0.3 * np.sin(2 * np.pi * t / d)) * 0.4
    wind = lp(brown(pad), 700) * (0.7 + 0.3 * np.sin(2 * np.pi * t / 6.0))
    roof = np.stack([hvac + wind + rotor * 0.6, hvac + np.roll(wind, 9000) + rotor], axis=1)
    write_bed("arena_rooftop_loop", roof, d, -8.0)

    # The alley: drips, a neon tube buzzing, the club's bass through a wall.
    drips = np.zeros(n)
    for _ in range(int(pad * 2.5)):
        s = rng.uniform(0, pad - 0.1)
        drips += at(np.sin(2 * np.pi * rng.uniform(900, 1800) * t_axis(0.06) * (1 + 4 * t_axis(0.06))) * exp_env(0.06, 0.01) * 0.3, s, n)
    neon = bp(buzz(pad, 120, 12), 200, 4000) * 0.03 * (0.7 + 0.3 * (lp(noise(pad), 3) > 0))
    beat = np.zeros(n)
    for s in np.arange(0, pad, 60 / 124):
        beat += at(thump(0.3, 80, 45, 0.06) * 0.5, s, n)
    beat = lp(beat, 160)
    alley = reverb(drips + neon + beat, 2.0, 0.5, 0.4)[:n]
    write_bed("arena_alley_loop", alley, d, -8.0)

    # The market: rain drumming on canvas awnings and the hiss of a lantern (the wind chimes
    # are gone: bells over a fight).
    tarp = np.zeros(n)
    for _ in range(int(pad * 40)):
        s = rng.uniform(0, pad - 0.05)
        tarp += at(bp(noise(0.03), 250, 1400) * exp_env(0.03, 0.006) * rng.uniform(0.05, 0.16), s, n)
    lantern = hp(noise(pad), 3000) * 0.015
    market = reverb(tarp + lantern, 2.2, 0.6, 0.4)[:n]
    write_bed("arena_market_loop", market, d, -8.0)


# --- Music ----------------------------------------------------------------------------------------

def strings(freq, seconds, attack=0.4, release=1.2, bright=900.0, voices=5, vibrato=5.2):
    t = t_axis(seconds + release)
    out = np.zeros_like(t)
    for v in range(voices):
        det = (v - voices / 2) * 0.0025
        vib = 1 + 0.003 * np.sin(2 * np.pi * (vibrato + v * 0.13) * t + rng.random() * 6)
        ph = np.cumsum(freq * (1 + det) * vib) / RATE
        out += 2 * ((ph + rng.random()) % 1.0) - 1
    out = lp(out / voices, bright, 2)
    out = bp(out, 60, 9000, 1)
    return out * env_adsr(int(seconds * RATE), attack, 0.3, 0.85, release, len(t))


def choir(freq, seconds, vowel="ah"):
    shapes = {"ah": [(730, 120, 1.0), (1090, 150, 0.5), (2440, 250, 0.25)], "oo": [(300, 90, 1.0), (870, 120, 0.3), (2240, 250, 0.1)]}
    t = t_axis(seconds + 1.5)
    src = np.zeros_like(t)
    for v in range(6):
        vib = 1 + 0.004 * np.sin(2 * np.pi * (4.7 + v * 0.2) * t + v)
        ph = np.cumsum(freq * (1 + (v - 3) * 0.003) * vib) / RATE
        src += 2 * ((ph + rng.random()) % 1.0) - 1
    out = sum(bp(src, fc - bw, fc + bw) * g for fc, bw, g in shapes[vowel])
    return out * env_adsr(int(seconds * RATE), 0.9, 0.5, 0.8, 1.5, len(t)) * 0.5


def horn(freq, seconds, attack=0.12):
    t = t_axis(seconds + 0.6)
    vib = 1 + 0.003 * np.sin(2 * np.pi * 5 * t) * np.clip(t / 0.4, 0, 1)
    ph = np.cumsum(freq * vib) / RATE
    x = sum(np.sin(2 * np.pi * ph * h + h) / h ** 1.2 for h in range(1, 12))
    x = lp(x, 1800)
    return x * env_adsr(int(seconds * RATE), attack, 0.2, 0.8, 0.5, len(t))


def bell(freq, seconds=4.0):
    return metal_ring(seconds, freq, (1.0, 2.0, 2.4, 3.0, 4.5, 5.9), 1.6)


def taiko(seconds=0.9, f=70):
    return mix(thump(seconds, f * 1.6, f, 0.18) * 1.2, lp(noise(seconds), 600) * exp_env(seconds, 0.05) * 0.5)


def snare():
    return mix(thump(0.3, 220, 160, 0.03) * 0.5, bp(noise(0.3), 1500, 9000) * exp_env(0.3, 0.07) * 0.7)


def tick():
    return hp(noise(0.08), 6000) * exp_env(0.08, 0.012)


def music_ambient():
    # Port Feline at night: low strings and a wordless choir moving slowly through D minor,
    # a lone horn with its own melody, a distant bell. 64 seconds, seamless.
    d = 64.0
    pad = d + 6.0
    n = int(pad * RATE)
    left = np.zeros(n)
    right = np.zeros(n)
    chords = [("D2", "A2", "D3", "F3"), ("Bb1", "F2", "D3", "F3"), ("G1", "D2", "Bb2", "D3"), ("A1", "E2", "C#3", "E3"),
              ("D2", "A2", "D3", "F3"), ("F1", "C2", "A2", "C3"), ("Bb1", "F2", "D3", "F3"), ("A1", "E2", "C#3", "A2")]
    bar = 8.0

    for i, chord in enumerate(chords):
        start = i * bar
        for j, nm in enumerate(chord):
            s = strings(note(nm), bar + 0.4, 1.8, 2.5, 700 + 120 * j) * (0.22 if j == 0 else 0.14)
            p = -0.5 + j * 0.33
            left += at(s * np.cos((p + 1) * np.pi / 4), start, n)
            right += at(s * np.sin((p + 1) * np.pi / 4), start, n)
        c = choir(note(chord[2]) * 2, bar, "oo" if i % 2 else "ah") * 0.12
        left += at(c, start + 0.3, n)
        right += at(c, start + 0.5, n)

    # The horn's melody (in the second half, answered by the strings an octave down).
    melody = [("A3", 2.0), ("D4", 1.5), ("E4", 0.5), ("F4", 3.0), ("E4", 1.0), ("C#4", 2.0), ("D4", 2.0), ("A3", 4.0),
              ("Bb3", 2.0), ("A3", 1.0), ("G3", 1.0), ("F3", 2.0), ("E3", 2.0), ("A3", 4.0), ("D4", 4.0)]
    time = 32.0
    for nm, length in melody:
        h = horn(note(nm), length * 0.95, 0.25) * 0.16
        left += at(h * 0.8, time, n)
        right += at(h, time, n)
        time += length

    # Timpani swells at the turns, a bell over the water.
    for s in (0.0, 16.0, 32.0, 48.0):
        roll = np.zeros(int(3.0 * RATE))
        for k in range(36):
            roll += at(thump(0.4, 75, 58, 0.15) * (k / 36) ** 2 * 0.2, k * 0.06, len(roll))
        left += at(roll, s - 2.2 if s > 0 else d - 2.2, n)
        right += at(roll, s - 2.2 if s > 0 else d - 2.2, n)
    for s in (12.0, 44.0):
        b = bell(note("D5"), 5.0) * 0.05
        left += at(b, s, n)
        right += at(b * 0.6, s + 0.02, n)

    rev_l = signal.fftconvolve(left, reverb_ir(4.0, 1.6, 5000, False)[0])[:n]
    rev_r = signal.fftconvolve(right, reverb_ir(4.0, 1.6, 5000, False)[0])[:n]
    out = np.stack([left * 0.6 + rev_l * 0.55, right * 0.6 + rev_r * 0.55], axis=1)
    write_loop("music_ambient_loop", out, d, -3.0)


def music_fight():
    # The fight: 140 bpm in D minor. Taiko and snare drive a 16th-note string ostinato; the
    # bass pulses eighths; brass stabs mark the changes and take a melody in the second half.
    bpm = 140.0
    beat = 60.0 / bpm
    bars = 32
    d = bars * 4 * beat
    pad = d + 4.0
    n = int(pad * RATE)
    L = np.zeros(n)
    R = np.zeros(n)
    progression = [("D", "F", "A"), ("Bb", "D", "F"), ("G", "Bb", "D"), ("A", "C#", "E"),
                   ("D", "F", "A"), ("F", "A", "C"), ("C", "E", "G"), ("A", "C#", "E")]
    roots = ["D2", "Bb1", "G1", "A1", "D2", "F1", "C2", "A1"]
    ost = [0, 0, 2, 0, 1, 0, 2, 1, 0, 0, 2, 0, 1, 2, 1, 2]  # Indices into the chord.

    def add(x, start, p=0.0, g=1.0):
        nonlocal L, R
        a = (p + 1) * np.pi / 4
        L += at(x * g * np.cos(a), start, n)
        R += at(x * g * np.sin(a), start, n)

    six = beat / 4
    stacc = {}
    for b in range(bars):
        chord_i = (b // 2) % 8 if b < 16 else ((b - 16) // 2) % 8
        chord = progression[chord_i]
        root = roots[chord_i]
        bar_t = b * 4 * beat
        intensity = 0.7 if b < 4 else 1.0

        # The ostinato (two string sections, panned apart).
        for k in range(16):
            nm = chord[ost[k]]
            octave = 4 if ost[k] else 3
            name = f"{nm}{octave}"
            if name not in stacc:
                stacc[name] = strings(note(name), six * 0.9, 0.004, 0.06, 2200, 3, 0.0)
            accent = 1.0 if k % 4 == 0 else 0.7
            add(stacc[name] * 0.11 * accent * intensity, bar_t + k * six, -0.45 if k % 2 == 0 else 0.45)

        # The bass, eighths.
        for k in range(8):
            key = "bass" + root
            if key not in stacc:
                stacc[key] = lp(sum(saw(note(root), beat * 0.45, dd) for dd in (-0.004, 0.004)), 400) * env_adsr(int(beat * 0.45 * RATE), 0.005, 0.08, 0.7, 0.05)
            add(stacc[key] * 0.22 * intensity, bar_t + k * beat / 2, 0.0)

        # Drums: taiko on 1 and the "and" of 2 and 3, snare on 2 and 4, ticks on the 16ths.
        for pos, g in ((0, 1.0), (1.5, 0.7), (2.5, 0.8), (3.75, 0.5)):
            add(taiko(0.8, 62 if pos == 0 else 75) * 0.5 * g, bar_t + pos * beat, 0.0)
        if b >= 2:
            for pos in (1, 3):
                add(snare() * 0.3, bar_t + pos * beat, 0.1)
            for k in range(16):
                add(tick() * (0.12 if k % 2 else 0.06), bar_t + k * six, 0.5)
        if b % 4 == 3:
            # Fill.
            for k in range(8):
                add(taiko(0.4, 95 + k * 6) * 0.25, bar_t + 2 * beat + k * six, -0.3 + k * 0.08)

        # Brass stabs at the changes.
        if b % 2 == 0:
            stab = sum(brassy(note(f"{x}3"), beat * 0.8, 1.0, 0.02) for x in chord) * 0.08
            add(stab, bar_t, 0.2)

    # The melody in the second half (horns in octaves).
    melody = [("D4", 2), ("A4", 2), ("G4", 1), ("F4", 1), ("E4", 2), ("F4", 3), ("E4", 1), ("D4", 2), ("C#4", 2), ("D4", 4),
              ("F4", 2), ("C5", 2), ("Bb4", 1), ("A4", 1), ("G4", 2), ("A4", 3), ("G4", 1), ("F4", 2), ("E4", 2), ("A4", 4)]
    tpos = 16 * 4 * beat
    for nm, beats in melody:
        length = beats * beat
        h = (horn(note(nm), length * 0.92, 0.05) + horn(note(nm) / 2, length * 0.92, 0.05) * 0.6) * 0.13
        add(h, tpos, -0.15)
        tpos += length * 1.6  # 40 beats spread over the 16 bars (64 beats).

    rev_l = signal.fftconvolve(L, reverb_ir(2.5, 0.9, 7000, False)[0])[:n]
    rev_r = signal.fftconvolve(R, reverb_ir(2.5, 0.9, 7000, False)[0])[:n]
    out = np.stack([L * 0.8 + rev_l * 0.35, R * 0.8 + rev_r * 0.35], axis=1)
    out = soft(out * 1.2, 1.3)
    write_loop("music_fight_loop", out, d, -2.0)


JOBS = {
    "sfx": sfx,
    "rain_loop": rain_loop,
    "city_loop": city_loop,
    "wind_loop": wind_loop,
    "glide_loop": glide_loop,
    "arena": arena_loops,
    "music_ambient": music_ambient,
    "music_fight": music_fight,
}

if __name__ == "__main__":
    wanted = sys.argv[1:]
    for name, job in JOBS.items():
        if not wanted or any(name.startswith(w) for w in wanted):
            job()
