#include "jkCoopShow.h"

#include "Cog/sithCog.h"
#include "Devices/sithComm.h"
#include "Devices/sithSound.h"
#include "Devices/sithSoundMixer.h"
#include "Dss/sithDSSThing.h"
#include "Dss/sithMulti.h"
#include "Engine/sithCamera.h"
#include "Engine/sithRender.h"
#include "Gameplay/jkCoop.h"
#include "Gameplay/jkCoopActor.h"
#include "Gameplay/jkCoopStart.h"
#include "Gameplay/sithPlayer.h"
#include "General/stdPalEffects.h"
#include "World/jkPlayer.h"
#include "World/sithSector.h"
#include "World/sithSoundClass.h"
#include "World/sithWorld.h"
#include "jk.h"

#include <string.h>

#define JK_COOP_SHOW_MAX_LOOPS 64
#define JK_COOP_SHOW_MAX_SECTORS 256
#define JK_COOP_SHOW_MAX_EFFECTS 32
// The handles of effects on another player's screen: past those of the game's
// own (stdPalEffects_NewRequest).
#define JK_COOP_SHOW_ELSEWHERE 0x100

// The host's game: what is on by now, for who comes in later.
static int s_bSong = 0;
static int32_t s_aSong[3];
static int s_bMusicVol = 0;
static flex_t s_musicVol = 1.0;
static uint16_t s_aSectors[JK_COOP_SHOW_MAX_SECTORS]; // whose sound a script has set
static int s_numSectors = 0;
static int32_t s_aElsewhere[JK_COOP_SHOW_MAX_EFFECTS]; // whose effect it is: the player's id

// Loops the level's scripts have begun, by their refid. In the host's game
// those that are heard everywhere (the mixer can't tell them from the ones that
// are only for its own player). In the others all that the start scripts began
// here: the host's game says which of them are still on.
static int32_t s_aLoops[JK_COOP_SHOW_MAX_LOOPS];
static int s_numLoops = 0;
static int s_bTakingLoops = 0;

// The other games: the host's colour effects.
static struct
{
    int32_t handle; // in the host's game
    int32_t idx;    // here, or -1
} s_aEffects[JK_COOP_SHOW_MAX_EFFECTS];

void jkCoopShow_Reset(void)
{
    s_bSong = 0;
    s_bMusicVol = 0;
    s_numSectors = 0;
    s_numLoops = 0;
    s_bTakingLoops = 0;
    for (int i = 0; i < JK_COOP_SHOW_MAX_EFFECTS; ++i)
    {
        s_aElsewhere[i] = 0;
        s_aEffects[i].idx = -1;
    }
}

// ---- Whose it is

// A script of the level in the host's game. Those of the players' weapons,
// powers and pickups are LOCAL: they run in each player's own game.
static int jkCoopShow_IsLevels(const sithCog* pCog)
{
    return pCog && !(pCog->flags & SITH_COG_LOCAL) && sithMulti_IsCoop() && sithNet_isServer;
}

// What it does goes to the others. Not from a start script, which every game
// runs itself.
static int jkCoopShow_IsTold(const sithCog* pCog)
{
    return jkCoopShow_IsLevels(pCog) && COG_SHOULD_SYNC(pCog);
}

// The Force powers of the bosses are for the player they're used on.
static int jkCoopShow_IsBoss(const sithCog* pCog)
{
    static const char* const aBosses[] = {
        "darkjedi_yun.cog", "darkjedi_yun2.cog", "darkjedi_sariss.cog", "darkjedi_boc.cog",
        "darkjedi_jerec.cog", "darkjedi_mara.cog"
    };
    return JK_COOP_IS_SCRIPT(pCog, aBosses);
}

int jkCoopShow_IsForAll(const sithCog* pCog)
{
    return jkCoopShow_IsTold(pCog) && !jkCoopShow_IsBoss(pCog);
}

// The id of the game whose screen it is, or 0 when it's this one.
static int32_t jkCoopShow_ScreenOf(const SithThing* pPlayer)
{
    if (!pPlayer || pPlayer->type != SITH_THING_PLAYER || pPlayer == sithPlayer_g_pLocalPlayerThing)
        return 0;
    for (uint32_t i = 0; i < jkPlayer_maxPlayers && i < JKPLAYER_NUM_INFOS; ++i)
    {
        if (jkPlayer_playerInfos[i].pLocalPlayer == pPlayer && (jkPlayer_playerInfos[i].flags & 1))
            return (int32_t)jkPlayer_playerInfos[i].playerNetId;
    }
    return 0;
}

