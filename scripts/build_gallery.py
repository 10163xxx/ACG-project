"""Renders the feature gallery and composes the figures in results/figures.

Each figure groups the panels that demonstrate one section of the
project announcement (path tracing and lighting, materials, textures,
environment lighting, participating media, camera effects and the
acceleration structure). The panels are rendered by the path tracer:

    path_tracer --scene gallery --test <panel>

and kept as results/renders/gallery_<panel>.jpg (hyphens in a panel
name become underscores, as in the renderer's own output names).
Measured numbers that
appear in the figures (BVH node counts, benchmark timings, the Russian
roulette timing) come from the runs made here and are stored next to
the figures, so the figures always describe the current build.

Usage, from the repository root, after a Release build:

    py scripts/build_gallery.py                 # everything
    py scripts/build_gallery.py --quick         # half-size draft
    py scripts/build_gallery.py --only materials, volumes
    py scripts/build_gallery.py --skip-render   # recompose the figures only
    py scripts/build_gallery.py --exe build\\Release\\path_tracer.exe

Requires Pillow, NumPy and Matplotlib.
"""
import argparse
import colorsys
import json
import math
import re
import subprocess
import sys
import time
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
RENDERS = ROOT / "results" / "renders"
FIGURES = ROOT / "results" / "figures"
MEASUREMENTS = FIGURES / "measurements.json"
PANEL_WIDTH = 960
PANEL_HEIGHT = 540
TITLE_HEIGHT = 52

# Every gallery panel, by --test name.
PANELS = [
    "light-point",
    "light-bsdf-only",
    "light-mis",
    "materials",
    "principled-grid",
    "textures-plain",
    "textures-mapped",
    "textures-aliased",
    "textures-filtered",
    "hdr-rainforest",
    "hdr-sky",
    "hdr-forest",
    "volumes",
    "camera-1spp",
    "camera-pinhole",
    "camera-thin-lens",
    "bvh-scene",
    "bvh-mesh",
]

# Images a panel writes besides its own.
EXTRA_OUTPUTS = {"light-mis": ["gallery_light_mis_raw"]}


def image_name(panel):
    """The JPEG a panel is kept as, matching the renderer's PPM name."""
    return "gallery_" + panel.replace("-", "_")


# ---------------------------------------------------------------------------
# Rendering
# ---------------------------------------------------------------------------

def find_executable(override):
    if override:
        return Path(override).resolve()

    return ROOT / "build" / "Release" / "path_tracer.exe"


def run_renderer(exe, panel, extra=()):
    """Renders one panel and returns the parsed lines of interest."""
    command = [str(exe), "--scene", "gallery", "--test", panel, *map(str, extra)]

    started = time.time()
    result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True)
    output = result.stdout.replace("\r", "\n")

    if result.returncode != 0:
        sys.stderr.write(output[-2000:] + "\n" + result.stderr[-2000:] + "\n")
        raise RuntimeError(f"{panel}: renderer exited with {result.returncode}")

    info = {"wall_seconds": time.time() - started}

    match = re.search(r"Render time: ([\d.]+) seconds", output)
    if match:
        info["render_seconds"] = float(match.group(1))

    match = re.search(r"Render complete: (\S+)", output)
    if match:
        info["ppm"] = ROOT / match.group(1)

    match = re.search(
        r"\[bvh\] nodes: (\d+), leaves: (\d+), primitives: (\d+), "
        r"max leaf size: (\d+), max depth: (\d+)",
        output,
    )
    if match:
        info["bvh"] = dict(
            zip(
                ["nodes", "leaves", "primitives", "max_leaf_size", "max_depth"],
                map(int, match.groups()),
            )
        )

    return info


def read_ppm(path):
    """Reads the ASCII (P3) images the renderer writes."""
    tokens = []
    with open(path, "r") as file:
        for line in file:
            if not line.startswith("#"):
                tokens.extend(line.split())

    assert tokens[0] == "P3", f"{path} is not an ASCII PPM"
    width, height = int(tokens[1]), int(tokens[2])

    pixels = np.array(tokens[4 : 4 + 3 * width * height], dtype=np.uint8)
    image = Image.frombytes("RGB", (width, height), pixels.tobytes())
    path.unlink()
    return image


