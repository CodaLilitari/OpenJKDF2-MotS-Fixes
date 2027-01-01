// The game without a window, for run_coop_world_e2e_test.py: it hosts or joins a Co-op
// campaign, plays on by itself, and does and tells what the lines on one pipe ask for.
// Every answer goes to another, with a line of one dot after it. (Without a window, the
// game reads its console's commands from standard input.)
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "jk.h"
#include "types.h"
#include "types_enums.h"
#include "globals.h"
#include "stdPlatform.h"
#include "Main/Main.h"
#include "Main/jkMain.h"
#include "Main/jkSmack.h"
#include "Main/jkEpisode.h"
#include "Main/jkHudInv.h"
#include "Main/sithMain.h"
#include "Gameplay/jkCoop.h"
#include "Gameplay/jkCoopActor.h"
#include "Gameplay/jkCoopAlert.h"
#include "Gameplay/jkCoopEntry.h"
#include "Gameplay/sithPlayer.h"
#include "Gameplay/sithInventory.h"
#include "Gameplay/sithTime.h"
#include "Engine/sithCamera.h"
#include "Engine/sithCollision.h"
#include "World/jkPlayer.h"
#include "World/sithWorld.h"
#include "World/sithThing.h"
#include "World/sithTemplate.h"
#include "World/sithActor.h"
#include "World/sithSector.h"
#include "World/sithSurface.h"
#include "Cog/sithCog.h"
#include "Dss/sithMulti.h"
#include "Dss/sithDSSThing.h"
#include "Dss/sithGamesave.h"
#include "Dss/jkDSS.h"
#include "Win95/stdComm.h"
#include "Win95/Window.h"
#include "Devices/sithComm.h"
#include "Gui/jkGUIRend.h"
#include "Gui/jkGUINetHost.h"
#include "Gui/jkGUIMultiplayer.h"
#include "General/stdString.h"
#include "General/stdHashtbl.h"
#include "Primitives/rdVector.h"

#ifdef PLATFORM_PHYSFS
#include <physfs.h>
#endif

extern int jkGuiNetHost_portNum;
extern char16_t jkGuiMultiplayer_ipText[256];

// What src/main.c has otherwise.
void do_hooks(void) {}
void print_backtrace(void) {}
void crash_handler_basic(int sig) { fprintf(stderr, "CRASH sig=%d\n", sig); _exit(128 + sig); }
void crash_handler_full(int sig) { crash_handler_basic(sig); }
void int_handler(int sig) { (void)sig; _exit(130); }

static FILE* g_out;
static int g_inMenu, g_numEnds, g_noEnd, g_invulnerable;
static char g_error[256];

// Screens that wait for a player's click (linked with --wrap).
void __wrap_jkGuiMain_Show(void) { g_inMenu = 1; }
int __wrap_jkGuiMultiTally_Show(int a) { (void)a; return 1; }
int __wrap_jkGuiMultiTally_ShowOf(int a, int bCoop) { (void)a; (void)bCoop; return 1; }
int __wrap_jkCredits_Show(void) { return 1; }
int __wrap_jkCredits_Tick(void) { return 0; } // until the player skips them
void __wrap_jkCredits_Skip(void) {}
void __wrap_stdReleaseCheck_Start(void) {} // GitHub answers only so many of these an hour
void __wrap_jkGuiDialog_ErrorDialog(char16_t* title, char16_t* text)
{
    (void)title;
    stdString_WcharToChar(g_error, text, 255);
    fprintf(stderr, "DIALOG %s\n", g_error);
}
// While noend is on, nothing that a level's scripts do ends it.
void __real_jkCoop_OnEndLevel(int path);
void __wrap_jkCoop_OnEndLevel(int path)
{
    ++g_numEnds;
    if (!g_noEnd) __real_jkCoop_OnEndLevel(path);
}
int __real_jkMain_EndLevel(int path);
int __wrap_jkMain_EndLevel(int path) { return g_noEnd ? 0 : __real_jkMain_EndLevel(path); } // in single player

// A v2 host sends the entire initial world in one update. Hold the first
// update of a pending join on request, while still processing disconnects.
// This tests a real cancelled connection without racing the host's frame rate.
static int g_holdJoin;
void __real_sithMulti_Update(int msecDeltaTime);
void __wrap_sithMulti_Update(int msecDeltaTime)
{
    if (g_holdJoin && sithNet_isServer && sithNet_bNeedsFullThingSyncForLeaveJoin)
        return;
    __real_sithMulti_Update(msecDeltaTime);
}