// Who sees a script tint or whiten "the player's" screen: -1 for all of them,
// an id, or 0 for this game's player alone. A script names one, whom it heals
// or hits. In these two it's a flash that everyone is there to see: Kyle
// vanishing, and lightning.
static int32_t jkCoopShow_WhoseTint(const sithCog* pCog, const SithThing* pPlayer)
{
    static const char* const aForAll[] = { "darkjedi_kyle.cog", "s5l2_storm.cog" };

    if (!jkCoopShow_IsTold(pCog))
        return 0;
    if (JK_COOP_IS_SCRIPT(pCog, aForAll))
        return -1;
    return jkCoopShow_ScreenOf(pPlayer);
}

// ---- The verbs

static void jkCoopShow_SendSong(int idTo)
{
    NETMSG_START;
    NETMSG_PUSHU8(JK_COOP_SHOW_SONG);
    NETMSG_PUSHS32(s_aSong[0]);
    NETMSG_PUSHS32(s_aSong[1]);
    NETMSG_PUSHS32(s_aSong[2]);
    NETMSG_END(DSS_COOP_SHOW);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, 1);
}

static void jkCoopShow_SendMusicVol(int idTo)
{
    NETMSG_START;
    NETMSG_PUSHU8(JK_COOP_SHOW_MUSIC_VOL);
    NETMSG_PUSHF32((flex32_t)s_musicVol);
    NETMSG_END(DSS_COOP_SHOW);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, 1);
}

// How loud a sound is (JK_COOP_SHOW_SOUND_VOL), or how high.
static void jkCoopShow_SendSound(int op, int32_t refid, flex_t value, flex_t secs, int idTo)
{
    NETMSG_START;
    NETMSG_PUSHU8((uint8_t)op);
    NETMSG_PUSHS32(refid);
    NETMSG_PUSHF32((flex32_t)value);
    NETMSG_PUSHF32((flex32_t)secs);
    NETMSG_END(DSS_COOP_SHOW);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, 1);
}

static void jkCoopShow_SendSectorSound(const SithSector* pSector, int idTo)
{
    NETMSG_START;
    NETMSG_PUSHU8(JK_COOP_SHOW_SECTOR_SOUND);
    NETMSG_PUSHS32((int32_t)pSector->id);
    NETMSG_PUSHS32(pSector->hAmbientSound ? pSector->hAmbientSound->id : -1);
    NETMSG_PUSHF32((flex32_t)pSector->ambientSoundVolume);
    NETMSG_END(DSS_COOP_SHOW);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, 1);
}

void jkCoopShow_Song(const sithCog* pCog, int trackFrom, int trackTo, int trackNum)
{
    if (!jkCoopShow_IsLevels(pCog))
        return;

    s_aSong[0] = trackFrom;
    s_aSong[1] = trackTo;
    s_aSong[2] = trackNum;
    s_bSong = 1;
    if (trackNum > 0)
        s_bMusicVol = 0; // back at full (sithSoundMixer_PlaySong)
    if (jkCoopShow_IsTold(pCog))
        jkCoopShow_SendSong(-1);
}

void jkCoopShow_MusicVol(const sithCog* pCog, flex_t volume)
{
    if (!jkCoopShow_IsLevels(pCog))
        return;

    s_musicVol = volume;
    s_bMusicVol = 1;
    if (jkCoopShow_IsTold(pCog))
        jkCoopShow_SendMusicVol(-1);
}

void jkCoopShow_SoundVol(const sithCog* pCog, const sithPlayingSound* pPlaying, flex_t volume, flex_t secs)
{
    if (jkCoopShow_IsTold(pCog))
        jkCoopShow_SendSound(JK_COOP_SHOW_SOUND_VOL, pPlaying->refid, volume, secs, -1);
}

void jkCoopShow_SoundPitch(const sithCog* pCog, const sithPlayingSound* pPlaying, flex_t pitch, flex_t secs)
{
    if (jkCoopShow_IsTold(pCog))
        jkCoopShow_SendSound(JK_COOP_SHOW_SOUND_PITCH, pPlaying->refid, pitch, secs, -1);
}

