/*
 * OpenJedaii. What the scripts of an Infernal Machine level can say on top of Jedi Knight's.
 *
 * What each command does was learned from the game's own scripts and from watching the running game. Some have a name
 * that Jedi Knight knows too, but want other things: those here replace the engine's. A command takes what goes with it
 * from the end to the beginning.
 */
#include "Indy/indyVerbs.h"
#include "Indy/indyAudio.h"
#include "Indy/indyGame.h"
#include "Indy/indyMeshes.h"
#include "Indy/indyMinds.h"
#include "Indy/indyMotion.h"
#include "Indy/indyPlayer.h"
#include "Indy/indyPoses.h"
#include "Indy/indyScene.h"
#include "Indy/indyThings.h"

#include "AI/sithAI.h"
#include "Cog/sithCog.h"
#include "Cog/sithCogExec.h"
#include "Cog/sithCogParse.h"
#include "Devices/sithSoundMixer.h"
#include "Engine/rdPuppet.h"
#include "Engine/rdThing.h"
#include "Engine/sithPhysics.h"
#include "Engine/sithPuppet.h"
#include "Gameplay/sithInventory.h"
#include "Gameplay/sithPlayer.h"
#include "Gameplay/sithTime.h"
#include "General/stdConffile.h"
#include "General/stdHashtbl.h"
#include "General/stdMath.h"
#include "General/stdString.h"
#include "Primitives/rdMatrix.h"
#include "Primitives/rdVector.h"
#include "World/sithModel.h"
#include "World/sithThing.h"
#include "World/sithTrackThing.h"
#include "World/sithWeapon.h"
#include "World/sithWorld.h"
#include "stdPlatform.h"
#include "jk.h"

// Somebody who acts in a scene: he goes where he is told and doesn't notice anything else.
#define OJ_INDY_ACTOR (SITHAI_MODE_DISABLED | SITHAI_MODE_NOCHECKFORCLIFF)

// ---- helpers ----

static SithThing* ojIndyVerbs_PopActor(sithCog* pCog)
{
    SithThing* pThing = sithCogExec_PopThing(pCog);
    return pThing && pThing->controlType == SITH_CT_AI && pThing->actor ? pThing : NULL;
}

static rdVector3 ojIndyVerbs_PopVector(sithCog* pCog)
{
    rdVector3 v;
    if (!sithCogExec_PopVector(pCog, &v))
        rdVector_Zero3(&v);
    return v;
}

static const char* ojIndyVerbs_PopName(sithCog* pCog)
{
    const char* pName = sithCogExec_PopString(pCog);
    return pName ? pName : "";
}

static rdModel3* ojIndyVerbs_LoadModel(const char* pName)
{
    char name[64];
    stdString_SafeStrCopy(name, pName, sizeof(name));
    stdString_CStrToLower(name);
    return name[0] ? sithModel_Load(name, 1) : NULL;
}

static uint32_t ojIndyVerbs_Msec(flex_t seconds)
{
    return seconds > 0.0 ? (uint32_t)(seconds * 1000.0) : 0;
}

static void ojIndyVerbs_Nothing(sithCog* pCog)
{
}

static void ojIndyVerbs_Nothing1(sithCog* pCog)
{
    sithCogExec_PopInt(pCog);
}

static void ojIndyVerbs_Nothing2(sithCog* pCog)
{
    sithCogExec_PopInt(pCog);
    sithCogExec_PopInt(pCog);
}

static void ojIndyVerbs_Nothing3(sithCog* pCog)
{
    ojIndyVerbs_Nothing2(pCog);
    ojIndyVerbs_Nothing1(pCog);
}

static void ojIndyVerbs_Nothing5(sithCog* pCog)
{
    ojIndyVerbs_Nothing3(pCog);
    ojIndyVerbs_Nothing2(pCog);
}

static void ojIndyVerbs_False(sithCog* pCog)
{
    sithCogExec_PushInt(pCog, 0);
}

static void ojIndyVerbs_False1(sithCog* pCog)
{
    sithCogExec_PopInt(pCog);
    sithCogExec_PushInt(pCog, 0);
}

// ---- numbers and names ----

static void ojIndyVerbs_RandBetween(sithCog* pCog)
{
    const int most = sithCogExec_PopInt(pCog);
    const int least = sithCogExec_PopInt(pCog);
    const int number = least + (int)(_frand() * (most - least + 1));
    sithCogExec_PushInt(pCog, number > most ? most : number);
}

static void ojIndyVerbs_GetCogByIndex(sithCog* pCog)
{
    // A script that all levels share, by its place in the shared world.
    const int index = sithCogExec_PopInt(pCog);
    const SithWorld* pShared = sithWorld_g_pStaticWorld;
    sithCogExec_PushInt(pCog, pShared && index >= 0 && index < (int)pShared->numCogs ? 0x8000 | index : -1);
}

static void ojIndyVerbs_IsLevelName(sithCog* pCog)
{
    const char* pName = ojIndyVerbs_PopName(pCog);
    sithCogExec_PushInt(pCog, !__strcmpi(pName, sithWorld_g_pCurrentWorld->map_jkl_fname));
}

// ---- the scene and its cameras ----

static void ojIndyVerbs_StartCutscene(sithCog* pCog)
{
    ojIndyScene_Start(sithCogExec_PopInt(pCog));
}

static void ojIndyVerbs_EndCutscene(sithCog* pCog)
{
    ojIndyScene_End();
}

static void ojIndyVerbs_GetCutsceneMode(sithCog* pCog)
{
    sithCogExec_PushInt(pCog, ojIndyScene_GetKind() >= 0);
}

static void ojIndyVerbs_MakeMeStop(sithCog* pCog)
{
    // Whoever jumps comes down first.
    SithThing* pIndy = ojIndyPlayer_GetThing();
    if (!pIndy || (pIndy->flags & SITH_TF_DEAD))
    {
        sithCogExec_PushInt(pCog, -1);
        return;
    }
    pIndy->actorParams.flags |= SITH_AF_CONTROLSDISABLED;
    ojIndyPlayer_Stop();
    sithCogExec_PushInt(pCog, 1);
    ojIndyScene_WaitForPlayer(pCog);
}

static void ojIndyVerbs_SetCameraFocus(sithCog* pCog)
{
    SithThing* pThing = sithCogExec_PopThing(pCog);
    ojIndyScene_SetFocus(sithCogExec_PopInt(pCog), pThing);
}

