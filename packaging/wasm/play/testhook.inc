
/* ---- For the play tests' engine only (build.sh adds this to jkCoop.c): lets them
   end a level, visit a thing, hurt it, and read how this game sees the level. */
#include <emscripten.h>
#include <stdarg.h>
static char jkTest_buf[1 << 18];
static int jkTest_len;
static void jkTest_put(const char* fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    if (jkTest_len < (int)sizeof(jkTest_buf) - 512)
        jkTest_len += vsnprintf(jkTest_buf + jkTest_len, sizeof(jkTest_buf) - jkTest_len, fmt, a);
    va_end(a);
}
EMSCRIPTEN_KEEPALIVE void jkTest_EndLevel(int path)
{
    if (sithNet_isServer) jkCoop_OnEndLevel(path);
}
// While a level loads, a player can still point into the last one: only things
// and sectors of the level as it is now are looked at.
static int jkTest_InLevel(const SithThing* t)
{
    const SithWorld* w = sithWorld_g_pCurrentWorld;
    return w && w->aThings && t >= w->aThings && t < w->aThings + w->numThingsLoaded;
}
static int jkTest_Sector(const SithThing* t)
{
    const SithWorld* w = sithWorld_g_pCurrentWorld;
    return w && w->aSectors && t->sector >= w->aSectors && t->sector < w->aSectors + w->numSectors ? (int)(t->sector - w->aSectors) : -1;
}
EMSCRIPTEN_KEEPALIVE const char* jkTest_State(void)
{
    jkCoopReadyState st;
    jkCoop_GetReadyState(&st);
    jkTest_len = 0;
    jkTest_put("{\"level\":\"%s\",\"gui\":%d,\"multi\":%d,\"server\":%d,\"me\":%d,\"ms\":%u,\"diff\":%d,\"campaign\":%d,\"stage\":[%d,%d],\"ready\":%u,\"conn\":%u,\"released\":%d,\"players\":[",
               sithWorld_g_pCurrentWorld ? sithWorld_g_pCurrentWorld->map_jkl_fname : "", jkSmack_currentGuiState, sithNet_isMulti, sithNet_isServer,
               playerThingIdx, (unsigned)sithTime_g_msecGameTime, jkPlayer_setDiff, sithMulti_IsCampaign(), st.playerStages[0], st.playerStages[1],
               (unsigned)st.readyMask, (unsigned)st.connectedMask, (int)st.released);
    for (int i = 0, n = 0; i < 4; i++)
    {
        SithThing* t = jkPlayer_playerInfos[i].pLocalPlayer;
        if (!(jkPlayer_playerInfos[i].flags & 1) || !jkTest_InLevel(t)) continue;
        char name[64];
        stdString_WcharToChar(name, jkPlayer_playerInfos[i].player_name, 31);
        name[31] = 0;
        jkTest_put("%s{\"slot\":%d,\"name\":\"%s\",\"idx\":%d,\"hp\":%.1f,\"pos\":[%.3f,%.3f,%.3f],\"flags\":%u,\"sector\":%d}", n++ ? "," : "", i, name, t->idx,
                   (double)t->actorParams.health, (double)t->position.x, (double)t->position.y, (double)t->position.z, (unsigned)t->flags, jkTest_Sector(t));
    }
    int walls = 0, rooms = 0; // marked, for whoever joins
    for (int i = 0; sithWorld_g_pCurrentWorld && i < (int)sithWorld_g_pCurrentWorld->numSurfaces; i++) walls += (sithWorld_g_pCurrentWorld->surfaces[i].flags & SITH_SURFACE_CHANGED) != 0;
    for (int i = 0; sithWorld_g_pCurrentWorld && i < (int)sithWorld_g_pCurrentWorld->numSectors; i++) rooms += (sithWorld_g_pCurrentWorld->aSectors[i].flags & (SITH_SECTOR_SYNC | SITH_SECTOR_ADJOINSOFF)) != 0;
    // Whether a scene is on: the camera is on something else, or as Mysteries of the Sith has it.
    const SithCamera* camera = sithCamera_g_pCurCamera;
    int scene = sithWorld_g_pCurrentWorld && (jkGuiMultiplayer_mpcInfo.pCutsceneCog || (camera && sithPlayer_g_pLocalPlayerThing && camera->pPrimaryFocusThing != sithPlayer_g_pLocalPlayerThing));
    jkTest_put("],\"scene\":%d,\"marks\":[%d,%d],\"sync\":[%d,%d,%d,%d,%d]}", scene, walls, rooms, sithNet_bNeedsFullThingSyncForLeaveJoin, (int)stdComm_currentBigSyncStage, (int)stdComm_dword_832208, (int)sithMulti_newPlayerId,
               sithWorld_g_pCurrentWorld ? sithWorld_g_pCurrentWorld->numThings : 0);
    return jkTest_buf;
}
// One line a thing: index, type, guid, template, place, health, flags, sector, light, a lift's stops (from, to),
// which way its front and its top point (- if it spins), how solid it is and how big, how it's drawn, its model,
// its JK flags, and the thing that it stands on or is held to (-1 if none, -2 if that one doesn't know of it).
static int jkTest_StandsOn(const SithThing* t)
{
    if (!(t->attach_flags & (SITH_ATTACH_THING | SITH_ATTACH_THINGFACE))) return -1;
    for (const SithThing* i = jkTest_InLevel(t->attachedThing) ? t->attachedThing->pAttachedThing : NULL; i; i = i->pNextAttachedThing)
        if (i == t) return (int)t->attachedThing->guid;
    return -2;
}
EMSCRIPTEN_KEEPALIVE const char* jkTest_Things(void)
{
    SithWorld* w = sithWorld_g_pCurrentWorld;
    jkTest_len = 0;
    jkTest_buf[0] = 0;
    if (!w || !w->aThings || jkSmack_currentGuiState != 5) return jkTest_buf;
    for (int i = 0; i <= w->numThings && i < (int)w->numThingsLoaded; i++)
    {
        SithThing* t = &w->aThings[i];
        if (!t->type) continue;
        int actor = t->type == SITH_THING_ACTOR || t->type == SITH_THING_PLAYER;
        char way[80] = "-";
        if (t->moveType != SITH_MT_PHYSICS || rdVector_IsZero3(&t->physicsParams.angularVelocity))
            snprintf(way, sizeof(way), "%.2f %.2f %.2f %.2f %.2f %.2f", (double)t->orient.lvec.x, (double)t->orient.lvec.y, (double)t->orient.lvec.z,
                     (double)t->orient.uvec.x, (double)t->orient.uvec.y, (double)t->orient.uvec.z);
        jkTest_put("%d\t%u\t%u\t%s\t%.3f\t%.3f\t%.3f\t%.1f\t%u\t%d\t%.2f\t%d-%d\t%s\t%u %.2f\t%d\t%s\t%x\t%d\n", i, (unsigned)t->type, (unsigned)t->guid, t->pTemplate ? t->pTemplate->aName : "",
                   (double)t->position.x, (double)t->position.y, (double)t->position.z, actor ? (double)t->actorParams.health : 0.0, (unsigned)t->flags,
                   jkTest_Sector(t), (double)t->light, t->moveType == SITH_MT_PATH ? (int)t->curframe : 0, t->moveType == SITH_MT_PATH ? (int)t->goalframe : 0,
                   way,
                   (unsigned)t->collide, (double)t->collideSize, (int)t->renderData.curGeoMode, t->renderData.type == RD_THING_MODEL3 && t->renderData.model3 ? t->renderData.model3->filename : "-", (unsigned)t->jkFlags,
                   jkTest_StandsOn(t));
    }
    return jkTest_buf;
}
// Everybody who thinks for himself, in the host's game: his number, whether he's awake, and whom he goes for.
EMSCRIPTEN_KEEPALIVE const char* jkTest_Minds(void)
{
    SithWorld* w = sithWorld_g_pCurrentWorld;
    jkTest_len = 0;
    jkTest_buf[0] = 0;
    for (int i = 0; w && w->aThings && i <= w->numThings && i < (int)w->numThingsLoaded; i++)
    {
        const SithThing* t = &w->aThings[i];
        if (t->type != SITH_THING_ACTOR || t->controlType != SITH_CT_AI || !t->actor || (t->flags & SITH_TF_DEAD)) continue;
        jkTest_put("%u\t%d\t%d\n", (unsigned)t->guid, !(t->actor->flags & SITHAI_MODE_SLEEPING),
                   (t->actor->flags & SITHAI_MODE_ACTIVE) && jkTest_InLevel(t->actor->pDistractor) ? (int)t->actor->pDistractor->guid : -1);
    }
    return jkTest_buf;
}
// The keys that somebody or something is playing.
EMSCRIPTEN_KEEPALIVE const char* jkTest_Tracks(int idx)
{
    SithWorld* w = sithWorld_g_pCurrentWorld;
    jkTest_len = 0;
    jkTest_buf[0] = 0;
    if (!w || idx < 0 || idx > w->numThings || !w->aThings[idx].type || !w->aThings[idx].renderData.puppet) return jkTest_buf;
    for (int k = 0; k < RDPUPPET_MAX_TRACKS; k++)
    {
        const rdPuppetTrack* track = &w->aThings[idx].renderData.puppet->aTracks[k];
#ifdef SITH_DEBUG_STRUCT_NAMES
        if (track->status && track->keyframe) jkTest_put("%s ", track->keyframe->name);
#else
        if (track->status && track->keyframe) jkTest_put("%d ", (int)track->keyframe->id);
#endif
    }
    return jkTest_buf;
}
// Somebody dies in a blast that throws the body about in this game alone: every game has its own blasts.
EMSCRIPTEN_KEEPALIVE int jkTest_Throw(int idx, double x, double y, double z)
{
    SithWorld* w = sithWorld_g_pCurrentWorld;
    if (!w || idx < 0 || idx > w->numThings || w->aThings[idx].type != SITH_THING_ACTOR || w->aThings[idx].moveType != SITH_MT_PHYSICS) return 0;
    SithThing* t = &w->aThings[idx];
    sithThing_DamageThing(t, sithPlayer_g_pLocalPlayerThing, (flex_t)1000.0, 1);
    if ((t->type != SITH_THING_ACTOR && t->type != SITH_THING_CORPSE) || t->actorParams.health > 0 || (t->flags & SITH_TF_DESTROYED)) return 0;
    sithThing_DetachThing(t);
    t->physicsParams.vel.x = (flex_t)x;
    t->physicsParams.vel.y = (flex_t)y;
    t->physicsParams.vel.z = (flex_t)z;
    return 1;
}
// Puts this game's player in front of a thing, facing it. 0 with no room there.
EMSCRIPTEN_KEEPALIVE int jkTest_GoTo(int idx, double dist)
{
    SithWorld* w = sithWorld_g_pCurrentWorld;
    SithThing* me = sithPlayer_g_pLocalPlayerThing;
    if (!w || !me || idx < 0 || idx > w->numThings || !w->aThings[idx].type || !w->aThings[idx].sector) return 0;
    SithThing* t = &w->aThings[idx];
    for (int k = 0; k < 8; k++)
    {
        static const double c[8] = {1, .7071, 0, -.7071, -1, -.7071, 0, .7071}, s[8] = {0, .7071, 1, .7071, 0, -.7071, -1, -.7071};
        rdVector3 pos = t->position, pyr = {0};
        pos.x += (flex_t)(c[k] * dist);
        pos.y += (flex_t)(s[k] * dist);
        SithSector* sec = sithCollision_FindSectorInRadius(t->sector, &t->position, &pos, 0.0);
        if (!sec || (sec->flags & SITH_SECTOR_FALLDEATH) || sithSector_FindSectorAtPos(w, &pos) != sec) continue;
        // Yaw: 0 looks along +y, and turning left adds to it.
        pyr.y = (flex_t)(k * 45 + 90);
        jkCoop_TeleportLocalPlayerTo(sec, &pos, &pyr);
        return k + 1;
    }
    return 0;
}
// An ordinary match is over: on to the next level, as when the score limit is met.
void jkDSS_SendEndLevel(void);
EMSCRIPTEN_KEEPALIVE void jkTest_EndMatch(void)
{
    if (sithNet_isServer) jkDSS_SendEndLevel();
}
EMSCRIPTEN_KEEPALIVE double jkTest_Hurt(int idx, double damage, int hitType)
{
    SithWorld* w = sithWorld_g_pCurrentWorld;
    if (!w || idx < 0 || idx > w->numThings || !w->aThings[idx].type) return -1;
    return (double)sithThing_DamageThing(&w->aThings[idx], sithPlayer_g_pLocalPlayerThing, (flex_t)damage, hitType);
}
EMSCRIPTEN_KEEPALIVE void jkTest_Invul(int on)
{
    SithThing* me = sithPlayer_g_pLocalPlayerThing;
    if (!me) return;
    if (on) me->actorParams.flags |= SITH_AF_INVULNERABLE;
    else me->actorParams.flags &= ~SITH_AF_INVULNERABLE;
}
// On the score screen the campaign already points at what comes next. This makes
// it the first entry (its cutscene, or the level itself) of another level.
EMSCRIPTEN_KEEPALIVE int jkTest_Next(int level)
{
    jkEpisodeLoad* e = &jkEpisode_mLoad;
    for (int i = 0; i < e->numSeq; i++)
    {
        if (e->paEntries[i].level != level) continue;
        e->currentEpisodeEntryIdx = i;
        jkMain_pEpisodeEnt2 = &e->paEntries[i];
        return e->paEntries[i].lineNum;
    }
    return -1;
}
EMSCRIPTEN_KEEPALIVE int jkTest_Entry(void)
{
    jkEpisodeEntry* e = jkEpisode_GetCurrentEpisodeEntry(&jkEpisode_mLoad);
    return e ? e->lineNum : -1;
}
// What this game's own player carries: bin:amount, with a + when it can be used.
EMSCRIPTEN_KEEPALIVE const char* jkTest_Inv(void)
{
    jkTest_len = 0;
    jkTest_buf[0] = 0;
    for (int i = 0; sithPlayer_g_pLocalPlayer && i < SITHBIN_NUMBINS; i++)
    {
        const SithInventoryItem* it = &sithPlayer_g_pLocalPlayer->aItems[i];
        if (it->amount != 0 || (it->state & SITHINVENTORY_ITEM_AVAILABLE))
            jkTest_put("%d:%g%s ", i, (double)it->amount, (it->state & SITHINVENTORY_ITEM_AVAILABLE) ? "+" : "");
    }
    jkTest_put("weapon %d", sithPlayer_g_pLocalPlayer ? sithPlayer_g_pLocalPlayer->curWeaponID : -1);
    return jkTest_buf;
}
// The party walks into the level's nth secret area (0 is the first): the level's own script hears of it.
#include "General/stdHashtbl.h"
EMSCRIPTEN_KEEPALIVE int jkTest_Secret(int n)
{
    SithWorld* w = sithWorld_g_pCurrentWorld;
    const SithCogScript* script = stdHashtbl_Find(sithCog_g_pHashtable, "00_secretareas.cog");
    SithThing* me = sithPlayer_g_pLocalPlayerThing;
    for (int i = 0; w && me && script && i < w->numCogs; i++)
        if (w->aCogs[i].pScript == script)
        {
            sithCog_SendMessage(&w->aCogs[i], SITH_MESSAGE_ENTERED, SENDERTYPE_SECTOR, me->sector ? me->sector->id : 0, SENDERTYPE_THING, me->idx, 1 << n);
            return 1;
        }
    return 0;
}

