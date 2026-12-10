# Windows first-person mouse replay

The fixture drives the real SDL 3.4.12 event queue with synthetic relative
mouse reports. The game’s compiled event handler reads each report, followed
by its mouse reader, raw-axis binding, and yaw bank. The clock uses the
single-player fixed-step calculation or one variable step per frame. A
stationary player runs the yaw rotation portion of the attached physics
routine, including the engine’s trigonometric table and matrix rotation. The
first-person camera uses its ordinary orientation, head, eye and offset path.
The driver records the camera matrix before GPU presentation.

The driver stubs unrelated keyboard/button queries, menu pointer dispatch,
collision with other things and world rendering. The replay is a native host
test, with a synthetic time source and reports. It does not simulate a
particular device driver, a multiplayer match, or a person's perception.

Use Clang and Python 3 on Windows x64. Put the official SDL3.dll from
`SDL3-3.4.12-win32-x64.zip` beside `replay.py`. The upstream archive SHA256
is `326e9f5ae2cbab478c03a9e2b22a560e5a9358b5f5eed8e61f5a7c8333750cf1`.

```text
python replay.py PATH_TO_BASELINE base.csv
python replay.py PATH_TO_CANDIDATE candidate.csv
python compare.py base.csv candidate.csv
```

Each case sweeps forward for one second, stops for half a second, reverses for
one second and stops again. It uses 144 or 600 render frames per second,
125 or 1000 mouse reports per second, and whole or half counts. The binding
requests 0.125 degrees per count. The CSV separates received counts,
requested physics rotation, actual player orientation, and first-person
camera orientation. The `steps` column counts physics updates in a render
frame. Repeated camera samples convey cadence only.
