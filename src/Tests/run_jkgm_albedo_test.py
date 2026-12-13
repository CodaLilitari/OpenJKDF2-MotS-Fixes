#!/usr/bin/env python3
"""Test the production material path with synthetic PNGs in surfaceless EGL.

Usage from the repo root: python3 src/Tests/run_jkgm_albedo_test.py
Requires desktop GL/EGL, libpng, C++17 and the project's nlohmann/json headers.
No game data or game executable is used.
"""
import argparse
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib

sys.dont_write_bytecode = True


def png(pixel):
    def chunk(name, data):
        return struct.pack('>I', len(data)) + name + data + struct.pack('>I', zlib.crc32(name + data))
    return (b'\x89PNG\r\n\x1a\n' +
            chunk(b'IHDR', struct.pack('>IIBBBBB', 1, 1, 8, 6, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(bytes([0, *pixel]))) + chunk(b'IEND', b''))


def fixture(work):
    folder = work / 'jkgm/materials/lights'
    folder.mkdir(parents=True)
    (folder / 'white.png').write_bytes(png([255, 255, 255, 255]))
    (folder / 'glow.png').write_bytes(png([19, 63, 127, 255]))
    color = dict(albedo_factor=[0.125, 0.25, 0.5, 0.75])
    lit = dict(**color, emissive_map='glow.png', emissive_factor=[1.5, 1.0, 0.5])
    materials = [
        lit, dict(**lit, albedo_map='white.png'), color, dict(emissive_map='glow.png'),
        dict(**lit, albedo_map='missing.png'), dict(**lit, albedo_map=''),
        dict(emissive_map='missing.png'), {}, dict(albedo_map='white.png')
    ]
    for i, m in enumerate(materials):
        m.update(replaces=[dict(name='lamp.mat', cel=i)], replaces_signatures=[])
    (folder / 'metadata.json').write_text(json.dumps(dict(materials=materials)))


def main():
    here = Path(__file__).resolve().parent
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--root', type=Path, default=here.parents[1])
    ap.add_argument('--json-include', type=Path)
    ap.add_argument('--source', type=Path)
    ap.add_argument('--cxx', default=os.environ.get('CXX', 'g++'))
    args = ap.parse_args()
    src = args.root.resolve() / 'src'
    gl = src / 'Platform/GL'
    sys.path.insert(0, str(src / 'Tests'))
    from run_cog_locality_test import extract_block
    include = args.json_include or src.parent / '3rdparty/json/include'
    body = (args.source or gl / 'jkgm.cpp').read_text()
    std = (gl / 'std3D.c').read_text()
    blocks = []
    for name in ('jkgm_alloc_aligned', 'jkgm_aligned_free', 'loadPngImage'):
        blocks.append(extract_block(body, r'^(?:void\*?|bool) ' + name + r'\(', name))
    blocks.append(body[body.index('typedef struct jkgm_cache_entry_t'):body.index('static std::string jkgm_hash_to_str')])
    blocks.append(body[body.index('const fs::path jkgm_materials_path'):body.index('std::string jkgm_get_tex_hash')])
    for name in ('jkgm_std3D_AddToTextureCache', 'jkgm_free_cache_entry', 'std3D_PurgeTextureEntry'):
        blocks.append(extract_block(std if name.startswith('std3D') else body, r'^(?:void|int) ' + name + r'\(', name))
    with tempfile.TemporaryDirectory(prefix='jkgm-albedo-') as tmp:
        work = Path(tmp)
        fixture(work)
        (work / 'production.inc').write_text('\n'.join(blocks))
        cmd = [args.cxx, '-std=c++17', '-DOPENJKDF2_GL_HOST_TEST', '-I', str(work),
               '-I', str(src), '-I', str(include.resolve()), str(here / 'jkgm_albedo_test.cpp'),
               str(gl / 'jkgm_texture_upload.cpp'), '-lEGL', '-lGL', '-lpng', '-o', 'test']
        subprocess.run(cmd, cwd=work, check=True, timeout=70)
        subprocess.run([str(work / 'test')], cwd=work, check=True, timeout=20)


if __name__ == '__main__':
    main()
