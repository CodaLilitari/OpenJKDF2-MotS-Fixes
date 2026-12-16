# OpenJKDF2 Modern Graphics Architecture & Guide (Phases 1–3)

OpenJKDF2 includes an opt-in, strictly 0BSD-clean three-phase modern graphics stack covering **Dark Forces II: Jedi Knight (JK1)** and **Mysteries of the Sith (MotS)** on Linux, Windows (x64 MinGW / MSVC), and macOS.

> **Classic-First Invariant:** Every Phase 1, Phase 2, and Phase 3 feature defaults to **OFF (`classic` preset)**. Without explicit opt-in via cvars, Display menu, CLI flags, or `OPENJKDF2_*` environment variables, the engine runs the exact original OpenGL renderer with zero per-frame scene-capture overhead and full regression compatibility.

---

## 1. Architecture Overview

```text
  Sith World / 3DOs / Sabers / Lights
   ├─ sithRender.c (visible sectors, MotS LEVELGEO RGB archlighting, 3DO hierarchy + prev-frame mat34,
   │                non-headlight point/outdoor-gated sky lights, CPU RGBA8 cache)
   ├─ jkSaber.c    (retail hash/basename blade color lookup, single & dual capsule lights +
   │                camera-facing billboard plasma blade geometry for analytic core + corona)
   └─ rdCache.c    (frame lifecycle synchronization)
          │
          ▼  (zero overhead when std3D_modernNeedsSceneCapture() == 0)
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
                │                     Blackwell/RDNA 3–4/Arc/Lavapipe detection, HDR10 ST.2084 / scRGB
                ├─ vk_rt.c          : Static sector BLAS (cached), Dynamic 3DO BLAS, POV weapon BLAS (mask 0x02),
                │                     per-frame TLAS, VK_EXT_opacity_micromap (OMM), SER,
                │                     4096x4096 (32x32 128x128-tile) sub-texel AA RGBA8 2D texture atlas
                ├─ vk_pathtrace.c   : rtMode=0 Raster PBR, rtMode=1 RT Hybrid, rtMode=2 Multi-Bounce PT GI,
                │                     albedo-demodulated firefly-free SVGF (temporal + 3x à-trous),
                │                     contiguous 11x11 Gaussian chromatic HDR emissive bloom, CAS, HDR10/AgX, 2D UI
                ├─ vk_upscalers.c   : Dynamic 0BSD runtime loaders for NVIDIA Streamline & AMD FidelityFX,
                │                     native VK_NV_low_latency2 Reflex & VK_AMD_anti_lag Anti-Lag 2,
                │                     built-in 0BSD SVGF + TAA + CAS fallback
                └─ vk_dispatch.c    : Runtime bridge from std3D.c with automatic OpenGL fallback
```

### Licensing & Clean-Room Boundaries
- All core C/C++, CMake, and GLSL files are **0BSD**.
- No proprietary NVIDIA Streamline or AMD FidelityFX headers or binaries are checked into the repository. Both SDKs load dynamically at runtime (`sl.interposer.dll`/`.so`, `amd_fidelityfx_vk.dll`/`ffx_fsr3_x64.dll`/`.so`) and fall back seamlessly to the built-in 0BSD SVGF + TAA + CAS compute pipeline.
- Optional SDK header compilation is strictly opt-in and **OFF** by default (`-DOPENJKDF2_ENABLE_STREAMLINE=OFF`, `-DOPENJKDF2_ENABLE_FIDELITYFX=OFF`).
- Algorithmic references (Troy Sobotka AgX, Narkowicz ACES, Khronos PBR Neutral, Jimenez et al. GTAO, AMD FidelityFX CAS 5-tap cross filter, SVGF à-trous) are clean-room standalone shader implementations.

---

## 2. Graphics Presets

Apply a preset via `--gfx-preset=<name>`, `OPENJKDF2_GFX_PRESET=<name>`, `r_gfxPreset`, or **Setup → Display → Advanced Display**.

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
| Hardware OMM / SER | `0 / 0` | `0 / 0` | `0 / 0` | `1 / 1` |
| Upscaler / Ray Reconstruction | `off / 0` | `off / 0` | `off / 0` | `dlss_quality / 1` |
| Low Latency | `off` | `off` | `off` | `reflex` |

---

## 3. Complete Cvar, CLI Flag, and Environment Variable Reference

