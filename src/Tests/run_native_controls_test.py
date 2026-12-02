#!/usr/bin/env python3
"""Compile selected native game functions with synthetic inputs and no retail assets."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
FUNCTIONS = {
    "Platform/SDL2/stdControl.c": ("stdControl_RecordBindingKeydown", "stdControl_ReadBindingKey"),
    "Gui/jkGUIKeyboard.c": ("jkGuiKeyboard_DIKNumToStr", "jkGuiKeyboard_UpdateCaptureUi"),
    "Gui/jkGUIControlSaveLoad.c": ("jkGuiControlSaveLoad_FindFile", "jkGuiControlSaveLoad_PresetSlot"),
    "main.c": ("clear_restart_options",),
    "Devices/sithComm.c": ("sithMessage_RegisterFunction", "sithMessage_Process"),
    "Dss/sithDSS.c": ("sithDSS_IdToStr",),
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
    return "\n".join(code)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.getenv("CC", "cc"))
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()
    joystick = (SRC / "Gui/jkGUIJoystick.c").read_text()
    buttons = re.findall(r'\{ KEY_JOY2_B(\d+),\s+"[^"]+",\s+(0x[0-9A-Fa-f]+),', joystick)
    if [(int(number), int(mask, 16)) for number, mask in buttons] != [(n, 0xA00 + n - 1) for n in range(1, 33)]:
        raise ValueError("Unexpected joystick 2 button masks")
    header = (SRC / "Devices/sithComm.h").read_text()
    table_size = re.search(r"^#define SITH_NUM_DSS_HANDLERS \d+$", header, re.M).group()
    fixture = (SRC / "Tests/native_controls_test.c").read_text()
    code = table_size + "\n" + fixture.replace("/* NATIVE_FUNCTIONS */", production_functions())
    with tempfile.TemporaryDirectory(prefix="mots-native-controls-") as temp:
        work = Path(temp)
        (work / "fixture.c").write_text(code)
        flags = ["-std=c11", "-Wall", "-Wextra", "-Werror"]
        if args.sanitize:
            flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-fno-pie", "-no-pie"]
        subprocess.run([args.cc, *flags, "fixture.c", "-o", "fixture"], cwd=work, check=True, timeout=45)
        subprocess.run([work / "fixture"], cwd=work, check=True, timeout=15)


if __name__ == "__main__":
    main()
