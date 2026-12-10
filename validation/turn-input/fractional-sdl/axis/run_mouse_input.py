"""Compile and replay game mouse events. Pass the engine source tree, and optionally --overlay."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile


def function(text, name):
    definition = re.search(r"^[\w ][\w *]*\b" + name + r"\([^\n]*\)\n\{", text, re.M)
    if not definition:
        raise ValueError(name)
    return text[definition.start():text.index("\n}", definition.end()) + 2]


def load(root, overlay, file):
    path = overlay / file if overlay and (overlay / file).exists() else root / file
    return path.read_text(encoding="utf8")


def lifecycle(window):
    # Run the real focus-loss case and the gameplay/menu and console-close transitions.
    start = window.index("case SDL_EVENT_WINDOW_FOCUS_LOST:")
    end = window.index("case SDL_EVENT_WINDOW_CLOSE_REQUESTED:", start)
    focus = "static void lose_focus(void) { switch (SDL_EVENT_WINDOW_FOCUS_LOST) {" + window[start:end] + "} }"
    transitions = []
    for check, label in [("if (jkGame_isDDraw != last_jkGame_isDDraw)", "menu"),
                         ("if (!jkQuakeConsole_bOpen && jkQuakeConsole_bOpen != last_jkQuakeConsole_bOpen)", "console")]:
        start = window.rindex(check)
        body = window[window.index("{", start)+1:window.index("}", start)]
        transitions.append(f"static void change_{label}(void) {{{body}}}")
    return [focus, *transitions]


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("repo", type=Path)
parser.add_argument("--overlay", type=Path)
parser.add_argument("--cc", default=os.environ.get("CC", "clang"))
parser.add_argument("--sanitize", action="store_true")
parser.add_argument("--mapped", action="store_true", help="Check the legacy integer input ABI and per-event truncation")
args = parser.parse_args()
get = lambda name: load(args.repo, args.overlay, name)
window = get("src/Win95/Window.c")
platform = get("src/Platform/SDL2/stdControl.c")
common = get("src/Platform/Common/stdControl.c")
controls = get("src/Devices/sithControl.c")
window_globals = window[window.rindex("\n", 0, window.index("Window_lastXRel = 0;"))+1:window.index("// map raw SDL window coords")]
helpers = [function(window,"Window_ClearMouseMotion")] if "void Window_ClearMouseMotion(" in window else []
blocks = [window_globals, *helpers, function(window, "Window_HandleMouseMove"), *lifecycle(window),
          function(platform, "stdControl_ReadMouse"), function(common, "stdControl_ReadAxis"),
          function(common, "stdControl_ReadAxisRaw"),
          function(controls, "sithControl_GetAxis"), function(controls, "sithControl_GetTurnAxisVelocity"),
          function(platform, "stdControl_SetActivation"), function(platform, "stdControl_ToggleMouse")]
clearance = re.findall(r"_memset\(stdControl_aAxisStates, 0, [^;]+;", platform)
assert len(clearance) == 2
for number, statement in enumerate(clearance):
    blocks.append(f"static void clear_axes{number}(void) {{ {statement} }}")
fixture = Path(__file__).with_name("mouse_input_test.c")
with tempfile.TemporaryDirectory(prefix="mouse-fixture-", dir=Path(__file__).parent) as tmp:
    track = Path(tmp)
    (track / "game.inc").write_text("\n".join(blocks) + "\n", encoding="utf8")
    modern_axis = 'stdControlAxisValue_t' in function(common, "stdControl_ReadAxisRaw")
    if modern_axis:
        type_header = get("src/types.h")
        mode = re.search(r"#if[^\n]*\n(?:[^#\n]*\n)*?typedef [^;]* stdControlAxisValue_t;\s*#else\s*"
                         r"typedef [^;]* stdControlAxisValue_t;\s*#endif", type_header)
        if not mode:
            raise ValueError("Could not locate the game's axis sample type")
    else:
        mode = None
    definition = mode.group() if mode else "typedef int stdControlAxisValue_t;"
    (track / "sample_type.inc").write_text(definition + "\n", encoding="utf8")
    binary = track / ("mouse.exe" if os.name == "nt" else "mouse")
    cmd = [args.cc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-fms-extensions",
           "-I", str(track), str(fixture), "-o", str(binary)]
    if args.sanitize:
        cmd += ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
    if args.mapped:
        cmd += ["-DTEST_MAPPED_ABI"]
    subprocess.run(cmd, check=True, timeout=30)
    raise SystemExit(subprocess.run([str(binary)], timeout=15).returncode)
