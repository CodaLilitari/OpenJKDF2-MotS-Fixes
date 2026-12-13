# Compare renderer changes in JK and MotS

The [render probe](render-probe.md) records RGB frames and OpenGL metadata.
Run the same cases on a reference build and a candidate from isolated, writable game
folders. Keep installed player profiles and game assets out of this repository.

## Capture a matched pair

Use the same episode, map, player, camera, shader set for each build, graphics settings,
driver and starting state. Record the executable, asset and shader digests alongside
your report. Store each run in an empty directory. A small reproducible layout is

```text
before/JK/640x480/11/frame-000002.png
before/JK/640x480/11/frame-000002.png.txt
after/JK/640x480/11/frame-000002.png
after/JK/640x480/11/frame-000002.png.txt
```

The two digits name bloom and SSAO, in that order. For example, with JK data installed,
choose an existing absolute output directory outside the game folder and run

```sh
./openjkdf2 -renderprobe -autostart -sp -episode jk1 -map 01narshadda.jkl \
  -renderwidth 640 -renderheight 480 -renderframes 6 -renderdelayms 0 \
  -renderbloom 1 -renderssao 1 -renderout "$OUTPUT"
```

Use `-motsCompat -episode jkm -map s1l1_rebelbase.jkl` for MotS in place of the JK
episode and map. Save the game exit status and logs. Reject failed or incomplete runs.
Repeat a control twice first. Animation, game time and random SSAO noise can vary even
between launches of the same executable. For exact comparisons, use deterministic
fixtures with identical simulation steps and noise on both sides. Keep those controls
out of release builds.

## Compare

Install Pillow in your test environment. From the source root, run

```sh
python3 src/Tests/test_compare_render_probes.py
python3 src/Tests/compare_render_probes.py before after > comparison.json
```

Exit 0 means every supplied pair matches. Exit 1 means some RGB values changed. Exit 2
means the comparison is invalid. The report gives decoded RGB hashes, changed pixel
counts, maximum channel deltas and a bounding rectangle with exclusive right and
bottom coordinates. Use `--cross-device` only for intentional comparisons across
drivers. The tool still checks dimensions, actual effects, GL errors and exact pixels.
Use it on gameplay probes. A preview can intentionally suppress SSAO.

## Coverage before integration

* Exercise both games at 640×480 with all four effect combinations, then at 1920×1080,
  2560×1440 and 3840×2160 with both enabled. Check the requested case list against the
  captured list. A case missing from both trees cannot be detected by comparing them.
* Run the original shaders, the updated set, and one old stage at a time. Check the
  actual texture formats and framebuffer completeness on allocation and resize.
* Check the first multiplayer preview, advance and return, save, reopen and load a
  level again. Test original textures and a known replacement pack separately,
  with precaching on and off. Check texture identity as well as the final image.
* Time ordinary gameplay separately. Exclude readbacks, loading and warmup. Record
  active actors, cap and synchronization settings, frame interval percentiles, and
  GPU timings for the affected passes. A matching frame cannot establish speed.


## Guard the multiplayer preview separately

A black preview can pass a whole-frame comparison when both builds have the bug.
The menu and saber thumbnail also make an empty picker look like a nonuniform image.
Capture the game window after the model loads. Use the inner rectangle of the
preview on a black background, excluding the borders, text, cursor and buttons.
For the original JK layout at 1280×960, one example is

```sh
python3 src/Tests/check_character_preview.py --size 1280 960 \
  --box 640 240 1140 740 --threshold 10 --min-visible 1000 pick-05.png pick-06.png
```

Choose the box from the actual drawable. The right and bottom bounds are exclusive.
Calibrate the minimum on a known visible preview for the chosen skin and layout with
bloom off. Repeat with bloom on, with and without SSAO. The preview path deliberately
skips SSAO even when the setting is enabled. Exit 1 indicates a flat or too-dark crop.
Exit 2 indicates invalid input. This detects an empty region on a black background.
Inspect model identity, color, lighting and edge transparency separately.