// A guest who is being sent the level waits at a menu with a Cancel button.
static jkGuiMenu* g_menu;
static int g_cancelMs = -1; // press it that long after the menu opens, once
static uint32_t g_cancelAt;
int __real_jkGuiRend_DisplayAndReturnClicked(jkGuiMenu* menu);
int __wrap_jkGuiRend_DisplayAndReturnClicked(jkGuiMenu* menu)
{
    jkGuiMenu* before = g_menu;
    g_menu = menu;
    g_cancelAt = stdPlatform_GetTimeMsec() + g_cancelMs;
    int clicked = __real_jkGuiRend_DisplayAndReturnClicked(menu);
    g_menu = before;
    return clicked;
}
int __real_sithMessage_ProcessMessages(void);
int __wrap_sithMessage_ProcessMessages(void)
{
    if (g_menu && g_cancelMs >= 0 && stdPlatform_GetTimeMsec() >= g_cancelAt)
    {
        g_cancelMs = -1;
        g_menu->lastClicked = -1;
        return 0;
    }
    return __real_sithMessage_ProcessMessages();
}

static int in_level(const SithThing* t)
{
    const SithWorld* w = sithWorld_g_pCurrentWorld;
    return w && w->aThings && t >= w->aThings && t < w->aThings + w->numThingsLoaded;
}
static int sector_of(const SithThing* t)
{
    const SithWorld* w = sithWorld_g_pCurrentWorld;
    return w && w->aSectors && t->sector >= w->aSectors && t->sector < w->aSectors + w->numSectors ? (int)(t->sector - w->aSectors) : -1;
}
static const char* mat_name(const rdMaterial* m) { return m ? m->mat_fpath : "-"; }

