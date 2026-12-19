"""Generates the textures used by the gallery scenes (scene/gallery_scenes.cpp).

Everything is authored procedurally so the maps are self-made and
tileable where a scene repeats them. Color maps are written in linear
values, the space ImageTexture samples in; data maps (height, normal,
metallic, roughness) are linear by definition.

Outputs (P6 PPM, 512x512) in assets/gallery/:
    tiles_color.ppm        tiled floor with fine hatching, for the
                           adaptive mipmap comparison
    bricks_height.ppm      running-bond brick height field
    bricks_normal.ppm      tangent-space normal map derived from it
    paint_color.ppm        painted metal albedo
    paint_metallic.ppm     bare-metal mask (white = metal)
    paint_roughness.ppm    roughness of paint and bare metal

Run from the repository root:
    py scripts/make_gallery_textures.py
"""
from pathlib import Path

import numpy as np

SIZE = 512
OUTPUT_DIRECTORY = Path("assets") / "gallery"


def srgb_to_linear(value: float) -> float:
    value = min(max(value, 0.0), 1.0)
    if value <= 0.04045:
        return value / 12.92
    return ((value + 0.055) / 1.055) ** 2.4


def write_ppm(name: str, channels: np.ndarray) -> None:
    """channels: array (SIZE, SIZE, 3) or (SIZE, SIZE) in [0, 1]."""
    if channels.ndim == 2:
        channels = np.repeat(channels[:, :, None], 3, axis=2)

    data = np.clip(np.round(channels * 255.0), 0, 255).astype(np.uint8)

    OUTPUT_DIRECTORY.mkdir(parents=True, exist_ok=True)

    with open(OUTPUT_DIRECTORY / name, "wb") as file:
        file.write(b"P6\n%d %d\n255\n" % (SIZE, SIZE))
        file.write(data.tobytes())

    print(f"wrote {OUTPUT_DIRECTORY / name}")


def value_noise(cells: int, rng: np.random.Generator) -> np.ndarray:
    """Smooth, tileable value noise in [0, 1] from a random lattice."""
    lattice = rng.random((cells, cells))

    coordinates = np.linspace(0.0, cells, SIZE, endpoint=False)
    low = np.floor(coordinates).astype(int)
    t = coordinates - low
    # Smoothstep keeps the interpolation crease-free.
    t = t * t * (3.0 - 2.0 * t)

    low0 = low % cells
    low1 = (low + 1) % cells

    top = lattice[np.ix_(low0, low0)] * (1.0 - t)[None, :] \
        + lattice[np.ix_(low0, low1)] * t[None, :]
    bottom = lattice[np.ix_(low1, low0)] * (1.0 - t)[None, :] \
        + lattice[np.ix_(low1, low1)] * t[None, :]

    return top * (1.0 - t)[:, None] + bottom * t[:, None]


