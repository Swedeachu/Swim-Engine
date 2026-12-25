"""Super Strikers' sounds, synthesised from scratch (numpy + scipy, no samples).

Writes Assets/Audio/*.wav: 48 kHz, 16-bit. Things on the pitch are mono (they are placed
in the world); the crowd, the beds and the show are stereo. Every loop is built on a circular
timeline (events wrap round its end, the room is a circular convolution), so it has no seam at all.

The crowd is made of people: each voice is a glottal pulse train with its own pitch, jitter and
throat (formants moving from vowel to vowel), sitting somewhere in the stands, nearer or further
off, in a room. Hundreds are sung one by one; the thousands behind them are copies of the far rows
at other speeds and places.

    python scripts/audio/strikers_audio.py                 (everything, on every core)
    python scripts/audio/strikers_audio.py kick crowd_goal (only names starting with these)
    python scripts/audio/strikers_audio.py --check         (measures what is there: peak, loudness,
                                                            DC, loop seams, brightness)
"""

import os
import sys
import zlib
from concurrent.futures import ProcessPoolExecutor

import numpy as np
from scipy import signal
from scipy.io import wavfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mancat_audio as m  # The shared building blocks.

RATE = m.RATE
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "Assets", "Audio")
TAU = 2 * np.pi

JOBS = {}  # name -> (function, take, kind)

# How loud each kind of sound is written: the loudest 50 ms (one-shots) or the whole (loops), K-weighted
# dB. What is loud in the game is decided by StrikersAudio, not by the files.
LOUD = {"hit": -15.0, "deep": -15.0, "soft": -19.0, "show": -17.0, "far": -19.0, "ui": -19.0, "crowd": -17.0, "loop": -22.0, "bed": -26.0}


def sound(name, takes=1, kind="hit"):
    def add(f):
        for i in range(takes):
            JOBS[name if takes == 1 else f"{name}_{i + 1}"] = (f, i, kind)
        return f
    return add


# --- Tools ----------------------------------------------------------------------------------------

def rnd(lo, hi):
    return m.rng.uniform(lo, hi)


def glide(seconds, *points):
    """A curve through (share of the time, value) points, smooth."""
    x = np.linspace(0, 1, int(seconds * RATE))
    ts, vs = zip(*points)
    k = np.clip(np.searchsorted(ts, x, side="right") - 1, 0, len(ts) - 2)
    ts, vs = np.array(ts, float), np.array(vs, float)
    f = np.clip((x - ts[k]) / np.maximum(ts[k + 1] - ts[k], 1e-6), 0, 1)
    f = f * f * (3 - 2 * f)
    return vs[k] + (vs[k + 1] - vs[k]) * f


def tone(freq, phase=None):
    """A sine that follows a frequency curve."""
    return np.sin(TAU * np.cumsum(freq) / RATE + (rnd(0, TAU) if phase is None else phase))