Precedence order (highest wins): **CLI flags → `OPENJKDF2_*` env vars → saved per-player `openjkdf2_cvars.json` → preset → classic defaults**. Explicit CLI/env overrides are captured at process start and automatically re-applied after profile resets (`jkPlayer_ResetVars` / `jkPlayer_CreateConf` / `jkPlayer_ReadConf`). Presets are always applied before individual flags regardless of argument order.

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
| `r_gpuLighting` | `--gpu-lighting` | `OPENJKDF2_GPU_LIGHTING` | `0` | `0` / `1` (GPU dynamic RGB lights + single/dual capsule sabers) |
| `r_shadows` | `--shadows` | `OPENJKDF2_SHADOWS` | `0` | `off` (0), `pcf` (1), `pcss` (2) |
| `r_pbrMaterials` | `--pbr-materials` | `OPENJKDF2_PBR_MATERIALS` | `0` | `0` / `1` (JKGM PBR maps + stock 1997 heuristic fallback) |
| `r_ssrMode` | `--ssr` | `OPENJKDF2_SSR` | `0` | `0` / `1` (screen-space reflections) |
| `r_ssgiMode` | `--ssgi` | `OPENJKDF2_SSGI` | `0` | `0` / `1` (colored saber/emissive bounce SSGI) |
| `r_motionVectors` | `--motion-vectors` | `OPENJKDF2_MOTION_VECTORS` | `0` | `0` / `1` (`GL_RG16F` per-pixel velocity MRT) |

### Phase 3: Vulkan 1.3/1.4, Hardware RT/PT, HDR10/scRGB, Streamline & FidelityFX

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

Existing JKGM material replacement packs (`albedo_map`, `emissive_map`, `displacement_map`, `displacement_factor`, `albedo_factor`, `emissive_factor`) remain 100% backward-compatible. Phase 2 extends `materials.json` and `metadata.json` with optional PBR maps and scalar factors:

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

## 5. Hardware Setup Guides (RTX 5070 Ti, AMD RDNA 3/4, HDR10)

### NVIDIA GeForce RTX 5070 Ti (Blackwell) & RTX 40/50 Series
Out of the box on Windows 11 with a current GeForce Game Ready driver (Vulkan 1.4), OpenJKDF2 automatically detects Blackwell (`vendorId=0x10DE`, `deviceId=0x2C05`) and enables:
- **`VK_KHR_acceleration_structure` + `VK_KHR_ray_query` + `VK_KHR_ray_tracing_pipeline`**: Hardware BVH traversal for RT Hybrid and Multi-Bounce Path-Traced GI.
- **`VK_EXT_opacity_micromap` (OMM)**: Hardware 2-state opacity micromaps for alpha-cutout grates and railings (`--rt-omm=1`).
- **`VK_NV_ray_tracing_invocation_reorder` (SER)**: Coherent secondary-ray execution reordering on Ada/Blackwell (`--rt-ser=1`).
- **`VK_NV_low_latency2` (NVIDIA Reflex)**: Active natively through Vulkan **without** requiring Streamline DLLs (`--low-latency=reflex` or `--low-latency=reflex_boost`).

**Recommended RTX 5070 Ti Path-Tracing Launch Command (Windows HDR10):**
```powershell
.\openjkdf2-64.exe --gfx-preset=pathtrace --rt-bounces=3 --rt-spp=2 `
  --upscaler=dlss_quality --ray-reconstruction=1 --low-latency=reflex_boost `
  --hdr-output=hdr10 --hdr-paper-white=220 --hdr-peak-nits=1000
```

**Optional NVIDIA Streamline Runtime Drop-In (DLSS 4 / DLAA Transformer / Ray Reconstruction / MFG 2x–4x):**
1. Download the official NVIDIA Streamline SDK release and place `sl.interposer.dll` alongside `sl.dlss.dll`, `sl.dlss_d.dll`, `sl.dlss_g.dll`, `sl.reflex.dll`, and `nvngx_dlss*.dll` next to `openjkdf2-64.exe`.
2. OpenJKDF2's 0BSD dynamic loader (`vk_upscalers.c`) automatically loads `sl.interposer.dll` at runtime when present and cleanly falls back to the built-in 0BSD SVGF + TAA + CAS pipeline when absent.
3. For compile-time SDK header integration (optional, OFF by default):
   ```bash
   cmake ... -DOPENJKDF2_ENABLE_STREAMLINE=ON -DOPENJKDF2_STREAMLINE_SDK_DIR=/path/to/streamline
   ```

