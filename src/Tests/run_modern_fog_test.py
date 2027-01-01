#!/usr/bin/env python3
"""Check level fog in the modern world pass, from the fog file to the picture.

Run from any directory:
    python3 /path/to/OpenJKDF2-MotS-Fixes/src/Tests/run_modern_fog_test.py --cc gcc --cxx g++

Two programs are built in a temporary directory and removed on exit.

The first runs the fog and picture capture helpers from sithRender.c
with the production fog module and scene storage.

The second builds a synthetic scene with the production std3D_scene.c, draws it with the
production gl_modern_pbr.c and the shaders in resource/shaders, and reads the fog back from the
picture. It needs the EGL and OpenGL development libraries and Mesa's surfaceless software
renderer, like the pixel-unpack test.

No engine build, submodules, window or game assets are required.
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from run_cog_locality_test import extract_block, find_compiler

REPO = Path(__file__).resolve().parents[2]
SRC = REPO / "src"

DEFINES = ["-DSDL2_RENDER", "-DSTDSOUND_NULL", "-DQOL_IMPROVEMENTS", "-DARCH_64BIT", "-DLINUX_TMP",
           "-DNO_JK_MMAP", "-DLINUX", "-DPLATFORM_LINUX", "-DPLATFORM_POSIX"]

# The pass includes SDL2_helper.h for its GL declarations. Mesa's own headers declare the same
# functions, and shader_utils.c uses the few SDL names below only to report a failed compile.
GL_HEADER = r"""
#ifndef OPENJKDF2_MODERN_FOG_TEST_GL_H
#define OPENJKDF2_MODERN_FOG_TEST_GL_H
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>
#include <stdio.h>
#define SDL_LOG_CATEGORY_APPLICATION 0
#define SDL_LOG_PRIORITY_ERROR 0
#define SDL_MESSAGEBOX_ERROR 0
#define SDL_GL_CONTEXT_PROFILE_MASK 0
#define SDL_LogMessage(category, priority, ...) fprintf(stderr, __VA_ARGS__)
#define SDL_ShowSimpleMessageBox(flags, title, text, window) fprintf(stderr, "%s: %s\n", (title), (text))
#define SDL_GL_GetAttribute(attribute, out) (*(out) = 0)
#endif
"""
GL_PRODUCTION = ["Platform/GL/gl_modern_pbr.c", "Platform/std3D_scene.c", "Platform/GL/shader_utils.c"]


def run_scene_handoff(work, cxx, scene_object):
    """Fog metadata, material lists and picture capture with the production fog module."""
    render = (SRC / "Engine/sithRender.c").read_text(encoding="utf-8")
    helpers = [extract_block(render, rf"^static \w+ {name}\(", name)
               for name in ("sithRender_CopyFogToScene", "sithRender_FogSurfaceFlags", "sithRender_CapturePictureToScene")]
    # No host test runs the capture loops themselves. Keep count of where they use the helpers:
    # once a frame for the fields, and for every face of a model and of the world.
    uses = [len(re.findall(pattern, render)) for pattern in (
        r"sithRender_CopyFogToScene\(scene, &fp\);",
        r"sFlags \|= sithRender_FogSurfaceFlags\(face->material\);")]
    if uses != [1, 2]:
        raise RuntimeError(f"Review where sithRender.c hands fog to the modern scene; found {uses}")
    (work / "modern-fog-scene.inc").write_text("\n\n".join(helpers) + "\n", encoding="utf-8")
    binary = str(work / "modern-fog-scene")
    subprocess.run([cxx, "-std=c++17", "-fshort-wchar", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unused-parameter", "-Wno-missing-field-initializers", "-Wno-unused-variable",
                    *DEFINES, "-I", str(work), "-I", str(SRC), "-isystem", str(REPO / "3rdparty/json/include"),
                    str(SRC / "General/sithFog.cpp"), str(SRC / "Tests/modern_fog_scene_test.cpp"),
                    scene_object, "-o", binary],
                   check=True, timeout=180)
    subprocess.run([binary], cwd=work, check=True, timeout=60)


def run_world_pass(work, cc, cxx):
    """Build the scene storage once for both the capture and software GL checks."""
    (work / "SDL2_helper.h").write_text(GL_HEADER, encoding="utf-8")
    common = [cc, "-std=gnu11", "-fshort-wchar", "-O1", *DEFINES, "-I", str(work), "-I", str(SRC)]
    objects = []
    for source in GL_PRODUCTION:
        # The engine's own headers warn in a host build; this test is not their gate.
        objects.append(str(work / (Path(source).stem + ".o")))
        subprocess.run([*common, "-w", "-c", str(SRC / source), "-o", objects[-1]], check=True, timeout=120)
    run_scene_handoff(work, cxx, str(work / "std3D_scene.o"))
    binary = str(work / "modern-fog-gl")
    subprocess.run([*common, "-Wall", "-Wextra", "-Werror", str(SRC / "Tests/modern_fog_gl_test.c"),
                    *objects, "-lEGL", "-lGL", "-lm", "-o", binary], check=True, timeout=120)
    # The shaders are read from resource/shaders below the repository root.
    subprocess.run([binary], cwd=REPO, env=dict(os.environ, LIBGL_ALWAYS_SOFTWARE="1"), check=True, timeout=120)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.environ.get("CC"))
    parser.add_argument("--cxx", default=os.environ.get("CXX", "g++"))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="openjk-modern-fog-") as tmp:
        work = Path(tmp)
        # Both programs compile engine sources that include the build's generated globals.h.
        (work / "globals.h").write_text("#pragma once\n#ifdef __cplusplus\nextern \"C\" {\n#endif\n"
                                        "extern struct HostServices* pSithHS;\n"
                                        "#ifdef __cplusplus\n}\n#endif\n", encoding="utf-8")
        run_world_pass(work, find_compiler(args.cc), args.cxx)


if __name__ == "__main__":
    main()
