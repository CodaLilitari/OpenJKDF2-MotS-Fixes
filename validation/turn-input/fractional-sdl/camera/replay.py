"""Compile and replay a stationary player's native mouse, physics and camera path.

The exact engine source is read from a checkout, with optional candidate overlay.
This is a deterministic host fixture. It does not present frames or use an OS mouse.
"""
import argparse
import csv
import io
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile


def function(source, name):
    start = re.search(r"^[^\s#/][^\n;]*\b" + name + r"\([^\n;]*\)\n\{", source, re.M)
    if not start:
        raise ValueError(name)
    return source[start.start():source.index("\n}", start.end()) + 2]


def source_file(name):
    for root in (args.overlay, args.root):
        if root and (root / "src" / name).is_file():
            return (root / "src" / name).read_text(encoding="utf-8")
    raise FileNotFoundError(name)


def between(text, first, last):
    return text[text.index(first):text.index(last, text.index(first))]


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("root", type=Path)
parser.add_argument("output", type=Path)
parser.add_argument("--overlay", type=Path)
args = parser.parse_args()
here = Path(__file__).resolve().parent
window = source_file("Win95/Window.c")
read = source_file("Platform/SDL2/stdControl.c")
common = source_file("Platform/Common/stdControl.c")
control = source_file("Devices/sithControl.c")
phys = function(source_file("Engine/sithPhysics.c"), "sithPhysics_UpdateAttachedThingPhysics")
camera = function(source_file("Engine/sithCamera.c"), "sithCamera_Update")
collision = source_file("Engine/sithCollision.c")
matrix = source_file("Primitives/rdMatrix.c")
vector = source_file("Primitives/rdVector.c")
math = source_file("General/stdMath.c")
main = source_file("Main/sithMain.c")

symbols = next((p / "symbols.syms").read_text() for p in (args.overlay,args.root)
               if p and (p/"symbols.syms").is_file())
axis_storage = re.search(r"^stdControl_aAxisStates [^ ]+ (\w+)\[JK_NUM_AXES\]",symbols,re.M)[1]
sections = ["#define AXIS_STORAGE "+axis_storage, (here / "replay_support.h").read_text()]
for name in ["Window_lastXRel", "Window_lastYRel"]:
    sections.append(re.search(r"^.*\b"+name+r"\s*=\s*0(?:\.0[fF]?)?;", window, re.M)[0])
sections += [function(window, "Window_HandleMouseMove"), function(read, "stdControl_ReadMouse"),
             function(common, "stdControl_ReadAxisRaw"), function(control, "sithControl_GetAxis"),
             function(control, "sithControl_GetTurnAxisVelocity")]
sections += [function(math, "stdMath_NormalizeAngle"), function(math, "stdMath_SinCos")]
sections += [function(vector, f"rdVector_{f}") for f in
             ("Copy3", "Dot3", "Len3", "Normalize3Acc", "Scale3", "Zero3", "Add3Acc", "Sub3", "IsZero3")]
sections += [function(matrix, f"rdMatrix_{f}") for f in
             ("Build34", "BuildRotate34", "Copy34", "Normalize34", "Multiply34", "PreMultiply34",
              "PostMultiply34", "PreRotate34", "PreTranslate34", "PostTranslate34")]
sections.append(function(collision, "sithCollision_RotateThing"))
sections.append("static void apply_yaw(SithThing *pThing, flex_t secDeltaTime) { rdVector3 a3; rdMatrix34 a; "
                + between(phys, "    if ( pThing->physicsParams.angularVelocity.y != 0.0 )", "// MOTS added:")
                + between(phys, "        rdMatrix_BuildRotate34(&a, &a3);","        if ( possibly_undef_2 >= 1.0 )")
                + between(phys, "        if ( (((jkPlayer_currentTickIdx", "    if ( possibly_undef_2 < 0.25 )") + "\n}")
sections.append("static void sample_camera(SithCamera *pCamera) { rdVector3 v76; SithThing *focusThing=pCamera->pPrimaryFocusThing;"
                + between(camera, "            rdMatrix_Copy34(&pCamera->orient, &focusThing->orient);",
                          "            // Added: nullptr check") + "\n}")
sections.append("static int scheduled(flex_t sithTime_g_frameTimeFlex) {"
                + between(main[main.index("// TODO REMOVE"):], "            flex_d_t rolloverCombine =",
                          "            // Added: align stepped msec/sec clocks") +"return wholeFramesToApply; }")
sections.append((here/"replay_driver.c").read_text())
compiler = shutil.which("clang") or "C:/Program Files/LLVM/bin/clang.exe"
with tempfile.TemporaryDirectory() as d:
    d = Path(d)
    cfile = d/"replay.c"
    cfile.write_text("\n".join(sections))
    exe = d/("replay.exe" if os.name=="nt" else "replay")
    include_roots = ["-I"+str(p/"src") for p in (args.overlay, args.root) if p]
    subprocess.run([compiler, "-O2", "-DSTDSOUND_NULL", "-DQOL_IMPROVEMENTS",
                    "-DWIN32","-DPLATFORM_MINGW","-DNO_JK_MMAP","-DSDL2_RENDER", *include_roots,
                    str(cfile), "-o", str(exe)], check=True, timeout=45)
    out = subprocess.check_output([str(exe),str(here/"SDL3.dll")], timeout=60, text=True)
args.output.write_text(out)
rows = list(csv.DictReader(io.StringIO(out)))
summary = []
for fps in (144, 600):
    for fixed in (0, 1):
        for poll, delta in ((125, .5), (125,1), (1000, 1), (1000,.5)):
            group = [r for r in rows if (int(r["fps"]),int(r["fixed"]),int(r["poll"]),float(r["delta"]))==(fps,fixed,poll,delta)]
            mid = [r for r in group if .1<float(r["s"])<.85]
            stop = [r for r in group if 1.03<float(r["s"])<=1.2]
            end = group[-1]
            summary.append(dict(fps=fps,fixed=fixed,poll=poll,delta=delta,input_at_stop=float(stop[-1]["input"]),
                yaw_at_stop=float(stop[-1]["player"]),returned_yaw=float(end["player"]),
                applied_at_stop=float(stop[-1]["applied_degrees"]),returned_applied=float(end["applied_degrees"]),
                still_camera_frames=sum(r["camera_changed"]=="0" for r in mid),moving_frames=len(mid),
                max_camera_difference=max(abs(float(r["player"])-float(r["camera"])) for r in group),
                stopped_camera_changes=sum(r["camera_changed"]=="1" for r in stop)))
args.output.with_suffix(".json").write_text(json.dumps(summary,indent=2))
for r in summary:
    print(r)
