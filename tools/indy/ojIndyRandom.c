/* SPDX-License-Identifier: AGPL-3.0-only
 * Match the 15-bit Microsoft CRT sequence used by the original game and
 * Jones3DEX's non-Windows j3dcrt. Both platforms can resume the same stream.
 */
#include "ojIndyRandom.h"

static uint32_t ojRandomState = 1u;

uint32_t ojIndy_RandomState(void)
{
    return ojRandomState;
}

void ojIndy_Seed(unsigned seed)
{
    ojRandomState = seed;
}

int ojIndy_Rand(void)
{
    ojRandomState = ojRandomState * 214013u + 2531011u;
    return (int)((ojRandomState >> 16) & 0x7fffu);
}
