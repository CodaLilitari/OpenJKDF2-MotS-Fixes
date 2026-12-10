# Native Windows before and after

The same diagnostic COG ran during level load in a single-player session of Nar Shaddaa (`m2.jkl` from the stock multiplayer episode). The diagnostic counted the level's existing `ghost` objects in all 339 allocated slots, then created two more using the ordinary level template. Each engine got its own process and the same test episode.

| Last occupied slot | Independently counted ghosts | Shiny master | Proposed Shiny fix |
| ---: | ---: | ---: | ---: |
| 138 (on load) | 20 | 20 | 20 |
| 139 (first spawn) | 21 | 20 | 21 |
| 140 (second spawn) | 22 | 21 | 22 |

| Windows build | Source commit | Executable SHA-256 |
| --- | --- | --- |
| [Shiny base, win-before](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48546158385) | `08ebbaa0e5b0c25f57972802c9965fd0e89f379c` | `86d36dbda1a0e2bf076b6d613748cec569ea88ad52fcfa9e68099b80440672b9` |
| [Shiny fix, win-after](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48546470341) | `d7015447fc38f2b7c8be005dfb7ded5425fea92d` | `7ecb4d4dff8894270f794d4533cbaacbed8b6f79f1dc052255eeae8fb63e2efc` |

The locally built test episode had SHA-256 `c917bf56d328f657627d08f2785cfb213c4a3d00bc9fe0a9ddf68407922ee059` on both runs. [Reproduction instructions](README.md)
