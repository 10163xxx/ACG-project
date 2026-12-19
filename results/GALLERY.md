# Feature Gallery

Figures that show each feature of the project announcement
(Topic 1: Image Rendering) with a render from this path tracer.
Every panel is produced by `path_tracer --scene gallery --test <panel>`;
the labels and charts are composed by `scripts/build_gallery.py`.

```powershell
cmake --build build --config Release
py scripts/build_gallery.py          # add --quick for a half-size draft
```

| Figure | Shows | Panels |
|---|---|---|
| `figures/fig1_path_tracing_lighting.jpg` | Path tracing of diffuse, metal, glass and Principled spheres; point light vs. area light; BSDF-only sampling vs. next-event estimation with MIS at 32 spp; a-trous denoising; Russian roulette timing | `light-point`, `light-bsdf-only`, `light-mis` |
| `figures/fig2_materials.jpg` | Lambertian, metal, dielectric transmission, chromatic dispersion, multi-layer clearcoat; Principled BSDF over metallic and roughness | `materials`, `principled-grid` |
| `figures/fig3_textures.jpg` | Color texture, normal map, height (bump) map, metallic and roughness attribute maps; adaptive mipmaps with anisotropic filtering vs. the base texture level | `textures-plain`, `textures-mapped`, `textures-aliased`, `textures-filtered` |
| `figures/fig4_hdr_lighting.jpg` | One scene lit by three HDR environments | `hdr-rainforest`, `hdr-sky`, `hdr-forest` |
| `figures/fig5_volumes.jpg` | Homogeneous and inhomogeneous (delta-tracked) media, volumetric emission, volumetric alpha shadows | `volumes` |
| `figures/fig6_camera_effects.jpg` | Anti-aliasing (1 vs. 512 samples per pixel), thin-lens depth of field, alpha-cutout leaf shadows from an imported plant | `camera-1spp`, `camera-pinhole`, `camera-thin-lens` |
| `figures/fig7_bvh.jpg` | The SAH BVH drawn over the greenhouse and over one mesh; benchmark of linear list vs. median-split BVH vs. SAH BVH | `bvh-scene`, `bvh-mesh`, `benchmark_bvh` |

The scene itself is `renders/greenhouse_scene.jpg`.

## What to point out in each figure

**Figure 1.** Top left: a single point light, so every shadow edge is
sharp. Top right: the same room lit only by the ceiling area panel and
sampled by following the BSDF alone; 32 samples per pixel leave heavy
noise on the diffuse surfaces. Bottom left: the same 32 samples with
next-event estimation combined through the multiple-importance power
heuristic. Bottom right: the identical samples after denoising. The
caption quotes the measured cost of Russian roulette (from bounce 5)
against running every path to the depth cap, from two renders of the
same panel.

**Figure 2.** Left, in order: Lambertian, metal, a dielectric, the
same dielectric with per-channel refractive indices (the checker edges
behind it split into color fringes), a matte Principled surface and the
same surface under a clearcoat layer. Right: a 5 x 5 grid of
Principled spheres, metallic increasing to the right and roughness
increasing towards the back.

**Figure 3.** Top row: one scene without and with the texture
features. The two plaques carry the same brick pattern, the left one
through a tangent-space normal map and the right one through bump
mapping of the height field that normal map was derived from; the
sphere's metallic and roughness come from attribute maps; the floor
repeats a tiled color texture. Bottom row: an empty stretch of that
floor at 8 samples per pixel, without denoising. Sampling the base
texture level alone aliases at a distance; the adaptive mip level with
anisotropic filtering does not.

**Figure 4.** A mirror sphere, rough gold and glossy paint under the
three credited Poly Haven environments. The environment is importance
sampled by luminance and combined with BSDF sampling through MIS.

**Figure 5.** Left: a homogeneous medium. Centre: an inhomogeneous
medium sampled by delta tracking, whose density varies visibly. Right:
an emissive medium. The white balls are opaque and cast black shadows;
the media only attenuate the shadow rays that cross them, so their
shadows on the floor are grey.