void jkCoopShow_SectorSound(const sithCog* pCog, const SithSector* pSector, const sithSound* pSound, flex_t volume)
{
    (void)pSound;
    (void)volume;
    if (!jkCoopShow_IsLevels(pCog))
        return;

    int bNoted = 0;
    for (int i = 0; i < s_numSectors && !bNoted; ++i)
        bNoted = s_aSectors[i] == (uint16_t)pSector->id;
    if (!bNoted && s_numSectors < JK_COOP_SHOW_MAX_SECTORS)
        s_aSectors[s_numSectors++] = (uint16_t)pSector->id;
    if (jkCoopShow_IsTold(pCog))
        jkCoopShow_SendSectorSound(pSector, -1);
}

void jkCoopShow_Shake(const sithCog* pCog, const rdVector3* pPos, const rdVector3* pAngle, flex_t posDelta, flex_t angleDelta)
{
    if (!jkCoopShow_IsForAll(pCog))
        return;

    NETMSG_START;
    NETMSG_PUSHU8(JK_COOP_SHOW_SHAKE);
    NETMSG_PUSHVEC3(*pPos);
    NETMSG_PUSHVEC3(*pAngle);
    NETMSG_PUSHF32((flex32_t)posDelta);
    NETMSG_PUSHF32((flex32_t)angleDelta);
    NETMSG_END(DSS_COOP_SHOW);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, -1, 1, 0);
}

void jkCoopShow_Flash(const sithCog* pCog, flex_t light, flex_t fade)
{
    if (!jkCoopShow_IsForAll(pCog))
        return;

    NETMSG_START;
    NETMSG_PUSHU8(JK_COOP_SHOW_FLASH);
    NETMSG_PUSHF32((flex32_t)light);
    NETMSG_PUSHF32((flex32_t)fade);
    NETMSG_END(DSS_COOP_SHOW);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, -1, 1, 0);
}

void jkCoopShow_Tint(const sithCog* pCog, const SithThing* pPlayer, flex_t r, flex_t g, flex_t b)
{
    int32_t idTo = jkCoopShow_WhoseTint(pCog, pPlayer);
    if (!idTo)
        return;
    if (idTo == -1 && pPlayer != sithPlayer_g_pLocalPlayerThing)
        sithPlayer_AddDynamicTint(r, g, b);

    NETMSG_START;
    NETMSG_PUSHU8(JK_COOP_SHOW_TINT);
    NETMSG_PUSHF32((flex32_t)r);
    NETMSG_PUSHF32((flex32_t)g);
    NETMSG_PUSHF32((flex32_t)b);
    NETMSG_END(DSS_COOP_SHOW);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, 0);
}

void jkCoopShow_Add(const sithCog* pCog, const SithThing* pPlayer, int r, int g, int b)
{
    int32_t idTo = jkCoopShow_WhoseTint(pCog, pPlayer);
    if (!idTo)
        return;
    if (idTo == -1 && pPlayer != sithPlayer_g_pLocalPlayerThing)
        sithPlayer_AddDyamicAdd(r, g, b);

    NETMSG_START;
    NETMSG_PUSHU8(JK_COOP_SHOW_ADD);
    NETMSG_PUSHS32(r);
    NETMSG_PUSHS32(g);
    NETMSG_PUSHS32(b);
    NETMSG_END(DSS_COOP_SHOW);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, 0);
}

// ---- Colour effects

int jkCoopShow_NewElsewhere(const sithCog* pCog)
{
    if (!jkCoopShow_IsTold(pCog) || !jkCoopShow_IsBoss(pCog))
        return -1;
    int32_t id = jkCoopShow_ScreenOf(jkCoopActor_Get(pCog));
    if (!id)
        return -1;
    for (int i = 0; i < JK_COOP_SHOW_MAX_EFFECTS; ++i)
    {
        if (s_aElsewhere[i])
            continue;
        s_aElsewhere[i] = id;
        return JK_COOP_SHOW_ELSEWHERE + i;
    }
    return -1;
}

int jkCoopShow_IsElsewhere(int handle)
{
    return handle >= JK_COOP_SHOW_ELSEWHERE && handle < JK_COOP_SHOW_ELSEWHERE + JK_COOP_SHOW_MAX_EFFECTS;
}