static void tell_state(void)
{
    jkCoopReadyState st;
    const SithWorld* w = sithWorld_g_pCurrentWorld;
    int walls = 0, rooms = 0; // marked, for whoever joins
    jkCoop_GetReadyState(&st);
    for (int i = 0; w && i < (int)w->numSurfaces; i++) walls += (w->surfaces[i].flags & SITH_SURFACE_CHANGED) != 0;
    for (int i = 0; w && i < (int)w->numSectors; i++) rooms += (w->aSectors[i].flags & (SITH_SECTOR_SYNC | SITH_SECTOR_ADJOINSOFF)) != 0;
    const jkEpisodeEntry* entry = jkEpisode_mLoad.numSeq ? jkEpisode_GetCurrentEpisodeEntry(&jkEpisode_mLoad) : NULL;
    fprintf(g_out, "{\"level\":\"%s\",\"gui\":%d,\"menu\":%d,\"multi\":%d,\"server\":%d,\"me\":%d,\"ms\":%u,\"diff\":%d,\"coop\":%d,\"ends\":%d,\"entry\":%d,\"error\":\"%s\"",
            w ? w->map_jkl_fname : "", jkSmack_currentGuiState, g_inMenu, sithNet_isMulti, sithNet_isServer, playerThingIdx, (unsigned)sithTime_g_msecGameTime,
            jkPlayer_setDiff, sithMulti_IsCoop(), g_numEnds, entry ? entry->lineNum : -1, g_error);
    fprintf(g_out, ",\"waiting\":%d", w && jkCoopEntry_IsWaiting());
    // Whether a scene is on: the camera is on something else, or as Mysteries of the Sith has it.
    const SithCamera* camera = sithCamera_g_pCurCamera;
    fprintf(g_out, ",\"scene\":%d", w && (jkGuiMultiplayer_mpcInfo.pCutsceneCog || (camera && sithPlayer_g_pLocalPlayerThing && camera->pPrimaryFocusThing != sithPlayer_g_pLocalPlayerThing)));
    fprintf(g_out, ",\"stage\":[%d,%d],\"ready\":%u,\"conn\":%u,\"released\":%d,\"marks\":[%d,%d],\"joining\":%d,\"players\":[", st.playerStages[0], st.playerStages[1],
            (unsigned)st.readyMask, (unsigned)st.connectedMask, st.released, walls, rooms, (int)sithNet_bNeedsFullThingSyncForLeaveJoin);
    for (int i = 0, n = 0; i < 4 && i < jkPlayer_maxPlayers; i++)
    {
        const SithThing* t = jkPlayer_playerInfos[i].pLocalPlayer;
        char name[64];
        if (!((jkPlayer_playerInfos[i].flags & 1) || (!sithNet_isMulti && i == playerThingIdx)) || !in_level(t)) continue;
        stdString_WcharToChar(name, jkPlayer_playerInfos[i].player_name, 31);
        name[31] = 0;
        fprintf(g_out, "%s{\"slot\":%d,\"name\":\"%s\",\"idx\":%d,\"hp\":%.1f,\"pos\":[%.3f,%.3f,%.3f],\"flags\":%u,\"sector\":%d,\"score\":%d,\"secrets\":%g}", n++ ? "," : "", i, name, t->idx,
                (double)t->actorParams.health, (double)t->position.x, (double)t->position.y, (double)t->position.z, (unsigned)t->flags, sector_of(t),
                jkPlayer_playerInfos[i].score, (double)jkPlayer_playerInfos[i].aItems[SITHBIN_SECRETS].amount);
    }
    fprintf(g_out, "]}\n");
}
// One line a thing, tabs between: index, type, guid, template, place, health, flags, sector, light, a lift's
// stops (from-to), which way its front and its top point (- if it spins), how solid it is and how big, how
// it's drawn, its model, its JK flags, the keys that move it along if it's not somebody, how fast it goes, and
// the thing that it stands on or is held to (-1 if none, -2 if that one doesn't know of it).
static int stands_on(const SithThing* t)
{
    if (!(t->attach_flags & (SITH_ATTACH_THING | SITH_ATTACH_THINGFACE))) return -1;
    for (const SithThing* i = in_level(t->attachedThing) ? t->attachedThing->pAttachedThing : NULL; i; i = i->pNextAttachedThing)
        if (i == t) return (int)t->attachedThing->guid;
    return -2;
}
static void tell_things(void)
{
    const SithWorld* w = sithWorld_g_pCurrentWorld;
    for (int i = 0; w && w->aThings && i <= w->numThings && i < (int)w->numThingsLoaded; i++)
    {
        const SithThing* t = &w->aThings[i];
        if (!t->type) continue;
        const int actor = t->type == SITH_THING_ACTOR || t->type == SITH_THING_PLAYER, path = t->moveType == SITH_MT_PATH;
        char way[96] = "-";
        if (t->moveType != SITH_MT_PHYSICS || rdVector_IsZero3(&t->physicsParams.angularVelocity))
            snprintf(way, sizeof(way), "%.2f %.2f %.2f %.2f %.2f %.2f", (double)t->orient.lvec.x, (double)t->orient.lvec.y, (double)t->orient.lvec.z,
                     (double)t->orient.uvec.x, (double)t->orient.uvec.y, (double)t->orient.uvec.z);
        fprintf(g_out, "%d\t%u\t%u\t%s\t%.3f %.3f %.3f\t%.1f\t%u\t%d\t%.2f\t%d-%d\t%s\t%u %.2f\t%d\t%s\t%x\t", i, (unsigned)t->type, (unsigned)t->guid, t->pTemplate ? t->pTemplate->aName : "",
                (double)t->position.x, (double)t->position.y, (double)t->position.z, actor ? (double)t->actorParams.health : 0.0, (unsigned)t->flags,
                sector_of(t), (double)t->light, path ? (int)t->curframe : 0, path ? (int)t->goalframe : 0, way, (unsigned)t->collide, (double)t->collideSize,
                (int)t->renderData.curGeoMode, t->renderData.type == RD_THING_MODEL3 && t->renderData.model3 ? t->renderData.model3->filename : "-", (unsigned)t->jkFlags);
        for (int k = 0; path && t->renderData.puppet && k < RDPUPPET_MAX_TRACKS; k++)
            if (t->renderData.puppet->aTracks[k].status && t->renderData.puppet->aTracks[k].keyframe) fprintf(g_out, "%d ", t->renderData.puppet->aTracks[k].keyframe->id);
        fprintf(g_out, "\t%.2f\t%d\n", path ? (double)t->trackParams.moveVel : 0.0, stands_on(t));
    }
}
static void tell_walls(void)
{
    const SithWorld* w = sithWorld_g_pCurrentWorld;
    if (!w) return;

    // In co-op a camera operator sees a different button picture. Mark the
    // actual viewswitch only, never every surface linked to the monitor.
    static const char* const cameras[] = {
        "00_singlecam.cog", "00_unicam.cog", "s1l3_cameraviewswitch.cog",
    };
    unsigned char* local = calloc(w->numSurfaces, 1);
    for (int i = 0; local && i < (int)w->numCogs; i++)
    {
        const sithCog* cog = &w->aCogs[i];
        if (!(cog->flags & SITH_COG_LOCAL) || !(cog->flags & SITHCOG_NOSYNC)
            || !cog->pScript || !JK_COOP_IS_SCRIPT(cog, cameras))
            continue;
        const SithCogSymbol* view = jkCoopActor_FindVariable(cog, "viewswitch");
        if (view && view->val.type == SITHCOG_VALUE_INT && (uint32_t)view->val.data[0] < w->numSurfaces)
            local[(uint32_t)view->val.data[0]] = 1;
    }
    for (int i = 0; i < (int)w->numSurfaces; i++)
    {
        const SithSurface* s = &w->surfaces[i];
        fprintf(g_out, "%x\t%x\t%d\t%d\t%d\t%.2f\t%s\t%d%s\n", (unsigned)(s->flags & ~SITH_SURFACE_CHANGED), (unsigned)(s->pAdjoin ? s->pAdjoin->flags : 0), (int)s->surfaceInfo.face.geometryMode,
                (int)s->surfaceInfo.face.lightingMode, (int)s->surfaceInfo.face.wallCel, (double)s->surfaceInfo.face.extraLight, mat_name(s->surfaceInfo.face.material),
                s->pSector ? (int)s->pSector->id : -1, local && local[i] ? "\tviewswitch" : "");
    }
    free(local);
}
static void tell_rooms(void)
{
    const SithWorld* w = sithWorld_g_pCurrentWorld;
    for (int i = 0; w && i < (int)w->numSectors; i++)
    {
        const SithSector* s = &w->aSectors[i];
        fprintf(g_out, "%x\t%.2f\t%.1f %.1f %.1f\t%.1f %.1f %.1f\t%s\n", (unsigned)(s->flags & ~(SITH_SECTOR_SYNC | SITH_SECTOR_SEEN)), (double)s->extraLight, (double)s->thrust.x, (double)s->thrust.y,
                (double)s->thrust.z, (double)s->tint.x, (double)s->tint.y, (double)s->tint.z, s->colormap ? s->colormap->colormap_fname : "-");
    }
}
// What moves or changes by itself: what it is about, whose number it has, and how.
static void tell_anims(void)
{
    for (int i = 0; i <= sithSurface_numSurfaces && i < 0x1000; i++)
    {
        const rdSurface* a = &sithSurface_aSurfaces[i];
        if (!a->flags) continue;
        fprintf(g_out, "%s\t%d\t%d\t%x\n", (a->flags & 0xC0000) ? "thing" : (a->flags & 0x20000) ? "wall" : (a->flags & 0x10000) ? mat_name(a->material) : (a->flags & 0x2000000) ? "room" : "sky",
                (a->flags & 0xC0000) ? (a->parent_thing ? (int)a->parent_thing->guid : -1) : (a->flags & 0x20000) ? (a->sithSurfaceParent ? (int)a->sithSurfaceParent->index : -1) : 0,
                (int)(a->index >> 16), (unsigned)a->flags);
    }
}
// Everybody who thinks for himself: his number, whether he's awake, and whom he goes for.
static void tell_minds(void)
{
    const SithWorld* w = sithWorld_g_pCurrentWorld;
    for (int i = 0; i <= w->numThings && i < (int)w->numThingsLoaded; i++)
    {
        const SithThing* t = &w->aThings[i];
        if (t->type != SITH_THING_ACTOR || t->controlType != SITH_CT_AI || !t->actor || (t->flags & SITH_TF_DEAD)) continue;
        fprintf(g_out, "%u\t%d\t%d\n", (unsigned)t->guid, !(t->actor->flags & SITHAI_MODE_SLEEPING), (t->actor->flags & SITHAI_MODE_ACTIVE) && in_level(t->actor->pDistractor) ? (int)t->actor->pDistractor->guid : -1);
    }
}
// What this game's own player carries, a + where it can be used.
static void tell_gear(void)
{
    for (int i = 0; sithPlayer_g_pLocalPlayer && i < SITHBIN_NUMBINS; i++)
    {
        const SithInventoryItem* it = &sithPlayer_g_pLocalPlayer->aItems[i];
        if (it->amount != 0 || (it->state & SITHINVENTORY_ITEM_AVAILABLE)) fprintf(g_out, "%d:%g%s ", i, (double)it->amount, (it->state & SITHINVENTORY_ITEM_AVAILABLE) ? "+" : "");
    }
    fprintf(g_out, "weapon:%d\n", sithPlayer_g_pLocalPlayer ? sithPlayer_g_pLocalPlayer->curWeaponID : -1);
}