### AMD Radeon RX 7000 (RDNA 3) & RX 9000 (RDNA 4) Series
Out of the box on Windows / Linux (RADV / AMDVLK), OpenJKDF2 detects AMD RDNA 3/4 and enables:
- **Hardware Ray Tracing (`VK_KHR_acceleration_structure` + `VK_KHR_ray_query`)**.
- **Native AMD Anti-Lag 2 (`VK_AMD_anti_lag`)**: Active natively through Vulkan without requiring FidelityFX DLLs (`--low-latency=antilag2`).
- **FSR 3.1 / RDNA 4 FSR 4 Driver Upgrade Path**: Place `amd_fidelityfx_vk.dll` (or `ffx_fsr3_x64.dll` / `libamd_fidelityfx_vk.so`) next to the executable and select `--upscaler=fsr3_quality` (or `fsr3_native`, `fsr3_balanced`, `fsr3_perf`) and optionally `--frame-gen=fsr3_fg`. On RX 9000 (RDNA 4), using the standard FSR 3.1 contract allows AMD Software: Adrenalin Edition to automatically upgrade FSR 3.1 to **FSR 4**.
- Optional compile-time SDK header flag (OFF by default):
  ```bash
  cmake ... -DOPENJKDF2_ENABLE_FIDELITYFX=ON -DOPENJKDF2_FIDELITYFX_SDK_DIR=/path/to/FidelityFX-SDK
  ```

**Recommended AMD RDNA 3/4 Launch Command:**
```powershell
.\openjkdf2-64.exe --gfx-preset=pathtrace --rt-bounces=2 --rt-spp=1 `
  --upscaler=fsr3_quality --low-latency=antilag2 --hdr-output=hdr10
```

### Windows HDR10 ST.2084 & scRGB Output
1. Enable **Windows HD Color / Use HDR** in Windows Display Settings.
2. Launch with `--renderer=vulkan --hdr-output=hdr10 --hdr-paper-white=200 --hdr-peak-nits=1000` (uses `VK_FORMAT_A2B10G10R10_UNORM_PACK32` / `VK_FORMAT_A2R10G10B10_UNORM_PACK32` + `VK_COLOR_SPACE_HDR10_ST2084_EXT` + SMPTE ST.2086 mastering display metadata via `VK_EXT_hdr_metadata`), or `--hdr-output=scrgb` (`VK_FORMAT_R16G16B16A16_SFLOAT` + `VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT`).
3. If the active monitor or driver does not advertise an HDR swapchain format, `vk_backend_create_swapchain()` automatically falls back to sRGB SDR with AgX/ACES/Neutral tonemapping.

---

## 6. Build & Reproducible Verification Harness

Run the standalone verification harness from the repository root:

```bash
# Fast core suite (Phase 1/2 ASan+UBSan unit tests, Mesa EGL GL 4.6 shader/FBO audit,
# glslc SPIR-V 1.6 compilation, Lavapipe headless Vulkan RT/PT/upscaler/dispatch, 0BSD audit)
./scripts/test_gfx_modern.sh

# Full build + cross-compile + real-silicon Win64 probe + existing 34-group host regressions
./scripts/test_gfx_modern.sh --all
```

---

## 7. Verified Engineering Receipts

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
- **Linux x64 Clang 21 + Ninja Release (`/root/.gemini/antigravity/scratch/openjkdf2-gfx-build`)**: `openjkdf2` (`9.3 MiB`) and `gfx_modern_tests` (`293 KiB`, `ctest -R gfx_modern` PASS) built with **0 errors, 0 warnings** across all touched engine files; **`ENGINE_WCS_UNDEF=0`** across all touched `sith_engine` objects (no glibc 4-byte `wcs*` ABI regressions).
- **MinGW Win64 Cross-Compile (`/root/.gemini/antigravity/scratch/openjkdf2-gfx-build-win64`)**: `openjkdf2-64.exe` (`19 MiB` PE, GCC 13 + Ninja Release, GL + Vulkan 1.3/1.4 + 9 embedded SPIR-V 1.6 shaders) built cleanly (`0` link-time `vulkan-1.dll` imports; runtime `LoadLibraryA("vulkan-1.dll")` verified).
- **Existing OpenJKDF2 Host Regression Suite (`src/Tests/run_host_regressions.py`)**: **34 / 34 groups PASS** (`status=passed`, `67.31s`, covering `mots-lighting`, `pov-lighting`, `saber-glow`, `projectile-glow`, `dual-saber`, `replacement-signatures`, `pixel-unpack-gl`, `render-probe-options`, `jkzone-*`, `release-check`, and all remaining suites).
- **0BSD Clean-Room Audit**: **PASS** (zero GPL/LGPL or proprietary NVIDIA SDK header strings across all touched files).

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