// Whose screen an effect of pCog's is on, as jkCoopShow_WhoseTint.
static int32_t jkCoopShow_WhoseEffect(const sithCog* pCog, int handle)
{
    if (jkCoopShow_IsElsewhere(handle))
        return s_aElsewhere[handle - JK_COOP_SHOW_ELSEWHERE];
    return handle >= 0 && jkCoopShow_IsForAll(pCog) ? -1 : 0;
}

void jkCoopShow_Effect(const sithCog* pCog, int handle, const stdPalEffect* pEffect)
{
    int32_t idTo = jkCoopShow_WhoseEffect(pCog, handle);
    if (!idTo)
        return;

    NETMSG_START;
    NETMSG_PUSHU8(JK_COOP_SHOW_EFFECT);
    NETMSG_PUSHS32(handle);
    NETMSG_PUSHVEC3I(pEffect->filter);
    NETMSG_PUSHF32((flex32_t)pEffect->tint.x);
    NETMSG_PUSHF32((flex32_t)pEffect->tint.y);
    NETMSG_PUSHF32((flex32_t)pEffect->tint.z);
    NETMSG_PUSHVEC3I(pEffect->add);
    NETMSG_PUSHF32((flex32_t)pEffect->fade);
    NETMSG_END(DSS_COOP_SHOW);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, 1);
}

void jkCoopShow_EffectEnd(const sithCog* pCog, int handle)
{
    int32_t idTo = jkCoopShow_WhoseEffect(pCog, handle);
    if (jkCoopShow_IsElsewhere(handle))
        s_aElsewhere[handle - JK_COOP_SHOW_ELSEWHERE] = 0;
    if (!idTo)
        return;

    NETMSG_START;
    NETMSG_PUSHU8(JK_COOP_SHOW_EFFECT_END);
    NETMSG_PUSHS32(handle);
    NETMSG_END(DSS_COOP_SHOW);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, 1);
}

static void jkCoopShow_TakeEffect(int32_t handle, const stdPalEffect* pEffect)
{
    int slot = -1;
    for (int i = 0; i < JK_COOP_SHOW_MAX_EFFECTS; ++i)
    {
        if (s_aEffects[i].idx >= 0 && s_aEffects[i].handle == handle)
        {
            slot = i;
            break;
        }
        if (slot < 0 && s_aEffects[i].idx < 0)
            slot = i;
    }
    if (slot < 0)
        return;
    if (s_aEffects[slot].idx < 0)
    {
        s_aEffects[slot].idx = stdPalEffects_NewRequest(1);
        s_aEffects[slot].handle = handle;
    }

    int idx = s_aEffects[slot].idx;
    if (idx < 0)
        return;
    stdPalEffects_SetFilter(idx, pEffect->filter.x, pEffect->filter.y, pEffect->filter.z);
    stdPalEffects_SetTint(idx, pEffect->tint.x, pEffect->tint.y, pEffect->tint.z);
    stdPalEffects_SetAdd(idx, pEffect->add.x, pEffect->add.y, pEffect->add.z);
    stdPalEffects_SetFade(idx, pEffect->fade);
}

static void jkCoopShow_TakeEffectEnd(int32_t handle)
{
    for (int i = 0; i < JK_COOP_SHOW_MAX_EFFECTS; ++i)
    {
        if (s_aEffects[i].idx < 0 || s_aEffects[i].handle != handle)
            continue;
        stdPalEffects_FreeRequest(s_aEffects[i].idx);
        s_aEffects[i].idx = -1;
        return;
    }
}

// ---- Looping sounds

static int jkCoopShow_IsLoop(const sithPlayingSound* pPlaying)
{
    return pPlaying->sound && (pPlaying->flags & (SITHSOUNDFLAG_LOOP | SITHSOUNDFLAG_FADING)) == SITHSOUNDFLAG_LOOP;
}

static int jkCoopShow_IsEverywhere(int flags)
{
    return !(flags & (SITHSOUNDFLAG_ABSOLUTE | SITHSOUNDFLAG_FOLLOWSTHING));
}

// Where it stands among the loops noted, or -1.
static int jkCoopShow_FindLoop(int32_t refid)
{
    for (int i = 0; i < s_numLoops; ++i)
    {
        if (s_aLoops[i] == refid)
            return i;
    }
    return -1;
}