static void ojIndyVerbs_SetCameraSecondaryFocus(sithCog* pCog)
{
    SithThing* pThing = sithCogExec_PopThing(pCog);
    ojIndyScene_SetSecondaryFocus(sithCogExec_PopInt(pCog), pThing);
}

static void ojIndyVerbs_SetCurrentCamera(sithCog* pCog)
{
    ojIndyScene_SetCurrentCamera(sithCogExec_PopInt(pCog));
}

static void ojIndyVerbs_GetCurrentCamera(sithCog* pCog)
{
    sithCogExec_PushInt(pCog, ojIndyScene_GetCurrentCamera());
}

static void ojIndyVerbs_SetCameraPosInterp(sithCog* pCog)
{
    const int bOn = sithCogExec_PopInt(pCog);
    ojIndyScene_SetPosInterp(sithCogExec_PopInt(pCog), bOn);
}

static void ojIndyVerbs_SetCameraLookInterp(sithCog* pCog)
{
    const int bOn = sithCogExec_PopInt(pCog);
    ojIndyScene_SetLookInterp(sithCogExec_PopInt(pCog), bOn);
}

static void ojIndyVerbs_SetCameraInterpSpeed(sithCog* pCog)
{
    const flex_t seconds = sithCogExec_PopFlex(pCog);
    ojIndyScene_SetInterpSpeed(sithCogExec_PopInt(pCog), seconds);
}

static void ojIndyVerbs_SetCameraPosition(sithCog* pCog)
{
    // The camera behind Indy comes back to him from there. The others are where their objects are.
    const rdVector3 position = ojIndyVerbs_PopVector(pCog);
    if (sithCogExec_PopInt(pCog) == OJ_INDY_CAMERA_BEHIND)
        ojIndyPlayer_SetCamera(&position);
}

static void ojIndyVerbs_SetCameraFov(sithCog* pCog)
{
    const flex_t seconds = sithCogExec_PopFlex(pCog);
    const int bGlides = sithCogExec_PopInt(pCog);
    const flex_t fov = sithCogExec_PopFlex(pCog);
    ojIndyScene_SetFov(fov, bGlides ? seconds : 0.0);
}

static void ojIndyVerbs_ResetCameraFov(sithCog* pCog)
{
    const flex_t seconds = sithCogExec_PopFlex(pCog);
    const int bGlides = sithCogExec_PopInt(pCog);
    ojIndyScene_SetFov(90.0, bGlides ? seconds : 0.0);
}

static void ojIndyVerbs_GetCameraFov(sithCog* pCog)
{
    sithCogExec_PushFlex(pCog, ojIndyScene_GetFov());
}

static void ojIndyVerbs_SetExtCamOffset(sithCog* pCog)
{
    const rdVector3 offset = ojIndyVerbs_PopVector(pCog);
    ojIndyPlayer_SetCameraOffset(&offset);
}

static void ojIndyVerbs_SetExtCamLookOffset(sithCog* pCog)
{
    const rdVector3 offset = ojIndyVerbs_PopVector(pCog);
    ojIndyPlayer_SetCameraLook(&offset);
}

static void ojIndyVerbs_SetExtCamOffsetToThing(sithCog* pCog)
{
    const SithThing* pThing = sithCogExec_PopThing(pCog);
    rdVector3 offset;
    if (!pThing)
        return;
    ojIndyPlayer_GetOffsetOf(&pThing->position, &offset);
    ojIndyPlayer_SetCameraOffset(&offset);
}

static void ojIndyVerbs_SetExtCamLookOffsetToThing(sithCog* pCog)
{
    const SithThing* pThing = sithCogExec_PopThing(pCog);
    rdVector3 offset;
    if (!pThing)
        return;
    ojIndyPlayer_GetOffsetOf(&pThing->position, &offset);
    ojIndyPlayer_SetCameraLook(&offset);
}

static void ojIndyVerbs_RestoreExtCam(sithCog* pCog)
{
    ojIndyPlayer_ResetCameraOffset();
}

// ---- what an object looks like ----

static flex_t ojIndyVerbs_GetSolid(const SithThing* pThing)
{
    return 1.0 - pThing->fading;
}

static void ojIndyVerbs_SetThingAlpha(sithCog* pCog)
{
    const rdVector3 solid = {sithCogExec_PopFlex(pCog), 0.0, 0.0};
    SithThing* pThing = sithCogExec_PopThing(pCog);
    if (pThing)
        ojIndyMotion_Start(pThing, OJ_INDY_MOTION_FADE, &solid, &solid, 0.0);
}

static void ojIndyVerbs_GetThingAlpha(sithCog* pCog)
{
    const SithThing* pThing = sithCogExec_PopThing(pCog);
    sithCogExec_PushFlex(pCog, pThing ? ojIndyVerbs_GetSolid(pThing) : 0.0);
}

static void ojIndyVerbs_ThingFadeAnim(sithCog* pCog)
{
    const int bWait = sithCogExec_PopInt(pCog);
    const flex_t seconds = sithCogExec_PopFlex(pCog);
    const rdVector3 to = {sithCogExec_PopFlex(pCog), 0.0, 0.0};
    const rdVector3 from = {sithCogExec_PopFlex(pCog), 0.0, 0.0};
    SithThing* pThing = sithCogExec_PopThing(pCog);
    if (!pThing)
        return;
    ojIndyMotion_Start(pThing, OJ_INDY_MOTION_FADE, &from, &to, seconds);
    if (bWait)
        ojIndyScene_WaitFor(pCog, ojIndyVerbs_Msec(seconds));
}

static void ojIndyVerbs_AnimateSpriteSize(sithCog* pCog)
{
    const flex_t seconds = sithCogExec_PopFlex(pCog);
    const rdVector3 to = ojIndyVerbs_PopVector(pCog);
    const rdVector3 from = ojIndyVerbs_PopVector(pCog);
    SithThing* pThing = sithCogExec_PopThing(pCog);
    if (pThing)
        ojIndyMotion_Start(pThing, OJ_INDY_MOTION_SIZE, &from, &to, seconds);
}

static void ojIndyVerbs_SetThingLight(sithCog* pCog)
{
    const flex_t seconds = sithCogExec_PopFlex(pCog);
    sithCogExec_PopFlex(pCog); // how far it reaches. Objects don't light their surroundings yet
    const rdVector3 color = ojIndyVerbs_PopVector(pCog);
    SithThing* pThing = sithCogExec_PopThing(pCog);
    if (pThing)
        ojIndyMotion_Start(pThing, OJ_INDY_MOTION_LIGHT, &pThing->ownLight, &color, seconds);
}