// As if this game's player had been everywhere: uses, shoots and enters all that the level's scripts listen to.
static void go_everywhere(void)
{
    SithWorld* w = sithWorld_g_pCurrentWorld;
    SithThing* me = sithPlayer_g_pLocalPlayerThing;
    for (int i = 0; i < (int)w->numSurfaces; i++)
        if (w->surfaces[i].flags & SITH_SURFACE_COG_LINKED)
        {
            sithCog_SurfaceSendMessage(&w->surfaces[i], me, SITH_MESSAGE_ACTIVATE);
            sithCog_SurfaceSendMessageEx(&w->surfaces[i], me, SITH_MESSAGE_DAMAGED, 200.0, 4.0, 0.0, 0.0);
        }
    for (int i = 0; i < (int)w->numSectors; i++)
        if (w->aSectors[i].flags & SITH_SECTOR_COGLINKED) sithCog_SectorSendMessage(&w->aSectors[i], me, SITH_MESSAGE_ENTERED);
    for (int i = 0; i < (int)w->numThingsLoaded; i++)
        if (w->aThings[i].type && w->aThings[i].type != SITH_THING_PLAYER && w->aThings[i].type != SITH_THING_ITEM && (w->aThings[i].flags & SITH_TF_CAPTURED))
            sithCog_ThingSendMessage(&w->aThings[i], me, SITH_MESSAGE_ACTIVATE);
}
// And as if it had seen and touched them all, and gone through every opening they watch.
static void see_everything(void)
{
    SithWorld* w = sithWorld_g_pCurrentWorld;
    SithThing* me = sithPlayer_g_pLocalPlayerThing;
    for (int i = 0; i < (int)w->numSurfaces; i++)
        if (w->surfaces[i].flags & SITH_SURFACE_COG_LINKED)
        {
            sithCog_SurfaceSendMessage(&w->surfaces[i], me, SITH_MESSAGE_TOUCHED);
            if (w->surfaces[i].pAdjoin) sithCog_SurfaceSendMessage(&w->surfaces[i], me, SITH_MESSAGE_CROSSED);
        }
    for (int i = 0; i < (int)w->numSectors; i++)
        if (w->aSectors[i].flags & SITH_SECTOR_COGLINKED) sithCog_SectorSendMessage(&w->aSectors[i], 0, SITH_MESSAGE_SIGHTED);
    for (int i = 0; i < (int)w->numThingsLoaded; i++)
        if (w->aThings[i].type && w->aThings[i].type != SITH_THING_PLAYER && w->aThings[i].type != SITH_THING_ITEM && (w->aThings[i].flags & SITH_TF_CAPTURED))
        {
            sithCog_ThingSendMessage(&w->aThings[i], 0, SITH_MESSAGE_SIGHTED);
            sithCog_ThingSendMessage(&w->aThings[i], me, SITH_MESSAGE_TOUCHED);
        }
}
// Something comes on this game's screen for the first time, as sithRender_RenderThing has it.
static int see(int idx)
{
    SithWorld* w = sithWorld_g_pCurrentWorld;
    if (idx < 0 || idx > w->numThings || !w->aThings[idx].type) return 0;
    SithThing* t = &w->aThings[idx];
    if (t->flags & SITH_TF_INCAMFOV) return 1;
    if (t->flags & SITH_TF_CAPTURED) sithCog_ThingSendMessage(t, 0, SITH_MESSAGE_SIGHTED);
    if (t->controlType == SITH_CT_AI && t->actor) t->actor->flags &= ~SITHAI_MODE_SLEEPING;
    jkCoopAlert_Saw(t);
    t->flags |= SITH_TF_INCAMFOV;
    return 1;
}
// Things come and go all the time, as scripts make and destroy them. One in eight stays.
// Somewhere so far from a thing, first to the side that turn says of eight, 0 for where it looks.
static SithSector* room_beside(const SithThing* t, double dist, int turn, rdVector3* pos)
{
    for (int k = 0; k < 8; k++)
    {
        const double a = atan2((double)t->orient.lvec.y, (double)t->orient.lvec.x) + turn * 3.14159265358979 / 4 + (k & 1 ? k + 1 : -k) * 3.14159265358979 / 8;
        *pos = t->position;
        pos->x += (flex_t)(cos(a) * dist);
        pos->y += (flex_t)(sin(a) * dist);
        SithSector* sector = sithCollision_FindSectorInRadius(t->sector, (rdVector3*)&t->position, pos, 0.0);
        if (sector && !(sector->flags & SITH_SECTOR_FALLDEATH) && sithSector_FindSectorAtPos(sithWorld_g_pCurrentWorld, pos) == sector) return sector;
    }
    return NULL;
}

