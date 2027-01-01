# OpenJKDF2 Modern Graphics Architecture & Guide (Phases 1–3)

The experimental graphics branch supports JK and MotS. Classic OpenGL is the default. Try a preset for one run with `--gfx-preset=modern`, `--gfx-preset=ultra` or `--gfx-preset=pathtrace`. The last one requests Vulkan. Each preset has a different lighting and filtering path. Check the actual backend in a capture before comparing them.

## 1. Architecture Overview

```text
  Sith World / 3DOs / Sabers / Lights
   ├─ sithRender.c (visible sectors, MotS LEVELGEO RGB archlighting, 3DO hierarchy + prev-frame mat34,
   │                non-headlight point/outdoor-gated sky lights, CPU RGBA8 cache)
   ├─ jkSaber.c    (retail hash/basename blade color lookup, single & dual capsule lights +
   │                camera-facing billboard plasma blade geometry for analytic core + corona)
   └─ rdCache.c    (frame lifecycle synchronization)
          │
          ▼  (skipped when std3D_modernNeedsSceneCapture() == 0)
  std3D_sceneFrame_t  (src/Platform/std3D_scene.h/.c)
   • Column-major view / proj / viewProj / invViewProj / prevViewProj + Halton(2,3) jitter
   • World-space static sector & dynamic 3DO triangles (pos, prevPos, normal, tangent, UV, RGBA, emissive)
   • Analytical POINT, CAPSULE_SABER, and DIRECTIONAL_SKY GPU lights
   • Deduplicated PBR material registry + stock 1997 heuristic fallback
          │
          ├──► Phase 1 & 2 OpenGL 3.3–4.6 Pipeline (src/Platform/GL/)
          │     ├─ gl_modern_post.c : Trilinear + AF 2–16x, Frame-1 8-bit RGBA8 expansion + row-0 emissive mask,
          │     │                     GL_RGBA16F HDR scene FBO, MSAA 4x/8x + MRT resolve,
          │     │                     5-level Dual-Kawase bloom (1.35 HDR threshold), linear Horizon GTAO,
          │     │                     SMAA, TAA, FidelityFX CAS, hue-preserving toe-unity AgX/ACES/Neutral + IGN dither
          │     ├─ gl_modern_pbr.c  : GPU world-space PBR (Cook-Torrance GGX, normal map, POM),
          │     │                     analytic tapered white-hot core + colored corona lightsabers,
          │     │                     PCF/PCSS soft shadow maps, GL_RG16F motion vectors, energy-conserving SSR & SSGI
          │     └─ jkgm.cpp         : Extended JKGM PBR materials.json / metadata.json loader
          │
          └──► Phase 3 Vulkan 1.3/1.4 + Hardware RT/PT Backend (src/Platform/Vulkan/)
                ├─ vk_backend.c     : Runtime-loaded Vulkan (VK_NO_PROTOTYPES, zero link dep),
                │                     device and display capability queries
                ├─ vk_rt.c          : Static sector BLAS (cached), Dynamic 3DO BLAS, POV weapon BLAS (mask 0x02),
                │                     per-frame TLAS, optional VK_EXT_opacity_micromap (OMM)
                ├─ vk_textures.c    : Level cache for native RGBA8 images, mipmaps and compatibility tiles
                ├─ vk_pathtrace.c   : rtMode=0 Raster PBR, rtMode=1 RT Hybrid, rtMode=2 Multi-Bounce PT GI,
                │                     albedo-demodulated SVGF (temporal + 3x à-trous),
                │                     contiguous 11x11 Gaussian chromatic HDR emissive bloom, CAS, SDR output, 2D UI
                ├─ vk_upscalers.c   : Optional FSR 3.1 dispatch and native-resolution fallback
                └─ vk_dispatch.c    : Offscreen frames read back to OpenGL for display
```

### Lighting performance

GPU lighting captures the visible faces of the world and its models. The
engine reuses the default roughness, metallic and displacement values it
infers for a material name and set of surface flags. It still selects the
current animation frame, palette and texture replacements for each face.
This saves CPU work on detailed models even when PBR maps are off.

OpenGL prepares optional post-processing programs the first time you
select the corresponding effects. The first frame can still pause for
shader compilation or texture loading. For a useful comparison, stay on
the same map at the same resolution, point the camera the same way and
repeat the change. Compare the sustained frame rate separately from the
first frame. Try the same view with stock models and with your mod.

Vulkan prefers host-cached, coherent memory for readback where available.
The SDR presenter uploads the completed frame directly to OpenGL. Both
renderers still synchronize during that transfer, so the cost depends on
the device, driver and pixel count. Turning ray tracing off leaves the
transfer in place.

### Backend limits

Classic remains the default. The newer world renderers follow the Classic alternating triangle split and the sector's stored RGB values. This preserves the gradient between authored corners. Vulkan materials can also carry palette emission. Traced lighting clamps stale history when illumination changes without camera motion.