**Figure 6.** Left: one jittered sample per pixel, with stair-stepped
edges and broken thin sticks. Centre: 512 samples per pixel, which
averages the edges; the fern's shadow has the shape of its alpha-cutout
leaves. Right: a thin lens focused on the middle sphere.

**Figure 7.** Left: the top-level SAH BVH over every object of the
greenhouse scene, drawn over an exterior view. Centre: the BVH over the
triangles of the imported statue. Boxes are colored by tree depth, from
blue at the root to red; the captions give node and primitive counts
measured on the build. Right: `benchmark_bvh`, which traces the same
rays through a linear list, a median-split BVH and the SAH BVH and
checks that all three find the same hits. On uniformly scattered
spheres a median split is nearly as good; on clustered scenes the SAH
gains more.

## Coverage against the announcement

| Announcement item | Status | Figure |
|---|---|---|
| Base: path tracing with diffuse and specular materials | done | 1, scene |
| Scene creation | done | scene |
| Acceleration structure: BVH with surface area heuristic | done | 7 |
| Material: transmissive | done | 1, 2 |
| Material: Principled BSDF | done | 2 |
| Material: multi-layer | done | 2 |
| Material: fur, hair, skin | not implemented | |
| Texture: color texture | done | 3 |
| Texture: normal map | done | 3 |
| Texture: height map | done | 3 |
| Texture: attribute map | done | 3 |
| Texture: adaptive mipmap | done | 3 |
| Importance sampling: Russian roulette and MIS | done | 1 |
| Volume: homogeneous | done | 5 |
| Volume: inhomogeneous | done | 5 |
| Volume: volumetric emission | done | 5 |
| Volume: volumetric alpha shadow | done | 5 |
| Volume: subsurface scattering, channel-independent SSS | not implemented | |
| Special effects: depth of field | done | 6 |
| Special effects: alpha shadow | done | 6 |
| Special effects: chromatic dispersion | done | 2 |
| Special effects: motion blur, cartoon style | not implemented | |
| Lighting: point light and area light | done | 1 |
| Lighting: HDR environment lighting | done | 4 |
| Anti-aliasing | done | 6 |
| Simulation-based content creation | not implemented | |

Beyond the list, the figures also show the a-trous denoiser with
albedo, normal and depth guides (Figure 1), adaptive per-pixel sampling
and OBJ/MTL import with alpha cutouts and image textures (Figure 6).

## Notes

- The dispersion offsets in Figure 2 (+-0.05 around an index of 1.5)
  are larger than those of real glass, so the fringes are clearly
  visible at slide size.
- The BVH overlays are drawn from the project's own SAH BVH
  (`src/acceleration/bvh.h`), built over the scene by the same code the
  tests exercise. The renderer's default acceleration backend is embree
  whenever `third_party/embree` is present; `--accel sah` traces a frame
  through the project's BVH instead. The two agree: rendering the
  `volumes` panel at 128 spp through each gave a difference with an RMS
  of 7.32 of 255, against 7.26 for two runs of the same backend, which
  is the run-to-run sampling noise. `BVHTests` and the benchmark's
  hit-count check compare the SAH BVH against a linear list exactly.
- The gallery panels enable the optional bilinear filtering of the HDR
  environment lookup (`environment_bilinear` in the panel setup); the
  greenhouse renders keep the single-texel lookup they were made with.
- `figures/measurements.json` holds the numbers printed in the figures
  (BVH node counts, benchmark timings, Russian roulette timing).
- The brick, tile and paint textures are authored by
  `scripts/make_gallery_textures.py` into `assets/gallery/`.

## Rendering one panel

```powershell
.\scripts\render.ps1 -Config Release -Scene Gallery -Panel materials
# or
build\Release\path_tracer.exe --scene gallery --test materials --samples 64 --width 480 --height 270
```

`path_tracer --help` lists every panel name.