// Somebody dies in a blast that throws the body about in this game alone: every game has its own blasts.
static int throw_about(int idx, const rdVector3* way, SithThing* me)
{
    SithWorld* w = sithWorld_g_pCurrentWorld;
    if (idx < 0 || idx > w->numThings || w->aThings[idx].type != SITH_THING_ACTOR || w->aThings[idx].moveType != SITH_MT_PHYSICS) return 0;
    SithThing* t = &w->aThings[idx];
    sithThing_DamageThing(t, me, (flex_t)1000.0, 1);
    if ((t->type != SITH_THING_ACTOR && t->type != SITH_THING_CORPSE) || t->actorParams.health > 0 || (t->flags & SITH_TF_DESTROYED)) return 0;
    sithThing_DetachThing(t);
    t->physicsParams.vel = *way;
    return 1;
}

static int g_churn, g_churned[16];
static void churn(void)
{
    int* guid = &g_churned[g_churn % 16];
    SithThing* me = sithPlayer_g_pLocalPlayerThing;
    SithThing* tmpl = sithTemplate_GetTemplate("bryarpistol");
    SithThing* old = *guid ? sithThing_GetGuidThing(*guid) : NULL;
    if (old && g_churn % 8)
    {
        sithDSSThing_DestroyThing(old->guid, -1);
        sithThing_DestroyThing(old);
    }
    // Not in the player, whose copy in the other game pushes it about as they arrive there.
    rdVector3 pos, pyr = {0, 0, 0};
    SithSector* sector = tmpl && me->sector ? room_beside(me, 0.3, g_churn / 8, &pos) : NULL;
    SithThing* item = sector ? sithThing_CreateThingAtPos(tmpl, &pos, &rdroid_identMatrix34, sector, 0) : NULL;
    if (item) sithDSSThing_CreateThing(tmpl, item, NULL, sector, &pos, &pyr, 255, 1);
    *guid = item ? (int)item->guid : 0;
    ++g_churn;
}
// The party walks into the level's nth secret area (0 is the first): the level's own script hears of it.
static int find_secret(int n)
{
    SithWorld* w = sithWorld_g_pCurrentWorld;
    const SithCogScript* script = stdHashtbl_Find(sithCog_g_pHashtable, "00_secretareas.cog");
    SithThing* me = sithPlayer_g_pLocalPlayerThing;
    for (int i = 0; script && i < (int)w->numCogs; i++)
        if (w->aCogs[i].pScript == script)
        {
            sithCog_SendMessage(&w->aCogs[i], SITH_MESSAGE_ENTERED, SENDERTYPE_SECTOR, me->sector ? me->sector->id : 0, SENDERTYPE_THING, me->idx, 1 << n);
            return 1;
        }
    return 0;
}
// Puts this game's player beside a thing, in front of it if there's room. 0 with no room at all.
static int go_to(int idx, double dist)
{
    SithWorld* w = sithWorld_g_pCurrentWorld;
    SithThing* me = sithPlayer_g_pLocalPlayerThing;
    if (idx < 0 || idx > w->numThings || !w->aThings[idx].type || !w->aThings[idx].sector) return 0;
    const SithThing* t = &w->aThings[idx];
    rdVector3 pos;
    SithSector* sector = room_beside(t, dist, 0, &pos);
    if (!sector) return 0;
    sithThing_DetachThing(me);
    me->position = pos;
    rdVector_Zero3(&me->physicsParams.vel);
    sithThing_SetSector(me, sector, 0);
    return 1;
}