static void ojIndyVerbs_ThingLightAnim(sithCog* pCog)
{
    // From one color to the other and back again. It isn't seen yet for the same reason, so it stays between them.
    sithCogExec_PopFlex(pCog);
    sithCogExec_PopFlex(pCog);
    const rdVector3 to = ojIndyVerbs_PopVector(pCog);
    sithCogExec_PopFlex(pCog);
    const rdVector3 from = ojIndyVerbs_PopVector(pCog);
    SithThing* pThing = sithCogExec_PopThing(pCog);
    if (pThing)
    {
        rdVector3 color;
        rdVector_Add3(&color, &from, &to);
        rdVector_Scale3Acc(&color, 0.5);
        ojIndyMotion_Start(pThing, OJ_INDY_MOTION_LIGHT, &color, &color, 0.0);
    }
    sithCogExec_PushInt(pCog, -1);
}

static void ojIndyVerbs_IsThingModelName(sithCog* pCog)
{
    const char* pName = ojIndyVerbs_PopName(pCog);
    const SithThing* pThing = sithCogExec_PopThing(pCog);
    sithCogExec_PushInt(pCog, pThing && pThing->renderData.type == RD_THING_MODEL3 && !__strcmpi(pThing->renderData.model3->filename, pName));
}

static void ojIndyVerbs_GetMeshByName(sithCog* pCog)
{
    const char* pName = ojIndyVerbs_PopName(pCog);
    const SithThing* pThing = sithCogExec_PopThing(pCog);
    sithCogExec_PushInt(pCog, pThing ? ojIndyMeshes_Find(pThing, pName) : -1);
}

static void ojIndyVerbs_GetNodeByName(sithCog* pCog)
{
    const char* pName = ojIndyVerbs_PopName(pCog);
    const SithThing* pThing = sithCogExec_PopThing(pCog);
    sithCogExec_PushInt(pCog, pThing ? ojIndyMeshes_FindJoint(pThing, pName) : -1);
}

static void ojIndyVerbs_GetThingJointPos(sithCog* pCog)
{
    const int joint = sithCogExec_PopInt(pCog);
    SithThing* pThing = sithCogExec_PopThing(pCog);
    rdVector3 position = {0};
    rdMatrix34 place;
    if (pThing)
        position = ojIndyMeshes_GetJoint(pThing, joint, &place) ? place.scale : pThing->position;
    sithCogExec_PushVector(pCog, &position);
}

static void ojIndyVerbs_SetThingMesh(sithCog* pCog)
{
    const int part = sithCogExec_PopInt(pCog);
    rdModel3* pModel = sithCogExec_PopModel3(pCog);
    const int mesh = sithCogExec_PopInt(pCog);
    SithThing* pThing = sithCogExec_PopThing(pCog);
    sithCogExec_PushInt(pCog, pThing ? ojIndyMeshes_Wear(pThing, mesh, pModel, part) : -1);
}

static void ojIndyVerbs_RestoreThingMesh(sithCog* pCog)
{
    const int number = sithCogExec_PopInt(pCog);
    SithThing* pThing = sithCogExec_PopThing(pCog);
    if (pThing)
        ojIndyMeshes_TakeOff(pThing, number);
}

static void ojIndyVerbs_SetThingVoiceHeads(sithCog* pCog)
{
    rdModel3* apFaces[4];
    for (int i = 3; i >= 0; i--)
        apFaces[i] = ojIndyVerbs_LoadModel(ojIndyVerbs_PopName(pCog));
    const char* pMesh = ojIndyVerbs_PopName(pCog);
    SithThing* pThing = sithCogExec_PopThing(pCog);
    if (pThing)
        ojIndyMeshes_SetFaces(pThing, ojIndyMeshes_Find(pThing, pMesh), apFaces);
}

// ---- what hangs on Indy ----

#define OJ_INDY_WEAPONS (32)
static rdModel3* ojIndyVerbs_apHolsters[OJ_INDY_WEAPONS]; // what a weapon looks like while he carries it

// His whip, a pistol and a rifle each have a place, which the mesh there tells.
static int ojIndyVerbs_GetHolster(const SithThing* pThing, int mesh)
{
    static const char* const aPlaces[] = {"inwhip", "inholster", "intorso"};
    for (int i = 0; i < 3; i++)
    {
        if (ojIndyMeshes_Find(pThing, aPlaces[i]) == mesh)
            return OJ_INDY_HOLSTER_WHIP + i;
    }
    return 0;
}

static void ojIndyVerbs_LoadHolsterModel(sithCog* pCog)
{
    rdModel3* pModel = ojIndyVerbs_LoadModel(ojIndyVerbs_PopName(pCog));
    const int weapon = sithCogExec_PopInt(pCog);
    if (weapon >= 0 && weapon < OJ_INDY_WEAPONS)
        ojIndyVerbs_apHolsters[weapon] = pModel;
}

static void ojIndyVerbs_SetHolsterModel(sithCog* pCog)
{
    const int mesh = sithCogExec_PopInt(pCog);
    const int weapon = sithCogExec_PopInt(pCog);
    SithThing* pThing = sithCogExec_PopThing(pCog);
    if (pThing && mesh >= 0 && weapon >= 0 && weapon < OJ_INDY_WEAPONS)
        ojIndyMeshes_SetHolster(pThing, ojIndyVerbs_GetHolster(pThing, mesh), mesh, ojIndyVerbs_apHolsters[weapon]);
}

static void ojIndyVerbs_ResetHolsterModel(sithCog* pCog)
{
    const int holster = sithCogExec_PopInt(pCog);
    SithThing* pThing = sithCogExec_PopThing(pCog);
    if (pThing)
        ojIndyMeshes_SetHolster(pThing, holster, -1, NULL);
}

static void ojIndyVerbs_CopyPlayerHolsters(sithCog* pCog)
{
    SithThing* pTo = sithCogExec_PopThing(pCog);
    const SithThing* pFrom = sithCogExec_PopThing(pCog);
    if (pFrom && pTo)
        ojIndyMeshes_CopyHolsters(pFrom, pTo);
}