static void jkCoopShow_NoteLoop(int32_t refid)
{
    if (s_numLoops == JK_COOP_SHOW_MAX_LOOPS)
    {
        // Those that have ended leave room.
        int num = 0;
        for (int i = 0; i < s_numLoops; ++i)
        {
            if (sithSoundMixer_GetChannelHandle(s_aLoops[i]))
                s_aLoops[num++] = s_aLoops[i];
        }
        s_numLoops = num;
    }
    if (s_numLoops < JK_COOP_SHOW_MAX_LOOPS)
        s_aLoops[s_numLoops++] = refid;
}

void jkCoopShow_Loop(const sithCog* pCog, const sithPlayingSound* pPlaying)
{
    if (!sithMulti_IsCoop() || !pCog || (pCog->flags & SITH_COG_LOCAL) || !pPlaying || !jkCoopShow_IsLoop(pPlaying))
        return;

    if (!sithNet_isServer)
    {
        if (jkCoopStart_IsRunning())
            jkCoopShow_NoteLoop(pPlaying->refid);
        return;
    }
    if (jkCoopShow_IsEverywhere(pPlaying->flags))
        jkCoopShow_NoteLoop(pPlaying->refid);
    else if (pPlaying->vol_2 != 1.0 && jkCoopShow_IsTold(pCog)) // DSS_PLAYSOUND has no room for it
        jkCoopShow_SendSound(JK_COOP_SHOW_SOUND_VOL, pPlaying->refid, pPlaying->vol_2, 0.0, -1);
}

static void jkCoopShow_SendLoops(int idTo, int bBegin)
{
    NETMSG_START;
    NETMSG_PUSHU8(JK_COOP_SHOW_LOOPS);
    NETMSG_PUSHU8((uint8_t)bBegin);
    NETMSG_END(DSS_COOP_SHOW);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, 1);
}

// What only the host's own playing of a sound says isn't sent: that it's its
// own player's (NO_3D), or partway through a change.
#define JK_COOP_SHOW_OWN_FLAGS (SITHSOUNDFLAG_PLAYING | SITHSOUNDFLAG_PAUSED | SITHSOUNDFLAG_NO_3D \
                                | SITHSOUNDFLAG_FADE_IN | SITHSOUNDFLAG_FADE_OUT | SITHSOUNDFLAG_PER_VEL_PITCH_BEND)

static void jkCoopShow_SyncLoop(sithPlayingSound* pPlaying, int idTo)
{
    int flags = pPlaying->flags & ~JK_COOP_SHOW_OWN_FLAGS;
    flex_t volume = (pPlaying->flags & (SITHSOUNDFLAG_FADE_IN | SITHSOUNDFLAG_FADE_OUT)) ? pPlaying->volume : pPlaying->vol_2;
    flex_t pitch = (pPlaying->flags & SITHSOUNDFLAG_PER_VEL_PITCH_BEND) ? pPlaying->nextPitch : pPlaying->pitch;

    if (jkCoopShow_IsEverywhere(flags))
    {
        if (jkCoopShow_FindLoop(pPlaying->refid) < 0)
            return;
        sithDSSThing_PlaySound(NULL, NULL, pPlaying->sound, volume, 0.0, flags, pPlaying->refid, idTo, 1);
    }
    else
    {
        SithThing* pThing = NULL;
        if (flags & SITHSOUNDFLAG_FOLLOWSTHING)
        {
            pThing = pPlaying->thing;
            // Whoever comes in is the only one to know what's on around them.
            if (!pThing || (idTo != -1 && jkCoopShow_ScreenOf(pThing) == idTo))
                return;
            flags &= ~SITHSOUNDFLAG_ABSOLUTE;
        }
        sithDSSThing_PlaySound(pThing, &pPlaying->pos, pPlaying->sound, pPlaying->anonymous_5, pPlaying->maxPosition,
                               flags, pPlaying->refid, idTo, 1);
    }
    // Both every time: one that the start scripts began in that game too goes
    // on there (jkCoopShow_TakeLoop), as loud and as high as it began.
    jkCoopShow_SendSound(JK_COOP_SHOW_SOUND_VOL, pPlaying->refid, volume, 0.0, idTo);
    jkCoopShow_SendSound(JK_COOP_SHOW_SOUND_PITCH, pPlaying->refid, pitch, 0.0, idTo);
}

