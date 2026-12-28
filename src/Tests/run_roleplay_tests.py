#!/usr/bin/env python3
"""Compile and run the OpenJKDF2 roleplay host tests under ASan + UBSan."""
from __future__ import annotations

import argparse
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[2]


def find_compiler(preferred: str | None = None) -> str:
    candidates = [preferred] if preferred else ["cc", "gcc", "clang"]
    for cand in candidates:
        if cand and shutil.which(cand):
            return cand
    raise RuntimeError("No C compiler found in PATH")


def extract_functions(sources: dict[str, list[str]]) -> str:
    functions = []
    for path, names in sources.items():
        source = (ROOT / "src" / path).read_text(encoding="utf-8")
        for name in names:
            match = re.search(rf"^(?:static )?(?:int|void|rdKeyframe\*|sithSound\*) {name}\([^\n]*\)\n\{{[\s\S]*?^\}}", source, re.M)
            if not match:
                raise ValueError(f"Cannot find {name} in {path}")
            functions.append(match.group())
    return "\n\n".join(functions)


def main() -> int:
    parser = argparse.ArgumentParser(description="Run Roleplay Mod host unit tests (ASan + UBSan)")
    parser.add_argument("--cc", default=None, help="C compiler to use")
    args = parser.parse_args()

    cc = find_compiler(args.cc)
    with tempfile.TemporaryDirectory(prefix="openjk-rp-tests-") as tmpdir:
        # Use the real command routing functions with a recording chat transport.
        sources = {
            "General/stdString.c": ["stdString_CharToWchar"],
            "Gameplay/jkRoleplay.c": [
                "jkRoleplay_IsOn", "jkRoleplay_HostModeFlags",
                "rp_cmd_whisper", "jkRoleplay_TrySlashChat", "jkRoleplay_StartupCvars",
                "jkRoleplay_StartupCommands", "rp_release_overrides",
            ],
        }
        (Path(tmpdir) / "roleplay_routing.inc").write_text(extract_functions(sources), encoding="utf-8")

        skin = {"Gameplay/jkRoleplay.c": ["rp_load_skins_list", "jkRoleplay_ApplySkinVoice", "rp_cmd_skin"]}
        (Path(tmpdir) / "roleplay_skin.inc").write_text(extract_functions(skin), encoding="utf-8")
        # Use the production roster limit so a regression to the old 128 rows is visible.
        roleplay = (ROOT / "src/Gameplay/jkRoleplay.c").read_text(encoding="utf-8")
        limit = re.search(r"^#define JKRP_MAX_SKINS\s+(\d+)", roleplay, re.M)
        if not limit:
            raise ValueError("Cannot find JKRP_MAX_SKINS")

        performances = {
            "Gameplay/jkRoleplay.c": [
                "rp_performance_busy", "rp_flourish_active", "rp_flourish_fx_load", "rp_flourish_fx_stage",
                "rp_flourish_swing_load", "rp_flourish_swing_tick", "rp_flourish_fx_tick",
                "rp_update_flourish", "rp_flourish_key", "rp_cmd_flourish",
                "rp_taunt_clips", "rp_taunt_voice", "rp_update_taunt", "rp_cmd_taunt", "rp_performance_controls",
            ],
            "Dss/sithDSSThing.c": ["sithDSSThing_ProcessStopKey"],
        }
        (Path(tmpdir) / "roleplay_performances.inc").write_text(
            extract_functions(performances), encoding="utf-8"
        )

        compile_cmd = [
            cc,
            "-std=c11",
            "-O1",
            "-g",
            "-Wall",
            "-Wextra",
            "-Werror",
            "-fsanitize=address,undefined",
            "-fno-omit-frame-pointer",
            f"-I{ROOT / 'src'}",
            f"-I{tmpdir}",
            str(ROOT / "src/Gameplay/jkRoleplayPure.c"),
        ]
        for suite in ("test_roleplay_host", "test_roleplay_routing", "test_roleplay_skin",
                      "test_roleplay_performances"):
            binary = Path(tmpdir) / suite
            cmd = compile_cmd + [str(ROOT / f"src/Tests/{suite}.c"), "-lm", "-o", str(binary)]
            if suite == "test_roleplay_skin":
                cmd.insert(1, f"-DJKRP_MAX_SKINS={limit[1]}")
            print("$", " ".join(cmd), flush=True)
            subprocess.run(cmd, check=True)
            subprocess.run([str(binary)], check=True)
        # Exercise the menu and on-disk binding path as well as action dispatch.
        controls = (ROOT / "src/Devices/sithControl.c").read_text(encoding="utf-8")
        conf = (ROOT / "src/General/stdConffile.c").read_text(encoding="utf-8")
        first = controls.index("static const char *sithControl_aFunctionStrs[")
        definitions = [controls[first:controls.index("\n};", first) + 3]]
        definitions.append(extract_functions({
            "Devices/sithControl.c": ["sithControl_RegisterKeyFunction"],
            "Gameplay/sithInventory.c": ["sithInventory_KeybindInit"],
        }))
        # ReadConf calls this helper only in the QOL build.
        definitions.extend((
            "#ifdef QOL_IMPROVEMENTS",
            extract_functions({"Devices/sithControl.c": ["sithControl_RestoreStrafeDirection"]}),
            "#endif",
        ))
        for code, names in (
            (conf, ("stdConffile_ReadArgsFromStr", "stdConffile_ReadArgs")),
            (controls, ("sithControl_RegisterControlFunctions", "sithControl_BindControl",
                        "sithControl_UnbindControl", "sithControl_DefaultHelper",
                        "sithControl_RegisterKeyboardBindings", "sithControl_RegisterMouseBindings",
                        "sithControl_IsKeyBound", "sithControl_FixNumpadTurn",
                        "sithControl_ReadConf", "sithControl_WriteConf",
                        "sithControl_EnumBindings")),
        ):
            for name in names:
                start = re.search(r"^[\w *]+ " + name + r"\([^;{}]*\)\s*\{", code, re.M)
                if not start:
                    raise ValueError(f"Missing definition for {name}")
                definitions.append(code[start.start():code.index("\n}", start.end()) + 2])
        (Path(tmpdir) / "roleplay_bindings.inc").write_text("\n".join(definitions), encoding="utf-8")
        for extra in ([], ["-DQOL_IMPROVEMENTS"]):
            binary = Path(tmpdir) / "test_roleplay_bindings"
            subprocess.run([
                cc, "-std=gnu11", "-O1", "-Wall", "-Werror", "-Wno-parentheses",
                "-Wno-unused-result", "-Wno-unused-variable", "-Wno-unused-value",
                "-DLINUX", "-DNO_JK_MMAP", "-DSTDSOUND_OPENAL", *extra,
                "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
                f"-I{ROOT / 'src'}", f"-I{tmpdir}", str(ROOT / "src/Tests/test_roleplay_bindings.c"),
                "-o", str(binary),
            ], check=True)
            subprocess.run([str(binary)], check=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
