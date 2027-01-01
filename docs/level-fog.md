# Level fog

In the accelerated SDL renderer, open **Setup → Display → Advanced**, check
**Enable Level Fog** and confirm with **OK**. The per-player setting
`r_enableFog` defaults to off. Existing players who saved it in an earlier
build keep their preference. Texture replacement is independent.

A level needs its own entry even with the option on. No profiles ship in the
active search paths. The engine looks up the case-insensitive JKL filename
including the extension. Use unique filenames to avoid matching unrelated maps.
There are no changes to level, savegame or network formats.

## Add fog to an episode

Copy [the sample](../examples/level-fog/misc/fog.json) to `misc/fog.json` in
the episode archive or in the mod's search path. Change `my_canyon.jkl` to the
level's filename. Start the level again to reload edits. For a loose override
use `jkgm/fog.json` relative to the game working directory.

The engine reads the winning virtual filesystem copy of `misc/fog.json`,
then `jkgm/materials/<pack>/fog.json` in sorted directory order, then
`jkgm/fog.json`. A later file replaces the entire entry for a matching map.
Other maps keep their entries. Each file may be up to 4 MiB. Set
`schemaVersion` to the integer 1. The root `levels` object maps JKL names
to profiles. Missing files and unsupported versions have no effect.

## Profile fields

| Field | Default | Meaning |
| --- | --- | --- |
| `enabled` | true | A map entry opts in. Set false to suppress it. |
| `color` | black | RGB array. Use 0–1 floats, or 0–255 if any component exceeds 1. |
| `mode` | linear | `linear`, `exp2` or `off`. |
| `radial` | true | Use distance to the eye. False uses depth along the view axis. |
| `start`, `end` | 2, 24 | Linear start and end in JK world units. A negative start produces haze at the eye. Use a positive end greater than start. |
| `density` | 0.05 | Exponential falloff from the start distance, between 0 and 10. |
| `maxOpacity` | 1 | Upper limit on geometry fog, between 0 and 1. |
| `skyFogFactor` | 0 | Independent sky blend from 0 to 1. |
| `emissiveAttenuation` | 0.75 | Fraction of emissive light attenuated at full fog, between 0 and 1. |
| `transitionSec` | 0.4 | Approximate time to blend 95% of the way to the new values, up to 10 seconds. Zero snaps. |
| `skyMaterials`, `excludeMaterials` | empty | Lists of MAT basenames for model skies and exempt surfaces. Exclusion wins. |

For linear fog, the blend is `clamp((distance - start) / (end - start), 0, maxOpacity)`.
For example, start −2 and end 18 give 10% at the camera and 50% at eight units.
Exponential fog uses `1 - exp(-(max(distance - start, 0) * density)^2)` with the
same opacity limit. The first-person model and menu previews stay clear.

## Modern, Ultra and Vulkan

GPU lighting, shadows, PBR materials, reflections, indirect light, motion
vectors and TAA draw the world with a second shader. It reads the same
profile as Classic and keeps the first-person model clear. The material
lists apply to walls, models, sprites and particles. Listing a material in
`skyMaterials` changes its fog while preserving its lighting and depth.
The shader blends fog in linear light, so the same blend looks paler on
a bright surface than in Classic. Check a profile with both.

Vulkan raster, hybrid and path tracing use the same profile with both native
textures and compatibility tiles. Fog covers the visible surface once. A
muzzle flash adds its attenuated glow without painting a fog-colored
rectangle. The first-person weapon stays clear. In the traced modes the
renderer applies the fog color after filtering the light, so adjacent
textures cannot tint the fog or spread it onto an excluded material.
Changing the fog mode resets temporal history for one frame.

## Rooms and water

Override individual profile fields in this order. Omitted fields carry forward.

1. Apply matching `heightZones` entries in array order. Camera Z bounds
   `minZ` and `maxZ` are inclusive. Either one may be omitted.
2. Apply matching `sectors` ranges such as `"4-9"`, then the exact sector
   such as `"6"`. Use non-overlapping ranges.
3. Apply `underwater` if the camera sector has the underwater flag.

For the sample, sector 6 is clear on land and hazy underwater. Keep names
and material lists on the base entry. Check both sides of room boundaries
and look at the sky from each side. The engine resets interpolation on save
reload and clears the previous profile on level exit.

The host regression runs without game data using `python3 src/Tests/run_fog_test.py`.
`python3 src/Tests/run_modern_fog_test.py` draws a synthetic scene with the second
shader on software OpenGL and reads the fog back.
`bash scripts/test_gfx_modern.sh --spirv --vulkan` checks all three Vulkan
modes with a synthetic wall. Its red surface, green fog and blue emission
let the test measure each contribution separately.