void jkCoopShow_SyncTo(int idTo)
{
    if (!sithMulti_IsCoop() || !sithNet_isServer)
        return;

    if (s_bSong)
        jkCoopShow_SendSong(idTo);
    if (s_bMusicVol)
        jkCoopShow_SendMusicVol(idTo);
    for (int i = 0; i < s_numSectors; ++i)
    {
        SithSector* pSector = sithSector_GetPtrFromIdx(s_aSectors[i]);
        if (pSector)
            jkCoopShow_SendSectorSound(pSector, idTo);
    }

    jkCoopShow_SendLoops(idTo, 1);
    for (int i = 0; i < SITH_MIXER_NUMPLAYINGSOUNDS; ++i)
    {
        sithPlayingSound* pPlaying = &sithSoundMixer_aPlayingSounds[i];
        if (pPlaying != sithSoundMixer_hCurAmbientChannel && jkCoopShow_IsLoop(pPlaying))
            jkCoopShow_SyncLoop(pPlaying, idTo);
    }
    jkCoopShow_SendLoops(idTo, 0);
}

int jkCoopShow_IsHumming(const SithThing* pThing)
{
    const sithSoundClassEntry* pEntry = pThing->pSoundClass ? pThing->pSoundClass->entries[SITH_SC_MOVING] : NULL;
    if (!pEntry || !pEntry->sound)
        return 0;
    for (int i = 0; i < SITH_MIXER_NUMPLAYINGSOUNDS; ++i)
    {
        const sithPlayingSound* pPlaying = &sithSoundMixer_aPlayingSounds[i];
        if (pPlaying->sound == pEntry->sound && pPlaying->thing == pThing && jkCoopShow_IsLoop(pPlaying))
            return 1;
    }
    return 0;
}

// Started by this game itself (sithSoundMixer_PlayingSoundFromSound).
static int jkCoopShow_IsOwnRefid(int32_t refid)
{
    return ((uint32_t)refid >> 16) == (uint32_t)(playerThingIdx + 1);
}

int jkCoopShow_TakeLoop(const sithSound* pSound, const SithThing* pThing, const rdVector3* pPos, int flags, int refid)
{
    if (!sithMulti_IsCoop() || sithNet_isServer || !(flags & SITHSOUNDFLAG_LOOP))
        return 0;

    // Told twice: by its player, and by the host with all the others.
    const sithPlayingSound* pSame = sithSoundMixer_GetChannelHandle(refid);
    if (pSame && pSame->sound == pSound && jkCoopShow_IsLoop(pSame))
        return 1;
    if (!s_bTakingLoops)
        return 0;

    for (int i = 0; i < SITH_MIXER_NUMPLAYINGSOUNDS; ++i)
    {
        sithPlayingSound* pPlaying = &sithSoundMixer_aPlayingSounds[i];
        if (pPlaying == sithSoundMixer_hCurAmbientChannel || pPlaying->sound != pSound || !jkCoopShow_IsLoop(pPlaying)
            || !jkCoopShow_IsOwnRefid(pPlaying->refid))
            continue;
        if (flags & SITHSOUNDFLAG_FOLLOWSTHING)
        {
            if (!(pPlaying->flags & SITHSOUNDFLAG_FOLLOWSTHING) || pPlaying->thing != pThing)
                continue;
        }
        else if (flags & SITHSOUNDFLAG_ABSOLUTE)
        {
            rdVector3 d;
            if ((pPlaying->flags & SITHSOUNDFLAG_FOLLOWSTHING) || !(pPlaying->flags & SITHSOUNDFLAG_ABSOLUTE))
                continue;
            rdVector_Sub3(&d, &pPlaying->pos, pPos);
            if (rdVector_Dot3(&d, &d) >= 0.0001)
                continue;
        }
        else if (!jkCoopShow_IsEverywhere(pPlaying->flags))
            continue;

        // Begun by a script of the level: from here on it goes by the host's
        // number, for the script that stops it or turns it down runs there.
        // Others (a thing's own hum) are this game's to look after.
        int at = jkCoopShow_FindLoop(pPlaying->refid);
        if (at >= 0)
        {
            s_aLoops[at] = s_aLoops[--s_numLoops];
            pPlaying->refid = refid;
        }
        return 1;
    }
    return 0;
}

