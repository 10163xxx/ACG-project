# ACG Path Tracer

A CPU-based path tracer developed in C++17 for the Advanced Computer Graphics (ACG) 2026 course.

The project focuses on physically based light transport, material evaluation, texture mapping, geometric acceleration, and rendering scenes from external OBJ/MTL assets.

## Implemented Features

### Rendering and Light Transport

- CPU-based path tracing for static image rendering
- Iterative path tracing with configurable maximum path depth
- Monte Carlo sampling for anti-aliasing and light transport
- Firefly clamp on indirect environment and emission contributions
- Direct lighting and multiple importance sampling (MIS)
- Gamma correction and PPM image output
- Automated PPM-to-JPG conversion

### Geometry and Acceleration

- Ray and surface intersection infrastructure
- Sphere and triangle-based mesh geometry
- Axis-aligned bounding boxes (AABBs)
- Bounding Volume Hierarchy (BVH) acceleration
- Binned Surface Area Heuristic (SAH) for BVH construction
- Small multi-primitive leaves and median-split fallback

### Materials and Textures

- Lambertian diffuse reflection
- Metal reflection
- Dielectric transmission and refraction
- Dielectric reflection and refraction resolved through perturbed shading normals, so bump and ripple decorators affect water surfaces
- Procedural ripple normal perturbation for wind-ruffled water (`RippledWaterMaterial`)
- Principled BSDF material support
- Emissive materials and area lights
- Solid-color and procedural textures
- UV-coordinate checker and gradient textures
- Procedural UV-based normal textures
- Tangent-space normal mapping with transformation into world space
- Per-face material assignment on triangle meshes
- Constant per-instance tinting of any material (`TintedMaterial`)
- Texture filtering and mipmap support
- MTL texture options for UV scaling (`-s`), offset (`-o`), and clamp/repeat addressing (`-clamp`)
- Configurable bump-map strength through the MTL `-bm` option

### External Assets and Lighting

- OBJ mesh loading
- MTL material loading
- Imported mesh materials and textures
- Environment-map lighting with an HDR sky (rainforest trail)
- Multi-layer material: Fresnel clearcoat layer over an arbitrary
  base with balanced two-lobe MIS sampling
- Volumetric emission: analytic in-medium emission accumulation
- Volumetric alpha shadow: density-based partial occlusion along
  shadow rays through participating media
- Chromatic dispersion: per-channel refractive indices with one
  wavelength tracked per medium traversal
- Support for rendering scenes assembled from external assets

### Testing

The project includes automated tests covering implemented components, including:

- Material behavior and BSDF evaluation
- Geometry intersections
- Texture evaluation and normal mapping
- BVH correctness
- Area-light behavior
- Mixed-scene integration
- OBJ/MTL loading and integration

## Project Structure

```text
ACG-project/
├── CMakeLists.txt
├── README.md
├── src/
│   ├── core/           # Vectors, rays, intervals and sampling utilities
│   ├── geometry/       # Geometry, AABBs and intersection interfaces
│   ├── camera/         # Camera and ray generation
│   ├── materials/      # Materials, BSDFs and textures
│   ├── sampling/       # Sampling and PDF utilities
│   ├── acceleration/   # BVH and SAH acceleration
│   ├── integrator/     # Path tracing and light transport
│   ├── scene/          # Scene definitions, the feature gallery and asset integration
│   └── output/         # Image output utilities and the BVH debug overlay
├── tests/              # Tests and benchmarks
├── scripts/
│   ├── render.ps1      # Rendering automation
│   ├── build_gallery.py        # Renders the feature gallery and composes its figures
│   ├── make_gallery_textures.py  # Authors the textures the gallery scenes use
│   └── convert_ppm_to_jpg.py
├── assets/
│   ├── models/         # External models and related assets
│   └── gallery/        # Procedurally authored gallery textures
└── results/
    ├── renders/        # Rendered images
    └── figures/        # Labelled feature-gallery figures
```

## Requirements

- CMake 3.20 or later
- A C++17-compatible compiler
- A supported build toolchain, such as Visual Studio on Windows
- Python 3
- Pillow for JPG conversion

## Build on Windows

Run the following commands from the project root in PowerShell.

Configure the project:

```powershell
cmake -S . -B build
```

Build the Release configuration:

```powershell
cmake --build build --config Release
```

## Render Scenes

The project provides a PowerShell script to automate rendering and JPG conversion.

### OBJ Scene

Run:

```powershell
.\scripts\render.ps1 -Config Release -Scene OBJ
```

By default, the script loads:

```text
assets/tests/models/test_model.obj
```

The OBJ file and its referenced MTL files and textures must be available at the expected paths.

The default output files are:

```text
results/renders/obj_scene.ppm
results/renders/obj_scene.jpg
```

The script renders the scene and then converts the PPM image to JPG.

### Other Scenes

Render the showcase scene:

```powershell
.\scripts\render.ps1 -Config Release -Scene Showcase
```

Render the greenhouse conservatory scene:

```powershell
.\scripts\render.ps1 -Config Release -Scene Greenhouse
```

The greenhouse scene assembles imported botanical models (recorded
in `assets/ASSET_CREDITS.md`) with procedural architecture. Its
walkway is built from irregular flagstones with per-slab granite
materials and bump mapping, the pond is a closed dielectric volume
whose surface is ruffled by the procedural ripple material and
dressed with clefted lily pads and submerged rockwork, and the beds
are enriched with a boulder rockery and a stacked-stone sculpture.
`-Draft` and `-Preview` produce reduced-quality variants for quick
iteration. Per-pixel sampling is adaptive: pixels whose luminance
has converged stop early and donate their budget to noisy ones at
the same 288-sample cap, so quality stays fixed while time follows
content. `--width` and `--height` override the output resolution
directly, e.g. for a full-HD deliverable:

```powershell
build\Release\path_tracer.exe --scene greenhouse --width 1920 --height 1080
```

`--samples N` overrides the sample count of any scene and
`--rr-depth N` sets the bounce at which Russian roulette starts.
`--env-bilinear` blends the four environment texels around a lookup
direction instead of taking the nearest one, which removes the texel
grid a 2K map shows through the glazing; the existing greenhouse
renders were made without it. `-EnvBilinear` passes it through the
render script.
`--accel sah` traces a frame through the project's own binned SAH
BVH instead of embree (`--accel embree`). Embree is the default
backend whenever `third_party/embree` is present; without it the
renderer builds on its own BVH. `--output <file.ppm>` writes the image
to that file instead of the scene's default, e.g. to render a variant
next to an existing image.

The default output files are:

```text
results/renders/greenhouse_scene.ppm
results/renders/greenhouse_scene.jpg
```

Render the UV test scene:

```powershell
.\scripts\render.ps1 -Config Release -Scene Test -Test UV
```

Render the volume test scene:

```powershell
.\scripts\render.ps1 -Config Release -Scene Test -Test Volume
```

### Feature Gallery

Small scenes that each isolate one group of the announced features:
path tracing and lighting, materials, textures, HDR environment
lighting, participating media, camera effects and the SAH BVH.
`path_tracer --help` lists the panels. Render one:

```powershell
.\scripts\render.ps1 -Config Release -Scene Gallery -Panel materials
```

or render every panel and compose the labelled figures in
`results/figures/` in one go (`--quick` renders a half-size draft):

```powershell
py scripts/build_gallery.py
```

The panels are kept as `results/renders/gallery_<panel>.jpg`.
`results/GALLERY.md` maps each announced feature to its figure.

### BVH Benchmark

`benchmark_bvh` traces the same rays through a linear list, a
median-split BVH and the SAH BVH, and checks that all three report
identical hit counts:

```powershell
.\build\Release\benchmark_bvh.exe 4000 100000 5 clustered
```

The arguments are the sphere count, the ray count, the repetitions
and the layout: `uniform` scatters similar spheres, `clustered`
packs most of them into a few tight clusters among large ones.

To build before rendering, add `-Build`:

```powershell
.\scripts\render.ps1 -Config Release -Scene OBJ -Build
```

### Specify a Different OBJ File

Use `-ObjPath` to select a different model relative to the project root:

```powershell
.\scripts\render.ps1 -Config Release -Scene OBJ -ObjPath "assets\tests\models\my_model.obj"
```

## Run Tests

Run the test suite using CTest:

```powershell
ctest --test-dir build -C Release --output-on-failure
```

To build the test targets first:

```powershell
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

## Development Workflow

1. Implement or refine a rendering feature.
2. Build the Release configuration.
3. Run the relevant automated tests.
4. Render a representative scene using `scripts/render.ps1`.
5. Inspect the generated image to evaluate visual correctness.
6. Update the documentation when functionality or workflows change.

The project prioritizes correctness of rendering algorithms, physically based material behavior, and reliable integration of external scene assets.