// While on, nothing the level's scripts do ends the level (build.sh puts the check into jkCoop_OnEndLevel).
int jkTest_noEnd;
EMSCRIPTEN_KEEPALIVE void jkTest_NoEnd(int on) { jkTest_noEnd = on; }
// The whole party's keys and other quest items.
EMSCRIPTEN_KEEPALIVE void jkTest_Keys(void)
{
    for (int bin = 43; bin <= 56 && sithNet_isServer && sithPlayer_g_pLocalPlayer; bin++) jkCoop_SyncSharedInv(bin, (flex_t)1.0, 0, 1, -1);
}
// As if this game's player had been everywhere: uses, shoots and enters all that the level's
// scripts listen to, some at a time. How many are left.
EMSCRIPTEN_KEEPALIVE int jkTest_TryAll(int from, int count)
{
    SithWorld* w = sithWorld_g_pCurrentWorld;
    SithThing* me = sithPlayer_g_pLocalPlayerThing;
    if (!w || !me) return -1;
    int surfaces = (int)w->numSurfaces, sectors = (int)w->numSectors, things = (int)w->numThingsLoaded, all = surfaces + sectors + things;
    for (int i = from; i < from + count && i < all; i++)
        if (i < surfaces)
        {
            SithSurface* s = &w->surfaces[i];
            if (!(s->flags & SITH_SURFACE_COG_LINKED)) continue;
            sithCog_SurfaceSendMessage(s, me, SITH_MESSAGE_ACTIVATE);
            sithCog_SurfaceSendMessageEx(s, me, SITH_MESSAGE_DAMAGED, 200.0, 4.0, 0.0, 0.0);
        }
        else if (i < surfaces + sectors)
        {
            SithSector* s = &w->aSectors[i - surfaces];
            if (s->flags & SITH_SECTOR_COGLINKED) sithCog_SectorSendMessage(s, me, SITH_MESSAGE_ENTERED);
        }
        else
        {
            SithThing* t = &w->aThings[i - surfaces - sectors];
            if (!t->type || t->type == SITH_THING_PLAYER || t->type == SITH_THING_ITEM || !(t->flags & SITH_TF_CAPTURED)) continue;
            sithCog_ThingSendMessage(t, me, SITH_MESSAGE_ACTIVATE);
        }
    return all - from - count;
}
// And as if it had seen and touched them all, and gone through every opening they watch.
EMSCRIPTEN_KEEPALIVE int jkTest_TryMore(int from, int count)
{
    SithWorld* w = sithWorld_g_pCurrentWorld;
    SithThing* me = sithPlayer_g_pLocalPlayerThing;
    if (!w || !me) return -1;
    int surfaces = (int)w->numSurfaces, sectors = (int)w->numSectors, things = (int)w->numThingsLoaded, all = surfaces + sectors + things;
    for (int i = from; i < from + count && i < all; i++)
        if (i < surfaces)
        {
            SithSurface* s = &w->surfaces[i];
            if (!(s->flags & SITH_SURFACE_COG_LINKED)) continue;
            sithCog_SurfaceSendMessage(s, me, SITH_MESSAGE_TOUCHED);
            if (s->pAdjoin) sithCog_SurfaceSendMessage(s, me, SITH_MESSAGE_CROSSED);
        }
        else if (i < surfaces + sectors)
        {
            SithSector* s = &w->aSectors[i - surfaces];
            if (s->flags & SITH_SECTOR_COGLINKED) sithCog_SectorSendMessage(s, 0, SITH_MESSAGE_SIGHTED);
        }
        else
        {
            SithThing* t = &w->aThings[i - surfaces - sectors];
            if (!t->type || t->type == SITH_THING_PLAYER || t->type == SITH_THING_ITEM || !(t->flags & SITH_TF_CAPTURED)) continue;
            sithCog_ThingSendMessage(t, 0, SITH_MESSAGE_SIGHTED);
            sithCog_ThingSendMessage(t, me, SITH_MESSAGE_TOUCHED);
        }
    return all - from - count;
}
// What each surface (kind 0) or sector (kind 1) is like now, a short code each.
static unsigned jkTest_Mix(unsigned h, int v) { return (h ^ (unsigned)v) * 16777619u; }
static const char* jkTest_MatName(const rdMaterial* m) { return m ? m->mat_fpath : "-"; }
EMSCRIPTEN_KEEPALIVE const char* jkTest_World(int kind)
{
    SithWorld* w = sithWorld_g_pCurrentWorld;
    jkTest_len = 0;
    jkTest_buf[0] = 0;
    for (int i = 0; w && i < (int)(kind ? w->numSectors : w->numSurfaces); i++)
    {
        unsigned h = 2166136261u;
        if (kind)
        {
            const SithSector* s = &w->aSectors[i];
            h = jkTest_Mix(h, s->flags & ~(SITH_SECTOR_SYNC | SITH_SECTOR_SEEN));
            h = jkTest_Mix(h, (int)(s->extraLight * 20));
            h = jkTest_Mix(jkTest_Mix(jkTest_Mix(h, (int)(s->thrust.x * 10)), (int)(s->thrust.y * 10)), (int)(s->thrust.z * 10));
            h = jkTest_Mix(jkTest_Mix(jkTest_Mix(h, (int)(s->tint.x * 10)), (int)(s->tint.y * 10)), (int)(s->tint.z * 10));
        }
        else
        {
            const SithSurface* s = &w->surfaces[i];
            const char* n = jkTest_MatName(s->surfaceInfo.face.material);
            h = jkTest_Mix(h, s->flags & ~SITH_SURFACE_CHANGED);
            h = jkTest_Mix(h, s->pAdjoin ? s->pAdjoin->flags : 0);
            h = jkTest_Mix(h, (int)s->surfaceInfo.face.geometryMode);
            h = jkTest_Mix(h, s->surfaceInfo.face.wallCel);
            h = jkTest_Mix(h, (int)(s->surfaceInfo.face.extraLight * 20));
            for (; *n; n++) h = jkTest_Mix(h, *n);
        }
        if (jkTest_len < (int)sizeof(jkTest_buf) - 16) jkTest_len += snprintf(jkTest_buf + jkTest_len, 12, "%08x", h);
    }
    return jkTest_buf;
}
// One of them in full.
EMSCRIPTEN_KEEPALIVE const char* jkTest_Part(int kind, int i)
{
    SithWorld* w = sithWorld_g_pCurrentWorld;
    jkTest_len = 0;
    jkTest_buf[0] = 0;
    if (!w || i < 0 || i >= (int)(kind ? w->numSectors : w->numSurfaces)) return jkTest_buf;
    if (kind)
    {
        const SithSector* s = &w->aSectors[i];
        jkTest_put("flags=%x light=%.2f thrust=%.1f/%.1f/%.1f tint=%.1f/%.1f/%.1f", (unsigned)(s->flags & ~SITH_SECTOR_SEEN), (double)s->extraLight, (double)s->thrust.x,
                   (double)s->thrust.y, (double)s->thrust.z, (double)s->tint.x, (double)s->tint.y, (double)s->tint.z);
    }
    else
    {
        const SithSurface* s = &w->surfaces[i];
        jkTest_put("flags=%x adjoin=%x geo=%d cel=%d light=%.2f mat=%s sector=%d", (unsigned)s->flags, (unsigned)(s->pAdjoin ? s->pAdjoin->flags : 0),
                   (int)s->surfaceInfo.face.geometryMode, s->surfaceInfo.face.wallCel, (double)s->surfaceInfo.face.extraLight,
                   jkTest_MatName(s->surfaceInfo.face.material), s->pSector ? (int)s->pSector->id : -1);
    }
    return jkTest_buf;
}

// The walls, materials and skies that move or change by themselves, one line each: what it is about, and how.
EMSCRIPTEN_KEEPALIVE const char* jkTest_Anims(void)
{
    jkTest_len = 0;
    jkTest_buf[0] = 0;
    for (int i = 0; i <= sithSurface_numSurfaces && i < 0x1000; i++)
    {
        const rdSurface* a = &sithSurface_aSurfaces[i];
        if (!a->flags) continue;
        jkTest_put("%s %d by %d flags=%x\n", (a->flags & 0xC0000) ? "thing" : (a->flags & 0x20000) ? "surface" : (a->flags & 0x10000) ? jkTest_MatName(a->material) : (a->flags & 0x2000000) ? "sector" : "sky",
                   (a->flags & 0xC0000) ? (a->parent_thing ? (int)a->parent_thing->guid : -1) : (a->flags & 0x20000) ? (a->sithSurfaceParent ? (int)a->sithSurfaceParent->index : -1) : 0, (int)(a->index >> 16), (unsigned)a->flags);
    }
    return jkTest_buf;
}
