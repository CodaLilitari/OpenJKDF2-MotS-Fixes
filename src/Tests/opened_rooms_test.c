/* Late join: rooms whose openings a script has opened since the level began.
 * run_opened_rooms_test.py puts the production functions of sithSector.c and
 * the co-op check of sithMulti.c in place of the marker below. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SITH_SECTOR_ADJOINSOFF = 0x80, SITH_SECTOR_SYNC = 0x8000 };
#define SITH_ASSERTREL(x) ((void)0)
#define SITH_FREE free

typedef struct SithSurfaceAdjoin { uint32_t flags; struct SithSurfaceAdjoin* next; } SithSurfaceAdjoin;
typedef struct SithSector { uint32_t id, flags; SithSurfaceAdjoin* adjoins; int* aVertIdxs; } SithSector;
typedef struct SithWorld { SithSector* aSectors; uint32_t numSectors; } SithWorld;

static SithWorld* sithWorld_g_pCurrentWorld;
static int sithNet_isMulti;
static void sithSurface_ShowSectorAdjoin(SithSurfaceAdjoin* p) { p->flags |= 2; }
static void sithSurface_HideSectorAdjoin(SithSurfaceAdjoin* p) { p->flags &= ~2u; }

/* NATIVE_FUNCTIONS */

static int checks;
#define CHECK(x) do { ++checks; if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

static SithWorld load(uint32_t n)
{
    SithWorld w = {calloc(n, sizeof(SithSector)), n};
    for (uint32_t i = 0; i < n; ++i) w.aSectors[i].id = i;
    return w;
}

int main(void)
{
    SithWorld world = load(4);
    SithSurfaceAdjoin way = {2, NULL};
    world.aSectors[1].adjoins = &way;
    sithWorld_g_pCurrentWorld = &world;
    sithNet_isMulti = 1;

    for (int i = 0; i < 4; ++i) CHECK(!sithSector_DiffersFromStart(&world.aSectors[i]));
    /* The script shuts the room behind the door at the start ... */
    sithSector_HideSectorAdjoins(&world.aSectors[1]);
    CHECK(!(way.flags & 2) && sithSector_DiffersFromStart(&world.aSectors[1]));
    /* ... and opens it with the door. The joiner has to hear of that too. */
    sithSector_ShowSectorAdjoins(&world.aSectors[1]);
    CHECK((way.flags & 2) && !(world.aSectors[1].flags & SITH_SECTOR_ADJOINSOFF));
    CHECK(sithSector_DiffersFromStart(&world.aSectors[1]));
    CHECK(!sithSector_DiffersFromStart(&world.aSectors[0]) && !sithSector_DiffersFromStart(&world.aSectors[2]));
    world.aSectors[2].flags = SITH_SECTOR_SYNC;
    CHECK(sithSector_DiffersFromStart(&world.aSectors[2]));

    /* The next level starts afresh, with more rooms or fewer. */
    sithSector_FreeWorldSectors(&world);
    for (uint32_t n = 9; n > 0; n -= 4) {
        world = load(n);
        for (uint32_t i = 0; i < n; ++i) CHECK(!sithSector_DiffersFromStart(&world.aSectors[i]));
        sithSector_ShowSectorAdjoins(&world.aSectors[n - 1]);
        for (uint32_t i = 0; i < n; ++i) CHECK(sithSector_DiffersFromStart(&world.aSectors[i]) == (i == n - 1));
        sithSector_FreeWorldSectors(&world);
        if (n < 4) break;
    }

    /* A room of another world, as when one is loaded in the background, and single player. */
    world = load(3);
    SithWorld other = load(3);
    sithSector_ShowSectorAdjoins(&other.aSectors[2]);
    CHECK(!sithSector_DiffersFromStart(&other.aSectors[2]));
    sithNet_isMulti = 0;
    sithSector_ShowSectorAdjoins(&world.aSectors[2]);
    CHECK(!sithSector_DiffersFromStart(&world.aSectors[2]));
    sithSector_FreeWorldSectors(&other);
    sithSector_FreeWorldSectors(&world);
    printf("opened rooms: %d checks passed\n", checks);
    return 0;
}
