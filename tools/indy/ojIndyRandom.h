/* SPDX-License-Identifier: AGPL-3.0-only
 * Preinclude only in the optional game's C translation units. The simulation
 * and HUD share a stream. Never modify the process C library's random state.
 */
#ifndef OPENJEDAII_INDY_RANDOM_H
#define OPENJEDAII_INDY_RANDOM_H

#include <stdint.h>
/* Only the game targets opt into redirecting C library calls. */
#ifdef OJ_INDY_GAME_RANDOM
#include <stdlib.h>
#ifndef _WIN32
#include <j3dcore/j3dcrt.h>
#endif

#if RAND_MAX != 32767
#error "The Jones game scales samples using the 15-bit CRT range"
#endif
#undef rand
#undef srand
#define rand ojIndy_Rand
#define srand ojIndy_Seed
#endif

int ojIndy_Rand(void);
void ojIndy_Seed(unsigned seed);
uint32_t ojIndy_RandomState(void);

#endif
