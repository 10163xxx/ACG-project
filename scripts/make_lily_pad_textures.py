"""Synthesize a real-looking lily-pad albedo and height texture pair.

The pads read as paper cutouts on a flat pond: the old texture was a
subtle radial darkening whose veins never surfaced. This script draws
the structure a real Nymphaea leaf shows from above:

- primary and secondary radial veins, raised, tapering to the rim;
- intervein mottling and a slight glaucous (blue-green) cast;
- dark red-brown speckle flecks;
- a bright rim ring and a darker waterline edge.

Outputs 512x512 RGB P6 PPMs (albedo + height-encoded albedo) in
polar layout centred at 0.5/0.5, matching the pad mesh UVs.
"""

import math

import numpy as np
from PIL import Image, ImageFilter

SIZE = 512
CENTER = SIZE / 2.0

# Polar grids: radius in [0, 1] from the pad centre, angle in [0, 2pi).
xs, ys = np.meshgrid(
    np.arange(SIZE, dtype=np.float64),
    np.arange(SIZE, dtype=np.float64),
)

dx = xs - CENTER
dy = ys - CENTER

radius = np.sqrt(dx * dx + dy * dy) / (SIZE * 0.5)
radius = np.clip(radius, 0.0, 2.0)

angle = np.arctan2(dy, dx)


def smooth_noise(blur_radius, seed):
    """Organic smooth noise: white noise, gaussian blurred, rescaled.

    The pad UVs only sample the inscribed circle, so the un-tiled
    texture borders never surface.
    """
    rng = np.random.default_rng(seed)
    noise = (rng.random((SIZE, SIZE)) * 255.0).astype(np.uint8)

    image = Image.fromarray(noise, mode="L")
    image = image.filter(ImageFilter.GaussianBlur(radius=blur_radius))

    smoothed = np.asarray(image).astype(np.float64) / 255.0

    low = smoothed.min()
    high = smoothed.max()

    return (smoothed - low) / max(high - low, 1e-9)


# --- Vein skeleton ----------------------------------------------------
# Eight primary veins radiate from the centre with angular jitter, each
# carrying paired secondary veins that fork toward the rim.

vein_field = np.zeros((SIZE, SIZE))
rng = np.random.default_rng(20261130)

PRIMARY_VEINS = 9

for k in range(PRIMARY_VEINS):
    spine = 2.0 * math.pi * k / PRIMARY_VEINS + 0.35 * rng.random()

    # Angular width of the primary vein: wide at the base, tapering.
    delta = np.arctan2(np.sin(angle - spine), np.cos(angle - spine))
    width = 0.060 * (1.0 - 0.55 * radius) + 0.010

    primary = np.exp(-0.5 * (delta / width) ** 2)
    primary *= np.clip(radius * 1.15, 0.0, 1.0)  # fade at centre

    vein_field += primary

    # Secondary veins fork off both sides, curving toward the rim.
    for side in (-1, 1):
        offset = spine + side * (0.32 + 0.2 * rng.random())
        delta2 = np.arctan2(np.sin(angle - offset), np.cos(angle - offset))
        width2 = 0.038 * (1.0 - 0.4 * radius) + 0.009

        # Secondary veins only occupy the outer half, curving with r.
        fork = np.exp(-0.5 * (delta2 / width2) ** 2)
        fork *= np.clip((radius - 0.30) * 2.2, 0.0, 1.0)
        fork *= np.exp(-1.5 * np.abs(delta))  # stay near their primary

        vein_field += 0.55 * fork

vein_field = np.clip(vein_field, 0.0, 1.0)

# Fine radial striations between veins.
striation = 0.5 + 0.5 * np.cos(angle * 46 + 3.0 * smooth_noise(6.0, 11))
striation *= np.clip(radius * 1.4, 0.0, 1.0)

# Intervein mottling.
mottle = smooth_noise(5.0, 23)
mottle_blotch = smooth_noise(16.0, 41)

# Speckle flecks: sparse dark red-brown dots, denser toward the rim.
speckle_seed = smooth_noise(1.2, 87)
speckle = (speckle_seed > 0.965).astype(np.float64)
speckle *= np.clip((radius - 0.25) * 1.6, 0.0, 1.0)

# Rim ring: bright rim band then the dark waterline edge.
rim = np.exp(-((radius - 0.94) / 0.035) ** 2)
waterline = np.exp(-((radius - 0.995) / 0.05) ** 2)

# --- Albedo ------------------------------------------------------------
# Glaucous base: darker and bluer than the water so pads separate.
base = np.zeros((SIZE, SIZE, 3))

green_dark = np.array([0.062, 0.125, 0.050])
green_light = np.array([0.150, 0.270, 0.100])

t = np.clip(0.20 + 0.40 * mottle + 0.25 * mottle_blotch, 0.0, 1.0)
base = (1.0 - t)[..., None] * green_dark + t[..., None] * green_light

# Veins read as pale yellow-green ridges.
vein_color = np.array([0.245, 0.350, 0.155])
base = base * (1.0 - 0.30 * vein_field[..., None]) + \
    vein_color * 0.30 * vein_field[..., None]

base += (0.008 * striation)[..., None] * np.array([0.9, 1.0, 0.6])

# Speckles: dark red-brown.
speckle_color = np.array([0.180, 0.075, 0.055])
base = base * (1.0 - 0.85 * speckle[..., None]) + \
    speckle_color * 0.85 * speckle[..., None]

# Rim highlight and waterline shadow.
base += (0.03 * rim)[..., None] * np.array([1.0, 1.1, 0.8])
base -= (0.07 * waterline)[..., None]

base = np.clip(base, 0.0, 1.0)

# --- Height ------------------------------------------------------------
# Veins are the dominant relief; add a gentle centre dome, a rim roll
# and fine striation ripple.
height = 0.30
height += 0.55 * vein_field
height += 0.10 * striation
height += 0.22 * np.exp(-((radius / 0.35) ** 2))
height += 0.30 * rim
height -= 0.15 * waterline
height += 0.06 * (mottle - 0.5)
height = np.clip(height, 0.0, 1.0)

# --- Write P6 PPMs -----------------------------------------------------
def write_ppm(path, array):
    data = (np.clip(array, 0.0, 1.0) * 255.0 + 0.5).astype(np.uint8)
    with open(path, "wb") as handle:
        handle.write(f"P6\n{SIZE} {SIZE}\n255\n".encode("ascii"))
        handle.write(data.tobytes())


write_ppm(
    "assets/textures/lily_pad_vein.ppm",
    base,
)

# Blur the height channel: an unblurred vein gradient sends the bump
# normals skyward (the same pitfall as the old pad texture).
height_image = Image.fromarray(
    (np.clip(height, 0.0, 1.0) * 255.0).astype(np.uint8), mode="L"
)
height_image = height_image.filter(ImageFilter.GaussianBlur(radius=2.5))

height_soft = (
    np.asarray(height_image).astype(np.float64) / 255.0
)

write_ppm(
    "assets/textures/lily_pad_vein_height.ppm",
    np.stack([height_soft, height_soft, height_soft], axis=-1),
)

print("wrote lily_pad_vein.ppm and lily_pad_vein_height.ppm")
