"""Detail textures for surfaces painted in code: gritty, PS2-era surface detail made from scratch.

Writes tiling 512 x 512 images to Assets/Textures/Surfaces as uncompressed 32-bit TGA
(top-left origin, BGRA), which Engine/Runtime/Procedural/SurfaceTextures.cpp reads at track build time.
Every image is a colour *multiplier*: 128 means x1.0, so the game keeps its per-track tints
and painted lines and only takes the grain, wear and grime from here. Alpha is a mask
(described per image) the game uses for gloss.

    python tools/SurfaceTextures/make_surface_textures.py [--seed N] [--preview DIR]

The look: low resolution, hard contrast in the middle frequencies (stones, stains, cracks,
seams), a coarse value palette, and dirt everywhere. Nothing is a photo: noise is spectral
(FFT band-passed white noise, so it tiles), stones and cracks are wrapped Voronoi cells.
Needs numpy and Pillow.
"""

from __future__ import annotations

import argparse
import os
import struct

import numpy as np

SIZE = 512


# --- Tiling building blocks ----------------------------------------------------------------

def band_noise(rng: np.random.Generator, lo: float, hi: float, size: int = SIZE) -> np.ndarray:
    """Periodic noise with energy between `lo` and `hi` cycles per tile, normalised 0..1."""
    white = rng.standard_normal((size, size))
    fy = np.fft.fftfreq(size)[:, None] * size
    fx = np.fft.fftfreq(size)[None, :] * size
    f = np.sqrt(fx * fx + fy * fy)
    # Soft band edges, with a 1/f tilt so the low end dominates like real weathering.
    mask = np.clip((f - lo * 0.7) / (lo * 0.6 + 1e-6), 0, 1) * np.clip((hi * 1.3 - f) / (hi * 0.6 + 1e-6), 0, 1)
    mask /= np.maximum(f, 1.0) ** 0.6
    out = np.real(np.fft.ifft2(np.fft.fft2(white) * mask))
    out -= out.min()
    return out / max(out.max(), 1e-9)


def fbm(rng: np.random.Generator, base: float, octaves: int, size: int = SIZE) -> np.ndarray:
    total = np.zeros((size, size))
    amp = 1.0
    norm = 0.0
    f = base
    for _ in range(octaves):
        total += amp * band_noise(rng, f, f * 2.0, size)
        norm += amp
        amp *= 0.5
        f *= 2.0
    return total / norm


def voronoi(rng: np.random.Generator, cell: int, warp: np.ndarray | None = None, size: int = SIZE):
    """Wrapped jittered-grid Voronoi: (F1, F2, cell id) per pixel. `cell` must divide size."""
    n = size // cell
    jitter = rng.random((n, n, 2)) * cell
    ids = rng.random((n, n))
    yy, xx = np.mgrid[0:size, 0:size].astype(np.float64)
    if warp is not None:
        xx = xx + warp[0]
        yy = yy + warp[1]
    cx = np.floor(xx / cell).astype(int)
    cy = np.floor(yy / cell).astype(int)
    f1 = np.full((size, size), 1e9)
    f2 = np.full((size, size), 1e9)
    best = np.zeros((size, size))
    for oy in (-1, 0, 1):
        for ox in (-1, 0, 1):
            gx = cx + ox
            gy = cy + oy
            wx = gx % n
            wy = gy % n
            px = gx * cell + jitter[wy, wx, 0]
            py = gy * cell + jitter[wy, wx, 1]
            d = np.hypot(xx - px, yy - py)
            closer = d < f1
            f2 = np.where(closer, f1, np.minimum(f2, d))
            best = np.where(closer, ids[wy, wx], best)
            f1 = np.where(closer, d, f1)
    return f1, f2, best


def walk_mask(rng: np.random.Generator, walks: int, steps: int, width: float, turn: float, size: int = SIZE) -> np.ndarray:
    """Wandering strokes (tar sealant, cracks, scratches) drawn with wrap-around."""
    from PIL import Image, ImageDraw

    img = Image.new("L", (size, size), 0)
    draw = ImageDraw.Draw(img)
    for _ in range(walks):
        x, y = rng.random() * size, rng.random() * size
        a = rng.random() * np.pi * 2
        w = max(1, int(round(width * (0.6 + 0.8 * rng.random()))))
        for _ in range(steps):
            a += rng.normal() * turn
            nx, ny = x + np.cos(a) * 3.0, y + np.sin(a) * 3.0
            for dx in (-size, 0, size):
                for dy in (-size, 0, size):
                    draw.line((x + dx, y + dy, nx + dx, ny + dy), fill=255, width=w)
            x, y = nx % size, ny % size
    return np.asarray(img, dtype=np.float64) / 255.0