static void ojIndyVerbs_AttachThingToThingMesh(sithCog* pCog)
{
    // A new object from a template, or one that is there already.
    const int mesh = sithCogExec_PopInt(pCog);
    SithCogSymbolValue what;
    const int bThere = sithCogExec_PopSymbol(pCog, &what);
    SithThing* pOwner = sithCogExec_PopThing(pCog);
    SithThing* pTemplate = NULL;
    if (bThere)
    {
        sithCogExec_PushStack(pCog, &what);
        pTemplate = sithCogExec_PopTemplate(pCog);
    }
    SithThing* pThing = pOwner && pTemplate ? sithThing_CreateThing(pTemplate, pOwner) : NULL;
    if (pThing)
        ojIndyMotion_Hang(pThing, pOwner, mesh);
    sithCogExec_PushInt(pCog, pThing ? (int)pThing->idx : -1);
}

static void ojIndyVerbs_DetachThingMesh(sithCog* pCog)
{
    SithThing* pThing = sithCogExec_PopThing(pCog);
    if (pThing)
        ojIndyMotion_Hang(pThing, NULL, -1);
}

// ---- where an object is ----

static void ojIndyVerbs_Put(SithThing* pThing, const SithThing* pAt)
{
    if (!pThing || !pAt || !pAt->sector)
        return;
    ojIndyMotion_Stop(pThing, OJ_INDY_MOTION_PLACE);
    if (pThing == ojIndyPlayer_GetThing())
    {
        rdVector3 pyr;
        const rdVector3 position = pAt->position;
        rdMatrix_ExtractAngles34(&pAt->orient, &pyr);
        ojIndyPlayer_Place(&position, pAt->sector, pyr.y);
        return;
    }
    if (pThing->attach_flags)
        sithThing_DetachThing(pThing);
    pThing->orient = pAt->orient;
    pThing->position = pAt->position;
    if (pThing->sector)
        sithThing_SetSector(pThing, pAt->sector, 0);
    else
        sithThing_EnterSector(pThing, pAt->sector, 1, 0);
    if (pThing->moveType == SITH_MT_PHYSICS)
    {
        sithPhysics_ResetThingMovement(pThing);
        if (pThing->physicsParams.flags & SITH_PF_FLOORSTICK)
            sithPhysics_FindFloor(pThing, 1);
    }
    if (pThing->actor)
        pThing->actor->flags &= ~(SITHAI_MODE_MOVING | SITHAI_MODE_TURNING);
}

static void ojIndyVerbs_TeleportThing(sithCog* pCog)
{
    const SithThing* pAt = sithCogExec_PopThing(pCog);
    ojIndyVerbs_Put(sithCogExec_PopThing(pCog), pAt);
}

static void ojIndyVerbs_CopyOrientAndPos(sithCog* pCog)
{
    SithThing* pTo = sithCogExec_PopThing(pCog);
    ojIndyVerbs_Put(pTo, sithCogExec_PopThing(pCog));
}

static void ojIndyVerbs_MoveThingToPos(sithCog* pCog)
{
    const flex_t seconds = sithCogExec_PopFlex(pCog);
    const rdVector3 to = ojIndyVerbs_PopVector(pCog);
    SithThing* pThing = sithCogExec_PopThing(pCog);
    if (pThing)
        ojIndyMotion_Start(pThing, OJ_INDY_MOTION_PLACE, &pThing->position, &to, seconds);
}

static void ojIndyVerbs_Rotate(sithCog* pCog)
{
    // Around its right, its up or its forward axis.
    const flex_t seconds = sithCogExec_PopFlex(pCog);
    const int axis = sithCogExec_PopInt(pCog);
    const flex_t angle = sithCogExec_PopFlex(pCog);
    SithThing* pThing = sithCogExec_PopThing(pCog);
    const rdVector3 from = {0};
    const rdVector3 turn = {axis == 0 ? angle : 0.0, axis == 1 ? angle : 0.0, axis == 2 ? angle : 0.0};
    if (pThing)
        ojIndyMotion_Start(pThing, OJ_INDY_MOTION_TURN, &from, &turn, seconds);
}

static void ojIndyVerbs_SetThingMaxRotVel(sithCog* pCog)
{
    const flex_t speed = sithCogExec_PopFlex(pCog);
    SithThing* pThing = sithCogExec_PopThing(pCog);
    if (pThing && pThing->moveType == SITH_MT_PHYSICS)
        pThing->physicsParams.maxRotationVelocity = speed;
}

static void ojIndyVerbs_GetThingMaxRotVel(sithCog* pCog)
{
    const SithThing* pThing = sithCogExec_PopThing(pCog);
    sithCogExec_PushFlex(pCog, pThing && pThing->moveType == SITH_MT_PHYSICS ? pThing->physicsParams.maxRotationVelocity : 0.0);
}

static void ojIndyVerbs_ResetThing(sithCog* pCog)
{
    SithThing* pThing = sithCogExec_PopThing(pCog);
    if (!pThing)
        return;
    if (pThing == ojIndyPlayer_GetThing())
        ojIndyPlayer_Stop();
    else if (pThing->moveType == SITH_MT_PHYSICS)
        sithPhysics_ResetThingMovement(pThing);
    if (pThing->renderData.puppet && pThing->puppet)
        sithPuppet_ResetTrack(pThing);
}

static void ojIndyVerbs_StopThing(sithCog* pCog)
{
    SithThing* pThing = sithCogExec_PopThing(pCog);
    if (!pThing)
        return;
    if (pThing == ojIndyPlayer_GetThing())
    {
        ojIndyPlayer_Stop();
        return;
    }
    if (pThing->moveType == SITH_MT_PATH)
        sithTrackThing_Stop(pThing);
    else if (pThing->moveType == SITH_MT_PHYSICS)
        sithPhysics_ResetThingMovement(pThing);
    if (pThing->actor)
        pThing->actor->flags &= ~SITHAI_MODE_MOVING;
}

static void ojIndyVerbs_GetMoveStatus(sithCog* pCog)
{
    const SithThing* pThing = sithCogExec_PopThing(pCog);
    int status = 0;
    if (pThing && pThing == ojIndyPlayer_GetThing())
    {
        status = ojIndyPlayer_GetMoveStatus();
    }
    else if (pThing && pThing->moveType == SITH_MT_PHYSICS)
    {
        const rdVector3* pVelocity = &pThing->physicsParams.vel;
        status = pVelocity->x * pVelocity->x + pVelocity->y * pVelocity->y > 0.0001;
    }
    sithCogExec_PushInt(pCog, status);
}

// ---- how somebody moves ----

