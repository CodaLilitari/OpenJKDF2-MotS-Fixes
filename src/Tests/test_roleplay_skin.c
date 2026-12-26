#include "Gameplay/jkRoleplayPure.h"

#include <assert.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define __strcmpi strcasecmp
#define SITH_THING_PLAYER 1

typedef int SithWorld;
typedef int sithSoundClass;
typedef struct { char filename[32]; } rdModel3;
typedef struct { int type; rdModel3* model; sithSoundClass* voice; } SithThing;

static SithWorld world, previous;
static SithWorld* sithWorld_g_pCurrentWorld = &world;
static SithWorld* sithWorld_g_pLastLoadedWorld = &previous;
static sithSoundClass original, pilot;
static rdModel3 model = {"pilot.3do"};
static SithThing player = {SITH_THING_PLAYER, &model, &original};
static int roleplayOn = 1, sithNet_isMulti = 1, duel, sends, loads;
static int jkRoleplay_IsOn(void) { return roleplayOn; }
static struct {
    int skinsLoaded, numSkins, curSkinIdx;
    char skinModels[JKRP_MAX_SKINS][32], skinSounds[JKRP_MAX_SKINS][32];
} s_rp;

/* Place the desired model beyond the old limit, with repeated personality rows. */
static char stdConffile_g_aLine[160];
static int row, opens;
static int stdConffile_Open(const char* name)
{
    assert(!strcmp(name, "misc\\models.dat"));
    ++opens;
    row = -1;
    return 1;
}
static void stdConffile_Close(void) {}
static int stdConffile_ReadLine(void)
{
    static const char* const tail[] = {
        "pilot.3do pilot.snd 1", "pilot.3do other.snd 2", "absent.3do missing.snd",
        "mute.3do none", "long.3do 12345678901234567890123456789012.snd",
        "123456789012345678901234567.3doextra pilot.snd", "invalid.3do"
    };
    const int count = 764 + (int)(sizeof(tail) / sizeof(tail[0]));
    if (row == count) return 0;
    if (row < 0)
        snprintf(stdConffile_g_aLine, sizeof(stdConffile_g_aLine), "nummodels: %d", count);
    else if (row < 764)
        snprintf(stdConffile_g_aLine, sizeof(stdConffile_g_aLine), "%d: model%d.3do fill.snd 1", row, row);
    else
        snprintf(stdConffile_g_aLine, sizeof(stdConffile_g_aLine), "%d: %s", row, tail[row - 764]);
    ++row;
    return 1;
}

static sithSoundClass* sithSoundClass_Load(const char* name)
{
    assert(sithWorld_g_pLastLoadedWorld == &world);
    ++loads;
    if (!strcmp(name, "missing.snd")) return NULL;
    assert(!strcmp(name, "pilot.snd"));
    return &pilot;
}
static void sithSoundClass_SetThingClass(SithThing* p, sithSoundClass* voice)
{
    assert(p == &player && voice);
    p->voice = voice;
}
static SithThing* rp_get_local_player(void) { return &player; }
static int rp_is_in_duel(const SithThing* p) { assert(p == &player); return duel; }
static void rp_notify_local(const char* text) { (void)text; }
static rdModel3* sithModel_Load(const char* name, int flags)
{
    assert(flags == 1 && sithWorld_g_pLastLoadedWorld == &world);
    return !__strcmpi(name, model.filename) ? &model : NULL;
}
static int sithThing_SetThingModel(SithThing* p, rdModel3* m)
{
    if (p->model == m) return 0;
    p->model = m;
    return 1;
}
static void sithDSSThing_SetRoleplaySkin(SithThing* p, int idTo)
{
    assert(p == &player && p->voice == &pilot && idTo == -1);
    ++sends;
}

#include "roleplay_skin.inc"

int main(void)
{
    duel = 1;
    rp_cmd_skin("pilot");
    assert(!sends && !loads && player.voice == &original);
    duel = 0;
    rp_cmd_skin("list");
    rp_cmd_skin("unavailable");
    assert(!sends && !loads && player.voice == &original);

    /* A no-op model assignment must still repair and replicate a stale voice. */
    rp_cmd_skin("pilot");
    assert(sends == 1 && loads == 1 && player.voice == &pilot);
    assert(sithWorld_g_pLastLoadedWorld == &previous);
    player.voice = &original;
    jkRoleplay_ApplySkinVoice(&player, "PILOT.3DO");
    assert(player.voice == &pilot && opens == 1);

    jkRoleplay_ApplySkinVoice(&player, "absent.3do");
    assert(loads == 3 && player.voice == &pilot && sithWorld_g_pLastLoadedWorld == &previous);
    jkRoleplay_ApplySkinVoice(&player, "unknown.3do");
    jkRoleplay_ApplySkinVoice(&player, "mute.3do");
    jkRoleplay_ApplySkinVoice(&player, "long.3do");
    jkRoleplay_ApplySkinVoice(&player, "123456789012345678901234567.3do");
    jkRoleplay_ApplySkinVoice(&player, "invalid.3do");
    player.type = 0;
    jkRoleplay_ApplySkinVoice(&player, "pilot.3do");
    player.type = SITH_THING_PLAYER;
    roleplayOn = 0;
    jkRoleplay_ApplySkinVoice(&player, "pilot.3do");
    roleplayOn = 1;
    sithWorld_g_pCurrentWorld = NULL;
    jkRoleplay_ApplySkinVoice(&player, "pilot.3do");
    assert(loads == 3 && sends == 1 && opens == 1 && player.voice == &pilot);
    assert(sithWorld_g_pLastLoadedWorld == &previous);
    puts("Roleplay skin roster, voice and reselect passed.");
    return 0;
}
