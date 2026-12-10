#!/usr/bin/env python3
"""Compile the JK Zone lobby screen's labels and menu from jkzone_gui.c with
jkGuiRend_UpdateDrawMenu from jkGUIRend.c, and check that moving the mouse
over the screen's elements leaves its title and labels alone."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
GUI = "Platform/Networking/JKZone/jkzone_gui.c"
REND = "Gui/jkGUIRend.c"
BUFFERS = ("jkGuiJKZone_wStatus", "jkGuiJKZone_wChatTitle", "jkGuiJKZone_wInput")


def function(source, path, name):
    match = re.search(r"^[\w *]+ " + re.escape(name) + r"\([^;{}]*\)\s*\{", source, re.M)
    if not match:
        raise ValueError(f"Missing definition for {name} in {path}")
    end = source.index("\n}", match.end()) + 2
    return source[match.start():end]


def production_code():
    gui = (SRC / GUI).read_text(encoding="utf-8")
    rend = (SRC / REND).read_text(encoding="utf-8")
    enum = re.search(r"^enum\s*\{\s*JKZG_TITLE = 0,.*?^\};", gui, re.M | re.S)
    if not enum:
        raise ValueError(f"Missing the element enum in {GUI}")
    declarations = [enum.group()]
    for name in BUFFERS:
        match = re.search(r"^static char16_t " + re.escape(name) + r"\[\d+\];", gui, re.M)
        if not match:
            raise ValueError(f"Missing {name} in {GUI}")
        declarations.append(match.group())
    menu = re.search(r"^static jkGuiMenu jkGuiJKZone_menu = \{jkGuiJKZone_aElements, (-?\d+),", gui, re.M)
    if not menu:
        raise ValueError(f"Missing jkGuiJKZone_menu's hint line in {GUI}")
    declarations.append(f"#define JKZONE_MENU_HINT_IDX ({menu.group(1)})")
    show = function(gui, GUI, "jkGuiJKZone_ShowLobby")
    if show.index("jkGuiJKZone_PrepareMenu();") > show.index("jkZoneLobby_Open();"):
        raise ValueError("Opening the lobby must prepare its current GUI resources first")
    functions = [function(gui, GUI, "jkGuiJKZone_SetLabels"),
                 function(gui, GUI, "jkGuiJKZone_PrepareMenu"),
                 function(rend, REND, "jkGuiRend_UpdateDrawMenu")]
    return "\n".join(declarations), "\n".join(functions)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.getenv("CC", "cc"))
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()
    declarations, functions = production_code()
    fixture = (SRC / "Tests/jkzone_lobby_title_test.c").read_text(encoding="utf-8")
    code = (fixture.replace("/* JKZONE_DECLARATIONS */", declarations)
                   .replace("/* NATIVE_FUNCTIONS */", functions))
    with tempfile.TemporaryDirectory(prefix="jkzone-lobby-title-") as temp:
        work = Path(temp)
        (work / "fixture.c").write_text(code, encoding="utf-8")
        flags = ["-std=c11", "-Wall", "-Wextra", "-Werror"]
        if args.sanitize:
            flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-fno-pie", "-no-pie"]
        subprocess.run([args.cc, *flags, "fixture.c", "-o", "fixture"], cwd=work, check=True, timeout=45)
        subprocess.run([work / "fixture"], cwd=work, check=True, timeout=15)


if __name__ == "__main__":
    main()