static void ojIndyVerbs_PlayKey(sithCog* pCog)
{
    const int bWait = sithCogExec_PopInt(pCog);
    const int flags = sithCogExec_PopInt(pCog);
    const int priority = sithCogExec_PopInt(pCog);
    rdKeyframe* pKey = sithCogExec_PopKeyframe(pCog);
    SithThing* pThing = sithCogExec_PopThing(pCog);
    int track = -1;
    if (pThing && pKey && pThing->renderData.puppet)
    {
        track = sithPuppet_PlayKey(pThing->renderData.puppet, pKey, priority, priority + 2, flags, NULL);
        if (track >= 0 && pThing->moveType == SITH_MT_PATH)
            rdVector_Copy3(&pThing->trackParams.curOrient.scale, &pThing->position);
    }
    sithCogExec_PushInt(pCog, track);
    if (bWait && track >= 0 && pKey->fps > 0.0)
        ojIndyScene_WaitFor(pCog, ojIndyVerbs_Msec(pKey->numFrames / pKey->fps));
}

static void ojIndyVerbs_PlayMode(sithCog* pCog)
{
    const int bWait = sithCogExec_PopInt(pCog);
    const int pose = sithCogExec_PopInt(pCog);
    SithThing* pThing = sithCogExec_PopThing(pCog);
    const int track = pThing ? ojIndyPoses_Play(pThing, pose) : -1;
    sithCogExec_PushInt(pCog, track);
    if (bWait && track >= 0)
        ojIndyScene_WaitFor(pCog, ojIndyPoses_GetLength(pThing, pose));
}

static void ojIndyVerbs_StopMode(sithCog* pCog)
{
    const flex_t fade = sithCogExec_PopFlex(pCog);
    const int pose = sithCogExec_PopInt(pCog);
    SithThing* pThing = sithCogExec_PopThing(pCog);
    if (pThing)
        ojIndyPoses_Stop(pThing, pose, fade);
}

static void ojIndyVerbs_IsModePlaying(sithCog* pCog)
{
    const int pose = sithCogExec_PopInt(pCog);
    const SithThing* pThing = sithCogExec_PopThing(pCog);
    sithCogExec_PushInt(pCog, pThing && ojIndyPoses_IsPlaying(pThing, pose));
}

static void ojIndyVerbs_SetPuppetModeFps(sithCog* pCog)
{
    const flex_t fps = sithCogExec_PopFlex(pCog);
    const int pose = sithCogExec_PopInt(pCog);
    const int hands = sithCogExec_PopInt(pCog);
    const SithThing* pThing = sithCogExec_PopThing(pCog);
    if (pThing)
        ojIndyPoses_SetSpeed(pThing, hands, pose, fps);
}

static void ojIndyVerbs_SetArmedMode(sithCog* pCog)
{
    const int hands = sithCogExec_PopInt(pCog);
    const SithThing* pThing = sithCogExec_PopThing(pCog);
    if (pThing)
        ojIndyPoses_SetHands(pThing, hands);
}

// ---- people who go somewhere by themselves ----

static void ojIndyVerbs_AISetCutsceneMode(sithCog* pCog)
{
    SithThing* pThing = ojIndyVerbs_PopActor(pCog);
    if (!pThing)
        return;
    pThing->actor->flags &= ~(SITHAI_MODE_SLEEPING | SITHAI_MODE_MOVING | SITHAI_MODE_TURNING);
    pThing->actor->flags |= OJ_INDY_ACTOR;
}

static void ojIndyVerbs_AIClearCutsceneMode(sithCog* pCog)
{
    SithThing* pThing = ojIndyVerbs_PopActor(pCog);
    if (pThing)
        pThing->actor->flags &= ~(OJ_INDY_ACTOR | SITHAI_MODE_SLEEPING);
}

static void ojIndyVerbs_AISetSubmode(sithCog* pCog)
{
    const int bits = sithCogExec_PopInt(pCog);
    const SithThing* pThing = ojIndyVerbs_PopActor(pCog);
    if (pThing)
        ojIndyMinds_SetSubmode(pThing, bits, 1);
}

static void ojIndyVerbs_AIClearSubmode(sithCog* pCog)
{
    const int bits = sithCogExec_PopInt(pCog);
    const SithThing* pThing = ojIndyVerbs_PopActor(pCog);
    if (pThing)
        ojIndyMinds_SetSubmode(pThing, bits, 0);
}

static void ojIndyVerbs_AISetMoveSpeed(sithCog* pCog)
{
    const flex_t speed = sithCogExec_PopFlex(pCog);
    SithThing* pThing = ojIndyVerbs_PopActor(pCog);
    if (pThing)
        pThing->actor->moveSpeed = stdMath_Clamp(speed, 0.0, 10.0);
}

static void ojIndyVerbs_Go(sithCog* pCog, SithThing* pThing, const rdVector3* pTo, int bWait)
{
    pThing->actor->movePos = *pTo;
    pThing->actor->flags |= SITHAI_MODE_MOVING;
    if (bWait)
        ojIndyScene_WaitForStop(pCog, pThing);
}

static void ojIndyVerbs_AISetMoveThing(sithCog* pCog)
{
    const int bWait = sithCogExec_PopInt(pCog);
    SithThing* pTo = sithCogExec_PopThing(pCog);
    SithThing* pThing = ojIndyVerbs_PopActor(pCog);
    if (!pThing || !pTo)
        return;
    pThing->actor->pMoveThing = pTo;
    ojIndyVerbs_Go(pCog, pThing, &pTo->position, bWait);
}

static void ojIndyVerbs_AISetMovePos(sithCog* pCog)
{
    const int bWait = sithCogExec_PopInt(pCog);
    const rdVector3 to = ojIndyVerbs_PopVector(pCog);
    SithThing* pThing = ojIndyVerbs_PopActor(pCog);
    if (pThing)
        ojIndyVerbs_Go(pCog, pThing, &to, bWait);
}

static void ojIndyVerbs_AIWaitForStop(sithCog* pCog)
{
    const SithThing* pThing = ojIndyVerbs_PopActor(pCog);
    if (pThing)
        ojIndyScene_WaitForStop(pCog, pThing);
}

static void ojIndyVerbs_AISetLookThing(sithCog* pCog)
{
    const SithThing* pTarget = sithCogExec_PopThing(pCog);
    SithThing* pThing = ojIndyVerbs_PopActor(pCog);
    if (pThing && pTarget)
        ojIndyMotion_TurnTo(pThing, &pTarget->position);
}

static void ojIndyVerbs_AIEnableHeadTracking(sithCog* pCog)
{
    SithThing* pTarget = sithCogExec_PopThing(pCog);
    SithThing* pThing = sithCogExec_PopThing(pCog);
    if (pThing)
        ojIndyMotion_LookAt(pThing, pTarget);
}