static int start_engine(int mots, const char16_t* name)
{
    char line[128];
    snprintf(line, sizeof(line), "-headless -verboseNetworking%s", mots ? " -motsCompat" : "");
    OpenJKDF2_Globals_Reset();
    Main_bHeadless = 1;
    Main_bMotsCompat = mots;
    if (!Main_Startup(line)) return 0;
    sithOpenStatic("static.jkl");
    jkHudInv_InitItems();
    stdString_SafeWStrCopy(jkPlayer_playerShortName, name, 32);
    jkPlayer_CreateConf(jkPlayer_playerShortName);
    stdString_SafeWStrCopy(jkGuiMultiplayer_mpcInfo.name, name, 32);
    stdString_SafeStrCopy(jkGuiMultiplayer_mpcInfo.model, "ky.3do", 32);
    stdString_SafeStrCopy(jkGuiMultiplayer_mpcInfo.soundClass, "ky.snd", 32);
    stdString_SafeStrCopy(jkGuiMultiplayer_mpcInfo.sideMat, "sabergreen1.mat", 32);
    stdString_SafeStrCopy(jkGuiMultiplayer_mpcInfo.tipMat, "sabergreen0.mat", 32);
    jkPlayer_setDisableCutscenes = 1;
    jkSmack_currentGuiState = jkSmack_nextGuiState = JK_GAMEMODE_MAIN;
    jkSmack_stopTick = 0; // the title screen would come next, and load static.jkl once more
    g_inMenu = 1;
    // It's the program in front, or the game wouldn't go from screen to screen.
    Window_msg_main_handler(g_hWnd, 0x6, 2, 0);  // WM_ACTIVATE
    Window_msg_main_handler(g_hWnd, 0x1C, 1, 0); // WM_ACTIVATEAPP
    return 1;
}
static const char* host(int port, char* episode, char* map, int difficulty, char* save)
{
    jkCoopSessionConfig cfg;
    jkGuiNetHost_portNum = port;
    stdComm_OpenConnection((void*)0);
    jkCoop_InitDefaultConfig(&cfg);
    cfg.difficulty = (uint8_t)difficulty;
    if (Main_bMotsCompat) cfg.metaFlags |= JK_COOP_METAFLAG_MOTS;
    if (save) cfg.metaFlags |= JK_COOP_METAFLAG_FROMSAVE;
    jkCoop_SetSessionConfig(&cfg);
    jkCoop_ApplySessionConfig(&cfg);
    sithMulti_SetCoopMode(1);
    if (sithMulti_CreatePlayer(u"CoopWorld", u"", episode, map, 4, 0, MULTIMODEFLAG_COOP | MULTIMODEFLAG_4, 33, 4)) return "no game made";
    if (!(save ? jkMain_LoadCoopSave(episode, map, save) : jkMain_loadFile2(episode, map))) return "no such level";
    g_inMenu = 0;
    return "ok";
}
// The player's own difficulty, also in their profile, which is read again as a level starts.
static void set_difficulty(int difficulty)
{
    jkPlayer_setDiff = difficulty;
    jkPlayer_WriteConf(jkPlayer_playerShortName);
}
static const char* play_alone(char* episode, char* map, int difficulty)
{
    set_difficulty(difficulty);
    if (!jkMain_LoadLevelSingleplayer(episode, map)) return "no such level";
    g_inMenu = 0;
    return "ok";
}
static const char* join(int port)
{
    char address[64];
    int found = 0;
    stdComm_OpenConnection((void*)0);
    snprintf(address, sizeof(address), "127.0.0.1:%d", port);
    stdString_CharToWchar(jkGuiMultiplayer_ipText, address, 255);
    jkGuiMultiplayer_ipText[255] = 0;
    for (int i = 0; i < 100 && !found; ++i)
    {
        stdComm_EnumSessions(1, u"");
        found = dplay_dword_55D618 > 0 && jkGuiMultiplayer_aEntries[0].mapJklFname[0];
        if (!found) usleep(100000);
    }
    stdComm_EnumSessions2();
    if (!found) return "no game found";
    if (stdComm_Open(0, u"")) return "can't open it";
    jkMultiEntry* entry = &jkGuiMultiplayer_aEntries[0];
    sithMulti_InitTick(entry->tickRateMs ? entry->tickRateMs : 33);
    if (!jkMain_loadFile2(entry->episodeGobName, entry->mapJklFname)) return "no such level";
    g_inMenu = 0;
    return "ok";
}