def air(seconds, centre, octaves=0.7, env=None):
    """Noise through a band that follows `centre` (a curve or a number): soft-edged, no ringing."""
    n = int(seconds * RATE)
    size, hop = 1024, 256
    x = np.pad(m.rng.standard_normal(n), (size, size * 2))
    c = np.broadcast_to(np.asarray(centre, float), (n,))
    frames = (len(x) - size) // hop
    idx = np.arange(size)[None, :] + hop * np.arange(frames)[:, None]
    win = np.hanning(size)
    spec = np.fft.rfft(x[idx] * win, axis=1)
    f = np.maximum(np.fft.rfftfreq(size, 1 / RATE), 1.0)
    mid = c[np.clip(hop * np.arange(frames) + size // 2 - size, 0, n - 1)]
    band = np.exp(-0.5 * (np.log2(f[None, :] / mid[:, None]) / octaves) ** 2)
    band /= np.sqrt((band ** 2).mean(axis=1, keepdims=True)) * 3.0
    out = np.zeros(len(x))
    y = np.fft.irfft(spec * band, size, axis=1) * win

    for i in range(frames):
        out[i * hop: i * hop + size] += y[i]

    out = out[size: size + n] / 1.5
    return out if env is None else out * env


def hump(seconds, attack, decay, power=1.0):
    """Rises smoothly, falls away exponentially, and ends at nothing."""
    t = m.t_axis(seconds)
    e = np.where(t < attack, 0.5 - 0.5 * np.cos(np.pi * np.minimum(t / attack, 1)), np.exp(-np.maximum(t - attack, 0) / decay))
    close = min(0.25 * seconds, 0.2)
    e *= np.clip((seconds - t) / close, 0, 1) ** 0.5
    return e ** power


def modes(seconds, freqs, decays, amps):
    """Something struck: a bank of ringing modes."""
    t = m.t_axis(seconds)
    x = np.zeros(len(t))
    for f, d, a in zip(freqs, decays, amps):
        x += a * np.sin(TAU * f * t + rnd(0, 0.6)) * np.exp(-t / d)
    n = int(0.0012 * RATE)
    x[:n] *= np.linspace(0, 1, n)
    return x


def grains(seconds, count, spread, make):
    """`count` little sounds, thinning out with time constant `spread`."""
    n = int(seconds * RATE)
    x = np.zeros(n)
    for _ in range(count):
        i = int(min(m.rng.exponential(spread), seconds * 0.95) * RATE)
        g = make() * np.exp(-i / RATE / (spread * 1.6))
        k = min(len(g), n - i)
        x[i: i + k] += g[:k]
    return x


def stereo(x, seconds=1.0, decay=0.17, wet=0.22, bright=5000):
    """A mono thing in a room."""
    return m.reverb(np.pad(x, (0, int(0.05 * RATE))), seconds, decay, wet, bright)


def k_weight(x):
    """About how loud an ear finds it (BS.1770)."""
    y = signal.sosfilt(signal.butter(2, 60, "high", fs=RATE, output="sos"), x, axis=0)
    high = signal.sosfilt(signal.butter(1, 1700, "high", fs=RATE, output="sos"), y, axis=0)
    return y + 0.58 * high


def loudness(x, whole):
    y = k_weight(x if x.ndim == 2 else x[:, None])
    power = (y ** 2).mean(axis=1)
    if not whole:
        w = int(0.05 * RATE)
        power = np.convolve(power, np.ones(w) / w, "same") if len(power) > w else np.array([power.mean()])
        return 10 * np.log10(power.max() + 1e-12)
    return 10 * np.log10(power.mean() + 1e-12)


def finish(name, x, kind):
    loop = kind in ("loop", "bed")
    x = np.asarray(x, float)
    if kind in ("hit", "soft"):  # The weight stays felt, but what is heard on small speakers is the skin and the wood.
        x = x - 0.6 * signal.sosfilt(signal.butter(1, 170, "low", fs=RATE, output="sos"), x, axis=0)
    if not loop:
        x = signal.sosfilt(signal.butter(2, 32, "high", fs=RATE, output="sos"), x, axis=0)
        level = np.abs(x) if x.ndim == 1 else np.abs(x).max(axis=1)
        idx = np.nonzero(level > level.max() * (0.008 if x.ndim == 2 or kind == "far" else 0.003))[0]
        x = x[: min(len(x), idx[-1] + int((0.12 if x.ndim == 2 else 0.03) * RATE))]
        x = m.fade(x, 0.0006, min(0.25, 0.2 * len(x) / RATE) if x.ndim == 2 or kind == "far" else 0.03)
    x = x - x.mean(axis=0)
    x = x * 10 ** ((LOUD[kind] - loudness(x, loop)) / 20)
    # Over the ceiling: rounded off rather than turned down, so a family stays equally loud.
    ceiling = 10 ** (-1.5 / 20)
    knee = 0.6 * ceiling
    a = np.abs(x)
    over = a > knee
    x = np.where(over, np.sign(x) * (knee + (ceiling - knee) * np.tanh((a - knee) / (ceiling - knee))), x)
    if not loop:
        x = m.fade(x, 0.0004, 0.01)
    os.makedirs(OUT, exist_ok=True)
    wavfile.write(os.path.join(OUT, name + ".wav"), RATE, np.round(x * 32767).astype(np.int16))
    return f"{name}: {len(x) / RATE:.2f} s {'stereo' if x.ndim == 2 else 'mono'}"


# --- The ball --------------------------------------------------------------------------------------

def leather(power, low, slap, length=0.4):
    """A foot into a ball: the air inside it booms, the skin slaps, the boot scuffs."""
    d = length
    v = rnd(0.94, 1.07)
    body = m.sine_glide(d, (low * 2.3 + 30 * power) * v, low * v, 14.0) * m.exp_env(d, 0.045 + 0.05 * power, 0.0016)
    hollow = modes(d, [low * 2.9 * v, low * 4.3 * v, low * 6.6 * v, low * 9.7 * v], [0.045, 0.034, 0.022, 0.014], [0.6, 0.5, 0.36, 0.2])
    skin = m.bp(m.noise(d), 700, 1900 + 1500 * slap) * m.exp_env(d, 0.007 + 0.006 * power, 0.0012)
    scuff = m.bp(m.noise(d), 1200, 5200) * hump(d, 0.012, 0.03) * 0.07
    return body * 0.8 + hollow * 1.0 + skin * (0.7 + 2.0 * slap) + scuff * 1.6


@sound("kick_soft", 5, "soft")
def kick_soft(i):
    return m.lp(leather(0.1, 96, 0.15, 0.25), 3800)


@sound("kick_firm", 5)
def kick_firm(i):
    return m.lp(leather(0.4, 86, 0.4, 0.3), 5600)


@sound("kick_lob", 4)
def kick_lob(i):
    return m.lp(leather(0.35, 74, 0.25, 0.35) + 0.12 * air(0.35, glide(0.35, (0, 700), (1, 1300)), 0.6, hump(0.35, 0.09, 0.08)), 4600)


@sound("kick_shot", 4)
def kick_shot(i):
    return m.soft(leather(0.75, 70, 0.75, 0.4) + 0.14 * air(0.4, glide(0.4, (0, 1700), (1, 700)), 0.6, hump(0.4, 0.03, 0.09)), 1.3)


@sound("kick_power", 3)
def kick_power(i):
    d = 0.7
    hit = m.pad_to(leather(1.0, 58, 0.85, 0.5), int(d * RATE))
    under = m.sine_glide(d, 105, 42, 8) * m.exp_env(d, 0.16, 0.004)
    gust = air(d, glide(d, (0, 1500), (0.3, 900), (1, 380)), 0.8, hump(d, 0.04, 0.17))
    return m.soft(hit + under * 0.8 + gust * 0.3, 1.5)


@sound("kick_volley", 3)
def kick_volley(i):
    return m.soft(leather(0.7, 80, 1.0, 0.35), 1.4)


@sound("touch", 5, "soft")
def touch(i):
    d = 0.14
    v = rnd(0.92, 1.1)
    return m.lp(m.sine_glide(d, 210 * v, 120 * v, 12) * m.exp_env(d, 0.022, 0.002) * 0.7 + modes(d, [390 * v, 640 * v], [0.016, 0.01], [0.4, 0.25]) + 0.75 * m.bp(m.noise(d), 500, 2200) * m.exp_env(d, 0.008, 0.002), 3000)


@sound("chest", 3, "soft")
def chest(i):
    d = 0.25
    v = rnd(0.93, 1.07)
    return m.lp(m.sine_glide(d, 150 * v, 78 * v, 10) * m.exp_env(d, 0.05, 0.003) + 0.9 * m.bp(m.noise(d), 250, 1300) * m.exp_env(d, 0.018, 0.002), 2200)


@sound("head", 3, "soft")
def head(i):
    d = 0.22
    v = rnd(0.94, 1.08)
    return m.lp(modes(d, [172 * v, 330 * v, 610 * v], [0.04, 0.022, 0.012], [1, 0.5, 0.25]) + 0.3 * m.bp(m.noise(d), 600, 2400) * m.exp_env(d, 0.006), 3600)


@sound("bounce_turf", 4, "soft")
def bounce_turf(i):
    d = 0.3
    v = rnd(0.93, 1.08)
    ball = modes(d, [118 * v, 243 * v, 395 * v], [0.05, 0.03, 0.02], [1, 0.4, 0.15])
    grass = m.bp(m.noise(d), 900, 4200) * hump(d, 0.006, 0.03) * 0.16
    return m.lp(ball + grass, 4000)


@sound("bounce_hard", 4, "soft")
def bounce_hard(i):
    d = 0.3
    v = rnd(0.94, 1.07)
    # The ring of a street ball on concrete, kept short.
    ball = modes(d, [142 * v, 291 * v, 468 * v, 905 * v], [0.055, 0.04, 0.028, 0.03], [1, 0.55, 0.3, 0.1])
    return m.lp(ball + m.bp(m.noise(d), 800, 3200) * m.exp_env(d, 0.005) * 0.35, 4800)


def panel(low, count, decay, seconds):
    f = low * np.cumprod(np.concatenate([[1.0], m.rng.uniform(1.09, 1.34, count - 1)]))
    return modes(seconds, f, decay / (1 + np.arange(count) * 0.22), 1 / (1 + np.arange(count) * 0.3))


def rattle(seconds, first, gap, hits, low=700, high=3600):
    n = int(seconds * RATE)
    x = np.zeros(n)
    t = first
    for k in range(hits):
        g = panel(rnd(low, low * 1.4), 5, 0.016, 0.06) * 0.6 + m.bp(m.noise(0.06), low, high) * m.exp_env(0.06, 0.005)
        x += m.at(g * 0.66 ** k * rnd(0.6, 1.0), t, n)
        t += gap * rnd(0.7, 1.25) * 0.93 ** k
    return x


@sound("board_soft", 4, "soft")
def board_soft(i):
    d = 0.55
    return m.lp(panel(rnd(118, 146), 9, 0.075, d) + rattle(d, 0.03, 0.045, 4) * 0.2 + m.bp(m.noise(d), 350, 1500) * m.exp_env(d, 0.01, 0.0015) * 0.35, 3200)


@sound("board_hard", 4)
def board_hard(i):
    d = 0.95
    thud = m.sine_glide(d, 130, 54, 10) * m.exp_env(d, 0.09, 0.002)
    x = panel(rnd(104, 128), 12, 0.11, d) * 1.2 + thud * 0.9 + rattle(d, 0.028, 0.042, 9) * 0.45 + m.bp(m.noise(d), 350, 1800) * m.exp_env(d, 0.012, 0.0015) * 0.7
    return m.lp(m.soft(x * 0.6, 1.4), 4600)


def links(seconds, count, spread, low=1500, high=4300):
    def link():
        f = rnd(low, high)
        return modes(0.12, [f, f * 1.47, f * 2.09], [rnd(0.012, 0.04), 0.014, 0.008], [1, 0.5, 0.2]) * rnd(0.2, 1)
    return grains(seconds, count, spread, link)


@sound("netting", 4, "soft")
def netting(i):
    d = 1.0
    sway = modes(d, [64, 97, 141], [0.16, 0.12, 0.08], [0.8, 0.5, 0.3]) * 1.6
    return m.lp(links(d, 95, 0.13) * 0.7 + sway, 5200, 1)


@sound("post", 3)
def post(i):
    d = 1.5
    v = rnd(0.95, 1.06)
    f = np.array([318, 321.5, 876, 884, 1716, 2790]) * v
    ring = modes(d, f, [0.5, 0.45, 0.3, 0.27, 0.13, 0.06], [0.7, 0.5, 0.55, 0.35, 0.22, 0.09])
    return m.lp(ring + m.pad_to(leather(0.7, 82, 0.8, 0.3), int(d * RATE)) * 0.9, 5500)


@sound("bar", 3)
def bar(i):
    d = 1.6
    v = rnd(0.95, 1.05)
    f = np.array([226, 229, 622, 629, 1218, 2010]) * v
    ring = modes(d, f, [0.62, 0.55, 0.36, 0.3, 0.16, 0.08], [0.8, 0.55, 0.55, 0.35, 0.24, 0.1])
    return m.lp(ring + m.pad_to(leather(0.7, 76, 0.7, 0.3), int(d * RATE)) * 0.9, 4800)


@sound("goal_net", 3)
def goal_net(i):
    d = 0.95
    # Cord sliding over leather: a soft rush that slows down, made of many small threads.
    rush = air(d, glide(d, (0, 2600), (0.25, 1700), (1, 650)), 0.75, hump(d, 0.035, 0.17))
    thread = np.clip(m.lp(np.abs(m.noise(d)), 90) * 2.2 - 1.2, 0, 2)
    pull = m.sine_glide(d, 105, 48, 6) * hump(d, 0.05, 0.11)
    return m.lp(rush * (0.45 + 0.75 * thread) + pull * 0.85 + links(d, 14, 0.2, 700, 1700) * 0.05, 5200)


@sound("net_bulge", 3)
def net_bulge(i):
    d = 0.8
    whump = m.sine_glide(d, 88, 40, 5) * hump(d, 0.045, 0.14)
    flap = air(d, glide(d, (0, 420), (1, 210)), 0.8, hump(d, 0.06, 0.15)) * (1 + 0.5 * np.sin(TAU * 13 * m.t_axis(d)))
    return m.lp(whump + flap * 0.8 + links(d, 24, 0.22, 900, 2100) * 0.09, 3200)


@sound("glove_catch", 4)
def glove_catch(i):
    d = 0.32
    v = rnd(0.94, 1.08)
    palm = m.bp(m.noise(d), 420, 1700 * v) * m.exp_env(d, 0.014, 0.0015)
    second = m.at(m.bp(m.noise(0.1), 500, 2000) * m.exp_env(0.1, 0.009, 0.001), rnd(0.014, 0.024), len(palm))
    return m.lp(palm * 2.2 + second * 1.2 + m.sine_glide(d, 165 * v, 82, 11) * m.exp_env(d, 0.045, 0.002) * 1.15, 3800)


@sound("parry", 3)
def parry(i):
    d = 0.35
    return m.lp(leather(0.55, 92, 0.85, d) + m.bp(m.noise(d), 500, 2300) * m.exp_env(d, 0.012) * 0.5, 4600)


# --- Bodies ---------------------------------------------------------------------------------------

def cloth(seconds, attack=0.03, decay=0.07):
    return air(seconds, 1500, 0.9, hump(seconds, attack, decay))


def thud(seconds, high, low, decay, mud=0.4):
    return m.sine_glide(seconds, high, low, 9) * m.exp_env(seconds, decay, 0.003) + mud * m.bp(m.noise(seconds), 140, 900) * m.exp_env(seconds, decay * 0.5, 0.003)


@sound("tackle", 4)
def tackle(i):
    d = 0.4
    return m.lp(m.pad_to(leather(0.3, 90, 0.5, 0.3), int(d * RATE)) + 0.5 * thud(d, 170, 85, 0.05) + 0.16 * cloth(d, 0.03, 0.08), 4600)


@sound("slide", 3, "soft")
def slide(i):
    d = 0.9
    grit = np.clip(m.lp(np.abs(m.noise(d)), 160) * 2.4 - 1.1, 0.1, 2)
    return m.lp(air(d, glide(d, (0, 1500), (0.3, 1900), (1, 900)), 0.8, hump(d, 0.07, 0.26)) * grit + thud(d, 110, 62, 0.06) * 0.35, 5200)


@sound("body_light", 4)
def body_light(i):
    d = 0.3
    v = rnd(0.92, 1.08)
    return m.lp(thud(d, 160 * v, 84 * v, 0.05, 0.6) + cloth(d) * 0.18, 2600)


@sound("body_heavy", 4)
def body_heavy(i):
    d = 0.5
    v = rnd(0.93, 1.07)
    crack = m.bp(m.noise(d), 420, 1900) * m.exp_env(d, 0.012, 0.0015)
    return m.lp(m.soft(thud(d, 150 * v, 50 * v, 0.1, 0.7) * 1.1 + crack * 1.5 + cloth(d) * 0.35, 1.7), 3400)


@sound("body_boards", 3)
def body_boards(i):
    d = 1.1
    x = thud(d, 130, 48, 0.12, 0.6) + panel(rnd(96, 118), 12, 0.13, d) + rattle(d, 0.04, 0.05, 11) * 0.28 + links(d, 40, 0.24) * 0.1
    return m.lp(m.soft(x * 0.7, 1.4), 3900)


@sound("fall", 4, "soft")
def fall(i):
    d = 0.6
    x = thud(d, 118, 58, 0.075, 0.6) + m.at(thud(0.3, 135, 72, 0.05, 0.6) * 0.5, rnd(0.09, 0.16), int(d * RATE))
    return m.lp(x + cloth(d, 0.06, 0.12) * 0.2, 2500)


@sound("step", 6, "soft")
def step(i):
    d = 0.12
    v = rnd(0.88, 1.12)
    heel = m.sine_glide(d, 120 * v, 70, 8) * m.exp_env(d, 0.016, 0.003)
    return m.lp(heel + m.bp(m.noise(d), 500 * v, 2600 * v) * hump(d, 0.008, 0.018) * 0.4, 3000)


@sound("skid", 3, "soft")
def skid(i):
    d = 0.32
    grit = np.clip(m.lp(np.abs(m.noise(d)), 220) * 2.4 - 1.0, 0.1, 2)
    return m.lp(air(d, glide(d, (0, 1700), (1, 1150)), 0.6, hump(d, 0.03, 0.09)) * grit, 4200)


# --- The referee ----------------------------------------------------------------------------------

def whistle(seconds, push=0.0, open_end=0.05):
    """A pea whistle: two close notes chopped by the cork ball tumbling round, and the breath."""
    n = int(seconds * RATE)
    t = np.arange(n) / RATE
    e = np.clip(t / 0.022, 0, 1) ** 0.7 * np.clip((seconds - t) / open_end, 0, 1)
    wander = m.lp(m.noise(seconds), 6)
    wander /= np.abs(wander).max() + 1e-9
    spin = 33 + 7 * push + 3.5 * wander  # Turns of the pea a second.
    pea = np.cumsum(spin) / RATE * TAU + rnd(0, TAU)
    chop = 0.5 + 0.5 * np.tanh(1.7 * np.sin(pea) + 0.35)
    bend = 1 + 0.010 * np.sin(pea + 0.8) + 0.004 * wander - 0.03 * np.exp(-t / 0.018) - 0.03 * np.clip((t - seconds + 0.06) / 0.06, 0, 1)
    f = (2060 + 90 * push) * bend
    x = 0.8 * tone(f) + 0.55 * tone(f * 1.083) + 0.10 * tone(f * 2.0) + 0.05 * tone(f * 2.17)
    x = x * (0.28 + 0.72 * chop) + air(seconds, 2300, 0.35) * 0.35 * (0.5 + 0.5 * chop)
    return m.lp(x * e, 5200)


def outdoors(x, wet=0.2):
    return m.reverb(np.pad(x, (0, int(0.5 * RATE))), 0.9, 0.16, wet, 3600).mean(axis=1)


@sound("whistle_short", 3, "show")
def whistle_short(i):
    return outdoors(whistle(rnd(0.24, 0.34), rnd(0, 0.5)))


@sound("whistle_long", 2, "show")
def whistle_long(i):
    return outdoors(whistle(rnd(0.85, 1.0), 0.5))


@sound("whistle_full", 1, "show")
def whistle_full(i):
    total = int(3.2 * RATE)
    x = m.at(whistle(0.34, 0.3), 0.0, total) + m.at(whistle(0.36, 0.4), 0.52, total) + m.at(whistle(1.35, 0.8, 0.12), 1.06, total)
    return outdoors(x)


@sound("card", 2, "soft")
def card(i):
    d = 0.3
    flick = air(d, glide(d, (0, 900), (0.25, 2600), (1, 1500)), 0.5, hump(d, 0.045, 0.03)) * 0.5
    snap = m.at(m.bp(m.noise(0.12), 900, 3800) * m.exp_env(0.12, 0.007, 0.001) + modes(0.12, [540, 1180], [0.016, 0.009], [0.5, 0.3]), 0.055, int(d * RATE))
    return m.lp(flick + snap, 5600)


# --- Power-ups ------------------------------------------------------------------------------------

def bell(f, seconds, decay, bright=0.35):
    """A soft mallet note (marimba over glass), never a chime in the ear."""
    x = modes(seconds, [f, f * 2.0, f * 3.93, f * 6.2], [decay, decay * 0.5, decay * 0.22, decay * 0.08], [1, 0.22, bright * 0.5, bright * 0.18])
    return m.fade(x, 0.0, 0.3 * len(x) / RATE)


def notes(seq, seconds, decay=0.35, bright=0.35):
    n = int(seconds * RATE)
    return sum(m.at(bell(f, min(seconds - t, decay * 5), decay, bright) * g, t, n) for t, f, g in seq)


@sound("power_earned", 1, "show")
def power_earned(i):
    x = notes([(0, 392.0, 0.7), (0.075, 587.3, 0.8), (0.15, 880.0, 0.7)], 1.0, 0.2)
    lift = air(1.0, glide(1.0, (0, 500), (0.3, 1800), (1, 2400)), 0.5, hump(1.0, 0.13, 0.12)) * 0.22
    return stereo(m.lp(x + lift, 6000), wet=0.18)


@sound("use_nitro", 1, "show")
def use_nitro(i):
    d = 1.3
    t = m.t_axis(d)
    gas = air(d, glide(d, (0, 500), (0.18, 2100), (1, 700)), 0.8, hump(d, 0.09, 0.32))
    pulse = tone(glide(d, (0, 62), (0.25, 128), (1, 84))) * hump(d, 0.07, 0.3) * (1 + 0.35 * np.sin(TAU * 27 * t))
    return room(m.lp(gas + m.soft(pulse, 1.8) * 0.8, 5200), wet=0.15)


@sound("use_grease", 1, "show")
def use_grease(i):
    d = 0.9
    def blob():
        f = rnd(130, 420)
        k = rnd(0.05, 0.11)
        return m.sine_glide(k, f, f * rnd(1.5, 2.1), 3) * hump(k, 0.012, 0.02)
    splat = m.bp(m.noise(d), 260, 1500) * hump(d, 0.012, 0.09)
    return m.lp(splat * 0.7 + grains(d, 26, 0.17, blob) * 0.55 + thud(d, 140, 66, 0.07) * 0.7, 3000)


@sound("use_keg", 1, "show")
def use_keg(i):
    d = 1.7
    t = m.t_axis(d)
    # A barrel rolling off: hollow wood turning over its staves, and a fuse.
    roll = m.pad_to(sum(m.at(panel(rnd(88, 108), 7, 0.05, 0.25) * g, s, int(d * RATE)) for s, g in [(0.05 + 0.115 * k + rnd(-0.008, 0.008), 0.95 ** k * rnd(0.6, 1)) for k in range(12)]), len(t))
    fuse = m.bp(m.noise(d), 2300, 5000) * np.clip(m.lp(np.abs(m.noise(d)), 60) * 2 - 0.9, 0, 1.5) * hump(d, 0.2, 0.7) * 0.10
    return m.lp(roll + fuse + air(d, 210, 0.7, hump(d, 0.25, 0.5)) * 0.5, 4600)


@sound("keg_boom", 3, "deep")
def keg_boom(i):
    d = 2.4
    n = int(d * RATE)
    # Warm and round: the weight comes in over a few milliseconds and rolls away.
    body = m.sine_glide(d, 92, 34, 7) * hump(d, 0.012, 0.32)
    chest_ = m.sine_glide(d, 170, 62, 9) * hump(d, 0.007, 0.13)
    fire = air(d, glide(d, (0, 900), (0.12, 420), (1, 130)), 1.0, hump(d, 0.02, 0.36))
    wood = grains(d, 34, 0.32, lambda: panel(rnd(230, 640), 4, 0.022, 0.09) * rnd(0.1, 0.5))
    x = body * 1.3 + chest_ * 0.8 + fire * 0.85 + m.at(wood[: n - 2400], 0.05, n) * 0.16
    return m.lp(m.soft(x * 0.8, 1.6), 3300)


@sound("use_can", 1, "show")
def use_can(i):
    d = 1.1
    n = int(d * RATE)
    shake = sum(m.at(modes(0.06, [1450 * rnd(0.95, 1.05), 2260], [0.010, 0.006], [0.6, 0.25]), 0.03 + 0.085 * k, n) for k in range(4))
    spray = air(d, glide(d, (0, 2600), (0.5, 3100), (1, 2700)), 0.45, np.roll(hump(d, 0.05, 0.2), int(0.36 * RATE)) * (m.t_axis(d) > 0.36))
    return m.lp(shake * 0.7 + spray * 0.4, 5600)


@sound("can_hit", 3)
def can_hit(i):
    d = 0.55
    v = rnd(0.94, 1.07)
    tin = modes(d, np.array([410, 1010, 1690, 2480]) * v, [0.07, 0.05, 0.03, 0.02], [0.6, 0.4, 0.22, 0.1])
    burst = air(d, glide(d, (0, 2300), (1, 900)), 0.7, hump(d, 0.012, 0.09))
    return m.lp(tin + burst * 0.7 + thud(d, 160, 72, 0.06) * 0.9, 4800)


def ice(seconds, count, spread, low=1100, high=3800):
    def chip():
        f = rnd(low, high)
        return modes(0.2, [f, f * 1.32, f * 2.4], [rnd(0.02, 0.06), 0.02, 0.01], [1, 0.4, 0.15]) * rnd(0.15, 1)
    return grains(seconds, count, spread, chip)


@sound("use_freeze", 1, "show")
def use_freeze(i):
    d = 1.6
    fizz = air(d, glide(d, (0, 1300), (0.2, 3000), (1, 1500)), 0.6, hump(d, 0.08, 0.35)) * (0.6 + 0.7 * np.clip(m.lp(np.abs(m.noise(d)), 200) * 2 - 1, 0, 2))
    pop = m.sine_glide(d, 130, 330, 25) * m.exp_env(d, 0.035, 0.002)
    return room(m.lp(fizz * 0.8 + pop + ice(d, 40, 0.45) * 0.16, 5600), wet=0.2)


@sound("freeze_hit", 3)
def freeze_hit(i):
    d = 1.1
    grow = ice(d, 60, 0.16, 800, 2900)
    lock = panel(rnd(190, 230), 9, 0.07, d) * 0.6 + thud(d, 150, 66, 0.08)
    return m.lp(grow * 0.32 + lock, 4800)


@sound("ice_break", 3)
def ice_break(i):
    d = 1.0
    return m.lp(ice(d, 110, 0.12, 700, 3400) * 0.45 + m.bp(m.noise(d), 500, 2700) * m.exp_env(d, 0.028, 0.002) * 0.5 + thud(d, 170, 80, 0.05) * 0.7, 5200)


@sound("use_iron", 1, "show")
def use_iron(i):
    d = 1.6
    f = np.array([98, 147.5, 233, 371, 590, 934])
    ring = modes(d, f, [0.7, 0.55, 0.42, 0.28, 0.16, 0.09], [1, 0.7, 0.6, 0.4, 0.25, 0.12])
    swell = tone(glide(d, (0, 98), (1, 98)), 0) * hump(d, 0.25, 0.4)
    return room(m.lp(ring + swell * 0.6 + thud(d, 150, 60, 0.07) * 0.8, 3600), wet=0.2)


@sound("iron_hit", 3)
def iron_hit(i):
    d = 0.9
    v = rnd(0.94, 1.06)
    return m.lp(m.soft(modes(d, np.array([124, 201, 333, 518, 846]) * v, [0.28, 0.2, 0.14, 0.08, 0.05], [1, 0.7, 0.5, 0.3, 0.16]) * 0.7 + thud(d, 160, 52, 0.09, 0.7), 1.4), 3600)


@sound("use_magnet", 1, "show")
def use_magnet(i):
    d = 1.4
    t = m.t_axis(d)
    f = glide(d, (0, 74), (0.7, 148), (1, 156))
    hum = sum(tone(f * k, 0) / k ** 1.3 for k in (1, 2, 3, 5)) * hump(d, 0.55, 0.22) * (1 + 0.4 * np.sin(TAU * np.cumsum(glide(d, (0, 5), (1, 17))) / RATE))
    return room(m.lp(hum + links(d, 16, 0.6, 800, 1900) * 0.05 + air(d, glide(d, (0, 300), (1, 1100)), 0.5, hump(d, 0.7, 0.14)) * 0.3, 3000), wet=0.18)


@sound("magnet_hit", 2)
def magnet_hit(i):
    d = 0.5
    return m.lp(modes(d, np.array([188, 402, 760, 1290]) * rnd(0.96, 1.05), [0.09, 0.06, 0.04, 0.02], [1, 0.6, 0.35, 0.15]) + thud(d, 150, 80, 0.05), 3400)


@sound("use_wreck", 1, "show")
def use_wreck(i):
    d = 3.0
    n = int(d * RATE)
    # The crane pays out chain, then the ball comes across: a great slow breath.
    chain = sum(m.at(modes(0.2, np.array([310, 742, 1190, 1980]) * rnd(0.9, 1.1), [0.05, 0.04, 0.025, 0.012], [0.7, 0.5, 0.3, 0.12]) * rnd(0.5, 1) * (1 - 0.03 * k), 0.04 + 0.072 * k + rnd(-0.01, 0.01), n) for k in range(20))
    swoosh = air(d, glide(d, (0, 120), (0.62, 520), (1, 150)), 0.9, np.exp(-((m.t_axis(d) - 1.85) / 0.42) ** 2))
    groan = m.soft(tone(glide(d, (0, 74), (0.5, 88), (1, 66))) * (1 + 0.4 * m.lp(m.noise(d), 20) * 8), 1.4) * np.exp(-((m.t_axis(d) - 1.5) / 0.7) ** 2)
    return m.lp(chain * 0.34 + swoosh * 1.5 + groan * 0.28, 3400)


@sound("wreck_hit", 2)
def wreck_hit(i):
    d = 1.5
    bell_ = modes(d, np.array([87, 139, 226, 361, 577]) * rnd(0.96, 1.05), [0.5, 0.36, 0.24, 0.13, 0.07], [1, 0.8, 0.5, 0.3, 0.15])
    return m.lp(m.soft(thud(d, 135, 40, 0.17, 0.8) * 1.2 + bell_ * 0.55, 1.6), 2900)


@sound("slip", 3, "soft")
def slip(i):
    d = 0.5
    v = rnd(0.9, 1.12)
    squelch = m.sine_glide(d, 210 * v, 480 * v, 4) * hump(d, 0.05, 0.05) * (1 + 0.6 * np.sin(TAU * 34 * m.t_axis(d)))
    return m.lp(squelch * 0.5 + air(d, glide(d, (0, 700), (0.5, 1700), (1, 900)), 0.6, hump(d, 0.06, 0.09)), 3400)


# --- The captains' moves --------------------------------------------------------------------------

def room(x, wet=0.22, decay=0.5):
    """It happens on the pitch: one place, so one channel, with some of the ground round it."""
    return m.reverb(np.pad(x, (0, int(0.1 * RATE))), 1.4, decay * 0.42, wet, 4200)[:, 0]


def pack(*parts):
    n = max(len(p) for p in parts)
    return sum(m.pad_to(p, n) for p in parts)


@sound("ability_ram", 1, "show")
def ability_ram(i):
    d = 1.6
    n = int(d * RATE)
    stomp = sum(m.at(thud(0.4, 130, 46, 0.09, 0.7) * (0.55 + 0.15 * k), s, n) for k, s in enumerate((0.0, 0.2, 0.36)))
    snort = air(d, glide(d, (0, 380), (0.3, 700), (1, 260)), 0.7, hump(d, 0.1, 0.12)) * 0.8
    charge = air(d, glide(d, (0, 200), (1, 640)), 0.9, np.roll(hump(d, 0.35, 0.3), int(0.3 * RATE)) * (m.t_axis(d) > 0.3))
    return room(m.lp(m.soft(stomp, 1.5) + snort + charge * 0.8, 3200))


@sound("ability_undertow", 1, "show")
def ability_undertow(i):
    d = 2.2
    t = m.t_axis(d)
    pull = air(d, glide(d, (0, 1400), (0.6, 380), (1, 160)), 0.8, hump(d, 0.7, 0.4)) * (1 + 0.45 * np.sin(TAU * np.cumsum(glide(d, (0, 2.5), (1, 9))) / RATE))
    deep = tone(glide(d, (0, 96), (0.7, 48), (1, 44))) * hump(d, 0.6, 0.45)
    def bubble():
        f = rnd(180, 520)
        return m.sine_glide(0.07, f, f * 1.8, 3) * hump(0.07, 0.012, 0.018)
    return room(m.lp(pull + deep * 0.9 + grains(d, 40, 0.7, bubble) * 0.35, 3400))


@sound("ability_ghost", 1, "show")
def ability_ghost(i):
    d = 1.5
    out = air(d, glide(d, (0, 500), (0.35, 2200), (1, 900)), 0.4, hump(d, 0.4, 0.1))
    back = np.roll(out[::-1], int(0.12 * RATE)) * 0.6
    sing = sum(tone(glide(d, (0, f), (0.5, f * 1.06), (1, f * 0.99))) * g for f, g in ((294, 0.5), (441, 0.35), (662, 0.16))) * hump(d, 0.35, 0.3)
    return room(m.lp(out * 0.7 + back * 0.6 + sing * 0.55, 4600), 0.4, 0.7)


@sound("ability_grave", 1, "show")
def ability_grave(i):
    d = 2.6
    t = m.t_axis(d)
    moan = sum(tone(glide(d, (0, f * 1.02), (0.4, f), (1, f * 0.9))) * g for f, g in ((73.4, 0.9), (77.8, 0.5), (110, 0.5), (155.6, 0.25))) * hump(d, 0.45, 0.6)
    chill = air(d, glide(d, (0, 700), (0.4, 1500), (1, 500)), 0.35, hump(d, 0.6, 0.45)) * (1 + 0.3 * np.sin(TAU * 5.3 * t))
    return room(m.lp(moan + chill * 0.4 + m.pad_to(thud(0.8, 100, 38, 0.2), len(t)) * 0.8, 3000), 0.35, 0.9)


@sound("ability_hotfoot", 1, "show")
def ability_hotfoot(i):
    d = 1.7
    light = air(d, glide(d, (0, 380), (0.18, 1100), (1, 420)), 1.0, hump(d, 0.1, 0.4))
    flutter = 1 + 1.1 * m.lp(m.noise(d), 14) * 12
    crack = grains(d, 60, 0.5, lambda: m.bp(m.noise(0.02), 900, 3800) * m.exp_env(0.02, 0.0025, 0.0006) * rnd(0.1, 0.8))
    return room(m.lp(light * np.clip(flutter, 0.3, 2) + crack * 0.35 + m.pad_to(thud(0.5, 140, 58, 0.1), int(d * RATE)) * 0.7, 4600), 0.15)


@sound("ability_drum", 1, "show")
def ability_drum(i):
    d = 2.2
    n = int(d * RATE)
    def skin(f, g):
        return modes(1.6, np.array([f, f * 1.59, f * 2.14, f * 2.65]), [0.42, 0.2, 0.12, 0.07], [1, 0.5, 0.3, 0.16]) * g + m.pad_to(m.bp(m.noise(0.1), 200, 1400) * m.exp_env(0.1, 0.012) * g * 0.5, int(1.6 * RATE))
    x = m.at(skin(78, 0.5), 0, n) + m.at(skin(78, 0.7), 0.17, n) + m.at(skin(54, 1.3), 0.36, n)
    wave = air(d, glide(d, (0, 260), (1, 90)), 0.8, np.roll(hump(d, 0.05, 0.4), int(0.36 * RATE)) * (m.t_axis(d) > 0.36))
    return room(m.lp(m.soft(x, 1.3) + wave * 0.8, 2800), 0.25, 0.6)


@sound("ability_icewall", 1, "show")
def ability_icewall(i):
    d = 1.9
    n = int(d * RATE)
    grow = sum(m.at(panel(rnd(150, 260) * (1 + 0.05 * k), 8, 0.07, 0.4) * rnd(0.5, 1), 0.06 * k + rnd(0, 0.02), n) for k in range(12))
    return room(m.lp(grow * 0.5 + ice(d, 90, 0.4, 700, 2900) * 0.22 + m.pad_to(thud(0.8, 110, 40, 0.18), n) + air(d, 300, 0.8, hump(d, 0.3, 0.3)) * 0.6, 4400))


@sound("ability_arc", 1, "show")
def ability_arc(i):
    d = 1.5
    t = m.t_axis(d)
    buzz = m.soft(sum(tone(np.full(len(t), 100.0 * k), 0) / k for k in range(1, 9)), 1.6)
    gate = np.clip(m.lp(np.abs(m.noise(d)), 26) * 3.4 - 2.0, 0, 1.6)
    spark = grains(d, 130, 0.33, lambda: m.bp(m.noise(0.02), 800, 4200) * m.exp_env(0.02, 0.002, 0.0006) * rnd(0.1, 1))
    clap = m.pad_to(thud(0.9, 150, 48, 0.14, 1.0), len(t))
    return room(m.lp(buzz * gate * hump(d, 0.02, 0.35) * 0.5 + spark * 0.42 + clap, 4600), 0.2)


@sound("ability_dust", 1, "show")
def ability_dust(i):
    d = 3.2
    t = m.t_axis(d)
    turn = np.sin(TAU * np.cumsum(glide(d, (0, 1.6), (0.4, 3.6), (1, 2.2))) / RATE)
    wind = air(d, 520 * 2 ** (0.55 * turn) * glide(d, (0, 0.7), (0.4, 1.25), (1, 0.7)), 0.5, hump(d, 0.7, 0.9))
    grit = air(d, 2400, 0.5, hump(d, 0.8, 0.7)) * np.clip(turn, 0, 1)
    y = m.lp(wind * (1 + 0.3 * turn) + grit * 0.16 + air(d, 130, 0.6, hump(d, 0.7, 0.9)) * 0.7, 3800)
    return room(y, 0.15)


@sound("ability_royal", 1, "show")
def ability_royal(i):
    d = 1.9
    n = int(d * RATE)
    # Three great wingbeats and a horn-like fifth opening above them.
    wing = sum(m.at(air(0.36, glide(0.36, (0, 260), (0.4, 620), (1, 240)), 0.7, hump(0.36, 0.09, 0.06)) * g, s, n) for s, g in ((0.0, 1.0), (0.32, 0.85), (0.62, 0.7)))
    def horn(f, a):
        env = hump(d, 0.22, 0.42)
        return sum(tone(np.full(n, f * k) * (1 + 0.003 * np.sin(TAU * 5 * m.t_axis(d))), 0) * env ** (1 + 0.35 * k) / k for k in range(1, 7)) * a
    return room(m.lp(wing * 1.2 + (horn(196, 0.5) + horn(293.7, 0.42) + horn(392, 0.2)) * 0.5, 3600), 0.3, 0.7)


@sound("ability_mud", 1, "show")
def ability_mud(i):
    d = 1.9
    def glop():
        f = rnd(70, 190)
        k = rnd(0.09, 0.2)
        return m.sine_glide(k, f, f * rnd(1.4, 2.2), 2.5) * hump(k, 0.03, 0.035)
    slop = m.bp(m.noise(d), 160, 1100) * hump(d, 0.05, 0.2)
    return room(m.lp(slop * 0.8 + grains(d, 46, 0.5, glop) * 0.8 + m.pad_to(thud(0.7, 105, 40, 0.15), int(d * RATE)), 2300), 0.14)


@sound("ability_zerog", 1, "show")
def ability_zerog(i):
    d = 2.4
    t = m.t_axis(d)
    rise = sum(tone(glide(d, (0, f), (1, f * 1.5)) * (1 + 0.006 * np.sin(TAU * 4.5 * t + p))) * g for f, g, p in ((110, 0.8, 0), (165, 0.5, 1), (220.6, 0.4, 2), (330, 0.2, 3))) * hump(d, 0.7, 0.5)
    hiss = air(d, glide(d, (0, 400), (1, 2000)), 0.4, hump(d, 0.9, 0.35))
    return room(m.lp(rise + hiss * 0.3, 3600), 0.4, 0.9)


# --- The super strike -----------------------------------------------------------------------------

@sound("super_charge", 1, "show")
def super_charge(i):
    d = 4.0
    t = m.t_axis(d)
    e = glide(d, (0, 0.0), (0.12, 0.25), (0.85, 1.0), (0.97, 0.95), (1, 0))
    root = glide(d, (0, 55), (0.9, 110), (1, 112))
    chord = sum(tone(root * k * (1 + 0.004 * np.sin(TAU * 0.7 * t + k))) * g for k, g in ((1, 1), (1.5, 0.5), (2, 0.5), (3, 0.25), (4, 0.13)))
    beat = 0.62 + 0.38 * np.sin(TAU * np.cumsum(glide(d, (0, 2.5), (1, 11))) / RATE)
    wind = air(d, glide(d, (0, 220), (1, 1500)), 0.7)
    return room(m.lp(m.soft(chord * 0.6, 1.2) * e * beat + wind * e ** 2 * 0.45, 4200), 0.25, 0.7)


@sound("super_tick", 3, "ui")
def super_tick(i):
    d = 0.09
    return m.lp(modes(d, [880 * [1, 1.02, 0.98][i], 1790], [0.013, 0.006], [1, 0.25]), 4000)


@sound("super_stop", 2, "show")
def super_stop(i):
    d = 1.0
    f = (196.0, 246.9)[i]
    x = bell(f, d, 0.25) + bell(f * 1.5, d, 0.2) * 0.6 + bell(f * 2, d, 0.16) * 0.4
    return room(m.lp(x + m.pad_to(thud(0.4, 140, 62, 0.07), int(d * RATE)), 4600), 0.18)


@sound("super_launch", 2, "show")
def super_launch(i):
    d = 2.6
    # Not a bang: a deep push that opens out, and the air closing behind it.
    push = m.sine_glide(d, 118, 33, 5) * hump(d, 0.02, 0.42)
    ball = m.pad_to(leather(1.0, 56, 0.7, 0.5), int(d * RATE))
    roar = air(d, glide(d, (0, 420), (0.1, 1300), (1, 240)), 0.9, hump(d, 0.06, 0.5))
    fifth = sum(tone(glide(d, (0, f), (1, f * 0.94))) * g for f, g in ((110, 0.5), (165, 0.35), (220, 0.2))) * hump(d, 0.05, 0.5)
    return room(m.lp(m.soft(push * 1.3 + ball * 0.7 + roar * 0.75 + fifth * 0.5, 1.4), 4200), 0.22, 0.6)


def circular(n, shape, seed_amp=1.0):
    """Noise with a spectrum of your own that repeats after n samples without a seam."""
    f = np.fft.rfftfreq(n, 1 / RATE)
    s = shape(np.maximum(f, 0.5)) * (m.rng.standard_normal(len(f)) + 1j * m.rng.standard_normal(len(f)))
    s[0] = 0
    x = np.fft.irfft(s, n)
    return x / (x.std() + 1e-12) * seed_amp


def band(lo, hi, slope=2):
    return lambda f: 1 / np.sqrt((1 + (lo / f) ** (2 * slope)) * (1 + (f / hi) ** (2 * slope)))


def slow(n, hz, depth=1.0):
    """A slowly wandering 0..1 that joins up with itself."""
    x = circular(n, band(hz * 0.2, hz, 3))
    return np.clip(0.5 + 0.28 * depth * x, 0, 1)


@sound("super_flight", 1, "loop")
def super_flight(i):
    n = 2 * RATE
    t = np.arange(n) / RATE
    x = circular(n, band(260, 900)) * (0.8 + 0.2 * np.sin(TAU * 9 * t)) * 0.7
    x += sum(np.sin(TAU * f * t + p) * g for f, g, p in ((110, 0.5, 0), (165, 0.4, 1), (220, 0.25, 2))) * (0.8 + 0.2 * np.sin(TAU * 12 * t))
    return x


@sound("hype_full", 1, "show")
def hype_full(i):
    x = notes([(0, 220.0, 0.8), (0.09, 329.6, 0.8), (0.18, 440.0, 0.8), (0.30, 659.3, 0.6)], 1.7, 0.36, 0.25)
    under = tone(glide(1.7, (0, 82), (0.3, 110), (1, 110))) * hump(1.7, 0.25, 0.4)
    return room(m.lp(x + under * 0.8 + air(1.7, glide(1.7, (0, 400), (0.3, 1600), (1, 1000)), 0.5, hump(1.7, 0.3, 0.3)) * 0.25, 5000), 0.25)


# --- Menus and the show ---------------------------------------------------------------------------

@sound("ui_move", 3, "ui")
def ui_move(i):
    d = 0.12
    return m.lp(bell(523.3 * [1, 1.03, 0.97][i], d, 0.022, 0.2) + m.bp(m.noise(d), 700, 2200) * m.exp_env(d, 0.003, 0.0006) * 0.12, 3600)


@sound("ui_select", 1, "ui")
def ui_select(i):
    return m.lp(notes([(0, 392, 0.9), (0.055, 587.3, 0.9)], 0.5, 0.09, 0.25) + m.pad_to(thud(0.15, 170, 90, 0.025), int(0.5 * RATE)) * 0.5, 4600)


@sound("ui_back", 1, "ui")
def ui_back(i):
    return m.lp(notes([(0, 440, 0.9), (0.055, 293.7, 0.9)], 0.45, 0.08, 0.2), 3600)


@sound("ui_slide", 1, "ui")
def ui_slide(i):
    d = 0.08
    return m.lp(bell(440, d, 0.012, 0.15), 3000)


@sound("ui_toggle", 1, "ui")
def ui_toggle(i):
    d = 0.2
    n = int(d * RATE)
    click = lambda f: modes(0.05, [f, f * 2.3], [0.01, 0.005], [1, 0.3])
    return m.lp(m.at(click(360), 0, n) + m.at(click(520), 0.045, n), 3600)


@sound("ui_error", 1, "ui")
def ui_error(i):
    return m.lp(notes([(0, 196, 1.0), (0.09, 185, 1.0)], 0.5, 0.07, 0.1), 2000)


@sound("swipe", 2, "show")
def swipe(i):
    d = 0.7
    y = air(d, glide(d, (0, 320), (0.45, 1500), (1, 420)), 0.7, np.sin(np.pi * np.linspace(0, 1, int(d * RATE))) ** 2)
    p = np.linspace(-0.8, 0.8, len(y)) * (1 if i == 0 else -1)
    return np.stack([y * np.sqrt((1 - p) / 2), y * np.sqrt((1 + p) / 2)], axis=1)


@sound("replay_in", 1, "show")
def replay_in(i):
    d = 1.1
    y = air(d, glide(d, (0, 1700), (0.6, 420), (1, 200)), 0.7, hump(d, 0.32, 0.2)) + tone(glide(d, (0, 180), (0.7, 58), (1, 55))) * hump(d, 0.4, 0.17) * 0.8
    return stereo(m.lp(y, 3800), wet=0.25)


@sound("replay_out", 1, "show")
def replay_out(i):
    d = 0.9
    y = air(d, glide(d, (0, 260), (0.6, 1500), (1, 1900)), 0.7, hump(d, 0.42, 0.1)) + tone(glide(d, (0, 58), (0.6, 150), (1, 170))) * hump(d, 0.35, 0.1) * 0.6
    return stereo(m.lp(y, 3800), wet=0.25)


@sound("board_slam", 2, "show")
def board_slam(i):
    d = 0.9
    x = thud(d, 140, 50, 0.1, 0.6) + panel(rnd(105, 120), 9, 0.07, d) * 0.5
    return stereo(m.lp(m.soft(x, 1.3), 3200), wet=0.2)


@sound("count_tick", 1, "ui")
def count_tick(i):
    return stereo(m.lp(bell(293.7, 0.5, 0.09, 0.2) + m.pad_to(thud(0.2, 150, 80, 0.03), int(0.5 * RATE)) * 0.6, 3000), wet=0.15)


@sound("count_go", 1, "show")
def count_go(i):
    return stereo(m.lp(bell(440, 1.0, 0.22, 0.25) + bell(587.3, 1.0, 0.2, 0.25) * 0.7 + m.pad_to(thud(0.4, 140, 60, 0.07), RATE) * 0.8, 4000), wet=0.2)


def brass(f, seconds, attack=0.07, bright=1.0):
    """A small horn section: the brightness follows the breath."""
    n = int(seconds * RATE)
    t = np.arange(n) / RATE
    e = np.clip(t / attack, 0, 1) ** 0.8 * np.clip((seconds - t) / 0.16, 0, 1)
    out = np.zeros(n)
    for cents in (-6, 1, 7):
        vib = 1 + 0.0035 * np.sin(TAU * 5.1 * t + rnd(0, 6)) * np.clip(t / 0.5, 0, 1)
        g = f * 2 ** (cents / 1200) * vib
        for k in range(1, 11):
            out += tone(g * k) * e ** (1 + 0.28 * k) / k ** (1.25 - 0.2 * bright)
    return out / 3


@sound("trophy", 1, "show")
def trophy(i):
    beat = 60 / 108
    n = int(6.6 * RATE)
    x = np.zeros(n)
    # D major, up by way of the sixth, home on a wide chord.
    line = [(0, 293.7, 0.75), (0.75, 293.7, 0.25), (1, 370.0, 1), (2, 493.9, 0.75), (2.75, 440.0, 0.25), (3, 587.3, 1), (4, 659.3, 1), (5, 587.3, 4.2)]
    low = [(0, 146.8, 1), (1, 185.0, 1), (2, 196.0, 1), (3, 220.0, 1), (4, 220.0, 1), (5, 146.8, 4.2), (5, 220.0, 4.2), (5, 370.0, 4.2)]
    for b, f, l in line:
        x += m.at(brass(f, l * beat * 0.96, 0.05) * 0.5, b * beat, n)
    for b, f, l in low:
        x += m.at(brass(f, l * beat * 0.97, 0.08, 0.4) * 0.34, b * beat, n)
    for b, g in ((0, 0.8), (2, 0.6), (4, 0.6), (4.5, 0.6), (5, 1.2)):
        x += m.at(modes(1.4, [58, 93, 124], [0.35, 0.18, 0.1], [1, 0.4, 0.2]) * g * 0.8, b * beat, n)
    return m.reverb(m.lp(x, 4600), 1.8, 0.33, 0.26, 4600)


# --- Weather and places ---------------------------------------------------------------------------

def wrap_add(buffer, x, start):
    """Lays x into a circular buffer."""
    n = len(buffer)
    i = int(start) % n
    while len(x):
        k = min(len(x), n - i)
        buffer[i: i + k] += x[:k]
        x = x[k:]
        i = 0


def ring_room(x, decay=0.6, wet=0.3, bright=4000, seconds=2.0):
    """A room for a loop: circular, so the tail of its end is under its start."""
    n = len(x)
    out = []
    for c in range(2):
        ir = np.zeros(n)
        k = min(n, int(seconds * RATE))
        t = np.arange(k) / RATE
        r = m.lp(m.rng.standard_normal(k), bright, 1) * np.exp(-t / decay)
        r[: int(0.015 * RATE)] *= np.linspace(0, 1, int(0.015 * RATE))
        ir[:k] = r / np.sqrt((r ** 2).sum())
        y = x if x.ndim == 1 else x[:, c]
        out.append(y * (1 - wet) + wet * np.fft.irfft(np.fft.rfft(y) * np.fft.rfft(ir), n))
    return np.stack(out, axis=1)


def wide(make, n, share=0.55):
    """The same kind of noise left and right, partly shared."""
    c, l, r = make(n), make(n), make(n)
    return np.stack([c * share + l * (1 - share), c * share + r * (1 - share)], axis=1)


@sound("rain_loop", 1, "bed")
def rain_loop(i):
    n = 8 * RATE
    x = wide(lambda k: circular(k, band(420, 3000, 2)), n) * (0.75 + 0.25 * slow(n, 0.4))[:, None]
    x += wide(lambda k: circular(k, band(120, 420, 1)), n) * 0.35
    for _ in range(1000):  # The near drops.
        f = rnd(700, 2600)
        g = modes(0.03, [f], [rnd(0.003, 0.009)], [1]) * rnd(0.1, 1.0) ** 2 * 1.5
        p = rnd(0, 1)
        s = rnd(0, n)
        wrap_add(x[:, 0], g * np.sqrt(1 - p), s)
        wrap_add(x[:, 1], g * np.sqrt(p), s)
    return x


@sound("wind_loop", 1, "bed")
def wind_loop(i):
    n = 8 * RATE
    def gusts(k):
        a = slow(k, 0.22, 1.4)
        return circular(k, band(90, 380)) * (0.35 + a) + circular(k, band(420, 760, 3)) * a ** 2 * 0.5
    return wide(gusts, n)


@sound("thunder", 2, "show")
def thunder(i):
    d = 5.0
    n = int(d * RATE)
    x = np.zeros((n, 2))
    # Far off: no crack, only the roll coming in from several places.
    for k in range(9):
        s = rnd(0, 2.6) if k else 0.05
        r = air(3.2, glide(3.2, (0, rnd(110, 190)), (1, 55)), 0.8, hump(3.2, rnd(0.12, 0.4), rnd(0.4, 0.9))) * rnd(0.4, 1)
        x += m.pan(m.at(r, s, n), rnd(-0.7, 0.7))
    return m.lp(x.sum(axis=1), 520)


@sound("bed_scrapyard", 1, "bed")
def bed_scrapyard(i):
    n = 8 * RATE
    t = np.arange(n) / RATE
    hum = sum(np.sin(TAU * f * t + p) * g for f, g, p in ((50, 0.5, 0), (100, 0.7, 1), (150, 0.25, 2), (200, 0.2, 0.5), (300, 0.08, 3))) * (0.8 + 0.2 * slow(n, 0.3))
    pump = np.zeros(n)
    for k in range(4):  # An engine far behind the walls, every two seconds.
        wrap_add(pump, m.lp(thud(1.0, 82, 44, 0.16, 0.8), 380) * rnd(0.8, 1), k * 2 * RATE)
        wrap_add(pump, air(1.0, 420, 0.7, hump(1.0, 0.16, 0.16)) * 0.35, (k * 2 + 0.7) * RATE)
    x = wide(lambda k: circular(k, band(70, 240, 1)) * (0.6 + 0.6 * slow(k, 0.2)), n) * 0.55
    return x + ring_room(pump * 0.8, 0.9, 0.6, 1200) + (hum * 0.28)[:, None]


@sound("bed_docks", 1, "bed")
def bed_docks(i):
    n = 8 * RATE
    def water(k):
        y = np.zeros(k)
        for _ in range(8):  # Swell against the quay.
            s = rnd(1.4, 2.6)
            wrap_add(y, air(s, glide(s, (0, 320), (0.4, rnd(600, 1000)), (1, 360)), 0.8, np.sin(np.pi * np.linspace(0, 1, int(s * RATE))) ** 2) * rnd(0.4, 1), rnd(0, k))
        return y
    x = wide(water, n, 0.3)
    drops = np.zeros(n)
    for _ in range(56):
        f = rnd(260, 700)
        wrap_add(drops, m.sine_glide(0.06, f, f * 1.7, 3) * hump(0.06, 0.01, 0.014) * rnd(0.05, 0.3), rnd(0, n))
    x += ring_room(drops, 0.6, 0.4)
    x += wide(lambda k: circular(k, band(40, 150)), n) * 0.45
    return x


@sound("bed_rooftop", 1, "bed")
def bed_rooftop(i):
    n = 8 * RATE
    t = np.arange(n) / RATE
    x = wide(lambda k: circular(k, band(45, 260, 1)) * (0.6 + 0.6 * slow(k, 0.25)), n)
    for _ in range(6):  # Cars far below.
        s = rnd(2.5, 4.5)
        y = air(s, glide(s, (0, 420), (0.5, 640), (1, 380)), 0.8, np.sin(np.pi * np.linspace(0, 1, int(s * RATE))) ** 2) * rnd(0.12, 0.35)
        p = rnd(0.1, 0.9)
        at_ = rnd(0, n)
        wrap_add(x[:, 0], y * np.sqrt(1 - p), at_)
        wrap_add(x[:, 1], y * np.sqrt(p), at_)
    fan = sum(np.sin(TAU * f * t) * g for f, g in ((59, 0.4), (118, 0.35), (236, 0.12))) * 0.3
    return x + fan[:, None]


@sound("bed_foundry", 1, "bed")
def bed_foundry(i):
    n = 8 * RATE
    t = np.arange(n) / RATE
    x = wide(lambda k: circular(k, band(48, 330, 1)) * (0.75 + 0.5 * slow(k, 3.0)), n)
    x += wide(lambda k: circular(k, band(900, 2600)) * slow(k, 0.35, 1.5) ** 2, n, 0.2) * 0.16
    x += (np.sin(TAU * 41 * t) * (0.6 + 0.4 * np.sin(TAU * 0.3 * t)) * 0.4)[:, None]
    return x


@sound("bed_colosseum", 1, "bed")
def bed_colosseum(i):
    n = 8 * RATE
    t = np.arange(n) / RATE
    x = wide(lambda k: circular(k, band(35, 170, 1)) * (0.7 + 0.5 * slow(k, 0.2)), n)
    x += wide(lambda k: circular(k, band(300, 520, 3)) * slow(k, 0.15, 1.3), n, 0.3) * 0.22  # The vents.
    return ring_room(x, 1.6, 0.5, 1600, 4.0) + ((np.sin(TAU * 60 * t) + 0.5 * np.sin(TAU * 120 * t)) * 0.14)[:, None]


def far(x, wet, bright):
    """Somewhere out there: more of the town than of the thing."""
    return m.reverb(np.pad(x, (0, int(0.2 * RATE))), 1.8, 0.4, wet, bright)[:, 0]


@sound("spot_scrapyard", 2, "far")
def spot_scrapyard(i):
    d = 2.6
    n = int(d * RATE)
    # Something heavy set down, streets away.
    x = sum(m.at(panel(rnd(130, 240), 9, 0.2, 1.2) * g, s, n) for s, g in ((0.05, 1), (rnd(0.3, 0.6), 0.5), (rnd(0.7, 1.0), 0.3)))
    return far(m.lp(x, 1500), 0.7, 1500)


@sound("spot_docks", 2, "far")
def spot_docks(i):
    n = int(2.6 * RATE)
    x = np.zeros(n)
    s = 0.1
    # Gulls, a good way out.
    for k in range(int(rnd(3, 6))):
        l = rnd(0.2, 0.36)
        f = rnd(820, 1050) * glide(l, (0, 0.8), (0.3, 1.25), (1, 0.85))
        call = sum(tone(f * h) * g for h, g in ((1, 0.8), (2, 0.6), (3, 0.3), (4, 0.12))) * hump(l, 0.05, 0.1) * (1 + 0.25 * np.sin(TAU * 38 * m.t_axis(l)))
        x += m.at(call * rnd(0.5, 1), s, n)
        s += l + rnd(0.05, 0.22)
    return far(m.lp(x, 2600), 0.55, 2400)


@sound("docks_horn", 1, "far")
def docks_horn(i):
    d = 4.5
    n = int(d * RATE)
    e = glide(d, (0, 0), (0.12, 0.8), (0.55, 1), (0.8, 0))
    x = sum(tone(np.full(n, f * k) * glide(d, (0, 0.985), (0.1, 1), (1, 0.99))) * e ** (1 + 0.25 * k) / k ** 1.3 for f in (73.4, 87.3) for k in range(1, 8))
    return far(m.lp(x, 620), 0.6, 700)


@sound("spot_rooftop", 2, "far")
def spot_rooftop(i):
    d = 2.4
    n = int(d * RATE)
    if i == 0:  # A car horn down in the streets.
        e = m.at(hump(0.35, 0.03, 0.4), 0.1, n) + m.at(hump(0.3, 0.03, 0.3), 0.55, n)
        x = sum(tone(np.full(n, f * k)) / k ** 1.2 for f in (311, 392) for k in range(1, 6)) * e
    else:  # Something with rotors goes over.
        x = air(d, 170, 0.8, np.sin(np.pi * np.linspace(0, 1, n)) ** 2) * (0.5 + 0.5 * np.tanh(2 * np.sin(TAU * 13 * m.t_axis(d)))) * 2
    return far(m.lp(x, 900), 0.6, 1100)


@sound("spot_foundry", 2, "far")
def spot_foundry(i):
    d = 2.4
    vent = air(d, glide(d, (0, 1500), (1, 900)), 0.7, hump(d, 0.25, 0.5))
    clang = panel(rnd(110, 170), 9, 0.35, d)
    return far(m.lp(vent * (0.8 if i != 1 else 0.15) + clang * (0.2 if i != 1 else 1.0), 1900), 0.6, 1700)


@sound("spot_colosseum", 2, "far")
def spot_colosseum(i):
    d = 4.5
    n = int(d * RATE)
    # A train passes somewhere beyond the concrete.
    e = np.sin(np.pi * np.linspace(0, 1, n)) ** 2
    clack = np.zeros(n)
    for k in range(9):
        for o in (0, 0.13):
            clack += m.at(thud(0.3, 95, 52, 0.05, 0.9), 0.3 + 0.42 * k + o + rnd(-0.01, 0.01), n)
    return far(m.lp((air(d, 95, 0.7) * 1.2 + clack * 0.6) * e, 420), 0.6, 600)


# --- The crowd ------------------------------------------------------------------------------------

VR = 24000  # Voices are sung at half rate: there is nothing of them above 12 kHz at this distance.

VOWELS = {  # First four formants of a man's throat.
    "a": (760, 1180, 2550, 3450), "e": (560, 1780, 2520, 3500), "i": (320, 2200, 2900, 3600), "o": (480, 860, 2450, 3300),
    "u": (340, 780, 2300, 3250), "A": (690, 1600, 2450, 3450), "@": (520, 1350, 2480, 3400), "O": (610, 960, 2450, 3300),
}


class Person:
    """One throat."""

    def __init__(self):
        r = m.rng
        self.woman = r.random() < 0.38
        self.f0 = (205 if self.woman else 118) * np.exp(r.normal(0, 0.13))
        self.size = (1.16 if self.woman else 1.0) * np.exp(r.normal(0, 0.05))
        self.rough = r.uniform(0.006, 0.02)
        self.breath = r.uniform(0.02, 0.09)
        self.tilt = r.uniform(0.7, 1.3)


def sing(who, seconds, pitch, level, vowels, effort=0.5, breath=1.0):
    """pitch and level: curves of [(share, value)...]; vowels: [(share, name)...] it moves through."""
    n = max(int(seconds * VR), 512)
    x = np.linspace(0, 1, n)

    def curve(points):
        ts, vs = zip(*points)
        return np.interp(x, ts, vs)

    def wander(hz):
        k = max(int(seconds * hz) + 3, 4)
        return np.interp(x, np.linspace(0, 1, k), m.rng.standard_normal(k))

    f0 = curve(pitch) * who.f0 * (1 + who.rough * wander(9) + 0.6 * who.rough * wander(45))
    phase = np.cumsum(f0) / VR + m.rng.random()
    p = phase % 1.0
    step_ = f0 / VR
    # The folds open slowly and shut fast: a saw with its corner rounded (polyBLEP).
    saw = 2 * p - 1
    low = p < step_
    high = p > 1 - step_
    a = p / step_
    b = (p - 1) / step_
    saw = saw - np.where(low, a + a - a * a - 1, 0) - np.where(high, b * b + b + b + 1, 0)
    hiss = m.rng.standard_normal(n) * who.breath * breath * (0.45 + 0.55 * (1 - p))
    src = (saw * (1 + 0.10 * wander(30)) + hiss * 1.6) * curve(level)

    size, hop = 1024, 256
    pad = np.pad(src, (size // 2, size))
    frames = (len(pad) - size) // hop + 1
    idx = np.arange(size)[None, :] + hop * np.arange(frames)[:, None]
    win = np.hanning(size + 1)[:-1]
    spec = np.fft.rfft(pad[idx] * win, axis=1)
    f = np.fft.rfftfreq(size, 1 / VR)[None, :]
    share = np.clip(np.arange(frames) * hop / n, 0, 1)
    ts = [v[0] for v in vowels]
    h = np.ones_like(spec, dtype=float)

    for k in range(4):
        fk = np.interp(share, ts, [VOWELS[v[1]][k] for v in vowels])[:, None] * who.size
        if k == 0:  # A mouth opens wide to shout, and the first formant never sits under the note.
            fk = np.maximum(fk * (1 + 0.3 * effort), np.interp(share, x, f0)[:, None] * 1.05)
        bw = (70, 100, 150, 220)[k] * (1 + 0.9 * effort)
        h *= 1 / np.sqrt((1 - (f / fk) ** 2) ** 2 + (f * bw / fk ** 2) ** 2)

    # The upper formants not drawn, and the throat's own slope: a shout is brighter than talk.
    h *= (1 + (f / 1000) ** 2) ** (0.70 + 0.55 * effort - 0.2 * who.tilt)
    h *= 1 / (1 + (f / 6500) ** 4)
    y = np.fft.irfft(spec * h, size, axis=1) * win
    out = np.zeros(len(pad) + size)

    for i in range(frames):
        out[i * hop: i * hop + size] += y[i]

    return out[size // 2: size // 2 + n] * 0.67


def talk(who):
    """A phrase of babble: syllables, stress, a falling line."""
    r = m.rng
    count = int(r.integers(3, 13))
    length = count / r.uniform(4.0, 6.0)
    names = list("aeioAuO@@e")
    pitch, level, vowels = [], [], []
    for k in range(count):
        a, b = k / count, (k + 1) / count
        stress = r.random() < 0.35
        fall = 1.12 - 0.26 * a
        pitch += [(a + 0.02 / count, fall * r.uniform(0.95, 1.05)), ((a + b) / 2, fall * (r.uniform(1.12, 1.35) if stress else r.uniform(0.95, 1.08)))]
        level += [(a, 0.08), (a + 0.3 * (b - a), 1.0 if stress else r.uniform(0.45, 0.75)), (a + 0.75 * (b - a), 0.5)]
        v = names[int(r.integers(len(names)))]
        vowels += [(a + 0.25 * (b - a), v), (a + 0.8 * (b - a), v)]
    level[0] = (0, 0)
    level.append((1, 0))
    return sing(who, length, pitch, level, vowels, 0.1)


def shout(who):
    """One or two calls across the pitch: "oi", "come on", "hey"."""
    r = m.rng
    up = r.uniform(1.7, 2.3) if not who.woman else r.uniform(1.4, 1.9)
    word = [[(0, "O"), (0.5, "O"), (1, "i")], [(0, "e"), (0.7, "i"), (1, "i")], [(0, "@"), (0.35, "O"), (1, "O")], [(0, "A"), (1, "a")], [(0, "o"), (1, "u")]][int(r.integers(5))]
    double = r.random() < 0.4
    level = [(0, 0), (0.08, 0.8), (0.3, 1), (0.42, 0.12), (0.52, 1), (0.8, 0.7), (1, 0)] if double else [(0, 0), (0.1, 0.9), (0.45, 1), (0.8, 0.55), (1, 0)]
    return sing(who, r.uniform(0.3, 0.55) * (1.7 if double else 1), [(0, up * 0.82), (0.3, up * 1.05), (0.7, up), (1, up * 0.7)], level, word, 0.8)


def cry():
    return "aaAOe"[int(m.rng.integers(5))]


def hold(who, seconds, up, start="e", end="a", rise=0.25, drop=0.8, attack=0.12):
    """A long open cry."""
    r = m.rng
    a = min(attack / seconds, 0.6)
    level = [(0, 0), (a * 0.5, 0.55), (a, 1), (0.6, r.uniform(0.75, 1)), (0.85, 0.45), (1, 0)]
    return sing(who, seconds, [(0, up * (1 - rise)), (min(a * 1.4, 0.7), up), (0.7, up * r.uniform(0.93, 1.05)), (1, up * drop)], sorted(level), [(0, start), (min(a * 1.5, 0.7), end), (1, end)], 0.85)


def laugh(who):
    r = m.rng
    count = int(r.integers(4, 9))
    level, pitch = [(0, 0)], []
    for k in range(count):
        a = k / count
        level += [(a + 0.02, 0.06), (a + 0.25 / count, 1 - 0.07 * k), (a + 0.65 / count, 0.12)]
        pitch.append((a, (1.7 if not who.woman else 1.5) * (1.1 - 0.35 * a) * r.uniform(0.95, 1.05)))
    level.append((1, 0))
    return sing(who, count / r.uniform(4.6, 5.8), pitch, sorted(level), [(0, "a"), (1, "@")], 0.35, 3.0)


def clap_sound():
    d = 0.05
    n = int(d * VR)
    t = np.arange(n) / VR
    f = rnd(750, 1650)
    x = m.rng.standard_normal(n) * np.exp(-t / rnd(0.004, 0.009)) * np.minimum(t / 0.0008, 1)
    lo, hi = f * 0.65, min(f * 1.7, 5000)
    return signal.sosfilt(signal.butter(1, [lo, hi], "bandpass", fs=VR, output="sos"), x) * 1.7


def finger_whistle(seconds=None):
    """Two fingers in the mouth, somewhere up in the stand."""
    d = seconds or rnd(0.35, 0.9)
    n = int(d * VR)
    x = np.linspace(0, 1, n)
    f = rnd(1500, 2100)
    shape = [[0.85, 1.1, 1.0], [1.0, 1.25, 0.8], [0.8, 1.0, 1.3]][int(m.rng.integers(3))]
    freq = f * np.interp(x, [0, 0.45, 1], shape)
    y = np.sin(TAU * np.cumsum(freq) / VR) + 0.25 * signal.sosfilt(signal.butter(1, [1300, 2600], "bandpass", fs=VR, output="sos"), m.rng.standard_normal(n))
    return y * np.interp(x, [0, 0.12, 0.8, 1], [0, 1, 0.8, 0])


class Stands:
    """Three depths of seats round the pitch, mixed apart: near ones clear, far ones only room."""

    ROWS = ((9, 20, 10000, 0.14), (22, 48, 6000, 0.34), (50, 110, 3400, 0.6))  # Metres from, to; what the air leaves; how much room.

    def __init__(self, seconds, loop, tail=1.6):
        self.loop = loop
        self.n = int(seconds * VR)
        self.total = self.n if loop else self.n + int(tail * VR)
        self.rows = [np.zeros((self.total, 2)) for _ in self.ROWS]
        self.waves = [(k, rnd(0, TAU), rnd(1.5, 4)) for k in (2, 3, 5)]

    def surge(self, start, side):
        """Noise goes round a ground in waves: part of it swells while another draws breath."""
        t = start * VR / self.n
        return 1 + 0.32 * sum(np.sin(TAU * k * t + p + side * w) for k, p, w in self.waves) / 1.5

    def seat(self):
        """More people the further back you look."""
        row = int(m.rng.choice(3, p=(0.18, 0.40, 0.42)))
        lo, hi = self.ROWS[row][:2]
        return row, rnd(lo, hi), rnd(-0.95, 0.95)

    def add(self, x, start, seat, gain=1.0):
        row, distance, side = seat
        g = gain * 14.0 / distance
        a = (side + 1) * np.pi / 4
        late = int(abs(side) * 0.0006 * VR)
        for c, (level, wait) in enumerate(((np.cos(a), late if side > 0 else 0), (np.sin(a), late if side < 0 else 0))):
            level = 0.25 + 0.75 * level  # Nobody sits in one ear only.
            i = int(start * VR) + wait
            if self.loop:
                wrap_add(self.rows[row][:, c], x * g * level, i)
            elif i < self.total:
                i = max(i, 0)
                k = min(len(x), self.total - i)
                self.rows[row][i: i + k, c] += x[:k] * g * level

    def thicken(self, copies, rows=(1, 2)):
        """Thousands behind the hundreds: the far rows again at other speeds, places and sides."""
        for row in rows:
            base = self.rows[row]
            n = len(base)
            total = base.copy()
            for _ in range(copies):
                y = self.others(base, rnd(0.89, 1.12))
                total += (y[:, ::-1] if m.rng.random() < 0.5 else y) * rnd(0.5, 0.9)
            self.rows[row] = total / np.sqrt(1 + copies * 0.7)

    def others(self, x, speed):
        """The same rows with other throats: played a little slower or faster, from somewhere else."""
        n = len(x)
        i = np.arange(n) * speed
        if not self.loop:
            i = i - rnd(0, 0.14) * VR
            return np.stack([np.interp(i, np.arange(n), x[:, c], left=0, right=0) for c in range(2)], axis=1)
        # A loop played at another speed no longer meets itself: its end fades into what came before its start.
        k = VR
        i = np.arange(-k, n) * speed + rnd(0, n)
        y = np.stack([np.interp(i, np.arange(n), x[:, c], period=n) for c in range(2)], axis=1)
        a = np.linspace(0, np.pi / 2, k)[:, None]
        out = y[k:].copy()
        out[-k:] = out[-k:] * np.cos(a) + y[:k] * np.sin(a)
        return np.roll(out, int(rnd(0, n)), axis=0)

    def render(self, wet=1.0, env=None):
        n = self.total
        size = n if self.loop else n + 2 * VR
        out = np.zeros((size, 2))
        for (lo, hi, cut, room_), row in zip(self.ROWS, self.rows):
            decay = 0.11 + hi / 520
            for c in range(2):
                k = min(int(1.6 * VR), size)
                t = np.arange(k) / VR
                ir = m.rng.standard_normal(k) * np.exp(-t / decay) * np.minimum(t / 0.03, 1)
                sos = signal.butter(1, min(cut * 0.8, 5000), "low", fs=VR, output="sos")
                ir = signal.sosfilt(sos, ir)
                ir *= room_ * wet / np.sqrt((ir ** 2).sum())
                ir[0] += 1 - room_ * 0.7
                for _ in range(7):  # The first walls and roofs.
                    ir[int(rnd(0.012, 0.02 + hi / 700) * VR)] += room_ * rnd(-0.22, 0.22)
                f = np.fft.rfftfreq(size, 1 / VR)
                gain = 1 / np.sqrt(1 + (f / cut) ** 2) / np.sqrt(1 + (170 / np.maximum(f, 1)) ** 4)
                out[:, c] += np.fft.irfft(np.fft.rfft(row[:, c], size) * np.fft.rfft(ir, size) * gain, size)
        up = signal.resample(out, size * RATE // VR, axis=0)
        return up


def people(count):
    return [Person() for _ in range(count)]


def fill(stands, count, make, gap, gain=1.0):
    """`count` people who each keep doing it, with pauses about `gap` seconds long."""
    seconds = stands.total / VR if stands.loop else stands.n / VR
    for who in people(count):
        seat = stands.seat()
        t = rnd(-gap - 1, 0) + 0.0
        end = seconds + t if stands.loop else seconds
        while t < end:
            x = make(who)
            if stands.loop and t + len(x) / VR > end + 0.5:
                break
            stands.add(x, t % seconds if stands.loop else max(t, 0), seat, gain * rnd(0.6, 1.2) * stands.surge(t, seat[2]))
            t += len(x) / VR + m.rng.exponential(gap)


def fill_claps(stands, count, gain=0.6, env=None, spread=1.0):
    """People clapping, each to a beat of their own."""
    seconds = stands.n / VR
    for _ in range(count):
        seat = stands.seat()
        beat = 1 / rnd(3.2, 4.8)
        t = rnd(0, 0.5 * spread)
        end = seconds if env is None else seconds * rnd(0.55, 1)
        sounds_ = [clap_sound() for _ in range(3)]
        while t < end:
            g = 1.0 if env is None else np.interp(t / seconds, *env)
            stands.add(sounds_[int(m.rng.integers(3))], t, seat, gain * g * rnd(0.6, 1.1))
            t += beat * rnd(0.9, 1.1)


@sound("crowd_calm", 1, "loop")
def crowd_calm(i):
    s = Stands(13, True)
    fill(s, 120, talk, 1.3)
    fill(s, 9, laugh, 9, 0.7)
    fill(s, 8, shout, 11, 0.45)
    s.thicken(3)
    return s.render()


@sound("crowd_engaged", 1, "loop")
def crowd_engaged(i):
    s = Stands(12, True)
    fill(s, 95, talk, 0.8, 1.2)
    fill(s, 60, shout, 3.2, 0.85)
    fill(s, 34, lambda w: hold(w, rnd(0.7, 1.6), 1.5 if w.woman else 1.75, "O", "a", 0.12, 0.8, 0.2), 4.0, 0.6)
    for _ in range(5):
        s.add(finger_whistle(), rnd(0, 12), (2, rnd(60, 100), rnd(-0.9, 0.9)), 0.35)
    s.thicken(3)
    return s.render()


@sound("crowd_tense", 1, "loop")
def crowd_tense(i):
    s = Stands(12, True)
    fill(s, 46, talk, 0.6, 1.3)
    fill(s, 60, lambda w: hold(w, rnd(1.2, 2.8), rnd(1.25, 1.6), "u", "O", 0.16, 0.95, 0.5), 1.6, 0.6)
    fill(s, 80, shout, 1.5, 1.15)
    fill_claps(s, 8, 0.4)
    s.thicken(3)
    return s.render()


@sound("crowd_roar", 1, "loop")
def crowd_roar(i):
    s = Stands(12, True)
    fill(s, 90, lambda w: hold(w, rnd(0.9, 2.4), rnd(1.6, 2.2) if w.woman else rnd(1.8, 2.8), "A", cry(), 0.18, 0.8, 0.2), 0.8, 0.8)
    fill(s, 95, shout, 0.7, 1.3)
    fill_claps(s, 26, 0.45)
    for _ in range(14):
        s.add(finger_whistle(), rnd(0, 12), (2, rnd(55, 100), rnd(-0.9, 0.9)), 0.4)
    s.thicken(3)
    return s.render()


def cheer(seconds, count, swell, high=1.0, claps=60, whistles=10):
    s = Stands(seconds, False)
    for who in people(count):
        seat = s.seat()
        # Everyone sees it go in, and nobody at quite the same moment.
        t = m.rng.gamma(2.2, swell / 2.2) + seat[1] * 0.0015
        first = True
        stay = seconds * rnd(0.4, 0.95)
        while t < stay:
            up = (rnd(1.6, 2.2) if who.woman else rnd(2.0, 3.0)) * high * (1 - 0.18 * t / seconds)
            length = rnd(1.5, 2.9) if first else rnd(0.7, 1.9)
            length = min(length, max(seconds - t, 0.5))
            fade_ = np.interp(t / seconds, [0, 0.45, 1], [1, 0.8, 0.25])
            s.add(hold(who, length, up, "e" if m.rng.random() < 0.6 else "O", cry(), 0.3 if first else 0.12, 0.75, 0.35 if first else 0.15), t, seat, fade_)
            t += length + rnd(0.15, 0.6)
            first = False
    fill_claps(s, claps, 1.3, ([0, 0.15, 0.4, 0.8, 1], [0, 0.2, 1, 0.8, 0]))
    for _ in range(whistles):
        s.add(finger_whistle(), rnd(seconds * 0.2, seconds * 0.8), (2, rnd(50, 100), rnd(-0.9, 0.9)), 0.5)
    s.thicken(4)
    return s.render()


def out_fade(x, start, seconds):
    t = np.arange(len(x)) / RATE
    return x * (np.clip((seconds - t) / (seconds - start), 0, 1) ** 1.4)[:, None]


@sound("crowd_goal", 4, "crowd")
def crowd_goal(i):
    return out_fade(cheer(5.8, 150, (0.42, 0.5, 0.36, 0.46)[i]), 3.0, 6.4)


@sound("crowd_goal_away", 2, "crowd")
def crowd_goal_away(i):
    # One corner of the ground.
    return out_fade(cheer(4.2, 42, 0.4, 1.0, 22, 4), 2.4, 5.2)


def together(seconds, count, make, spread=0.12, thick=4, gain=1.0):
    s = Stands(seconds, False)
    for who in people(count):
        seat = s.seat()
        s.add(make(who), abs(m.rng.normal(0, spread)) + seat[1] * 0.0015, seat, gain * rnd(0.6, 1.1))
    s.thicken(thick)
    return s


@sound("crowd_gasp", 3, "crowd")
def crowd_gasp(i):
    def ooh(w):
        l = rnd(1.3, 2.2)
        up = rnd(1.35, 1.8)
        return sing(w, l, [(0, up * 0.8), (0.3, up * 1.08), (0.6, up), (1, up * 0.66)], [(0, 0), (0.14, 0.6), (0.3, 1), (0.6, 0.6), (1, 0)], [(0, "u"), (0.3, "o"), (0.7, "O"), (1, "u")], 0.6)
    return together(2.6, 150, ooh, 0.10 + 0.02 * i).render()


@sound("crowd_groan", 3, "crowd")
def crowd_groan(i):
    def aww(w):
        l = rnd(1.4, 2.4)
        up = rnd(1.3, 1.7)
        return sing(w, l, [(0, up), (0.2, up * 1.04), (1, up * 0.58)], [(0, 0), (0.12, 0.9), (0.4, 0.8), (1, 0)], [(0, "A"), (0.35, "O"), (1, "u")], 0.45, 1.6)
    return together(2.8, 140, aww, 0.14).render()


@sound("crowd_applause", 2, "crowd")
def crowd_applause(i):
    s = Stands(4.4, False, 1.2)
    fill_claps(s, 230, 3.2, ([0, 0.08, 0.3, 0.7, 1], [0.1, 0.7, 1, 0.75, 0.1]))
    for who in people(24):
        s.add(shout(who) if m.rng.random() < 0.6 else hold(who, rnd(0.7, 1.4), 1.9), rnd(0.1, 2.6), s.seat(), 0.2)
    s.thicken(4)
    return out_fade(s.render(), 3.0, 5.4)


@sound("crowd_boo", 2, "crowd")
def crowd_boo(i):
    s = Stands(4.2, False)
    for who in people(130):
        l = rnd(1.4, 2.8)
        up = rnd(1.05, 1.4)
        s.add(sing(who, l, [(0, up), (0.3, up * 1.02), (1, up * 0.82)], [(0, 0), (0.15, 0.9), (0.6, 0.8), (1, 0)], [(0, "u"), (1, "u")], 0.4), m.rng.gamma(2, 0.35), s.seat(), rnd(0.6, 1.1))
    for _ in range(9):
        s.add(finger_whistle(rnd(0.6, 1.3)), rnd(0.3, 3.0), (2, rnd(50, 100), rnd(-0.9, 0.9)), 0.45)
    s.thicken(4)
    return s.render()


@sound("crowd_whistles", 1, "crowd")
def crowd_whistles(i):
    s = Stands(3.0, False)
    for _ in range(26):
        s.add(finger_whistle(rnd(0.5, 1.4)), min(m.rng.gamma(2, 0.4), 1.7), (2, rnd(50, 105), rnd(-0.95, 0.95)), rnd(1.0, 2.2))
    fill(s, 30, shout, 1.5, 0.22)
    x = s.render()
    return np.stack([m.lp(x[:, 0], 3600), m.lp(x[:, 1], 3600)], axis=1)


@sound("crowd_ole", 2, "crowd")
def crowd_ole(i):
    def ole(w):
        up = (1.75 if w.woman else 1.5) * rnd(0.95, 1.06) * 145 / w.f0 * (1.35 if w.woman else 1)
        return sing(w, 1.05, [(0, up * 0.84), (0.26, up * 0.86), (0.34, up * 1.12), (0.6, up * 1.1), (1, up * 0.9)], [(0, 0), (0.06, 0.75), (0.2, 0.7), (0.28, 0.12), (0.38, 1), (0.7, 0.8), (1, 0)], [(0, "o"), (0.26, "o"), (0.36, "e"), (1, "e")], 0.7)
    return together(1.7, 150, ole, 0.045).render()


@sound("crowd_laugh", 2, "crowd")
def crowd_laugh(i):
    s = Stands(2.8, False)
    for who in people(70):
        s.add(laugh(who), m.rng.gamma(2, 0.2), s.seat(), rnd(0.6, 1.1))
    for who in people(50):
        s.add(hold(who, rnd(0.8, 1.6), rnd(1.4, 1.9), "o", "O", 0.3, 0.75, 0.25), m.rng.gamma(2, 0.1), s.seat(), 0.6)
    s.thicken(3)
    return s.render()


@sound("crowd_shout", 5, "far")
def crowd_shout(i):
    s = Stands(1.4, False)
    s.add(shout(Person()), 0.02, (0, rnd(14, 20), rnd(-0.7, 0.7)), 1.0)
    if i % 2:
        s.add(shout(Person()), rnd(0.25, 0.6), (1, rnd(24, 34), rnd(-0.7, 0.7)), 1.0)
    return s.render().mean(axis=1)


@sound("crowd_swell", 1, "crowd")
def crowd_swell(i):
    s = Stands(6.0, False)
    for who in people(140):
        seat = s.seat()
        t = rnd(0, 1.2)
        while t < 5.0:
            k = t / 5.0
            l = rnd(1.0, 2.2)
            s.add(hold(who, l, (1.2 + 1.1 * k) * rnd(0.92, 1.1), "u" if k < 0.4 else "O", "O" if k < 0.4 else "a", 0.12, 1.02, 0.5), t, seat, 0.15 + 0.85 * k ** 1.3)
            t += l + rnd(0.05, 0.4)
    fill_claps(s, 50, 0.6, ([0, 0.3, 0.8, 1], [0, 0.25, 1, 0.4]))
    s.thicken(4)
    return out_fade(s.render(), 5.2, 7.6)


def drum(low=62, g=1.0):
    """The big drum at the back of the stand."""
    n = int(0.6 * VR)
    t = np.arange(n) / VR
    f = low * (1 + 0.8 * np.exp(-t / 0.02))
    x = np.sin(TAU * np.cumsum(f) / VR) * np.exp(-t / 0.13)
    skin = signal.sosfilt(signal.butter(1, [180, 1100], "bandpass", fs=VR, output="sos"), m.rng.standard_normal(n)) * np.exp(-t / 0.018)
    return (x * 1.5 + skin * 0.8) * np.minimum(t / 0.002, 1) * g


def chorus(bpm, bars, tune, root, vowel, drums, claps, count=95):
    """A song without words: a tune of (beat, length, semitones), sung by everyone who knows it."""
    beat = 60 / bpm
    s = Stands(bars * 4 * beat, True)
    for who in people(count):
        seat = s.seat()
        late = m.rng.normal(0.02, 0.028) + seat[1] * 0.0009
        off = 2 ** (m.rng.normal(0, 0.28) / 12)
        shift = 1 if not who.woman else 2  # Women an octave above.
        for b, l, semi in tune:
            if m.rng.random() < 0.06:
                continue  # Out of breath.
            f = root * shift * 2 ** (semi / 12) * off
            length = l * beat * rnd(0.86, 0.97)
            a = min(0.05 / length, 0.3)
            x = sing(who, length, [(0, f / who.f0 * 0.94), (min(a * 1.6, 0.5), f / who.f0), (1, f / who.f0 * 0.985)], [(0, 0), (a, 1), (0.7, 0.85), (1, 0)], [(0, vowel), (1, vowel)], 0.75)
            s.add(x, b * beat + late + rnd(-0.012, 0.012), seat, 0.9)
    s.thicken(3)
    for b, low, g in drums:
        for k in range(3):
            s.add(drum(low * rnd(0.97, 1.03), g), b * beat + rnd(0, 0.012), (1, 26 + 6 * k, (-0.35, 0.1, 0.5)[k]), 1.7)
    for b in claps:
        for _ in range(130):
            s.add(clap_sound(), b * beat + abs(m.rng.normal(0.01, 0.022)), s.seat(), 1.5)
    return s.render()


@sound("chant_1", 1, "loop")
def chant_1(i):
    # 96 a minute, major: broad, arms out.
    tune = [(0, 1, 7), (1, 0.5, 7), (1.5, 0.5, 9), (2, 2, 12), (4, 1, 9), (5, 1, 7), (6, 2, 4), (8, 1, 2), (9, 0.5, 4), (9.5, 0.5, 7), (10, 2, 9), (12, 1.5, 7), (13.5, 0.5, 4), (14, 2, 0)]
    return chorus(96, 4, tune, 146.8, "o", [(b, 60, 1.0 if b % 4 == 0 else 0.6) for b in range(0, 16, 2)] + [(15.5, 74, 0.5)], [])


@sound("chant_2", 1, "loop")
def chant_2(i):
    # 112, minor: a stamp that climbs.
    tune = [(0, 0.5, 0), (0.5, 0.5, 0), (1, 1, 3), (2, 1, 5), (3, 1, 3), (4, 0.5, 0), (4.5, 0.5, 0), (5, 1, 3), (6, 2, 7), (8, 0.5, 8), (8.5, 0.5, 8), (9, 1, 7), (10, 1, 5), (11, 1, 3), (12, 1, -2), (13, 0.5, 2), (13.5, 0.5, 3), (14, 2, 0)]
    drums_ = [(b + o, 58 if o == 0 else 72, g) for b in range(0, 16, 4) for o, g in ((0, 1.0), (1.5, 0.6), (2, 0.8), (3.5, 0.5))]
    return chorus(112, 4, tune, 164.8, "O", drums_, [b + 1 for b in range(0, 16, 2)])


@sound("chant_3", 1, "loop")
def chant_3(i):
    # 126: a call, and hands and drums for an answer.
    tune = [(0, 1.5, 7), (1.5, 0.5, 5), (2, 1.5, 7), (8, 1.5, 7), (9.5, 0.5, 5), (10, 1.5, 2)]
    answer = [4, 5, 6, 6.5, 7, 12, 13, 14, 14.5, 15]
    return chorus(126, 4, tune, 155.6, "a", [(b, 64, 0.9) for b in answer] + [(0, 56, 0.8), (8, 56, 0.8)], answer)


@sound("crowd_claps", 1, "loop")
def crowd_claps(i):
    # Two bars at 120: hands over their heads before a corner.
    return chorus(120, 2, [], 150, "a", [(0, 58, 0.9), (4, 58, 0.9)], [0, 1, 2, 2.5, 3, 4, 5, 6, 6.5, 7], 0)


# --- Running it -----------------------------------------------------------------------------------

def run(name):
    f, take, kind = JOBS[name]
    m.rng = np.random.default_rng(zlib.crc32(name.encode()))  # The same file every time, on its own.
    return finish(name, f(take), kind)


def check():
    """What can be known without ears. Loops: the jump over the seam against the jumps beside it."""
    total = 0
    bad = 0
    print(f"{'name':20} {'sec':>6} {'ch':>2} {'peak':>6} {'rms':>6} {'loud':>6} {'dc':>8} {'seam':>5} {'centre':>6} {'>5k':>5} {'rise ms':>7}")
    for name in JOBS:
        path = os.path.join(OUT, name + ".wav")
        if not os.path.exists(path):
            print("MISSING", name)
            bad += 1
            continue
        total += os.path.getsize(path)
        rate, data = wavfile.read(path)
        x = data / 32768.0
        x = x if x.ndim == 2 else x[:, None]
        kind = JOBS[name][2]
        loop = kind in ("loop", "bed")
        db = lambda v: 20 * np.log10(max(v, 1e-6))
        f, p = signal.welch(x.mean(axis=1), rate, nperseg=min(4096, len(x)))
        centre = (f * p).sum() / p.sum()
        treble = p[f > 5000].sum() / p.sum()
        level = np.sqrt(np.convolve((x ** 2).mean(axis=1), np.ones(240) / 240, "same"))
        top = level.max()
        rise = (np.argmax(level > 0.8 * top) - np.argmax(level > 0.1 * top)) / rate * 1000
        steps = np.abs(np.diff(x, axis=0)).max(axis=1)
        seam = np.abs(x[0] - x[-1]).max() / (np.percentile(steps, 99) + 1e-9) if loop else 0
        notes_ = []
        if rate != 48000:
            notes_.append("RATE")
        if np.abs(x).max() > 0.9:
            notes_.append("PEAK")
        if np.abs(x.mean()) > 0.001:
            notes_.append("DC")
        if seam > 1.5:
            notes_.append("SEAM")
        if not loop and np.abs(x[-1]).max() > 0.002:
            notes_.append("END")
        bad += len(notes_) > 0
        print(f"{name:20} {len(x) / rate:6.2f} {x.shape[1]:2} {db(np.abs(x).max()):6.1f} {db(np.sqrt((x ** 2).mean())):6.1f} {loudness(x, loop):6.1f} {x.mean():8.5f} {seam:5.2f} {centre:6.0f} {treble * 100:4.1f}% {rise:7.0f} {' '.join(notes_)}")
    print(f"{len(JOBS)} files, {total / 1e6:.1f} MB, {bad} to look at")
    return bad


if __name__ == "__main__":
    wanted = sys.argv[1:]
    if "--check" in wanted:
        sys.exit(1 if check() else 0)
    names = [n for n in JOBS if not wanted or any(n.startswith(w) for w in wanted)]
    with ProcessPoolExecutor(max(1, (os.cpu_count() or 4) - 4)) as pool:
        for line in pool.map(run, names):
            print(line, flush=True)