static void ojIndyVerbs_AIDisableHeadTracking(sithCog* pCog)
{
    SithThing* pThing = sithCogExec_PopThing(pCog);
    if (pThing)
        ojIndyMotion_LookAt(pThing, NULL);
}

static void ojIndyVerbs_AIEnableBodyTracking(sithCog* pCog)
{
    SithThing* pTarget = sithCogExec_PopThing(pCog);
    SithThing* pThing = sithCogExec_PopThing(pCog);
    if (pThing)
        ojIndyMotion_Face(pThing, pTarget);
}

static void ojIndyVerbs_AIDisableBodyTracking(sithCog* pCog)
{
    SithThing* pThing = sithCogExec_PopThing(pCog);
    if (pThing)
        ojIndyMotion_Face(pThing, NULL);
}

static void ojIndyVerbs_SetActorHeadPYR(sithCog* pCog)
{
    // Only ever used to let somebody look straight ahead.
    ojIndyVerbs_PopVector(pCog);
    ojIndyVerbs_AIDisableHeadTracking(pCog);
}

// ---- sounds ----

// What goes on for ever is wanted after a skipped scene too.
static int ojIndyVerbs_IsHeard(int flags)
{
    return !ojIndyScene_IsSilent() || (flags & SITHSOUNDFLAG_LOOP);
}

static void ojIndyVerbs_PlaySoundLocal(sithCog* pCog)
{
    const int bWait = sithCogExec_PopInt(pCog);
    const int flags = sithCogExec_PopInt(pCog);
    const flex_t pan = stdMath_Clamp(sithCogExec_PopFlex(pCog), -1.0, 1.0);
    const flex_t volume = stdMath_Clamp(sithCogExec_PopFlex(pCog), 0.0, 1.5);
    sithSound* pSound = sithCogExec_PopSound(pCog);
    sithPlayingSound* pPlaying = NULL;
    if (!pSound)
    {
        sithCogExec_PushInt(pCog, -1);
        return;
    }
    if (ojIndyVerbs_IsHeard(flags))
        pPlaying = sithSoundMixer_PlaySound(pSound, volume, pan, flags & ~(SITHSOUNDFLAG_FOLLOWSTHING | SITHSOUNDFLAG_ABSOLUTE));
    const int number = ojIndyScene_NoteSound(pSound, pPlaying);
    sithCogExec_PushInt(pCog, number);
    if (bWait)
        ojIndyScene_WaitFor(pCog, ojIndyScene_GetSoundRest(number));
}

// Scripts count these in meters, ten to a unit. Less than none is the usual distance.
static flex_t ojIndyVerbs_PopDistance(sithCog* pCog, flex_t usual)
{
    const flex_t meters = sithCogExec_PopFlex(pCog);
    return meters >= 0.0 ? meters * 0.1 : usual;
}

// The engine's own ones, but others can wait for their end and nobody hears them in a scene that is skipped.
static void ojIndyVerbs_PlaySoundAt(sithCog* pCog, int bThing)
{
    const int flags = sithCogExec_PopInt(pCog);
    flex_t most = ojIndyVerbs_PopDistance(pCog, 2.5);
    const flex_t least = ojIndyVerbs_PopDistance(pCog, 0.5);
    const flex_t volume = stdMath_Clamp(sithCogExec_PopFlex(pCog), 0.0, 1.5);
    SithThing* pThing = bThing ? sithCogExec_PopThing(pCog) : NULL;
    rdVector3 position = {0};
    if (!bThing)
        position = ojIndyVerbs_PopVector(pCog);
    else if (pThing)
        position = pThing->position;
    sithSound* pSound = sithCogExec_PopSound(pCog);
    sithPlayingSound* pPlaying = NULL;
    if (!pSound)
    {
        sithCogExec_PushInt(pCog, -1);
        return;
    }
    if (most < least)
        most = least;
    if (!ojIndyVerbs_IsHeard(flags))
        pPlaying = NULL;
    else if (bThing && !pThing)
        pPlaying = sithSoundMixer_PlaySound(pSound, volume, 0.0, flags & ~(SITHSOUNDFLAG_FOLLOWSTHING | SITHSOUNDFLAG_ABSOLUTE));
    else if (pThing && (flags & SITHSOUNDFLAG_FOLLOWSTHING))
        pPlaying = sithSoundMixer_PlaySoundThing(pSound, pThing, volume, least, most, flags & ~SITHSOUNDFLAG_ABSOLUTE);
    else
        pPlaying = sithSoundMixer_PlaySoundPos(pSound, &position, pThing ? pThing->sector : NULL, volume, least, most, flags | SITHSOUNDFLAG_ABSOLUTE);
    sithCogExec_PushInt(pCog, ojIndyScene_NoteSound(pSound, pPlaying));
}

static void ojIndyVerbs_PlaySoundThing(sithCog* pCog)
{
    ojIndyVerbs_PlaySoundAt(pCog, 1);
}

static void ojIndyVerbs_PlaySoundPos(sithCog* pCog)
{
    ojIndyVerbs_PlaySoundAt(pCog, 0);
}

static void ojIndyVerbs_PlayVoice(sithCog* pCog)
{
    const int bWait = sithCogExec_PopInt(pCog);
    const flex_t volume = sithCogExec_PopFlex(pCog);
    sithSound* pSound = sithCogExec_PopSound(pCog);
    SithThing* pThing = sithCogExec_PopThing(pCog);
    if (!pSound || !pThing)
    {
        sithCogExec_PushInt(pCog, -1);
        return;
    }
    const int number = ojIndyScene_Say(pThing, pSound, volume);
    sithCogExec_PushInt(pCog, number);
    if (bWait)
        ojIndyScene_WaitFor(pCog, ojIndyScene_GetSoundRest(number));
}

static void ojIndyVerbs_WaitForSound(sithCog* pCog)
{
    ojIndyScene_WaitFor(pCog, ojIndyScene_GetSoundRest(sithCogExec_PopInt(pCog)));
}

// ---- hints ----

#define OJ_INDY_HINTS (256)
static ojIndyRef ojIndyVerbs_aSolved[OJ_INDY_HINTS];

static int ojIndyVerbs_IsSolved(const SithThing* pHint)
{
    for (int i = 0; i < OJ_INDY_HINTS; i++)
    {
        if (ojIndyThings_Recall(ojIndyVerbs_aSolved[i]) == pHint)
            return 1;
    }
    return 0;
}