// The host's loops have all been named. What the start scripts began here and
// it didn't name has been stopped since.
static void jkCoopShow_EndTakingLoops(void)
{
    if (!s_bTakingLoops)
        return;
    s_bTakingLoops = 0;
    for (int i = 0; i < s_numLoops; ++i)
    {
        sithPlayingSound* pPlaying = sithSoundMixer_GetChannelHandle(s_aLoops[i]);
        if (pPlaying)
            sithSoundMixer_StopSound(pPlaying);
    }
    s_numLoops = 0;
}

// ---- The other games

int jkCoopShow_IsLasting(const SithMessage* pMsg)
{
    return pMsg->netMsg.msg_size && *(const uint8_t*)pMsg->pktData <= JK_COOP_SHOW_LOOPS;
}

static int jkCoopShow_PlaysSong(uint32_t trackFrom, uint32_t trackTo)
{
    if (trackTo < trackFrom)
        trackTo = trackFrom; // as sithSoundMixer_PlaySong has it
    return sithSoundMixer_bPlayingMci && (uint32_t)sithSoundMixer_trackFrom == trackFrom
        && (uint32_t)sithSoundMixer_trackTo == trackTo;
}

static int jkCoopShow_IsPipe(const sithCog* pCog)
{
    static const char* const aPipes[] = { "18_pipethrust.cog" };
    return JK_COOP_IS_SCRIPT(pCog, aPipes);
}

int jkCoopShow_Gust(sithCog* pCog, int bBegins)
{
    if (!sithMulti_IsCoop() || pCog->trigId != SITH_MESSAGE_STARTUP || !jkCoopShow_IsPipe(pCog))
        return 0;

    if (!sithNet_isServer)
    {
        if (bBegins)
            return 0;
        jkCoopStart_StopScript(pCog);
        return 1;
    }
    if (bBegins)
    {
        NETMSG_START;
        NETMSG_PUSHU8(JK_COOP_SHOW_GUST);
        NETMSG_PUSHU16(pCog->idx);
        NETMSG_END(DSS_COOP_SHOW);
        sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, -1, 1, 1);
    }
    return 0;
}

// What comes after the op, or -1 for one this game doesn't know.
static intptr_t jkCoopShow_SizeOf(int op)
{
    switch (op)
    {
        case JK_COOP_SHOW_SONG:         return 3 * 4;
        case JK_COOP_SHOW_MUSIC_VOL:    return 4;
        case JK_COOP_SHOW_SOUND_VOL:
        case JK_COOP_SHOW_SOUND_PITCH:  return 3 * 4;
        case JK_COOP_SHOW_SECTOR_SOUND: return 3 * 4;
        case JK_COOP_SHOW_LOOPS:        return 1;
        case JK_COOP_SHOW_SHAKE:        return 2 * sizeof(rdVector3) + 2 * 4;
        case JK_COOP_SHOW_FLASH:        return 2 * 4;
        case JK_COOP_SHOW_TINT:
        case JK_COOP_SHOW_ADD:          return 3 * 4;
        case JK_COOP_SHOW_EFFECT:       return 4 + 2 * sizeof(rdVector3i) + 4 * 4;
        case JK_COOP_SHOW_EFFECT_END:   return 4;
        case JK_COOP_SHOW_GUST:         return 2;
        default:                        return -1;
    }
}

