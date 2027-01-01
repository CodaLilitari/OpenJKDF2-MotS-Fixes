#!/usr/bin/env python3
"""Compile jkGUIRend.c's focus handling with SDL2_RENDER and check that hiding
the focused element lets the focus go instead of looping."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
FUNCTIONS = {
    "Gui/jkGUIRend.c": ("jkGuiRend_UpdateAndDrawClickable", "jkGuiRend_RenderIdk2_alt",
                        "jkGuiRend_SetVisibleAndDraw"),
}


def production_functions():
    code = []
    for path, names in FUNCTIONS.items():
        source = (SRC / path).read_text(encoding="utf-8")
        for name in names:
            match = re.search(r"^[\w *]+ " + re.escape(name) + r"\([^;{}]*\)\s*\{", source, re.M)
            if not match:
                raise ValueError(f"Missing definition for {name} in {path}")
            end = source.index("\n}", match.end()) + 2
            code.append(source[match.start():end])
    # Exercise the real message-dispatch guard and WM_PAINT route with a recorder
    # standing in for the renderer. Other input events need a full window.
    handler = source[source.index("int jkGuiRend_WindowHandler("):]
    guard = handler[handler.index("    if ("):handler.index("    switch ( a2 )")]
    paint = handler[handler.index("        case WM_PAINT:"):handler.index("        case WM_SETCURSOR:")]
    code.append("static int dispatch_message(int a2, int lParam) {\n"
                "    int ret, hWnd = 0, Rect, Paint;\n" + guard +
                "    switch (a2) {\n" + paint + "    }\n    return 0;\n}")
    return "\n".join(code)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.getenv("CC", "cc"))
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()
    fixture = (SRC / "Tests/gui_focus_test.c").read_text(encoding="utf-8")
    code = fixture.replace("/* NATIVE_FUNCTIONS */", production_functions())
    with tempfile.TemporaryDirectory(prefix="gui-focus-") as temp:
        work = Path(temp)
        (work / "fixture.c").write_text(code, encoding="utf-8")
        flags = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-DSDL2_RENDER"]
        if args.sanitize:
            flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-fno-pie", "-no-pie"]
        subprocess.run([args.cc, *flags, "fixture.c", "-o", "fixture"], cwd=work, check=True, timeout=45)
        subprocess.run([work / "fixture"], cwd=work, check=True, timeout=15)


if __name__ == "__main__":
    main()