static void ojIndyVerbs_SetHintSolved(sithCog* pCog)
{
    const SithThing* pHint = sithCogExec_PopThing(pCog);
    for (int i = 0; pHint && !ojIndyVerbs_IsSolved(pHint) && i < OJ_INDY_HINTS; i++)
    {
        if (!ojIndyVerbs_aSolved[i].place)
            ojIndyVerbs_aSolved[i] = ojIndyThings_Remember(pHint);
    }
}

static void ojIndyVerbs_GetHintSolved(sithCog* pCog)
{
    const SithThing* pHint = sithCogExec_PopThing(pCog);
    sithCogExec_PushInt(pCog, pHint && ojIndyVerbs_IsSolved(pHint));
}

// ---- weapons, which nobody can draw yet ----

static void ojIndyVerbs_ActivateWeapon(sithCog* pCog)
{
    const flex_t wait = sithCogExec_PopFlex(pCog);
    SithThing* pThing = sithCogExec_PopThing(pCog);
    if (pThing && wait >= 0.0)
        sithWeapon_ActivateWeapon(pThing, pCog, wait, 0);
}

static void ojIndyVerbs_DeactivateWeapon(sithCog* pCog)
{
    SithThing* pThing = sithCogExec_PopThing(pCog);
    sithCogExec_PushFlex(pCog, pThing ? sithWeapon_DeactivateWeapon(pThing, pCog, 0) : -1.0);
}

static void ojIndyVerbs_GetLastPistol(sithCog* pCog)
{
    enum { REVOLVER = 3 };
    sithCogExec_PopInt(pCog);
    sithCogExec_PushInt(pCog, REVOLVER);
}

static void ojIndyVerbs_GetLastRifle(sithCog* pCog)
{
    sithCogExec_PopInt(pCog);
    sithCogExec_PushInt(pCog, -1);
}

static void ojIndyVerbs_EndLevel(sithCog* pCog)
{
    ojIndyGame_EndLevel();
}

// ---- all of them ----

static const struct { const char* pName; cogSymbolFunc_t pFunction; } ojIndyVerbs_aAll[] = {
    {"randbetween", ojIndyVerbs_RandBetween},
    {"getcogbyindex", ojIndyVerbs_GetCogByIndex},
    {"islevelname", ojIndyVerbs_IsLevelName},

    {"startcutscene", ojIndyVerbs_StartCutscene},
    {"endcutscene", ojIndyVerbs_EndCutscene},
    {"getcutscenemode", ojIndyVerbs_GetCutsceneMode},
    {"makemestop", ojIndyVerbs_MakeMeStop},
    {"setcamerafocus", ojIndyVerbs_SetCameraFocus},
    {"setcamerasecondaryfocus", ojIndyVerbs_SetCameraSecondaryFocus},
    {"setcurrentcamera", ojIndyVerbs_SetCurrentCamera},
    {"getcurrentcamera", ojIndyVerbs_GetCurrentCamera},
    {"setcameraposinterp", ojIndyVerbs_SetCameraPosInterp},
    {"setcameralookinterp", ojIndyVerbs_SetCameraLookInterp},
    {"setcamerainterpspeed", ojIndyVerbs_SetCameraInterpSpeed},
    {"setcameraposition", ojIndyVerbs_SetCameraPosition},
    {"setcamerafov", ojIndyVerbs_SetCameraFov},
    {"resetcamerafov", ojIndyVerbs_ResetCameraFov},
    {"getcamerafov", ojIndyVerbs_GetCameraFov},
    {"setextcamoffset", ojIndyVerbs_SetExtCamOffset},
    {"setextcamlookoffset", ojIndyVerbs_SetExtCamLookOffset},
    {"setextcamoffsettothing", ojIndyVerbs_SetExtCamOffsetToThing},
    {"setextcamlookoffsettothing", ojIndyVerbs_SetExtCamLookOffsetToThing},
    {"restoreextcam", ojIndyVerbs_RestoreExtCam},

    {"setthingalpha", ojIndyVerbs_SetThingAlpha},
    {"getthingalpha", ojIndyVerbs_GetThingAlpha},
    {"thingfadeanim", ojIndyVerbs_ThingFadeAnim},
    {"animatespritesize", ojIndyVerbs_AnimateSpriteSize},
    {"setthinglight", ojIndyVerbs_SetThingLight},
    {"thinglightanim", ojIndyVerbs_ThingLightAnim},
    {"isthingmodelname", ojIndyVerbs_IsThingModelName},
    {"getmeshbyname", ojIndyVerbs_GetMeshByName},
    {"getnodebyname", ojIndyVerbs_GetNodeByName},
    {"getthingjointpos", ojIndyVerbs_GetThingJointPos},
    {"setthingmesh", ojIndyVerbs_SetThingMesh},
    {"restorethingmesh", ojIndyVerbs_RestoreThingMesh},
    {"setthingvoiceheads", ojIndyVerbs_SetThingVoiceHeads},

    {"loadholstermodel", ojIndyVerbs_LoadHolsterModel},
    {"setholstermodel", ojIndyVerbs_SetHolsterModel},
    {"resetholstermodel", ojIndyVerbs_ResetHolsterModel},
    {"copyplayerholsters", ojIndyVerbs_CopyPlayerHolsters},
    {"attachthingtothingmesh", ojIndyVerbs_AttachThingToThingMesh},
    {"detachthingmesh", ojIndyVerbs_DetachThingMesh},

    {"teleportthing", ojIndyVerbs_TeleportThing},
    {"copyorientandpos", ojIndyVerbs_CopyOrientAndPos},
    {"movethingtopos", ojIndyVerbs_MoveThingToPos},
    {"rotate", ojIndyVerbs_Rotate},
    {"setthingmaxrotvel", ojIndyVerbs_SetThingMaxRotVel},
    {"getthingmaxrotvel", ojIndyVerbs_GetThingMaxRotVel},
    {"resetthing", ojIndyVerbs_ResetThing},
    {"stopthing", ojIndyVerbs_StopThing},
    {"getmovestatus", ojIndyVerbs_GetMoveStatus},

    {"playkey", ojIndyVerbs_PlayKey},
    {"playmode", ojIndyVerbs_PlayMode},
    {"stopmode", ojIndyVerbs_StopMode},
    {"ismodeplaying", ojIndyVerbs_IsModePlaying},
    {"setpuppetmodefps", ojIndyVerbs_SetPuppetModeFps},
    {"setarmedmode", ojIndyVerbs_SetArmedMode},

    {"aisetcutscenemode", ojIndyVerbs_AISetCutsceneMode},
    {"aiclearcutscenemode", ojIndyVerbs_AIClearCutsceneMode},
    {"aisetmovespeed", ojIndyVerbs_AISetMoveSpeed},
    {"aisetmovething", ojIndyVerbs_AISetMoveThing},
    {"aisetmovepos", ojIndyVerbs_AISetMovePos},
    {"aiwaitforstop", ojIndyVerbs_AIWaitForStop},
    {"aisetlookthing", ojIndyVerbs_AISetLookThing},
    {"aienableheadtracking", ojIndyVerbs_AIEnableHeadTracking},
    {"aidisableheadtracking", ojIndyVerbs_AIDisableHeadTracking},
    {"aienablebodytracking", ojIndyVerbs_AIEnableBodyTracking},
    {"aidisablebodytracking", ojIndyVerbs_AIDisableBodyTracking},
    {"setactorheadpyr", ojIndyVerbs_SetActorHeadPYR},
    {"aisetsubmode", ojIndyVerbs_AISetSubmode},
    {"aiclearsubmode", ojIndyVerbs_AIClearSubmode},

    {"playsoundlocal", ojIndyVerbs_PlaySoundLocal},
    {"playsoundthing", ojIndyVerbs_PlaySoundThing},
    {"playsoundpos", ojIndyVerbs_PlaySoundPos},
    {"playvoice", ojIndyVerbs_PlayVoice},
    {"waitforsound", ojIndyVerbs_WaitForSound},
    {"playvoicemode", ojIndyVerbs_Nothing2},
    {"setvoiceheadheight", ojIndyVerbs_Nothing5}, // which face goes with which loudness, see ojIndyAudio_GetLoudness
    {"setvoiceparams", ojIndyVerbs_Nothing2},

    {"sethintsolved", ojIndyVerbs_SetHintSolved},
    {"gethintsolved", ojIndyVerbs_GetHintSolved},

    // Nobody can draw a weapon or use a part of the machine yet, and there is no list of what Indy carries to look at.
    {"activateweapon", ojIndyVerbs_ActivateWeapon},
    {"deactivateweapon", ojIndyVerbs_DeactivateWeapon},
    {"deactivatecurweapon", ojIndyVerbs_Nothing1},
    {"deselectweapon", ojIndyVerbs_Nothing1},
    {"deselectweaponwait", ojIndyVerbs_Nothing1},
    {"selectweaponwait", ojIndyVerbs_Nothing2},
    {"setweaponmodel", ojIndyVerbs_Nothing2},
    {"resetweaponmodel", ojIndyVerbs_Nothing1},
    {"setaimwait", ojIndyVerbs_Nothing2},
    {"isaiming", ojIndyVerbs_False1},
    {"getlastpistol", ojIndyVerbs_GetLastPistol},
    {"getlastrifle", ojIndyVerbs_GetLastRifle},
    {"impstartfiring", ojIndyVerbs_Nothing1},
    {"impendfiring", ojIndyVerbs_Nothing1},
    {"startinvisibility", ojIndyVerbs_Nothing},
    {"endinvisibility", ojIndyVerbs_Nothing},
    {"isinvisible", ojIndyVerbs_False},
    {"startjewelflying", ojIndyVerbs_Nothing},
    {"setwhipelectric", ojIndyVerbs_Nothing1},
    {"makefairydust", ojIndyVerbs_Nothing2},
    {"makefairydustdeluxe", ojIndyVerbs_Nothing2},
    {"enableinterface", ojIndyVerbs_Nothing1},
    {"getcuritem", ojIndyVerbs_False1},
    {"jonesinvitemchanged", ojIndyVerbs_Nothing1},
    {"setinvdisabled", ojIndyVerbs_Nothing3},
    {"setswimminginventory", ojIndyVerbs_Nothing2},

    {"jonesendlevel", ojIndyVerbs_EndLevel},
};