def blur(a: np.ndarray, radius: float) -> np.ndarray:
    """Periodic Gaussian blur through the FFT (keeps the tile seamless)."""
    size = a.shape[0]
    fy = np.fft.fftfreq(size)[:, None]
    fx = np.fft.fftfreq(size)[None, :]
    g = np.exp(-2 * (np.pi * radius) ** 2 * (fx * fx + fy * fy))
    if a.ndim == 3:
        return np.stack([np.real(np.fft.ifft2(np.fft.fft2(a[..., c]) * g)) for c in range(a.shape[2])], axis=-1)
    return np.real(np.fft.ifft2(np.fft.fft2(a) * g))


def posterize(rgb: np.ndarray, levels: int, rng: np.random.Generator) -> np.ndarray:
    """A coarse value palette with a little dither: the period's crunchy gradients."""
    d = (rng.random(rgb.shape[:2])[..., None] - 0.5) / levels
    return np.round((rgb + d) * levels) / levels


def to_multiplier(rgb: np.ndarray, contrast: float = 1.0) -> np.ndarray:
    """Normalise so the mean luminance maps to 128 (x1.0), then push the detail away from it
    by `contrast` (it has to survive the game's lighting, fog and grade); 0..255 floats."""
    lum = rgb @ np.array([0.2126, 0.7152, 0.0722])
    rgb = rgb / max(lum.mean(), 1e-6) * 0.5
    rgb = 0.5 + (rgb - 0.5) * contrast
    return np.clip(rgb * 255.0, 0, 255)


# --- The images ----------------------------------------------------------------------------

def asphalt(rng: np.random.Generator):
    """6 m of worn city asphalt. Alpha: tar sealant and oil (glossier than the rest)."""
    size = SIZE
    base = np.full((size, size, 3), 0.42)
    # Weathering: big lighter/darker blotches of differently aged binder.
    blotch = fbm(rng, 2, 4)
    base *= (0.72 + 0.56 * blotch)[..., None]
    # Aggregate at two sizes: pale chips standing proud of the dark binder.
    for cell, share, tone in ((8, 0.42, 0.55), (4, 0.5, 0.35)):
        f1, _, ids = voronoi(rng, cell)
        r = cell * (0.22 + 0.25 * ids)
        stone = np.clip((r - f1) / 1.2, 0, 1) * (ids < share)
        shade = 0.75 + 0.6 * np.modf(ids * 37.0)[0]
        warm = np.stack([1.04, 1.0, 0.95])
        cool = np.stack([0.95, 0.98, 1.04])
        tint = np.where((np.modf(ids * 91.0)[0] > 0.5)[..., None], warm, cool)
        base = base * (1 - tone * stone[..., None]) + (base * shade[..., None] * 1.55 * tint) * (tone * stone[..., None])
    # Fine grit and pits.
    grit = rng.random((size, size))
    base *= (0.86 + 0.28 * grit)[..., None]
    base *= np.where(grit > 0.985, 0.45, 1.0)[..., None]
    # Crack network: warped Voronoi edges, only where the road is old.
    warp = (band_noise(rng, 3, 10) - 0.5) * 30, (band_noise(rng, 3, 10) - 0.5) * 30
    f1, f2, _ = voronoi(rng, 64, warp)
    edge = np.clip(1.0 - (f2 - f1) / 1.6, 0, 1)
    old = np.clip((fbm(rng, 2, 3) - 0.48) * 6, 0, 1)
    base *= (1 - 0.65 * edge * old)[..., None]
    # Tar sealant snaking over cracks, and dark oil drips.
    tar = walk_mask(rng, 5, 70, 2.5, 0.12)
    tar = np.clip(blur(tar, 0.8) * 1.4, 0, 1)
    base = base * (1 - 0.6 * tar[..., None]) + 0.05 * tar[..., None]
    oil = np.clip((band_noise(rng, 6, 24) - 0.7) * 5, 0, 1) * old
    base *= (1 - 0.45 * oil)[..., None]
    # Rectangular patch repairs with hard seams.
    patch_mask = np.zeros((size, size))
    for _ in range(3):
        w, h = rng.integers(60, 170), rng.integers(80, 220)
        x0, y0 = rng.integers(0, size), rng.integers(0, size)
        ys = (np.arange(h) + y0) % size
        xs = (np.arange(w) + x0) % size
        patch_mask[np.ix_(ys, xs)] = 1.0
    seam = np.clip(patch_mask - blur(patch_mask, 1.2), 0, 1) * 3
    base *= (1 - 0.1 * patch_mask)[..., None]
    base *= (1 - 0.45 * np.clip(seam, 0, 1))[..., None]
    rgb = posterize(np.clip(base, 0, 1), 40, rng)
    gloss = np.clip(tar + oil * 0.8 + seam * 0.3, 0, 1)
    return to_multiplier(rgb, 1.8), gloss * 255.0