The game normally presents SDR through OpenGL. Vulkan renders offscreen and uses a GPU readback and upload. Windows x64 also has experimental scRGB presentation for Vulkan gameplay. This uses a separate linear RGBA16F output and a D3D11 child swapchain on an HDR-enabled display. Enable HDR in Windows first. Menus, captures, exclusive fullscreen, unsupported displays and failed presentation use SDR. The extra transfers can be expensive. Capture files do not establish live HDR output.

The Windows build can use AMD FSR 3.1 before the HUD and final output. Build with `-DOPENJKDF2_ENABLE_FIDELITYFX=ON -DOPENJKDF2_FIDELITYFX_SDK_DIR=/path/to/Kits/FidelityFX` against the [2.4.0 SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/tree/v2.4.0/Kits/FidelityFX). Place the signed `amd_fidelityfx_loader_vk.dll` and `amd_fidelityfx_upscaler_vk.dll` from its signedbin folder beside the executable and retain the SDK license. No SDK is needed for the built-in renderer. Only a selected FSR mode requests these DLLs. Failed setup keeps native resolution. A failed dispatch falls back for that frame and returns to native size on the next frame.

The offscreen Vulkan path has no Vulkan swapchain for presentation hooks. DLSS, DLAA, vendor ray reconstruction, frame generation, Reflex, Anti-Lag and HDR10 output remain inactive. Ray queries in compute shaders do not use SER. Stored legacy requests are retained for compatibility. Selecting a fresh preset clears them.

### Skies

A horizon or ceiling sky hangs on the view and not on its face. Classic projects it corner by corner after clipping. The other renderers draw whole faces, so `sithRenderSky_WorldToPicture` gives each corner coordinates with a divisor, and the shaders divide at every pixel. A sky isn't lit, so the divisor travels in the corner's red.

- The picture lies in the same place in Classic, Modern, Ultra and all three Vulkan modes, also with a tilted camera. Tone mapping still changes its colors.
- A ceiling sky goes on for 1000 units, as in Classic. Below its horizon there is nothing useful to see.
- Lamps don't light a sky, and it has no ambient occlusion. SSR finds it behind everything else.
- TAA and the Vulkan smoothing follow the picture and not the face.
- Modern, Ultra and all three Vulkan modes use the [level fog profile](level-fog.md). Its `skyFogFactor` sets the sky blend independently of the wall opacity limit.

### DroidWorks

The original game draws in software only, and so do its missions here by default. Tick **OpenGL graphics** in the game's setup screen to draw them with OpenGL. The choice is saved for the whole game, not per player, and `r_softwareRenderer` in the console is the same setting. It works during a mission too. All 15 missions were compared in both and show the same scene.

A graphics option at launch, such as `--gfx-preset=modern`, uses OpenGL for that run and leaves the saved choice alone. Filtering, anti-aliasing and image effects apply. The presets' GPU lighting and Vulkan are not connected there yet, so the view keeps Classic lighting. The droid workshop always draws in software.