void ojIndyVerbs_Register(void)
{
    char name[64];
    for (int i = 0; i < (int)(sizeof(ojIndyVerbs_aAll) / sizeof(ojIndyVerbs_aAll[0])); i++)
    {
        stdString_SafeStrCopy(name, ojIndyVerbs_aAll[i].pName, sizeof(name));
        SithCogSymbol* pSymbol = sithCogParse_GetSymbol(sithCog_g_pSymbolTable, name);
        if (pSymbol)
        {
            pSymbol->val.type = SITHCOG_VALUE_POINTER;
            pSymbol->val.dataAsFunc = ojIndyVerbs_aAll[i].pFunction;
        }
        else
        {
            sithCog_RegisterFunction(sithCog_g_pSymbolTable, ojIndyVerbs_aAll[i].pFunction, name);
        }
    }
}

// ---- what Indy can carry ----

static sithCog* ojIndyVerbs_FindSharedCog(const char* pScript)
{
    SithWorld* pShared = sithWorld_g_pStaticWorld;
    for (int i = 0; pShared && i < (int)pShared->numCogs; i++)
    {
        if (!__strcmpi(pShared->aCogs[i].pScript->aName, pScript))
            return &pShared->aCogs[i];
    }
    return NULL;
}

void ojIndyVerbs_AddItems(void)
{
    if (!stdConffile_Open("misc\\items.dat"))
        return;
    while (stdConffile_ReadArgs())
    {
        const StdConffileArg* aArgs = stdConffile_g_entry.aArgs;
        int flags = 0;
        if (stdConffile_g_entry.numArgs < 5u || !_strcmp(aArgs[0].value, "end"))
            continue;
        const int bin = _atoi(aArgs[1].value);
        if (bin < 0 || bin >= SITHBIN_NUMBINS)
            continue;
        _sscanf(aArgs[4].value, "%x", &flags);
        sithCog* pCog = NULL;
        for (unsigned int i = 5; i < stdConffile_g_entry.numArgs; i++)
        {
            if (!_strcmp(aArgs[i].key, "cog"))
                pCog = ojIndyVerbs_FindSharedCog(aArgs[i].value);
        }
        sithInventory_RegisterType(bin, pCog, aArgs[0].value, _atof(aArgs[2].value), _atof(aArgs[3].value), flags);
    }
    stdConffile_Close();
}

void ojIndyVerbs_Close(void)
{
    _memset(ojIndyVerbs_apHolsters, 0, sizeof(ojIndyVerbs_apHolsters));
    _memset(ojIndyVerbs_aSolved, 0, sizeof(ojIndyVerbs_aSolved));
}