// Answers one line. 0 to quit.
static int obey(char* line)
{
    char* a[8] = {0};
    int n = 0;
    for (char* p = strtok(line, " \r\n"); p && n < 8; p = strtok(NULL, " \r\n")) a[n++] = p;
#define IS(what, args) (n == (args) + 1 && !strcmp(a[0], what))
    const char* answer = "ok";
    SithThing* me = sithPlayer_g_pLocalPlayerThing;
    if (!n) return 1;
    if (IS("quit", 0)) return 0;
    if (IS("state", 0)) { tell_state(); answer = NULL; }
    else if (IS("host", 4)) answer = host(atoi(a[1]), a[2], a[3], atoi(a[4]), NULL);
    else if (IS("resume", 5)) answer = host(atoi(a[1]), a[2], a[3], atoi(a[4]), a[5]);
    else if (IS("join", 1)) answer = join(atoi(a[1]));
    else if (IS("single", 3)) answer = play_alone(a[1], a[2], atoi(a[3]));
    else if (IS("difficulty", 1)) set_difficulty(atoi(a[1]));
    else if (IS("menu", 0)) jkMain_MenuReturn(); // as from the menu that Esc opens
    else if (IS("holdjoin", 1)) g_holdJoin = atoi(a[1]);
    else if (IS("cancel", 1)) g_cancelMs = atoi(a[1]); // that long after they start to wait for the level
    else if (IS("noend", 1)) g_noEnd = atoi(a[1]);
    else if (IS("invulnerable", 1)) g_invulnerable = atoi(a[1]);
    else if (IS("churn", 1)) { g_churn = atoi(a[1]); memset(g_churned, 0, sizeof(g_churned)); }
    else if (!sithWorld_g_pCurrentWorld || !me || jkSmack_currentGuiState != JK_GAMEMODE_GAMEPLAY)
    {
        if (IS("next", 1))
        {
            // The campaign goes on at the first entry (its cutscene, or the level itself) of another level.
            answer = "no such level";
            for (int i = 0; i < jkEpisode_mLoad.numSeq; i++)
                if (jkEpisode_mLoad.paEntries[i].level == atoi(a[1])) { jkEpisode_mLoad.currentEpisodeEntryIdx = i; jkMain_pEpisodeEnt2 = &jkEpisode_mLoad.paEntries[i]; answer = "ok"; break; }
        }
        else answer = "not in a level";
    }
    else if (IS("things", 0)) { tell_things(); answer = NULL; }
    else if (IS("walls", 0)) { tell_walls(); answer = NULL; }
    else if (IS("rooms", 0)) { tell_rooms(); answer = NULL; }
    else if (IS("anims", 0)) { tell_anims(); answer = NULL; }
    else if (IS("gear", 0)) { tell_gear(); answer = NULL; }
    else if (IS("minds", 0)) { tell_minds(); answer = NULL; }
    else if (IS("everywhere", 0)) go_everywhere();
    else if (IS("everything", 0)) see_everything();
    else if (IS("secret", 1)) answer = find_secret(atoi(a[1])) ? "ok" : "none here";
    else if (IS("see", 1)) answer = see(atoi(a[1])) ? "ok" : "no such thing";
    else if (IS("goto", 2)) answer = go_to(atoi(a[1]), atof(a[2])) ? "ok" : "no room there";
    else if (IS("hurt", 3))
    {
        const int i = atoi(a[1]);
        if (i < 0 || i > sithWorld_g_pCurrentWorld->numThings || !sithWorld_g_pCurrentWorld->aThings[i].type) answer = "no such thing";
        else sithThing_DamageThing(&sithWorld_g_pCurrentWorld->aThings[i], me, (flex_t)atof(a[2]), atoi(a[3]));
    }
    else if (IS("throw", 4))
    {
        const int i = atoi(a[1]);
        const rdVector3 way = {(flex_t)atof(a[2]), (flex_t)atof(a[3]), (flex_t)atof(a[4])};
        answer = throw_about(i, &way, me) ? "ok" : "can't";
    }
    else if (IS("keys", 0)) for (int bin = 43; bin <= 56 && sithNet_isServer; bin++) jkCoop_SyncSharedInv(bin, (flex_t)1.0, 0, 1, -1); // and the party's other quest items
    else if (IS("endlevel", 1)) { if (sithNet_isServer) __real_jkCoop_OnEndLevel(atoi(a[1])); }
    else if (IS("save", 1)) { answer = sithGamesave_Save(a[1], 1, 0, NULL) ? "ok" : "can't save"; sithGamesave_Process(); }
    else answer = "what?";
    if (answer) fprintf(g_out, "%s\n", answer);
    return 1;
}