OpenGL shows at most 256 texture units of a MAT along each side, see [large MATs](mat-authoring.md#large-mats-with-several-stored-sizes). None of the game's own MATs is larger.

## 2. Graphics Presets

Use **Setup → Display** for saved preferences. Choose a page in the second row. Changes stay in a draft while you move between pages. **OK** saves all five pages for the current player. **Cancel** or Escape discards the whole draft. The footer identifies your chosen profile. It shows **Custom** after individual changes. Hardware fallback can affect which renderer draws the frame.

| Page | Controls |
| --- | --- |
| Screen | FOV, aspect ratio, frame limit, VSync, fullscreen, HiDPI, texture filtering, saber and projectile glow, supersampling, gamma and HUD scale |
| Renderers | Classic, Modern or Ultra OpenGL, Vulkan Raster, Vulkan Hybrid or Vulkan Path Tracing. Desktop builds also offer Software (CPU). |
| Image | Anti-aliasing, anisotropy, 8-bit filtering, HDR scene buffer, tone mapping, dithering, bloom, ambient occlusion and the CAS sharpness slider |
| Lighting | Light blend, GPU lighting, shadows, PBR materials, reflections, indirect light, motion vectors, JKGM texture replacements, precaching and level fog where built |
| Vulkan | Raster, Hybrid or Path tracing, raster TAA, path bounces (1–4), samples per pixel (1–8), opacity micromaps, FSR 3.1 and Windows scRGB output with paper white and peak brightness where supported |

- Click a preset to replace the advanced settings and clear any legacy bloom, SSAO and software overrides. Vulkan Raster and Hybrid start with Modern settings. The GPU backend switch keeps custom image and lighting settings. Switching to OpenGL clears the RT mode. Software keeps the GPU configuration for later.
- Click an option to cycle values. OpenGL shadows turn on GPU lighting. Turning GPU lighting off disables shadows. PBR stays independent. OpenGL may allocate HDR and motion buffers automatically for effects that need them.
- **Lighting → Light blend** controls point light on smooth world surfaces. Balanced uses 70% vertex lighting and 30% per-pixel diffuse. Vertex uses the original corner samples. Per pixel favors local falloff and sharper traced shadows. Models and highlights retain per-pixel light. Scenes with analytical saber capsules use per-pixel lighting to avoid doubling those emitters. OpenGL needs GPU lighting enabled.
- **Vulkan → FSR 3.1** cycles Off, Native AA, Quality, Balanced and Performance. FSR replaces raster TAA. Hybrid and Path Tracing denoise first. FSR uses native, roughly 67%, 59% and 50% of each output dimension, respectively. The HUD stays at display size. The active renderer reports the scene dimensions in capture logs. No frame generation is performed.
- **Vulkan → HDR output** cycles Off and Auto scRGB on Windows. With Auto selected, adjust paper white in 20-nit steps and peak brightness in 100-nit steps. These affect the linear display path only. The Image page HDR buffer controls internal OpenGL precision.
- Launch overrides affect the session. The menu edits the saved player profile and warns when overrides are active. To test the saved choice, restart without graphics flags or environment overrides.

The `r_gfxPreset` field records the selected preset. Writing that field alone does not expand the table into the other cvars. Values below are configuration requests. Backend support and fallback determine the result.

| Setting | `classic` (0) | `modern` (1) | `ultra` (2) | `pathtrace` (3) |
| :--- | :---: | :---: | :---: | :---: |
| Anisotropic Filtering | `0` (Off) | `8x` | `16x` | `16x` |
| 8-Bit Modern Filtering (RGBA expand) | `0` (Raw `GL_R8`) | `1` (On) | `1` (On) | `1` (On) |
| HDR 16F Pipeline (`GL_RGBA16F`) | `0` (`RGBA8`) | `1` | `1` | `1` |
| Tonemapper | `off` | `agx` | `agx` | `agx` |
| Output Dithering (Triangular IGN) | `0` | `1` | `1` | `1` |
| Bloom Quality | `legacy` | `dual_kawase` | `dual_kawase` | `dual_kawase` |
| Ambient Occlusion | `off` | `gtao` | `gtao` | `gtao` |
| Anti-Aliasing | `off` | `smaa` | `taa` | `taa` |
| CAS Sharpness | `0.00` | `0.25` | `0.35` | `0.25` |
| GPU World-Space Lighting + Sabers | `0` | `1` | `1` | `1` |
| Shadows | `off` | `pcf` | `pcss` | `pcss` |
| PBR Materials (JKGM + Stock Fallback) | `0` | `1` | `1` | `1` |
| SSR / SSGI / Motion Vectors | `0 / 0 / 0` | `0 / 0 / 0` | `1 / 1 / 1` | `1 / 1 / 1` |
| Renderer Backend | `gl` | `gl` | `gl` | `vulkan` |
| Ray Tracing Mode | `off` | `off` | `off` | `pathtrace` (3 bounces, 2 spp) |
| OMM / SER requests | `0 / 0` | `0 / 0` | `0 / 0` | `1 / 0` |
| Upscaler / Ray Reconstruction requests | `off / 0` | `off / 0` | `off / 0` | `off / 0` |
| Low latency request | `off` | `off` | `off` | `off` |

---

## 3. Complete Cvar, CLI Flag, and Environment Variable Reference

The engine starts with the player profile, applies environment values, then applies command-line values. Within each source the preset is applied before individual options. For example, a command-line preset can replace an environment setting, and a command-line individual option can refine that preset. The menu edits saved values, so restart without overrides to see the saved result.

### Phase 1: OpenGL Modern Quality Pack

| Cvar (`openjkdf2_cvars.json`) | CLI Flag (`--flag=val` or `-flag val`) | Environment Variable | Default | Valid Values |
| :--- | :--- | :--- | :---: | :--- |
| `r_gfxPreset` | `--gfx-preset` | `OPENJKDF2_GFX_PRESET` | `0` | `classic` (0), `modern` (1), `ultra` (2), `pathtrace` (3) |
| `r_anisotropy` | `--anisotropy` | `OPENJKDF2_ANISOTROPY` | `0` | `0`, `2`, `4`, `8`, `16` (clamped to GPU max) |
| `r_modernFiltering8bit` | `--filtering-8bit` | `OPENJKDF2_FILTERING_8BIT` | `0` | `0` (raw palette `GL_R8`), `1` (RGBA8 mipmaps + AF + emissive mask) |
| `r_hdrPipeline` | `--hdr-pipeline` | `OPENJKDF2_HDR_PIPELINE` | `0` | `0` (`GL_RGBA8`), `1` (`GL_RGBA16F` scene FBO) |
| `r_tonemapMode` | `--tonemap` | `OPENJKDF2_TONEMAP` | `0` | `off` (0), `agx` (1), `aces` (2), `neutral` (3) |
| `r_ditherOutput` | `--dither` | `OPENJKDF2_DITHER` | `0` | `0` / `1` (triangular interleaved-gradient noise) |
| `r_bloomQuality` | `--bloom-quality` | `OPENJKDF2_BLOOM_QUALITY` | `0` | `legacy` (0), `dual_kawase` / `kawase` (1) |
| `r_aoMode` | `--ao-mode` | `OPENJKDF2_AO_MODE` | `0` | `off` (0), `ssao` (1), `gtao` (2) |
| `r_aaMode` | `--aa-mode` | `OPENJKDF2_AA_MODE` | `0` | `off` (0), `msaa4x` (1), `msaa8x` (2), `smaa` (3), `taa` (4) |
| `r_casSharpness` | `--cas-sharpness` | `OPENJKDF2_CAS_SHARPNESS` | `0.0` | `0.0` .. `1.0` |

### Phase 2: GPU World-Space Lighting, Shadows & PBR

| Cvar | CLI Flag | Environment Variable | Default | Valid Values |
| :--- | :--- | :--- | :---: | :--- |
| `r_lightBalance` | — | — | `0` | Balanced (0), Vertex (1), Per pixel (2) |
| `r_gpuLighting` | `--gpu-lighting` | `OPENJKDF2_GPU_LIGHTING` | `0` | `0` / `1` (GPU dynamic RGB lights + single/dual capsule sabers) |
| `r_shadows` | `--shadows` | `OPENJKDF2_SHADOWS` | `0` | `off` (0), `pcf` (1), `pcss` (2) |
| `r_pbrMaterials` | `--pbr-materials` | `OPENJKDF2_PBR_MATERIALS` | `0` | `0` / `1` (JKGM PBR maps + stock 1997 heuristic fallback) |
| `r_ssrMode` | `--ssr` | `OPENJKDF2_SSR` | `0` | `0` / `1` (screen-space reflections) |
| `r_ssgiMode` | `--ssgi` | `OPENJKDF2_SSGI` | `0` | `0` / `1` (colored saber/emissive bounce SSGI) |
| `r_motionVectors` | `--motion-vectors` | `OPENJKDF2_MOTION_VECTORS` | `0` | `0` / `1` (`GL_RG16F` per-pixel velocity MRT) |

### Phase 3 Vulkan and experimental requests

The table includes legacy requests for profile compatibility. See Backend limits above for what runs in this build.

| Cvar | CLI Flag | Environment Variable | Default | Valid Values |
| :--- | :--- | :--- | :---: | :--- |
| `r_rendererBackend` | `--renderer` | `OPENJKDF2_RENDERER` | `0` | `gl` / `opengl` (0), `vulkan` / `vk` (1) |
| `r_rtMode` | `--rt-mode` | `OPENJKDF2_RT_MODE` | `0` | `off` (0, Raster PBR), `hybrid` (1), `pathtrace` / `pt` (2) |
| `r_rtBounces` | `--rt-bounces` | `OPENJKDF2_RT_BOUNCES` | `2` | `1` .. `4` |
| `r_rtSpp` | `--rt-spp` | `OPENJKDF2_RT_SPP` | `1` | `1` .. `8` |
| `r_rtOpacityMicromaps` | `--rt-omm` | `OPENJKDF2_RT_OMM` | `0` | `0` / `1` (`VK_EXT_opacity_micromap` for alpha-cutout grates) |
| `r_rtSER` | `--rt-ser` | `OPENJKDF2_RT_SER` | `0` | `0` / `1` (`VK_NV_ray_tracing_invocation_reorder` on RTX 40/50) |
| `r_hdrDisplay` | `--hdr-output` | `OPENJKDF2_HDR_OUTPUT` | `0` | `sdr` (0), `hdr10` / `st2084` (1), `scrgb` (2) |
| `r_hdrPaperWhiteNits` | `--hdr-paper-white` | `OPENJKDF2_HDR_PAPER_WHITE` | `200.0` | `80.0` .. `400.0` nits |
| `r_hdrPeakNits` | `--hdr-peak-nits` | `OPENJKDF2_HDR_PEAK_NITS` | `1000.0` | `400.0` .. `2000.0` nits (clamped `>= paperWhite`) |
| `r_upscaler` | `--upscaler` | `OPENJKDF2_UPSCALER` | `0` | `off` (0), `dlaa` (1), `dlss_quality` (2), `dlss_balanced` (3), `dlss_perf` (4), `fsr3_native` (5), `fsr3_quality` (6), `fsr3_balanced` (7), `fsr3_perf` (8) |
| `r_rayReconstruction` | `--ray-reconstruction` | `OPENJKDF2_RAY_RECONSTRUCTION` | `0` | `0` / `1` (DLSS 3.5/4 Ray Reconstruction with G-buffer guides) |
| `r_frameGen` | `--frame-gen` | `OPENJKDF2_FRAME_GEN` | `0` | `off` (0), `dlss_fg` (1), `dlss_mfg_2x` (2), `dlss_mfg_3x` (3), `dlss_mfg_4x` (4), `fsr3_fg` (5) |
| `r_lowLatency` | `--low-latency` | `OPENJKDF2_LOW_LATENCY` | `0` | `off` (0), `reflex` (1), `reflex_boost` (2), `antilag2` (3) |

---

## 4. JKGM PBR `materials.json` / `metadata.json` Specification

### Native Vulkan textures

On supported devices, Vulkan uses the source dimensions of the stock
MAT and JKGM replacement images it receives. A 512 × 1024 replacement
keeps that shape. A glow map can have a different size. Texture placement
still follows the original MAT coordinates. A missing replacement uses the
original material. The glow factor scales the light from the map, so dark
parts of a sign stay dark.

An effect such as an Enhancement Mod muzzle flash can have zero albedo
coverage and still emit light. These cards leave the wall and its depth
visible. When every such JKGM card lacks an emission map, for example
while the weapon is idle, Vulkan skips the extra glow pass or ray queries.
The cards still stay invisible to shadow and visibility rays.
For active effects, Vulkan projects the emitting triangles to a rectangle
in render pixels. Raster uses that rectangle as a scissor. Hybrid and
path tracing skip the extra primary rays outside it. The bounds include
a margin for sampling and jitter. If an effect crosses the camera plane,
the renderer conservatively checks the whole frame.

Raster, hybrid and path tracing share these images. Raster uses mipmaps
and the existing anisotropy setting on minified detail. Small stock MATs
keep their crisp pixel edges. Cutout visibility rays sample level zero.
The cache does not require GPU lighting or PBR to be switched on. This
change covers base color, alpha and emission. It does not add support for
the other optional PBR maps below.

The engine uploads each image on first use and releases the cached images
when the level changes. The native GPU budget defaults to 512 MiB, capped
at one eighth of the largest local memory heap. It includes the allocations
for the mip chains. A separate CPU allowance of the same size covers
level-owned JKGM pixels and MATs over 2,048 pixels on either axis.
Game data, the OpenGL cache, staging and frame buffers use additional
memory. The GPU cache can hold up to 2,048 native images per level.
Each color and glow pair uses two entries.

- Set `OPENJKDF2_VK_TEXTURE_MB` before launch to choose a budget in MiB
  (1–2048). Set it to `0` to force the previous 128 × 128 tiles. Unset it
  to restore automatic selection.
- A device without the required non-uniform indexing, partially bound
  descriptors, image limits or linear blits uses the compatibility shaders.
  On other devices a map that exceeds the budget or the device dimensions
  can use a tile alongside native images. The 64 MiB atlas holds up to
  1,024 tiles and is allocated on demand on the native path.
- Set `OPENJKDF2_VK_TEXTURE_TRACE=1` for diagnostics on standard error.
  Each new image reports its source size at upload, whether the CPU already
  reduced it, the selected path and the mip count. Batch summaries report
  native image count, allocated bytes, atlas usage and filter setting.
  For example, `src=512x1024 reduced=0 native=1 levels=11` means the
  base image kept its dimensions and Vulkan generated ten smaller levels.
  Leave tracing off when timing gameplay.

Existing JKGM material replacement packs (`albedo_map`, `emissive_map`, `displacement_map`, `displacement_factor`, `albedo_factor`, `emissive_factor`) use the original material keys. Phase 2 extends `materials.json` and `metadata.json` with optional PBR maps and scalar factors:

```json
{
  "replace": [
    {
      "albedo_map": "materials/imp_hull_albedo.png",
      "emissive_map": "materials/imp_hull_emissive.png",
      "normal_map": "materials/imp_hull_normal.png",
      "roughness_map": "materials/imp_hull_roughness.png",
      "metallic_map": "materials/imp_hull_metallic.png",
      "displacement_map": "materials/imp_hull_height.png",
      "albedo_factor": [1.0, 1.0, 1.0, 1.0],
      "emissive_factor": [1.0, 1.0, 1.0],
      "roughness_factor": 0.32,
      "metallic_factor": 0.88,
      "displacement_factor": 0.02
    }
  ]
}
```

### Channel & Value Conventions
- **`normal_map`**: Tangent-space OpenGL normal map (`RGB` mapped `[0,1] → [-1,1]`, `+Y` up).
- **`roughness_map`**: Linear perceptual roughness in the `.r` channel (multiplied by `roughness_factor`, clamped to `[0.04, 1.0]`).
- **`metallic_map`**: Linear metallic mask in the `.r` channel (multiplied by `metallic_factor`, clamped to `[0.0, 1.0]`).
- **`displacement_map`**: Height map in `.r` for Parallax Occlusion Mapping (scaled by `displacement_factor`).
- **`roughness_factor` / `metallic_factor`**: Optional scalar defaults when maps are absent.

### Automatic 1997 Stock Material PBR Fallback (`std3D_sceneInferPbrDefaults`)
When a stock JK1/MotS `.mat` has no JKGM PBR pack, `std3D_sceneInferPbrDefaults()` infers physically grounded defaults from surface flags and material names:

| Material / Surface Class | Heuristic Match | Roughness | Metallic | Displacement |
| :--- | :--- | :---: | :---: | :---: |
| Sky | `STD3D_SURF_FLAG_SKY` | `1.00` | `0.00` | `0.000` |
| Water / Slime / Liquid | `STD3D_SURF_FLAG_WATER`, `wat`, `slime`, `liq`, `pool`, `river`, `ocean` | `0.08` | `0.00` | `0.015` |
| Saber Blade | `STD3D_SURF_FLAG_SABER_BLADE` | `0.15` | `0.00` | `0.000` |
| Chrome / Hilts / Gold / Brass | `chrome`, `mirror`, `gold`, `brass`, `hilt`, `gloss` | `0.18` | `0.90` | `0.005` |
| Glass / Ice / Visors / Monitors | `glass`, `win`, `ice`, `cryst`, `visor`, `lens`, `scrn`, `mon` | `0.12` | `0.06` | `0.000` |
| Rusted / Corroded Metal | `rust`, `corrod` | `0.68` | `0.35` | `0.015` |
| Explicit Metal Surface | `STD3D_SURF_FLAG_METAL` | `0.54` | `0.40` | `0.010` |
| Industrial / Painted Satin Panels | `met`, `mtl`, `steel`, `hull`, `imp`, `pipe`, `grat`, `door`, `pan`, `plat`, `tech`, `drd`, `tie` | `0.58` | `0.28` | `0.008` |
| Fullbright / Light Fixture Trims / Consoles | `STD3D_SURF_FLAG_FULLBRIGHT`, `lit`, `lgt`, `light`, `lamp`, `glow`, `neon`, `cons`, `sign`, `lava`, `fire` | `0.56` | `0.12` | `0.000` |
| Polished Marble | `marb` | `0.38` | `0.04` | `0.010` |
| Tile / Floors | `tile`, `flr`, `floor` | `0.56` | `0.04` | `0.010` |
| Stone / Concrete / Ruins | `stn`, `stone`, `rock`, `brk`, `conc`, `wall`, `ruin`, `cave` | `0.82` | `0.00` | `0.025` |
| Wood / Crates | `wood`, `crat`, `plank`, `bark`, `tree` | `0.74` | `0.00` | `0.015` |
| Sand / Dirt / Cloth / Skin | `sand`, `dirt`, `gras`, `snow`, `clth`, `skin`, `face`, `hair` | `0.88` | `0.00` | `0.008` |

---

## 5. Checking which renderer drew a frame

Example launch options for an existing game installation

```text
--gfx-preset=classic
--gfx-preset=modern
--gfx-preset=ultra
--gfx-preset=modern --renderer=vulkan --rt-mode=off
--gfx-preset=modern --renderer=vulkan --rt-mode=hybrid
--gfx-preset=pathtrace --rt-spp=1 --rt-bounces=2
```

With an engine capture request active, inspect stderr for `capture: frame=`. `renderer=gl` indicates OpenGL, including fallback when a Vulkan request cannot be fulfilled. `renderer=vulkan` reports the device and the actual mode. The `rt` values 0, 1 and 2 denote raster, hybrid and path tracing respectively. The SDL window and the capture receipt still report the OpenGL presentation context for all three Vulkan modes.

For a comparison, hold the camera, level, render size and frame number constant. Record any overrides. Real-time game effects and the simulation can still change between launches.

## 6. Build & Reproducible Verification Harness

Run the standalone verification harness from the repository root:

```bash
# Fast core suite (Phase 1/2 ASan+UBSan unit tests, Mesa EGL GL 4.6 shader/FBO audit,
# glslc SPIR-V 1.6 compilation, Lavapipe headless Vulkan and source notice checks)
./scripts/test_gfx_modern.sh

# Full build + cross-compile + real-silicon Win64 probe + host regressions
./scripts/test_gfx_modern.sh --all
```

---

Use `OPENJKDF2_GFX_BUILD_LINUX` and `OPENJKDF2_GFX_BUILD_WIN64` to select dedicated out-of-tree builds. The default directories are siblings of the source checkout. The additional draw and camera-history checks in `tests/gl_pbr_draw.c` and `tests/gl_scene_history.c` include their Linux compile commands. They need the generated headers from the configured engine build.

## 7. Historical results from Vespera’s original branch

The measurements below describe the experiments recorded at `eaec8e6`, prior to the fixes described above. They are included for comparison. Rerun the tests on the revision under review to obtain current numbers. The hardware probe reports exposed device features only.

### 7.1 Unit, EGL OpenGL, SPIR-V 1.6, and Lavapipe Vulkan Integration (`tests/gfx_modern_tests.c`)
- **Phase 1 & 2 C11 + ASan + LSan + UBSan**: **4,389 / 4,389 PASS** (0 errors, 0 leaks, 0 UB).
- **Mesa Surfaceless EGL OpenGL 4.6 Core (`llvmpipe`, LLVM 22.1.2)**: **4,457 / 4,457 PASS** — all **18 / 18** OpenGL shaders (`default`, `texfbo`, `blur`, `ssao`, `ssao_mix`, `ui`, `menu`, `bloom_down`, `bloom_up`, `gtao`, `gtao_blur`, `smaa`, `cas`, `shadow_depth`, `ssr`, `ssgi`, `taa`, `modern_world`) compiled & linked with **0 GL errors**; `GL_RGBA16F` + `GL_RG16F` MRT FBO, MSAA 4x `GL_RGBA16F` FBO, AF + trilinear mipmap, and classic `GL_R8` vs RGBA8 uploads verified error-free.
- **Vulkan SPIR-V 1.6 (`glslc --target-env=vulkan1.3 --target-spv=spv1.6 -O -Werror`)**: **9 / 9** shaders compiled cleanly with **0 errors, 0 warnings** (`gbuffer.vert/frag`, `rt_hybrid.comp`, `pathtrace.comp`, `svgf_temporal.comp`, `svgf_atrous.comp`, `cas_tonemap.comp`, `ui_overlay.vert/frag`).
- **Vulkan Headless Lavapipe RT/PT/Upscaler/Dispatch (`llvmpipe`, Vulkan API 1.4.354)**: **4,424 / 4,424 PASS** — `VK_KHR_acceleration_structure` + `VK_KHR_ray_query` active, static + dynamic + POV weapon (`mask 0x02`) BLAS & TLAS built cleanly, `4096×4096` (`32×32` `128×128`-tile) sub-texel AA RGBA8 2D texture atlas active, built-in 0BSD SVGF+TAA+CAS fallback verified, `vk_dispatch` telemetry active, and all three Vulkan modes produced non-blank shaded pixels:
  - `rtMode=0` (Vulkan Raster PBR): `14,400 / 14,400` non-black pixels, `8,297` distinct runs (`avgCh=79.52`)
  - `rtMode=1` (Vulkan RT Hybrid): `14,400 / 14,400` non-black pixels, `8,083` distinct runs (`avgCh=75.62`)
  - `rtMode=2` (Vulkan Path-Traced GI): `14,400 / 14,400` non-black pixels, `8,698` distinct runs (`avgCh=29.17`)

### 7.2 Real-Silicon Win64 RTX 5070 Ti Hardware Probe (MinGW + WSL Interop)
Compiled `src/Platform/Vulkan/vk_backend.c` with `x86_64-w64-mingw32-gcc` (dynamically loading Windows `vulkan-1.dll`, zero link-time Vulkan dependency) and executed read-only hardware capability detection directly on physical NVIDIA Blackwell silicon:

```text
WIN64_VK_DEVICE=NVIDIA GeForce RTX 5070 Ti
VENDOR=0x10de DEVICE=0x2c05 ARCH=4 (VK_GPU_ARCH_NVIDIA_BLACKWELL) API=1.4.357
RT_AS=1 RT_QUERY=1 RT_PIPE=1 OMM=1 SER=1 REFLEX=1 ANTILAG=0 HDR_META=1 COLORSPACE=1
```

### 7.3 Builds, ABI, Clean-Room Audit, and Host Regressions
- **Linux x64 Clang 21 + Ninja Release**: `openjkdf2` (`9.3 MiB`) and `gfx_modern_tests` (`293 KiB`, `ctest -R gfx_modern` PASS) built with **0 errors, 0 warnings** across all touched engine files; **`ENGINE_WCS_UNDEF=0`** across all touched `sith_engine` objects (no glibc 4-byte `wcs*` ABI regressions).
- **MinGW Win64 Cross-Compile**: `openjkdf2-64.exe` (`19 MiB` PE, GCC 13 + Ninja Release, GL + Vulkan 1.3/1.4 + 9 embedded SPIR-V 1.6 shaders) built cleanly (`0` link-time `vulkan-1.dll` imports; runtime `LoadLibraryA("vulkan-1.dll")` verified).
- **Existing OpenJKDF2 Host Regression Suite (`src/Tests/run_host_regressions.py`)**: **34 / 34 groups PASS** (`status=passed`, `67.31s`, covering `mots-lighting`, `pov-lighting`, `saber-glow`, `projectile-glow`, `dual-saber`, `replacement-signatures`, `pixel-unpack-gl`, `render-probe-options`, `jkzone-*`, `release-check`, and all remaining suites).
- The original text search reported no matching license notices. This check cannot establish provenance or licensing on its own.

### 7.4 Live Retail JK1 & MotS Carbon High Visual QA Captures (800×600, Visually Inspected)
All 14 live captures exited `rc=0` with `prior_gl_error=0` and `capture_gl_error=0`. Carbon High QA calibrated baked Sith lighting (`sRGB -> linear` without `sec->ambientLight` or actor-only `SITH_AF_HEADLIGHT` double-counting), outdoor-sector sky-sun gating, MotS `SITH_TF_LEVELGEO` per-vertex RGB `sithArchLight` extraction, Frame-1 8-bit `GL_RGBA8` + row-0 fullbright emissive expansion, hue-preserving toe-unity AgX (`neutral` cubic shoulder across `[0..0.65]`, smooth highlight desaturation above `2.5` HDR), sub-texel anti-aliased `4096×4096` (`128×128`-tile) Vulkan texture filtering, firefly-free 1-spp SVGF denoising, and analytic tapered white-hot core + saturated colored corona lightsaber rendering:

| Scene / Frame | Backend | Mode / Preset | `srgb_mean` (vs Classic) | `srgb_p10` | `srgb_p50` | `srgb_p95` | Chromaticity / Notes | Firefly Px |
| :--- | :---: | :--- | :---: | :---: | :---: | :---: | :--- | :---: |
| JK1 `01narshadda.jkl` (F6) | GL | `classic` | `0.1583` (baseline) | `0.0275` | `0.1216` | `0.4226` | `RGB=[0.1548, 0.1603, 0.1488]` | — |
| JK1 `01narshadda.jkl` (F6) | GL | Phase 1 Modern GL (`AgX+GTAO+Kawase+SMAA+CAS+AF16`) | `0.1574` (`-0.6%`) | `0.0392` | `0.1244` | `0.4277` | Exact dark mood + crisp 16x AF | `0` |
| JK1 `01narshadda.jkl` (F6) | GL | Phase 2 `ultra` (`GPU PBR+PCSS+SSR+SSGI+TAA`) | `0.1862` (`+17.6%`, down from `0.3764` / `2.37x`) | `0.0655` | `0.1465` | `0.4824` | Grounded PBR + zero ceiling SSR dots | `0` |
| JK1 `01narshadda.jkl` (F6) | Vulkan | Phase 3 `rtMode=hybrid` (4K Atlas + RT Shadows/Refl/AO) | `0.1399` (`-11.6%`) | `0.0538` | `0.1087` | `0.3505` | Sub-texel AA 1997 textures + RTAO | `0` |
| JK1 `01narshadda.jkl` (F6) | Vulkan | Phase 3 `pathtrace` (`1 spp, 2 bounces + SVGF`) | `0.1727` (`+9.1%`, down from `0.2198` / `+38.5%`) | `0.0667` | `0.1361` | `0.4342` | Multi-bounce GI + POV BLAS mask `0x02` | `2` |
| MotS `s1l1_rebelbase.jkl` (F6) | GL | `classic` | `0.0760` (baseline) | `0.0280` | `0.0549` | `0.1807` | `R/G=1.028, B/G=1.082` (purple archlight) | — |
| MotS `s1l1_rebelbase.jkl` (F6) | GL | Phase 1 Modern GL (`AgX+GTAO+Kawase+SMAA+CAS+AF16`) | `0.0757` (`-0.4%`, fixed from `0.0478` crush) | `0.0258` | `0.0538` | `0.1840` | `R/G=1.072, B/G=1.084` (zero shadow crush) | `0` |
| MotS `s1l1_rebelbase.jkl` (F6) | GL | Phase 2 `ultra` (`GPU PBR+PCSS+SSR+SSGI+TAA`) | `0.0976` (down from `0.2368` / `3.08x`) | `0.0401` | `0.0787` | `0.1877` | `R/G=1.050, B/G=1.036` (no headlight wash) | `0` |
| MotS `s1l1_rebelbase.jkl` (F6) | Vulkan | Phase 3 `rtMode=hybrid` (4K Atlas + RT Shadows/Refl/AO) | `0.0680` (`-10.5%`) | `0.0305` | `0.0521` | `0.1507` | `R/G=1.080, B/G=1.090` | `1` |
| MotS `s1l1_rebelbase.jkl` (F6) | Vulkan | Phase 3 `pathtrace` (`1 spp, 2 bounces + SVGF`) | `0.0806` (`+6.1%`, down from `0.1505` / `1.96x`) | `0.0384` | `0.0628` | `0.1776` | `R/G=1.067, B/G=1.094` (0 fireflies!) | `0` |
| JK1 `07yun.jkl` Duel (F16) | GL | `classic` | `0.1466` (baseline) | `0.0377` | `0.1181` | `0.3468` | Yun yellow saber + Kyle green saber | — |
| JK1 `07yun.jkl` Duel (F16) | GL | Phase 2 `ultra` (Analytic Saber Plasma + Capsule PBR) | `0.2358` | `0.0993` | `0.2011` | `0.4614` | White-hot core + golden/emerald coronas | `0` |
| JK1 `07yun.jkl` Duel (F16) | Vulkan | Phase 3 `rtMode=hybrid` (Analytic Saber + 11×11 Bloom) | `0.1486` (`+1.4%`) | `0.0608` | `0.1184` | `0.2880` | Crisp 1px distant green aura + RT shadows | `0` |
| JK1 `07yun.jkl` Duel (F16) | Vulkan | Phase 3 `pathtrace` (Analytic Saber + Multi-Bounce GI) | `0.2169` | `0.0947` | `0.1723` | `0.5037` | Warm golden GI bounce + 0 ghost stripes | `0` |

### Hybrid shadow and denoising regressions

Hybrid shades up to 16 shadow-casting light slots in the ray-query pass.
Raster handles the remaining lights. Both paths share the BRDF and attenuation
in `resource/shaders/vulkan/direct_lighting.inc`. A light's shadow affects
only that light. Textured surfaces retain their authored lighting, while
untextured surfaces apply ambient occlusion to the ambient term. The spatial
denoiser uses albedo edges to protect small high-contrast markings.

Run `bash scripts/test_gfx_modern.sh` and check that the Vulkan section ran
on a device with ray queries. The matte console fixture compares small marks
against raster. The red lamp fixture requires an occluded red component and
an unchanged baked green component on the same wall.