def render_panels(exe, quick, panels=PANELS):
    print("Rendering gallery panels...")
    infos = {}

    for panel in panels:
        size = ["--width", PANEL_WIDTH // 2, "--height", PANEL_HEIGHT // 2] if quick else []
        info = run_renderer(exe, panel, size)

        image = read_ppm(info["ppm"])
        image.save(RENDERS / f"{image_name(panel)}.jpg", quality=95)

        for name in EXTRA_OUTPUTS.get(panel, []):
            read_ppm(RENDERS / f"{name}.ppm").save(RENDERS / f"{name}.jpg", quality=95)

        print(
            f"  {panel:20s} {image.size[0]}x{image.size[1]}  "
            f"{info.get('render_seconds', 0.0):7.1f} s"
        )
        infos[panel] = info

    return infos


# ---------------------------------------------------------------------------
# Measurements quoted in the figures
# ---------------------------------------------------------------------------

def measure_russian_roulette(exe):
    """Render time with and without Russian roulette, and how far the
    two images apart. Both estimate the same radiance, so their whole
    difference is sampling noise.

    Runs before the figure panels: it reuses a panel's output path and
    the figure renders overwrite it afterwards.
    """
    print("Measuring Russian roulette...")
    size = ["--width", "480", "--height", "270", "--samples", "64"]
    images = {}
    seconds = {}

    for label, depth in (("on", "5"), ("off", "1000")):
        info = run_renderer(exe, "light-mis", [*size, "--rr-depth", depth])
        seconds[label] = info["render_seconds"]
        images[label] = np.asarray(
            read_ppm(RENDERS / "gallery_light_mis_raw.ppm"), dtype=float
        )
        read_ppm(info["ppm"])

    difference = images["on"] - images["off"]
    rms = math.sqrt(float(np.mean(difference ** 2)))
    mean = float(np.mean(images["on"]))

    print(
        f"  with RR {seconds['on']:.1f} s, without {seconds['off']:.1f} s; "
        f"images differ by an RMS of {rms / mean:.1%} of the mean (noise only)"
    )

    return {
        "on_seconds": seconds["on"],
        "off_seconds": seconds["off"],
        "rms_over_mean": rms / mean,
    }


def run_benchmark(exe):
    """Trace times of the linear list, the median BVH and the SAH BVH."""
    print("Running the BVH benchmark...")
    benchmark = exe.parent / "benchmark_bvh.exe"
    spheres, rays, repetitions = 4000, 100000, 5
    layouts = {}

    for layout in ("uniform", "clustered"):
        result = subprocess.run(
            [str(benchmark), str(spheres), str(rays), str(repetitions), layout],
            cwd=ROOT, capture_output=True, text=True,
        )

        if result.returncode != 0:
            raise RuntimeError(f"benchmark failed:\n{result.stdout}\n{result.stderr}")

        assert "Result consistency: PASS" in result.stdout, result.stdout
        trace = {}

        for method, key in (
            ("Linear HittableList", "linear"),
            ("Median BVH", "median"),
            ("SAH BVH", "sah"),
        ):
            match = re.search(
                re.escape(method) + r"\s+(\S+)\s+([\d.]+)\s+\d+", result.stdout
            )
            assert match, f"no row for {method}:\n{result.stdout}"
            trace[key] = float(match.group(2))

        layouts[layout] = trace

        print(
            f"  {layout:9s} linear {trace['linear']:8.1f} ms  "
            f"median {trace['median']:7.1f} ms  SAH {trace['sah']:7.1f} ms"
        )

    return {
        "spheres": spheres, "rays": rays, "repetitions": repetitions, "layouts": layouts
    }


# ---------------------------------------------------------------------------
# Figure composition
# ---------------------------------------------------------------------------

def load_font(size, bold=False):
    try:
        return ImageFont.truetype("arialbd.ttf" if bold else "arial.ttf", size)
    except OSError:
        return ImageFont.load_default()


FONT_TITLE = load_font(30, bold=True)
FONT_CAPTION = load_font(21)
FONT_LABEL = load_font(19, bold=True)
FONT_NOTE = load_font(18)
CAPTION_LINE = 30
CAPTION_PADDING = 12
MEASURE = ImageDraw.Draw(Image.new("RGB", (8, 8)))


def wrap(text, font, max_width):
    """Splits text into lines that fit max_width pixels."""
    lines = []

    for paragraph in text.split("\n"):
        words = paragraph.split(" ")
        line = ""

        for word in words:
            candidate = word if not line else line + " " + word

            if line and MEASURE.textlength(candidate, font=font) > max_width:
                lines.append(line)
                line = word
            else:
                line = candidate

        lines.append(line)

    return lines


def depth_color(fraction):
    """The overlay's node colors: hue 0.66 (blue) at the root to 0 (red)."""
    return tuple(round(255 * c) for c in colorsys.hsv_to_rgb(0.66 - 0.66 * fraction, 0.95, 1.0))


def panel_image(name):
    return Image.open(RENDERS / f"{image_name(name)}.jpg").convert("RGB")


class Panel:
    """One image of a figure with its caption and optional callouts.

    Callouts are (text, x, y) in panel fractions, drawn on a dark
    backing so they stay readable over any render. The top strip of a
    panel is covered by the figure title and the bottom by the caption.
    """

    def __init__(self, image, caption="", callouts=()):
        if image.size != (PANEL_WIDTH, PANEL_HEIGHT):
            image = image.resize((PANEL_WIDTH, PANEL_HEIGHT), Image.LANCZOS)

        self.image = image
        self.lines = wrap(caption, FONT_CAPTION, PANEL_WIDTH - 32) if caption else []
        self.callouts = list(callouts)

    def render(self):
        image = self.image.copy()
        draw = ImageDraw.Draw(image, "RGBA")

        caption_top = PANEL_HEIGHT - len(self.lines) * CAPTION_LINE - CAPTION_PADDING

        for text, x, y in self.callouts:
            box = draw.textbbox((0, 0), text, font=FONT_LABEL)
            width, height = box[2] - box[0], box[3] - box[1]
            px = min(max(x * PANEL_WIDTH - width / 2, 6), PANEL_WIDTH - width - 18)
            py = min(max(y * PANEL_HEIGHT, TITLE_HEIGHT + 6), caption_top - height - 16)
            draw.rectangle(
                (px - 6, py - 4, px + width + 6, py + height + 10), fill=(0, 0, 0, 150)
            )
            draw.text((px, py), text, font=FONT_LABEL, fill=(255, 255, 255, 255))

        if self.lines:
            draw.rectangle((0, caption_top, PANEL_WIDTH, PANEL_HEIGHT), fill=(0, 0, 0, 170))
            for index, line in enumerate(self.lines):
                draw.text(
                    (16, caption_top + CAPTION_PADDING / 2 + index * CAPTION_LINE),
                    line, font=FONT_CAPTION, fill=(255, 255, 255, 255),
                )

        return image


def compose(panels, columns, title, path):
    rows = (len(panels) + columns - 1) // columns
    sheet = Image.new("RGB", (columns * PANEL_WIDTH, rows * PANEL_HEIGHT), (12, 12, 14))

    for index, panel in enumerate(panels):
        sheet.paste(
            panel.render(),
            ((index % columns) * PANEL_WIDTH, (index // columns) * PANEL_HEIGHT),
        )

    draw = ImageDraw.Draw(sheet, "RGBA")
    draw.rectangle((0, 0, columns * PANEL_WIDTH, TITLE_HEIGHT), fill=(0, 0, 0, 200))
    draw.text((16, (TITLE_HEIGHT - 34) / 2), title, font=FONT_TITLE, fill=(255, 255, 255, 255))

    path.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(path, quality=94)
    print(f"  figure: {path.relative_to(ROOT)}  {sheet.size[0]}x{sheet.size[1]}")


def benchmark_chart(benchmark):
    import matplotlib

    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    figure, axes = plt.subplots(1, 2, figsize=(9.6, 5.4), dpi=100, facecolor="#1b1d21")
    colors = {"linear": "#9aa3ad", "median": "#e8b93c", "sah": "#35b6e8"}
    names = {"linear": "Linear list", "median": "Median BVH", "sah": "SAH BVH (ours)"}
    keys = ["linear", "median", "sah"]

    # The top strip is covered by the figure title and the node-depth
    # legend, the bottom strip by the panel caption.
    figure.subplots_adjust(left=0.17, right=0.98, bottom=0.19, top=0.76, wspace=0.55)

    for axis, layout in zip(axes, ("uniform", "clustered")):
        trace = benchmark["layouts"][layout]
        positions = np.arange(len(keys))

        axis.barh(positions, [trace[key] for key in keys], color=[colors[key] for key in keys])
        axis.set_yticks(positions)
        axis.set_yticklabels([names[key] for key in keys], color="white", fontsize=11)
        axis.invert_yaxis()
        axis.set_facecolor("#26292e")
        axis.tick_params(colors="white", labelsize=10)
        axis.set_xlabel("trace time in ms, lower is better", color="white", fontsize=10)
        axis.set_xlim(0, max(trace.values()) * 1.3)
        axis.set_title(
            "uniform spheres" if layout == "uniform" else "clustered spheres",
            color="white", fontsize=13, pad=10,
        )

        for position, key in zip(positions, keys):
            axis.text(
                trace[key] * 1.03, position, f"{trace[key]:,.0f} ms",
                va="center", color="white", fontsize=11,
            )

        axis.text(
            0.97, 0.05,
            f"SAH: {trace['linear'] / trace['sah']:.1f}x faster than linear, "
            f"{trace['median'] / trace['sah']:.2f}x faster than median",
            transform=axis.transAxes, ha="right", va="bottom",
            color="white", fontsize=10.5,
            bbox=dict(facecolor="#111214", edgecolor="none", pad=5),
        )

        for spine in axis.spines.values():
            spine.set_color("#555a61")

    figure.text(
        0.5, 0.895,
        f"{benchmark['spheres']:,} spheres, {benchmark['rays']:,} rays x "
        f"{benchmark['repetitions']}, identical hit counts",
        ha="center", va="top", color="#d8d8d8", fontsize=11,
    )
    figure.savefig(FIGURES / "_benchmark.png", facecolor=figure.get_facecolor())
    plt.close(figure)

    chart = Image.open(FIGURES / "_benchmark.png").convert("RGB")
    (FIGURES / "_benchmark.png").unlink()

    # Node depth legend, on its own line under the benchmark line.
    draw = ImageDraw.Draw(chart)
    x0, x1, y = 400, 560, TITLE_HEIGHT + 30
    for x in range(x0, x1):
        draw.line((x, y, x, y + 12), fill=depth_color((x - x0) / (x1 - x0)))
    draw.text((x0 - 10, y + 5), "node depth: root", font=FONT_NOTE, fill=(235, 235, 235), anchor="rm")
    draw.text((x1 + 10, y + 5), "deep", font=FONT_NOTE, fill=(235, 235, 235), anchor="lm")
    return chart


def build_figures(measured):
    print("Composing figures...")
    roulette = measured["roulette"]
    rr_ratio = roulette["on_seconds"] / roulette["off_seconds"]
    scene = measured["bvh"]["bvh-scene"]
    mesh = measured["bvh"]["bvh-mesh"]

    # 1. Path tracing and lighting.
    compose(
        [
            Panel(panel_image("light-point"), "Point light: every shadow edge is hard"),
            Panel(panel_image("light-bsdf-only"), "Area light, BSDF sampling only, 32 spp"),
            Panel(
                panel_image("light_mis_raw"),
                "Area light, next-event estimation + MIS, 32 spp\n"
                f"Russian roulette from bounce 5: {rr_ratio:.2f}x the time of the untruncated path",
            ),
            Panel(panel_image("light-mis"), "The same samples after the a-trous denoiser"),
        ],
        2,
        "Path tracing and lighting",
        FIGURES / "fig1_path_tracing_lighting.jpg",
    )

    # 2. Materials. Neighbouring callouts sit on two rows so long
    # names do not run into each other.
    lineup = [
        ("Lambertian", 0.084),
        ("Metal", 0.251),
        ("Dielectric", 0.417),
        ("Dispersive dielectric", 0.583),
        ("Principled, matte", 0.749),
        ("Clearcoat + Principled", 0.916),
    ]
    compose(
        [
            Panel(
                panel_image("materials"),
                "Diffuse, metal and transmissive materials; chromatic dispersion; "
                "multi-layer clearcoat",
                [(text, x, 0.60 if index % 2 == 0 else 0.72)
                 for index, (text, x) in enumerate(lineup)],
            ),
            Panel(
                panel_image("principled-grid"),
                "Principled BSDF parameter space",
                [("metallic 0 to 1", 0.5, 0.845), ("roughness 0.08 to 1.0", 0.79, 0.16)],
            ),
        ],
        2,
        "Materials",
        FIGURES / "fig2_materials.jpg",
    )

    # 3. Textures.
    compose(
        [
            Panel(
                panel_image("textures-plain"),
                "Without texture mapping features: flat plaques, constant metallic "
                "and roughness",
            ),
            Panel(
                panel_image("textures-mapped"),
                "Tiled floor: adaptive mipmaps. Objects left to right:",
                [
                    ("color texture", 0.115, 0.845),
                    ("normal map", 0.365, 0.845),
                    ("height map", 0.55, 0.845),
                    ("attribute maps", 0.83, 0.845),
                ],
            ),
            Panel(
                panel_image("textures-aliased"),
                "The same floor at 8 spp, base texture level only: aliasing",
            ),
            Panel(
                panel_image("textures-filtered"),
                "The same floor at 8 spp, adaptive mipmaps with anisotropic filtering",
            ),
        ],
        2,
        "Textures",
        FIGURES / "fig3_textures.jpg",
    )

    # 4. Environment lighting.
    compose(
        [
            Panel(panel_image("hdr-rainforest"), "Rainforest Trail HDRI"),
            Panel(panel_image("hdr-sky"), "Kloofendal partly cloudy sky HDRI"),
            Panel(panel_image("hdr-forest"), "Mossy Forest HDRI"),
        ],
        3,
        "HDR environment lighting: importance-sampled environment with MIS",
        FIGURES / "fig4_hdr_lighting.jpg",
    )

    # 5. Participating media.
    volumes = [
        ("homogeneous", 0.244),
        ("inhomogeneous", 0.5),
        ("emissive", 0.756),
    ]
    compose(
        [
            Panel(
                panel_image("volumes"),
                "Left to right: homogeneous medium, inhomogeneous medium "
                "(delta tracking), emissive medium.\n"
                "Shadow rays through a medium are attenuated by its optical depth: "
                "the volumes cast grey shadows, the opaque balls black ones",
                [(text, x, 0.845) for text, x in volumes],
            ),
        ],
        1,
        "Participating media",
        FIGURES / "fig5_volumes.jpg",
    )

    # 6. Camera effects.
    compose(
        [
            Panel(panel_image("camera-1spp"), "Pinhole, 1 sample per pixel: aliased edges"),
            Panel(
                panel_image("camera-pinhole"),
                "Pinhole, 512 spp: anti-aliasing; alpha-cutout leaf shadows",
            ),
            Panel(panel_image("camera-thin-lens"), "Thin lens, 512 spp: depth of field"),
        ],
        3,
        "Camera: anti-aliasing, depth of field and alpha shadows",
        FIGURES / "fig6_camera_effects.jpg",
    )

    # 7. Acceleration structure.
    compose(
        [
            Panel(
                panel_image("bvh-scene"),
                "Top-level SAH BVH over the greenhouse: "
                f"{scene['primitives']:,} objects, {scene['nodes']:,} nodes, "
                f"depth {scene['max_depth']}",
            ),
            Panel(
                panel_image("bvh-mesh"),
                "Triangle-level SAH BVH of the statue: "
                f"{mesh['primitives']:,} primitives, {mesh['nodes']:,} nodes, "
                f"depth {mesh['max_depth']}",
            ),
            Panel(benchmark_chart(measured["benchmark"]), "Ray tracing time per method"),
        ],
        3,
        "Acceleration: binned surface area heuristic BVH",
        FIGURES / "fig7_bvh.jpg",
    )


# ---------------------------------------------------------------------------

def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--exe", help="path to path_tracer.exe (default: build/Release)")
    parser.add_argument(
        "--skip-render", action="store_true",
        help="reuse the rendered panels and the stored measurements",
    )
    parser.add_argument(
        "--only", metavar="PANELS",
        help="comma-separated panels to render again; the others are reused",
    )
    parser.add_argument("--quick", action="store_true", help="render the panels at half size")
    arguments = parser.parse_args()

    exe = find_executable(arguments.exe)

    if not exe.is_file():
        sys.exit(f"Renderer not found: {exe}. Build the Release configuration first.")

    if arguments.only or arguments.skip_render:
        if not MEASUREMENTS.is_file():
            sys.exit(f"Missing {MEASUREMENTS}; run without --only or --skip-render first.")
        measured = json.loads(MEASUREMENTS.read_text())

    if arguments.only:
        panels = [panel.strip() for panel in arguments.only.split(",") if panel.strip()]
        unknown = [panel for panel in panels if panel not in PANELS]

        if unknown:
            sys.exit(f"Unknown panels: {', '.join(unknown)}")

        for panel, info in render_panels(exe, arguments.quick, panels).items():
            if "bvh" in info:
                measured["bvh"][panel] = info["bvh"]
    elif not arguments.skip_render:
        infos = render_panels(exe, arguments.quick)
        measured = {
            "bvh": {"bvh-scene": infos["bvh-scene"]["bvh"], "bvh-mesh": infos["bvh-mesh"]["bvh"]},
            "roulette": measure_russian_roulette(exe),
        }

    # The benchmark is timed only on a full render; --only and
    # --skip-render keep the stored timings.
    if not arguments.skip_render and not arguments.only:
        measured["benchmark"] = run_benchmark(exe)

    FIGURES.mkdir(parents=True, exist_ok=True)
    MEASUREMENTS.write_text(json.dumps(measured, indent=2) + "\n")
    build_figures(measured)


if __name__ == "__main__":
    main()