int main(int argc, char** argv)
{
    static char line[4096];
    int len = 0, quit = 0;
    unsigned frames = 0;
    const int mots = argc > 1 && !strcmp(argv[1], "mots"), orders = argc > 3 ? atoi(argv[3]) : -1;
    if (argc != 5 || !(g_out = fdopen(atoi(argv[4]), "w")))
    {
        fprintf(stderr, "Usage: %s jk|mots NAME ORDERS ANSWERS, the last two being open file descriptors\n", argv[0]);
        return 1;
    }
    signal(SIGSEGV, crash_handler_basic);
    signal(SIGABRT, crash_handler_basic);
#ifdef PLATFORM_PHYSFS
    PHYSFS_init(argv[0]);
#endif
    char16_t name[32];
    stdString_CharToWchar(name, argv[2], 31);
    name[31] = 0;
    fprintf(g_out, "%s\n.\n", start_engine(mots, name) ? "ok" : "the game didn't start");
    fflush(g_out);

    while (!quit)
    {
        struct pollfd in = {.fd = orders, .events = POLLIN};
        while (!quit && poll(&in, 1, 0) > 0)
        {
            const ssize_t got = read(orders, line + len, 1);
            if (got <= 0) { quit = 1; break; }
            if (line[len] != '\n' && len < (int)sizeof(line) - 2) { ++len; continue; }
            line[len] = 0;
            len = 0;
            quit = !obey(line);
            fprintf(g_out, ".\n");
            fflush(g_out);
        }
        // The hero's own script takes it away again a moment after each start.
        if (g_invulnerable && jkSmack_currentGuiState == JK_GAMEMODE_GAMEPLAY && in_level(sithPlayer_g_pLocalPlayerThing)) sithPlayer_g_pLocalPlayerThing->actorParams.flags |= SITH_AF_INVULNERABLE;
        if (g_churn && ++frames % 3 == 0 && jkSmack_currentGuiState == JK_GAMEMODE_GAMEPLAY && in_level(sithPlayer_g_pLocalPlayerThing)) churn();
        if (!g_inMenu || jkSmack_stopTick) jkMain_GuiAdvance();
        usleep(8000);
    }
    if (sithNet_isMulti) sithMulti_Shutdown();
    Main_Shutdown();
#ifdef PLATFORM_PHYSFS
    PHYSFS_deinit();
#endif
    return 0;
}