int jkCoopShow_Process(SithMessage* pMsg)
{
    if (!sithMulti_IsCoop() || sithNet_isServer || !sithWorld_g_pCurrentWorld || !pMsg->netMsg.msg_size)
        return 0;

    NETMSG_IN_START(pMsg);
    int op = NETMSG_POPU8();
    intptr_t size = jkCoopShow_SizeOf(op);
    if (size < 0 || NETMSG_IN_LEFT(pMsg) < size)
        return 0;

    switch (op)
    {
        case JK_COOP_SHOW_SONG:
        {
            int32_t trackFrom = NETMSG_POPS32();
            int32_t trackTo = NETMSG_POPS32();
            int32_t trackNum = NETMSG_POPS32();
            if (trackNum <= 0)
                sithSoundMixer_StopSong();
            else if (!jkCoopShow_PlaysSong((uint32_t)trackFrom, (uint32_t)trackTo))
                sithSoundMixer_PlaySong(trackFrom, trackTo, trackNum, 1);
            return 1;
        }
        case JK_COOP_SHOW_MUSIC_VOL:
            sithSoundMixer_SetMusicVol(NETMSG_POPF32());
            return 1;
        case JK_COOP_SHOW_SOUND_VOL:
        case JK_COOP_SHOW_SOUND_PITCH:
        {
            sithPlayingSound* pPlaying = sithSoundMixer_GetChannelHandle(NETMSG_POPS32());
            flex_t value = NETMSG_POPF32();
            flex_t secs = NETMSG_POPF32();
            if (!pPlaying)
                return 1; // too far from here to have begun
            if (op == JK_COOP_SHOW_SOUND_VOL)
                sithSoundMixer_FadeVolume(pPlaying, value, secs > 0.0 ? secs : 0.0);
            else if (value > 0.0)
                sithSoundMixer_SetPitch(pPlaying, value, secs);
            return 1;
        }
        case JK_COOP_SHOW_SECTOR_SOUND:
        {
            SithSector* pSector = sithSector_GetPtrFromIdx(NETMSG_POPS32());
            int32_t idx = NETMSG_POPS32();
            flex_t volume = NETMSG_POPF32();
            if (!pSector)
                return 0;
            sithSoundMixer_SetSectorAmbientSound(pSector, idx < 0 ? NULL : sithSound_GetFromIdx(idx), volume);
            return 1;
        }
        case JK_COOP_SHOW_LOOPS:
            if (NETMSG_POPU8())
                s_bTakingLoops = 1;
            else
                jkCoopShow_EndTakingLoops();
            return 1;
        case JK_COOP_SHOW_SHAKE:
        {
            rdVector3 pos = NETMSG_POPVEC3();
            rdVector3 angle = NETMSG_POPVEC3();
            flex_t posDelta = NETMSG_POPF32();
            flex_t angleDelta = NETMSG_POPF32();
            sithCamera_SetPOVShake(&pos, &angle, posDelta, angleDelta);
            return 1;
        }
        case JK_COOP_SHOW_FLASH:
        {
            flex_t light = NETMSG_POPF32();
            flex_t fade = NETMSG_POPF32();
            sithRender_WorldFlash(light, fade);
            return 1;
        }
        default:
            break;
    }

    // The rest is on a player's screen. Who watches gets that with their eyes
    // (stdComm_WSRelay_ViewerPovFrame).
    if (jkCoop_IsWatching())
        return 1;

    switch (op)
    {
        case JK_COOP_SHOW_TINT:
        {
            flex_t r = NETMSG_POPF32();
            flex_t g = NETMSG_POPF32();
            flex_t b = NETMSG_POPF32();
            sithPlayer_AddDynamicTint(r, g, b);
            return 1;
        }
        case JK_COOP_SHOW_ADD:
        {
            int32_t r = NETMSG_POPS32();
            int32_t g = NETMSG_POPS32();
            int32_t b = NETMSG_POPS32();
            sithPlayer_AddDyamicAdd(r, g, b);
            return 1;
        }
        case JK_COOP_SHOW_EFFECT:
        {
            stdPalEffect effect;
            int32_t handle = NETMSG_POPS32();
            effect.filter = NETMSG_POPVEC3I();
            effect.tint.x = NETMSG_POPF32();
            effect.tint.y = NETMSG_POPF32();
            effect.tint.z = NETMSG_POPF32();
            effect.add = NETMSG_POPVEC3I();
            effect.fade = NETMSG_POPF32();
            jkCoopShow_TakeEffect(handle, &effect);
            return 1;
        }
        case JK_COOP_SHOW_EFFECT_END:
            jkCoopShow_TakeEffectEnd(NETMSG_POPS32());
            return 1;
        case JK_COOP_SHOW_GUST:
        {
            sithCog* pCog = sithCog_GetCogByIndex(NETMSG_POPU16());
            if (!pCog || !jkCoopShow_IsPipe(pCog))
                return 0;
            jkCoopStart_StopScript(pCog);
            sithCog_SendMessage(pCog, SITH_MESSAGE_STARTUP, 0, 0, 0, 0, 0);
            return 1;
        }
        default:
            return 0;
    }
}