def smoothstep(edge0: float, edge1: float, value: np.ndarray) -> np.ndarray:
    t = np.clip((value - edge0) / (edge1 - edge0), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def make_tiles(rng: np.random.Generator) -> None:
    """Eight by eight terracotta tiles with light grout and a fine
    hatch inside every tile, the detail that aliases without
    mipmaps."""
    tiles = 8
    tile_size = SIZE // tiles
    grout_half = 1.5

    y, x = np.mgrid[0:SIZE, 0:SIZE].astype(float)
    row = np.floor(y / tile_size).astype(int)
    column = np.floor(x / tile_size).astype(int)

    local_x = np.mod(x, tile_size)
    local_y = np.mod(y, tile_size)
    edge = np.minimum(
        np.minimum(local_x, tile_size - 1 - local_x),
        np.minimum(local_y, tile_size - 1 - local_y),
    )

    # Per-tile tone variation from a hash of the tile indices.
    tone = 0.5 + 0.5 * np.sin(row * 12.9898 + column * 78.233) \
        + 0.25 * np.sin(row * 3.17 + column * 5.31)
    tone = np.mod(tone, 1.0)

    face = np.stack(
        [
            0.62 + 0.16 * tone,
            0.34 + 0.10 * tone,
            0.22 + 0.07 * tone,
        ],
        axis=2,
    )

    # Fine diagonal hatch: a one-pixel darker line every three pixels.
    hatch = 0.82 + 0.18 * (((x + y).astype(int) % 3) != 0)
    face = face * hatch[:, :, None]

    grout = np.array([0.78, 0.74, 0.68])
    weight = smoothstep(grout_half, grout_half + 1.5, edge)[:, :, None]
    color = grout * (1.0 - weight) + face * weight

    linear = np.where(
        color <= 0.04045,
        color / 12.92,
        ((color + 0.055) / 1.055) ** 2.4,
    )
    write_ppm("tiles_color.ppm", linear)


def brick_height(rng: np.random.Generator) -> np.ndarray:
    """Running-bond bricks as a height field: raised faces, a bevel
    and recessed mortar."""
    brick_length = SIZE // 4
    brick_height = SIZE // 8
    mortar_half = 3.0
    bevel = 9.0

    y, x = np.mgrid[0:SIZE, 0:SIZE].astype(float)
    row = np.floor(y / brick_height).astype(int)

    shifted = np.mod(x + (row % 2) * (brick_length // 2), brick_length)
    local_y = np.mod(y, brick_height)

    edge = np.minimum(
        np.minimum(shifted, brick_length - shifted),
        np.minimum(local_y, brick_height - local_y),
    )

    column = np.floor(
        (x + (row % 2) * (brick_length // 2)) / brick_length
    ).astype(int)

    # Every brick sits at its own height, with a slight tilt.
    identity = np.mod(
        np.sin(row * 91.7 + column * 47.3) * 43758.5, 1.0
    )
    tilt_x = (shifted / brick_length - 0.5) * 0.10 * (identity - 0.5)
    tilt_y = (local_y / brick_height - 0.5) * 0.10 * (identity - 0.5)

    face = 0.72 + 0.18 * identity + 2.0 * (tilt_x + tilt_y)
    face = face + 0.05 * (value_noise(96, rng) - 0.5)
    mortar = 0.08 + 0.05 * value_noise(48, rng)

    weight = smoothstep(mortar_half, mortar_half + bevel, edge)
    return mortar * (1.0 - weight) + face * weight


def make_bricks(rng: np.random.Generator) -> None:
    height = brick_height(rng)
    write_ppm("bricks_height.ppm", height)

    # Image rows run from v = 1 at the top to v = 0 at the bottom, so
    # the height gradient along +v is minus the row gradient.
    gradient_x = (np.roll(height, -1, axis=1) - np.roll(height, 1, axis=1)) * 0.5
    gradient_y = (np.roll(height, -1, axis=0) - np.roll(height, 1, axis=0)) * 0.5

    strength = 9.0
    normal = np.stack(
        [
            -gradient_x * strength,
            gradient_y * strength,
            np.ones_like(height),
        ],
        axis=2,
    )
    normal /= np.linalg.norm(normal, axis=2)[:, :, None]

    write_ppm("bricks_normal.ppm", normal * 0.5 + 0.5)


def make_painted_metal(rng: np.random.Generator) -> None:
    """Paint flaking off a metal sheet. One mask drives the albedo,
    the metallic map and the roughness map."""
    field = 0.60 * value_noise(6, rng) \
        + 0.28 * value_noise(12, rng) \
        + 0.12 * value_noise(24, rng)

    bare = smoothstep(0.50, 0.54, field)
    metallic = bare

    paint_roughness = 0.62 + 0.10 * value_noise(32, rng)
    metal_roughness = 0.22 + 0.16 * value_noise(20, rng)
    roughness = paint_roughness * (1.0 - bare) + metal_roughness * bare
    write_ppm("paint_metallic.ppm", metallic)
    write_ppm("paint_roughness.ppm", roughness)

    paint = np.array([0.10, 0.32, 0.50])
    paint = paint * (0.85 + 0.30 * value_noise(16, rng))[:, :, None]
    metal = np.array([0.82, 0.83, 0.86])

    color = paint * (1.0 - bare)[:, :, None] + metal * bare[:, :, None]
    color = np.clip(color, 0.0, 1.0)

    linear = np.where(
        color <= 0.04045,
        color / 12.92,
        ((color + 0.055) / 1.055) ** 2.4,
    )
    write_ppm("paint_color.ppm", linear)


def main() -> None:
    # The lattice noise is deterministic so the figures regenerate
    # identically.
    rng = np.random.default_rng(20261219)

    make_tiles(rng)
    make_bricks(rng)
    make_painted_metal(rng)


if __name__ == "__main__":
    main()
