# Baked colored light in JK levels, and 16-bit cut-outs

Some converted levels build their world from 3DO Things inside a few large
sectors, with the original map's light baked into those models. This note
covers what the fork does with such levels in **JK mode**. MotS keeps its own
path, described in [the MotS lighting audit](MOTS_LIGHTING_AUDIT.md).

The fork has drawn solid baked models in their own color since 10 December 2026
(`67cbb1cb`). The light on players and the see-through models come from
tristamus' browser build (`web-mp`, commit `ec0f0401`, "Baked ARCHLIGHTING in JK
levels", author Antonio Aiello), cherry-picked with its authorship kept. The
desktop game and JKWeb therefore treat the same level the same way.

## What a level can carry

`SECTION: ARCHLIGHTING` in the JKL holds one record per lit model: a mono value
and red, green and blue for every vertex of every mesh. A Thing names its record
in the last column of its line in `SECTION: THINGS`. Stock JK levels have none
of this, so they draw exactly as before.

- A Thing with thing flag `0x8` (part of the world) is drawn with its record's
  color.
- A Thing without `0x8` also takes its record. That is what see-through models
  need, because a `0x8` model draws with the solid world.
- Records only match while the model keeps its mesh and vertex counts. A record
  that does not fit is ignored and the model's own vertex light is used.

## Players, weapons and pickups

Moving Things used to take the light of their sector. In a level with one huge
sector that is a single value for the whole map, so a player was equally dark
under a lamp and in a corner. They now also look at the lit floor below them and
use whichever is brighter. The floor can be an invisible Thing (`0x10`, no
collision) that only carries light.

## 16-bit cut-outs with texture filtering

Leaves and grilles stored as 16-bit ARGB1555 MATs had two flaws with filtering
on:

- A hidden texel still has a color in the file. Filtering mixed it into the
  edge of the leaf as a bright or dark outline. Hidden texels are now uploaded
  as black, and the shader divides by coverage, which gives back the color of
  the solid texels alone.
- Half-covered edge pixels were blended, so distant leaves turned to mist. A
  pixel is now solid from half cover up and absent below, the rule the filtered
  8-bit path already used.

With filtering off nothing changes.

## 16-bit and large pictures in the Vulkan scene

Checked with Naboo Hills on a software Vulkan driver, next to the GL renderer.

- `rdMaterial` hands on only the depth of a MAT, not its channel layout, so the
  scene capture has to know that RGB565 keeps red in the high bits. It assumed
  the opposite, the order the GL renderer uploads before its shader swaps the
  two, and every 16-bit picture came out with red and blue exchanged.
- `std3D_GetValidDimension` caps a picture at 256 units when UVs are normalized
  (see [MAT authoring](mat-authoring.md)). The scene capture divided by the real
  size instead, which magnified every MAT over 256 two to eight times. It now
  asks the same function as the GL renderer.
- The Vulkan scene drew horizon and ceiling sky surfaces with their plain UVs, as
  a flat picture. So did the Modern and Ultra presets. All of them project a sky
  now, see [Skies](MODERN_GRAPHICS.md#skies).

## Status and handoff, 23 December 2026

On main, not in a release yet. `mots-fixes-2026.12.20.2` draws the baked light in
color but leaves players, weapons and pickups nearly black where the floor is
bright.

Checked before the merge:

- the host regression gate, the ARCH scope test with sanitizers, the cache tests
  and `ctest`;
- the Linux build and the smaller Windows x64 build, which has no networking;
- 51 views of 11 stock JK levels against the previous main, with filtering off and
  on ([how](OFFSCREEN_CAPTURE.md#compare-two-builds));
- the KOTOR Flight School and Naboo Hills ports, on a software GL driver.

The full Windows x64 build, which releases use, had been broken since 21 December
for another reason and stopped before it finished. It passes from `2298fca1` on,
with this change in it.

Not checked: a physical graphics card, macOS, and MotS levels in pictures. The
light on players returns early in MotS mode, and the gate's MotS lighting tests
pass.

For whoever picks this up:

- The 16-bit half of the cut-out fix is only here. JKWeb has the 8-bit half.
- When `web-mp` is merged again, `ec0f0401` is already in. The places to watch are
  the two cut-out blocks in `default_f.glsl` and `std3D_AddToTextureCache`.
- The ports are private copies and are not in this repository. Their own README
  and change list travel with them.
