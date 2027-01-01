// A respawn mask on a level whose starting places are shared by more players than it
// has: a copy goes by its own slot and by the start that it stands in for.
//
// From JKWeb's packaging/wasm/test/shared-starts-test.c (tristamus/OpenJKDF2#238).
// run_jkweb_ports_test.py cuts the functions out of src/.
#include "types.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static SithWorld world;
static SithWorld *sithWorld_g_pCurrentWorld = &world;
static SithPlayer jkPlayer_playerInfos[JKPLAYER_NUM_INFOS];
static uint32_t jkPlayer_maxPlayers;
static int sithThing_bInitted2 = 1, coop;
static SithThing starts[2 * JKPLAYER_NUM_INFOS], tpl;
static SithSector sectors[JKPLAYER_NUM_INFOS];
static flex_t roll;

// One distinct sector per authored start. No obstacles or other players.
#define SITH_ASSERTREL(x) assert(x)
#define sithThing_SetThingBasedOn(t, p) ((t)->type = (p)->type)
#define sithThing_SetPositionAndOrient(t, pos, mat) ((void)0)
#define sithThing_EnterSector(t, sec, a, b) ((t)->sector = (sec))
#define sithThing_ExitSector(t) ((t)->sector = NULL)
#define sithThing_FindCoopStartRingSpot(w, start, slot, pos, sec) ((void)(slot), (void)(pos), *(sec) = (start)->sector)
#define sithMulti_IsCoop() coop
#define sithThing_Initialize(t) ((void)0)
#define stdPlatform_Printf(...) ((void)0)
#define stdString_SafeStrCopy(...) ((void)0)
#define rdMatrix_Copy34(dst, src) (*(dst) = *(src))
#define rdVector_Copy3(dst, src) (*(dst) = *(src))
#define _frand() roll
#define sithCollision_SearchForCollisions(...) ((void)0)
#define sithCollision_PopStack() NULL
#define sithCollision_DecreaseStackLevel() ((void)0)
static uint32_t sithNet_MultiModeFlags;
#include "starts.inc"

static void load(int count, int share)
{
    memset(&world, 0, sizeof(world));
    memset(starts, 0, sizeof(starts));
    world.aThings = starts;
    world.numThingsLoaded = count + JKPLAYER_NUM_INFOS; // as in the relay loader
    world.numThings = (share ? JKPLAYER_NUM_INFOS : count) - 1;
    tpl.type = SITH_THING_PLAYER;
    for (int i = 0; i < count; ++i)
    {
        starts[i].pTemplate = &tpl;
        starts[i].type = tpl.type;
        starts[i].sector = &sectors[i];
    }
    if (share)
        sithThing_AddSharedStarts(&world, count);
    sithPlayer_PlacePlayers(&world);
    assert(jkPlayer_maxPlayers == (share ? JKPLAYER_NUM_INFOS : count));
    for (uint32_t i = 0; i < jkPlayer_maxPlayers; ++i)
        assert(jkPlayer_playerInfos[i].pInSector == &sectors[i % count]);
}

// Probe every result bucket and the upper endpoint. Keep the distribution
// over slots (including copies), even when several refer to the same sector.
static void check(uint32_t mask, uint32_t allowed)
{
    jkPlayer_playerInfos[0].respawnMask = mask;
    int slots[JKPLAYER_NUM_INFOS], n = 0;
    for (uint32_t i = 0; i < jkPlayer_maxPlayers; ++i)
        if (allowed & (1u << i))
            slots[n++] = i;
    for (int i = n - 1; i >= 0; --i)
    {
        roll = (i + 0.5f) / n;
        int got = sithMulti_GetSpawnIdx(starts);
        int want = slots[i];
        if (got != want)
        {
            fprintf(stderr, "mask %08x: slot %d, expected %d\n", mask, got, want);
            assert(got == want);
        }
    }
    roll = 1;
    assert(sithMulti_GetSpawnIdx(starts) == slots[n - 1]);
}

int main(void)
{
    // ManoWar CTF: red 0-7, gold 8-15, lobby 16-23. Slots 24-31 copy red.
    load(24, 1);
    check(0x0000ffffu, 0x00ff0000u);
    check(0xffffff00u, 0x000000ffu);
    check(0xffff00ffu, 0x0000ff00u);
    check(0, 0xffffffffu);

    load(2, 1);
    check(0, 0xffffffffu);
    check(1u, 0xaaaaaaaau);
    check(0x80000001u, 0x2aaaaaaau); // also block slot 31 itself
    check(0x80000000u, 0x7fffffffu); // its source stays allowed

    load(3, 1); // multiple cycles, ending on a partial cycle
    check(2u, 0x6db6db6du);

    load(32, 1); // full stock CTF lobby, no copies
    check(0x0000ffffu, 0xffff0000u);
    load(24, 0); // no sharing
    check(0x0000ffffu, 0x00ff0000u);
    coop = 1;
    assert(sithMulti_GetSpawnIdx(starts) == 0);
    puts("shared starts: OK");
}
