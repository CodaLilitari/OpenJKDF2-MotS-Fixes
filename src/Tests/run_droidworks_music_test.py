"""Check the music of DroidWorks' missions with the engine's own mixer and script commands."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from run_cog_locality_test import extract_block, unique_match

SRC = Path(__file__).resolve().parents[1]
MIXER = (r'^int sithSoundMixer_PlaySong\(', r'^static void sithSoundMixer_PlayShuffleTrack\(',
         r'^void sithSoundMixer_ShuffleTracks\(', r'^void sithSoundMixer_StopSong\(',
         r'^void sithSoundMixer_UpdateMusicVolume\(', r'^void sithSoundMixer_SetMusicVol\(',
         r'^void sithSoundMixer_ResumeMusic\(')


def production():
    mixer = (SRC / 'Devices/sithSoundMixer.c').read_text(encoding='utf-8')
    cog = (SRC / 'Cog/sithCogFunctionSound.c').read_text(encoding='utf-8')
    parts = [unique_match(r'^static int ' + name + r'.*;$', mixer, name)[0]
             for name in ('sithSoundMixer_aShuffleTracks', 'sithSoundMixer_shuffleIndex')]
    parts += [extract_block(mixer, marker, marker) for marker in MIXER]
    # The names that the missions' scripts use have to lead to these functions.
    for verb in ('playsong', 'shuffletracks'):
        name = unique_match(r'^\s*sithCog_RegisterFunction\(pCog, (\w+),\s*"' + verb + r'"\)',
                            cog, f'registration of {verb}')[1]
        parts.append(extract_block(cog, r'^(?:static )?void ' + name + r'\(', name))
    return '\n'.join(parts) + '\n'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cxx', default=os.environ.get('CXX', 'c++'))
    parser.add_argument('--sanitize', action='store_true')
    args = parser.parse_args()
    flags = ['-std=c++17', '-Wall', '-Wextra', '-Werror', '-Wno-sign-compare', '-Wno-unused-parameter', '-O1', '-g']
    if args.sanitize:
        flags.extend(['-fsanitize=address,undefined', '-fno-sanitize-recover=all'])
    with tempfile.TemporaryDirectory(prefix='openjkdf2-droidworks-music-') as directory:
        work = Path(directory)
        (work / 'droidworks_music_production.inc').write_text(production(), encoding='utf-8')
        shutil.copyfile(SRC / 'Tests/droidworks_music_test.cpp', work / 'test.cpp')
        binary = work / ('test.exe' if os.name == 'nt' else 'test')
        subprocess.run([args.cxx, *flags, 'test.cpp', '-o', str(binary)], cwd=work, check=True, timeout=120)
        subprocess.run([str(binary)], cwd=work, check=True, timeout=60)


if __name__ == '__main__':
    main()