def concrete(rng: np.random.Generator):
    """A 4 m panel of poured concrete: pits, pour lines, rain streaks, cracks. Alpha: damp."""
    size = SIZE
    mottle = fbm(rng, 3, 5)
    base = np.stack([0.6, 0.59, 0.56]) * (0.75 + 0.5 * mottle)[..., None]
    # Aggregate showing through the cement skin.
    f1, _, ids = voronoi(rng, 4)
    agg = np.clip((1.6 - f1) / 1.0, 0, 1) * (ids < 0.35)
    base *= (1 + 0.18 * agg * (np.modf(ids * 53)[0] - 0.4))[..., None]
    # Air pits (bug holes): small dark dots with a lit lower lip.
    pits = rng.random((size, size)) > 0.9975
    pit = blur(pits.astype(float), 0.9) * 9
    base *= (1 - 0.4 * np.clip(pit, 0, 1))[..., None]
    # Horizontal pour lines every ~1 m, wavering.
    yy = np.arange(size)[:, None] + (band_noise(rng, 2, 6) - 0.5) * 10
    pour = np.clip(1 - np.abs(np.modf(yy / 128.0)[0] - 0.5) * 2 / 0.025, 0, 1)
    base *= (1 - 0.22 * pour)[..., None]
    # Rain streaks: vertical runs stretched from noise, heavier near the top of each lift.
    streak_src = rng.random((size // 16, size))
    streaks = np.repeat(streak_src, 16, axis=0)
    streaks = blur(streaks, 1.5)
    streaks = np.clip((streaks - 0.52) * 6, 0, 1) * (0.5 + 0.5 * fbm(rng, 2, 2))
    base = base * (1 - 0.35 * streaks[..., None]) + np.stack([0.1, 0.09, 0.07]) * 0.35 * streaks[..., None]
    # Hairline cracks.
    cracks = walk_mask(rng, 6, 70, 1.0, 0.5)
    base *= (1 - 0.5 * cracks)[..., None]
    # Moss and soot in low spots.
    low = np.clip((band_noise(rng, 3, 12) - 0.68) * 4, 0, 1)
    base = base * (1 - 0.4 * low[..., None]) + np.stack([0.14, 0.15, 0.08]) * 0.4 * low[..., None]
    rgb = posterize(np.clip(base, 0, 1), 36, rng)
    damp = np.clip(streaks * 0.7 + low, 0, 1)
    return to_multiplier(rgb, 1.5), damp * 255.0


def grime(rng: np.random.Generator):
    """A facade's weathering, laid over the building atlas 1:1: soot runs, water stains,
    dusty mottling, scuffs. Mostly darkening. Alpha: soot (rougher)."""
    size = SIZE
    mottle = fbm(rng, 3, 5)
    m = 0.82 + 0.3 * mottle
    # Soot runs: long vertical drips of varying length.
    runs = np.zeros((size, size))
    for _ in range(110):
        x = rng.integers(0, size)
        y0 = rng.integers(0, size)
        length = rng.integers(30, 260)
        w = rng.integers(2, 9)
        strength = 0.3 + 0.6 * rng.random()
        ys = (np.arange(length) + y0) % size
        fade = np.linspace(1, 0, length) ** 1.5 * strength
        for k in range(w):
            runs[ys, (x + k) % size] = np.maximum(runs[ys, (x + k) % size], fade * (1 - abs(k - w / 2) / (w / 2 + 1)))
    runs = blur(runs, 1.2)
    m = m * (1 - 0.45 * runs)
    # Big tide marks of old water damage.
    tide = band_noise(rng, 2, 6) + (band_noise(rng, 16, 48) - 0.5) * 0.12
    rim = np.clip(1 - np.abs(tide - 0.64) / 0.015, 0, 1)
    m *= 1 - 0.08 * rim - 0.05 * np.clip((tide - 0.64) * 8, 0, 1)
    # Scuffs and grit.
    m *= 0.9 + 0.2 * rng.random((size, size))
    rgb = np.stack([m * 1.0, m * 0.97, m * 0.92], axis=-1)
    rgb = posterize(np.clip(rgb * 0.5, 0, 1), 48, rng) * 2.0
    soot = np.clip(runs * 1.5 + rim * 0.5, 0, 1)
    return to_multiplier(rgb, 1.4), soot * 255.0


def grit(rng: np.random.Generator):
    """Ground grit: dirt clods, pebbles and dust for verges and lots. Alpha: unused (255)."""
    size = SIZE
    m = 0.7 + 0.6 * fbm(rng, 3, 5)
    f1, _, ids = voronoi(rng, 8)
    pebble = np.clip((8 * (0.15 + 0.2 * ids) - f1) / 1.0, 0, 1) * (ids < 0.3)
    m = m * (1 - 0.3 * pebble) + pebble * (0.7 + 0.8 * np.modf(ids * 17)[0]) * 0.3
    m *= 0.8 + 0.4 * rng.random((size, size))
    clods = np.clip((band_noise(rng, 10, 40) - 0.66) * 5, 0, 1)
    m *= 1 - 0.35 * clods
    rgb = np.stack([m * 1.03, m, m * 0.94], axis=-1)
    rgb = posterize(np.clip(rgb * 0.5, 0, 1), 40, rng) * 2.0
    return to_multiplier(rgb, 1.3), np.full((size, size), 255.0)


# --- Output --------------------------------------------------------------------------------

def write_tga(path: str, rgb: np.ndarray, alpha: np.ndarray) -> None:
    h, w = alpha.shape
    bgra = np.empty((h, w, 4), dtype=np.uint8)
    bgra[..., 0] = np.clip(rgb[..., 2] + 0.5, 0, 255)
    bgra[..., 1] = np.clip(rgb[..., 1] + 0.5, 0, 255)
    bgra[..., 2] = np.clip(rgb[..., 0] + 0.5, 0, 255)
    bgra[..., 3] = np.clip(alpha + 0.5, 0, 255)
    # Uncompressed true colour, 32 bpp, descriptor 0x28: top-left origin, 8 alpha bits.
    header = struct.pack("<BBBHHBHHHHBB", 0, 0, 2, 0, 0, 0, 0, 0, w, h, 32, 0x28)
    with open(path, "wb") as f:
        f.write(header)
        f.write(bgra.tobytes())


def main() -> None:
    root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--seed", type=int, default=2004)
    parser.add_argument("--out", default=os.path.join(root, "Assets", "Textures", "Surfaces"))
    parser.add_argument("--preview", default="", help="Also write PNG previews (tiled 2 x 2) here")
    args = parser.parse_args()
    os.makedirs(args.out, exist_ok=True)

    images = {"asphalt": asphalt, "concrete": concrete, "grime": grime, "grit": grit}
    for index, (name, make) in enumerate(images.items()):
        rng = np.random.default_rng(args.seed * 31 + index)
        rgb, alpha = make(rng)
        path = os.path.join(args.out, name + ".tga")
        write_tga(path, rgb, alpha)
        print(f"{name}: {path}  mean {rgb.mean():.1f}  min {rgb.min():.0f}  max {rgb.max():.0f}")
        if args.preview:
            from PIL import Image

            os.makedirs(args.preview, exist_ok=True)
            tile = np.tile(np.clip(rgb * 0.45, 0, 255), (2, 2, 1)).astype(np.uint8)
            Image.fromarray(tile).save(os.path.join(args.preview, f"tex_{name}.png"))


if __name__ == "__main__":
    main()
