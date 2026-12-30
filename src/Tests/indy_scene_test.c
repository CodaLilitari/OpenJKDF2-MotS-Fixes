/* What goes on in an Infernal Machine level while its scripts run, see run_indy_world_test.py: objects that glide, fade
 * and turn, cameras, people who look, wait, slide and talk, what they wear, and animals. The files of src/Indy are the
 * real ones, and so is the engine's reader of text files. The rest has stand-ins that note what they are asked.
 */
#include "Indy/indyAudio.h"
#include "Indy/indyGround.h"
#include "Indy/indyMeshes.h"
#include "Indy/indyMinds.h"
#include "Indy/indyMotion.h"
#include "Indy/indyPlayer.h"
#include "Indy/indyPoses.h"
#include "Indy/indyScene.h"
#include "Indy/indyThings.h"
#include "AI/sithAI.h"
#include "AI/sithAICmd.h"
#include "Devices/sithSoundMixer.h"
#include "Engine/rdPuppet.h"
#include "Engine/sithCollision.h"
#include "Engine/sithPuppet.h"
#include "General/stdHashtbl.h"
#include "Gameplay/sithTime.h"
#include "Primitives/rdMatrix.h"
#include "Primitives/rdVector.h"
#include "World/sithThing.h"
#include "World/sithWorld.h"
#include "stdPlatform.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
#define NEAR(a, b) (fabs((double)(a) - (double)(b)) < 0.0005)
#define STEP (1.0 / 150.0)

// ---- stand-ins for the rest of the engine ----

int32_t Main_bIndy = 1;
rdMesh* (*rdModel3_pfGetMesh)(const rdThing* pThing, int mesh, rdMesh* pOwn);

void* _memset(void* p, int value, size_t size) { return memset(p, value, size); }
void* _memcpy(void* to, const void* from, size_t size) { return memcpy(to, from, size); }
int _strcmp(const char* a, const char* b) { return strcmp(a, b); }
int __strcmpi(const char* a, const char* b) { return strcasecmp(a, b); }
char __tolower(char c) { return (char)tolower((unsigned char)c); }
char* _strncpy(char* to, const char* from, size_t size) { return strncpy(to, from, size); }
int _strlen(const char* s) { return (int)strlen(s); }
char* _strtok(char* s, const char* pEnds) { return strtok(s, pEnds); }
char* _strchr(char* s, char c) { return strchr(s, c); }
int _atoi(const char* s) { return atoi(s); }
int _sscanf(const char* s, const char* pFormat, ...)
{
    va_list args;
    va_start(args, pFormat);
    const int count = vsscanf(s, pFormat, args);
    va_end(args);
    return count;
}
int _memcmp(const void* a, const void* b, size_t size) { return memcmp(a, b, size); }
char* _strcpy(char* to, const char* from) { return strcpy(to, from); }
void stdPlatform_Memcpy32(void* to, const void* from, uint32_t size) { memcpy(to, from, size); }
int stdPlatform_Printf(const char* pFormat, ...) { return 0; }

static SithWorld world;
static SithThing aThings[640];
static SithSector aSectors[2];

ojIndyRef ojIndyThings_Remember(const SithThing* pThing)
{
    ojIndyRef ref = {pThing ? pThing->idx + 1 : 0, pThing ? pThing->signature : 0};
    return ref;
}
SithThing* ojIndyThings_Recall(ojIndyRef ref)
{
    SithThing* pThing = ref.place ? &aThings[ref.place - 1] : NULL;
    return pThing && pThing->type && pThing->signature == ref.signature ? pThing : NULL;
}

static SithThing* pIndy;
static int bStill, offsets;
SithThing* ojIndyPlayer_GetThing(void) { return pIndy; }
int ojIndyPlayer_IsStill(void) { return bStill; }
void ojIndyPlayer_ResetCameraOffset(void) { ++offsets; }

/* The level's rooms: one up to x = 5 and one beyond it. */
SithSector* sithCollision_FindSectorInRadius(SithSector* pSector, const rdVector3* pFrom, rdVector3* pTo, flex_t radius) { return &aSectors[pTo->x > 5.0]; }
void sithThing_SetSector(SithThing* pThing, SithSector* pSector, int bNotify) { CHECK(bNotify); pThing->sector = pSector; }
int sithThing_DetachThing(SithThing* pThing) { pThing->attach_flags = 0; return 1; }

static sithPlayingSound aPlaying[SITH_MIXER_NUMPLAYINGSOUNDS];
static int stopped;
sithPlayingSound* sithSoundMixer_GetSoundFromIdx(int i) { return &aPlaying[i]; }
void sithSoundMixer_StopSound(sithPlayingSound* p) { p->sound = NULL; ++stopped; }
sithPlayingSound* sithSoundMixer_PlaySound(sithSound* pSound, flex_t volume, flex_t pan, int flags)
{
    aPlaying[3].sound = pSound;
    aPlaying[3].refid = 77;
    return &aPlaying[3];
}
uint8_t* ojIndyAudio_GetLoudness(const sithSound* pSound, int msec, int* pCount)
{
    uint8_t* p = malloc(3);
    CHECK(msec == 80);
    p[0] = 1; p[1] = 3; p[2] = 0;
    *pCount = 3;
    return p;
}

static int built;
void rdPuppet_BuildJointMatrices(rdThing* pShown, rdMatrix34* pPlace)
{
    ++built;
    for (int i = 0; i < 3; i++)
    {
        rdMatrix_Copy34(&pShown->paJointMatrices[i], pPlace);
        pShown->paJointMatrices[i].scale.z += i;
    }
}

/* Animations by their names. */
static rdKeyframe aKeys[6];
void* stdHashtbl_Find(tHashTable* pTable, const char* pName)
{
    for (int i = 0; i < 6; i++)
        if (!strcmp(aKeys[i].name, pName)) return &aKeys[i];
    return NULL;
}
static int played[4]; // lower and upper priority, flags and how often
int sithPuppet_PlayKey(rdPuppet* pPuppet, rdKeyframe* pKey, int low, int high, int flags, rdPuppetTrackCallback_t pfDone)
{
    pPuppet->aTracks[1].status = 1;
    pPuppet->aTracks[1].keyframe = pKey;
    played[0] = low; played[1] = high; played[2] = flags; played[3]++;
    return 1;
}
int sithPuppet_StopKey(rdPuppet* pPuppet, int track, flex_t fade) { pPuppet->aTracks[track].status = 0; return 1; }

/* A text file that is only here. */
static const char* pText;
static HostServices services;
static void* test_alloc(uint32_t size) { return calloc(1, size); }
static stdFile_t test_open(const char* pPath, const char* pMode) { return !strcmp(pPath, "misc\\pup\\indy.pup") ? (stdFile_t)&pText : 0; }
static int test_close(stdFile_t file) { return 0; }
static const char* test_line(stdFile_t file, char* pOut, size_t size)
{
    if (!*pText) return NULL;
    size_t length = strcspn(pText, "\n") + 1;
    CHECK(length < size);
    memcpy(pOut, pText, length);
    pOut[length] = 0;
    pText += length;
    return pOut;
}

/* The engine's instincts note what they get. */
SithAIControlBlock sithAI_actors[SITHAI_MAX_ACTORS];
static SithAIInstinct got;
static int instincts;
static struct { const char* pName; sithAICommandFunc_t pfDo; } aInstincts[4];
void sithAI_RegisterInstinct(const char* pName, sithAICommandFunc_t pfDo, int allowed, int disallowed, int events)
{
    CHECK(instincts < 4);
    aInstincts[instincts].pName = pName;
    aInstincts[instincts++].pfDo = pfDo;
}
static int sees;
void sithAI_sub_4EAF40(SithAIControlBlock* pMind) { pMind->field_238 = sees; }
void sithAI_SetLookFrame(SithAIControlBlock* pMind, rdVector3* pPos) { pMind->goalLVec = *pPos; }
int sithAICmd_Follow(SithAIControlBlock* pMind, SithAIInstinct* p, SithAIInstinctState* pState, int event, intptr_t object) { got = *p; pState->nextUpdate = 1; return 1; }
int sithAICmd_Retreat(SithAIControlBlock* pMind, SithAIInstinct* p, SithAIInstinctState* pState, int event, SithThing* pThing) { got = *p; return 2; }
int sithAICmd_Talk(SithAIControlBlock* pMind, SithAIInstinct* p, SithAIInstinctState* pState, int event, void* pThing) { got = *p; return 3; }

/* What is under somebody's feet or in front of him. */
static SithCollision hit;
static SithSurface floor_;
static int hits;
flex_t sithCollision_SearchForCollisions(SithSector* pSector, SithThing* pThing, const rdVector3* pFrom, const rdVector3* pWay, flex_t distance, flex_t radius, int flags)
{
    hits = pWay->z < 0.0;
    return hits;
}
SithCollision* sithCollision_PopStack(void) { return hits-- > 0 ? &hit : NULL; }
void sithCollision_DecreaseStackLevel(void) {}

// ---- checks ----

static SithThing* place(int i, double x, double y, double z)
{
    static int next = 1;
    SithThing* p = &aThings[i];
    memset(p, 0, sizeof(*p));
    p->idx = i;
    p->signature = next++;
    p->type = SITH_THING_COG;
    p->sector = &aSectors[0];
    rdVector_Set3(&p->position, x, y, z);
    rdMatrix_Identity34(&p->orient);
    return p;
}

static SithThing* person(int i, double x, double y, double z)
{
    SithThing* p = place(i, x, y, z);
    p->type = SITH_THING_ACTOR;
    p->moveType = SITH_MT_PHYSICS;
    p->physicsParams.maxRotationVelocity = 100.0;
    return p;
}

static int isUpright(const SithThing* p)
{
    const rdMatrix34* m = &p->orient;
    return NEAR(m->uvec.x, 0.0) && NEAR(m->uvec.y, 0.0) && NEAR(m->uvec.z, 1.0) && NEAR(m->lvec.z, 0.0) && NEAR(m->rvec.z, 0.0)
           && NEAR(rdVector_Len3(&m->lvec), 1.0) && NEAR(rdVector_Dot3(&m->lvec, &m->rvec), 0.0);
}

static void motions(void)
{
    const rdVector3 zero = {0.0, 0.0, 0.0}, one = {1.0, 1.0, 1.0}, far = {8.0, 0.0, 2.0}, quarter = {0.0, 90.0, 0.0}, round = {360.0, 0.0, 0.0};
    SithThing* p = place(1, 0.0, 0.0, 0.0);

    // Solid, half and gone
    ojIndyMotion_Start(p, OJ_INDY_MOTION_FADE, &one, &zero, 2.0);
    CHECK(p->fading == 0.0 && ojIndyMotion_IsOn(p, OJ_INDY_MOTION_FADE) && !ojIndyMotion_IsOn(p, OJ_INDY_MOTION_SIZE));
    for (int i = 0; i < 150; i++) ojIndyMotion_Advance(STEP);
    CHECK(NEAR(p->fading, 0.5));
    for (int i = 0; i < 160; i++) ojIndyMotion_Advance(STEP);
    CHECK(p->fading == 1.0 && !ojIndyMotion_IsOn(p, OJ_INDY_MOTION_FADE));
    ojIndyMotion_Start(p, OJ_INDY_MOTION_FADE, &zero, &one, 0.0); // at once
    CHECK(p->fading == 0.0 && !ojIndyMotion_IsOn(p, OJ_INDY_MOTION_FADE));

    // Another room on the way, and a new wish on top of an old one
    p->attach_flags = 1;
    ojIndyMotion_Start(p, OJ_INDY_MOTION_PLACE, &zero, &far, 1.0);
    ojIndyMotion_Advance(0.5);
    CHECK(NEAR(p->position.x, 4.0) && NEAR(p->position.z, 1.0) && p->sector == &aSectors[0] && !p->attach_flags);
    ojIndyMotion_Advance(0.25);
    CHECK(NEAR(p->position.x, 6.0) && p->sector == &aSectors[1]);
    ojIndyMotion_Start(p, OJ_INDY_MOTION_PLACE, &p->position, &zero, 1.0);
    ojIndyMotion_Advance(0.5);
    CHECK(NEAR(p->position.x, 3.0) && p->sector == &aSectors[0]);
    ojIndyMotion_Stop(p, OJ_INDY_MOTION_PLACE);
    ojIndyMotion_Advance(0.5);
    CHECK(NEAR(p->position.x, 3.0));

    // Sizes and lights
    ojIndyMotion_Start(p, OJ_INDY_MOTION_SIZE, &zero, &far, 2.0);
    ojIndyMotion_Start(p, OJ_INDY_MOTION_LIGHT, &zero, &one, 1.0);
    ojIndyMotion_Advance(0.5);
    CHECK(NEAR(p->spriteSize.x, 2.0) && NEAR(p->ownLight.y, 0.5));

    // Many small turns are one large turn, and a whole one ends where it began.
    ojIndyMotion_Start(p, OJ_INDY_MOTION_TURN, &zero, &quarter, 1.0);
    for (int i = 0; i < 151; i++) ojIndyMotion_Advance(STEP);
    CHECK(NEAR(p->orient.lvec.x, -1.0) && NEAR(p->orient.lvec.y, 0.0) && isUpright(p));
    const rdMatrix34 before = p->orient;
    ojIndyMotion_Start(p, OJ_INDY_MOTION_TURN, &zero, &round, 60.0);
    for (int i = 0; i < 60 * 150 + 1; i++) ojIndyMotion_Advance(STEP);
    CHECK(!ojIndyMotion_IsOn(p, OJ_INDY_MOTION_TURN) && NEAR(p->orient.lvec.x, before.lvec.x) && isUpright(p));

    // It goes while something happens to it, and another one takes its place.
    ojIndyMotion_Start(p, OJ_INDY_MOTION_LIGHT, &zero, &one, 1.0);
    p->signature = 9999;
    p->ownLight = zero;
    ojIndyMotion_Advance(0.5);
    CHECK(p->ownLight.x == 0.0 && !ojIndyMotion_IsOn(p, OJ_INDY_MOTION_LIGHT));

    // More than anybody needs
    for (int i = 0; i < 640; i++) ojIndyMotion_Start(place(i, 0.0, 0.0, 0.0), OJ_INDY_MOTION_LIGHT, &zero, &one, 1.0);
    for (int i = 0; i < 640; i++) ojIndyMotion_Face(&aThings[i], &aThings[0]);
    ojIndyMotion_Advance(2.0);
    CHECK(aThings[0].ownLight.x == 1.0 && aThings[639].ownLight.x == 1.0);
    ojIndyMotion_Close();
}

static void looks(void)
{
    SithThing* p = person(1, 0.0, 0.0, 0.0);
    SithThing* pOther = place(2, 5.0, 0.0, 0.0);

    // To the right: a quarter turn at 100 degrees per second
    ojIndyMotion_TurnTo(p, &pOther->position);
    for (int i = 0; i < 75; i++) ojIndyMotion_Advance(STEP);
    CHECK(NEAR(p->orient.lvec.x, sin(50.0 * M_PI / 180.0)) && isUpright(p));
    for (int i = 0; i < 75; i++) ojIndyMotion_Advance(STEP);
    CHECK(NEAR(p->orient.lvec.x, 1.0) && isUpright(p));

    // Somebody who follows another one with his eyes for ten minutes doesn't lean over.
    ojIndyMotion_Face(p, pOther);
    for (int i = 0; i < 90000; i++)
    {
        pOther->position.x = 5.0 * cos(i * 0.003);
        pOther->position.y = 5.0 * sin(i * 0.003);
        ojIndyMotion_Advance(STEP);
    }
    CHECK(isUpright(p) && rdVector_Dot3(&p->orient.lvec, &pOther->position) > 4.9);
    ojIndyMotion_Face(p, NULL);
    const flex_t x = p->orient.lvec.x;
    rdVector_Scale3Acc(&pOther->position, -1.0);
    ojIndyMotion_Advance(1.0);
    CHECK(p->orient.lvec.x == x);

    // Only the head, half of it in the neck, and no farther than it goes
    static SithPuppetClass class;
    static rdHierarchyNode aNodes[3];
    static rdVector3 aTurns[3];
    static rdMatrix34 aPlaces[3];
    static rdModel3 model;
    model.numHNodes = 3;
    model.aHierarchyNodes = aNodes;
    strcpy(aNodes[1].name, "inhand");
    aNodes[1].meshIdx = 4;
    class.aJoints[JOINTTYPE_HEAD] = 1;
    class.aJoints[JOINTTYPE_NECK] = 2;
    p = person(1, 0.0, 0.0, 0.0);
    p->pPuppetClass = &class;
    p->renderData.type = RD_THING_MODEL3;
    p->renderData.model3 = &model;
    p->renderData.hierarchyNodes2 = aTurns;
    p->renderData.paJointMatrices = aPlaces;
    pOther = place(2, -3.0, 3.0, 0.0);
    ojIndyMotion_LookAt(p, pOther);
    ojIndyMotion_Advance(0.1);
    CHECK(NEAR(aTurns[1].y, 9.0) && NEAR(aTurns[2].y, 9.0));
    ojIndyMotion_Advance(5.0);
    CHECK(NEAR(aTurns[1].y, 22.5));
    pOther->position.y = -30.0;
    ojIndyMotion_Advance(5.0);
    CHECK(NEAR(aTurns[1].y, 35.0));
    ojIndyMotion_LookAt(p, NULL); // back again
    ojIndyMotion_Advance(5.0);
    CHECK(aTurns[1].y == 0.0);
    aTurns[1].y = 3.0;
    ojIndyMotion_Advance(5.0);
    CHECK(aTurns[1].y == 3.0); // and nobody holds it there

    // Something hangs from his hand
    SithThing* pLamp = place(3, 0.0, 0.0, 0.0);
    CHECK(ojIndyMeshes_FindJoint(p, "INHAND") == 1 && ojIndyMeshes_Find(p, "inhand") == 4 && ojIndyMeshes_Find(p, "infoot") == -1);
    ojIndyMotion_Hang(pLamp, p, 4);
    rdVector_Set3(&p->position, 1.0, 2.0, 3.0);
    p->sector = &aSectors[1];
    ojIndyMotion_Advance(STEP);
    CHECK(NEAR(pLamp->position.x, 1.0) && NEAR(pLamp->position.z, 4.0) && pLamp->sector == &aSectors[1]);
    ojIndyMotion_Hang(pLamp, NULL, 4);
    p->position.x = 9.0;
    ojIndyMotion_Advance(STEP);
    CHECK(NEAR(pLamp->position.x, 1.0));
    ojIndyMotion_Close();
}

static void cameras(void)
{
    rdVector3 at, pyr;
    SithThing* pEye = place(1, 0.0, 0.0, 0.0);
    SithThing* pTarget = place(2, 0.0, 10.0, 0.0);
    SithThing* pNext = place(3, 4.0, 0.0, 0.0);
    world.numThings = 3;
    ojIndyScene_Open();
    CHECK(ojIndyScene_GetCurrentCamera() == OJ_INDY_CAMERA_BEHIND && ojIndyScene_GetFov() == 90.0 && !ojIndyScene_GetCamera(&at, &pyr));

    // Every camera has its own angle
    ojIndyScene_SetCurrentCamera(7);
    ojIndyScene_SetFocus(-1, pEye);
    CHECK(ojIndyScene_GetCurrentCamera() == OJ_INDY_CAMERA_BEHIND);
    ojIndyScene_SetFocus(2, pEye);
    ojIndyScene_SetSecondaryFocus(2, pTarget);
    ojIndyScene_SetCurrentCamera(2);
    ojIndyScene_SetFov(60.0, 0.0);
    ojIndyScene_SetCurrentCamera(1);
    CHECK(ojIndyScene_GetFov() == 90.0);
    ojIndyScene_SetCurrentCamera(2);
    CHECK(ojIndyScene_GetFov() == 60.0);
    ojIndyScene_SetFov(90.0, 2.0);
    ojIndyScene_Advance(0.5);
    CHECK(NEAR(ojIndyScene_GetFov(), 67.5));
    ojIndyScene_Advance(5.0);
    CHECK(ojIndyScene_GetFov() == 90.0);

    // From one to the other
    CHECK(ojIndyScene_GetCamera(&at, &pyr) == &aSectors[0] && at.y == 0.0 && NEAR(pyr.x, 0.0) && NEAR(pyr.y, 0.0));
    pTarget->position.x = -10.0;
    pTarget->position.z = 1.0;
    ojIndyScene_Advance(STEP);
    CHECK(ojIndyScene_GetCamera(&at, &pyr) && NEAR(pyr.y, 45.0) && NEAR(pyr.x, atan(1.0 / sqrt(200.0)) * 180.0 / M_PI));

    // A glide to another place, which moves in the meantime. What it looks at changes at once.
    ojIndyScene_SetPosInterp(2, 1);
    ojIndyScene_SetInterpSpeed(2, 2.0);
    ojIndyScene_GetCamera(&at, &pyr);
    CHECK(at.x == 0.0);
    ojIndyScene_SetFocus(2, pNext);
    ojIndyScene_Advance(0.5);
    ojIndyScene_GetCamera(&at, &pyr);
    CHECK(NEAR(at.x, 1.0));
    pNext->position.x = 6.0;
    ojIndyScene_Advance(0.5);
    ojIndyScene_GetCamera(&at, &pyr);
    CHECK(NEAR(at.x, 3.0));
    ojIndyScene_Advance(1.5);
    ojIndyScene_GetCamera(&at, &pyr);
    CHECK(NEAR(at.x, 6.0));
    ojIndyScene_SetPosInterp(2, 0);
    ojIndyScene_SetFocus(2, pEye);
    ojIndyScene_GetCamera(&at, &pyr);
    CHECK(at.x == 0.0);
    pEye->type = SITH_THING_FREE; // it stays where that was
    ojIndyScene_Advance(STEP);
    CHECK(ojIndyScene_GetCamera(&at, &pyr) && at.x == 0.0);

    // Along somebody's look
    const rdVector3 turn = {0.0, 30.0, 0.0};
    rdMatrix_BuildRotate34(&pNext->orient, &turn);
    ojIndyScene_SetFocus(0, pNext);
    ojIndyScene_SetCurrentCamera(0);
    CHECK(ojIndyScene_GetCamera(&at, &pyr) && at.x == 6.0 && fabs(pyr.y - 30.0) < 0.1);

    // The scene itself
    pIndy = person(4, 0.0, 0.0, 0.0);
    CHECK(ojIndyScene_GetKind() == -1 && !ojIndyScene_IsLocked());
    ojIndyScene_Start(1);
    CHECK(ojIndyScene_GetKind() == 1 && ojIndyScene_IsLocked());
    offsets = 0;
    ojIndyScene_End();
    CHECK(!ojIndyScene_IsLocked() && offsets == 1);
    pIndy->actorParams.flags |= SITH_AF_CONTROLSDISABLED;
    CHECK(ojIndyScene_IsLocked());
    ojIndyScene_Close();
}

static void waits(void)
{
    static sithCog aCogs[3];
    SithAIControlBlock mind = {0};
    SithThing* p = person(1, 0.0, 0.0, 0.0);
    memset(aCogs, 0, sizeof(aCogs));
    world.aCogs = aCogs;
    world.numCogs = 3;
    world.numThings = 4;
    p->controlType = SITH_CT_AI;
    p->actor = &mind;
    mind.thing = p;
    mind.flags = SITHAI_MODE_MOVING;
    bStill = 0;
    sithTime_g_msecGameTime = 5000;
    ojIndyScene_Open();
    ojIndyScene_WaitFor(&aCogs[0], 500);
    ojIndyScene_WaitForStop(&aCogs[1], p);
    ojIndyScene_WaitForPlayer(&aCogs[2]);
    ojIndyScene_Advance(STEP);
    CHECK(aCogs[0].script_running == 2 && aCogs[0].msecTimerTimeout == 5500);
    CHECK(aCogs[1].script_running == 2 && aCogs[1].msecTimerTimeout >= 0xf0000000u && aCogs[2].msecTimerTimeout >= 0xf0000000u);
    mind.flags = 0;
    ojIndyScene_Advance(STEP);
    CHECK(!aCogs[1].msecTimerTimeout && aCogs[2].msecTimerTimeout && aCogs[0].msecTimerTimeout == 5500);
    bStill = 1;
    ojIndyScene_Advance(STEP);
    CHECK(!aCogs[2].msecTimerTimeout);
    mind.flags = SITHAI_MODE_MOVING; // whoever goes away can't arrive
    ojIndyScene_WaitForStop(&aCogs[1], p);
    p->type = SITH_THING_FREE;
    ojIndyScene_Advance(STEP);
    CHECK(!aCogs[1].msecTimerTimeout);
    world.numCogs = 0;
    ojIndyScene_Close();
}

static void sounds(void)
{
    static sithSound word, wind;
    static rdMesh own;
    static rdModel3 aFaces[2];
    static rdMesh aMouths[2];
    word.sound_len = 240;
    wind.sound_len = 9000;
    SithThing* p = person(1, 0.0, 0.0, 0.0);
    p->renderData.pThing = p;
    for (int i = 0; i < 2; i++) { aFaces[i].numGeos = 1; aFaces[i].aGeos[0].numMeshes = 1; aFaces[i].aGeos[0].aMeshes = &aMouths[i]; }
    rdModel3* const apFaces[4] = {NULL, &aFaces[0], NULL, &aFaces[1]};
    ojIndyScene_Open();
    memset(aPlaying, 0, sizeof(aPlaying));
    sithTime_g_msecGameTime = 1000;

    // The mouth moves with the voice, and is closed after it
    ojIndyMeshes_SetFaces(p, 2, apFaces);
    const int number = ojIndyScene_Say(p, &word, 1.0);
    CHECK(number == 77 && ojIndyScene_GetSoundRest(number) == 240 && !ojIndyScene_GetSoundRest(5));
    ojIndyScene_Advance(STEP);
    CHECK(rdModel3_pfGetMesh(&p->renderData, 2, &own) == &aMouths[0] && rdModel3_pfGetMesh(&p->renderData, 1, &own) == &own);
    sithTime_g_msecGameTime = 1100;
    ojIndyScene_Advance(STEP);
    CHECK(rdModel3_pfGetMesh(&p->renderData, 2, &own) == &aMouths[1] && ojIndyScene_GetSoundRest(number) == 140);
    sithTime_g_msecGameTime = 1300;
    ojIndyScene_Advance(STEP);
    CHECK(rdModel3_pfGetMesh(&p->renderData, 2, &own) == &own && !ojIndyScene_GetSoundRest(number));

    // A scene that is skipped can't be heard, and takes as long as ever. What goes on for ever goes on.
    aPlaying[0].sound = &wind;
    aPlaying[0].flags = SITHSOUNDFLAG_LOOP;
    aPlaying[3].sound = &word;
    stopped = 0;
    ojIndyScene_SetSilent(1);
    CHECK(stopped == 1 && aPlaying[0].sound == &wind && ojIndyScene_IsSilent());
    const int unheard = ojIndyScene_Say(p, &word, 1.0);
    CHECK(!aPlaying[3].sound && unheard != number && ojIndyScene_GetSoundRest(unheard) == 240);
    ojIndyScene_SetSilent(0);
    for (int i = 0; i < 300; i++) ojIndyScene_NoteSound(&wind, NULL); // the oldest ones are forgotten
    CHECK(!ojIndyScene_GetSoundRest(unheard));
    ojIndyScene_Close();
    CHECK(!rdModel3_pfGetMesh);
}

static void clothes(void)
{
    static rdMesh own, aHat[2], aWhip[1], aGun[1];
    static rdModel3 hat, whip, gun;
    SithThing* p = person(1, 0.0, 0.0, 0.0);
    SithThing* pTwin = person(2, 0.0, 0.0, 0.0);
    p->renderData.pThing = p;
    pTwin->renderData.pThing = pTwin;
    hat.numGeos = whip.numGeos = gun.numGeos = 1;
    hat.aGeos[0].numMeshes = 2; hat.aGeos[0].aMeshes = aHat;
    whip.aGeos[0].numMeshes = 1; whip.aGeos[0].aMeshes = aWhip;
    gun.aGeos[0].numMeshes = 1; gun.aGeos[0].aMeshes = aGun;
#define SEEN(who, mesh) rdModel3_pfGetMesh(&(who)->renderData, mesh, &own)
    CHECK(ojIndyMeshes_Wear(p, -1, &hat, 0) == -1 && ojIndyMeshes_Wear(p, 3, NULL, 0) == -1 && !rdModel3_pfGetMesh);
    const int first = ojIndyMeshes_Wear(p, 3, &hat, 0), second = ojIndyMeshes_Wear(p, 3, &hat, 1);
    CHECK(first > 0 && second != first && SEEN(p, 3) == &aHat[1] && SEEN(pTwin, 3) == &own && SEEN(p, 4) == &own);
    ojIndyMeshes_TakeOff(p, second);
    CHECK(SEEN(p, 3) == &aHat[0]);
    ojIndyMeshes_Wear(p, 4, &hat, 9); // it has no such part
    CHECK(SEEN(p, 4) == &own);

    ojIndyMeshes_SetHolster(p, OJ_INDY_HOLSTER_WHIP, 5, &whip);
    ojIndyMeshes_SetHolster(p, OJ_INDY_HOLSTER_PISTOL, 6, &gun);
    ojIndyMeshes_CopyHolsters(p, pTwin);
    CHECK(SEEN(pTwin, 5) == aWhip && SEEN(pTwin, 6) == aGun);
    ojIndyMeshes_SetHolster(p, OJ_INDY_HOLSTER_PISTOL, 6, NULL);
    ojIndyMeshes_CopyHolsters(p, pTwin);
    CHECK(SEEN(pTwin, 5) == aWhip && SEEN(pTwin, 6) == &own);

    pTwin->signature = 12345; // he is gone, and this is another one
    CHECK(SEEN(pTwin, 5) == &own);
    ojIndyMeshes_TakeOff(p, OJ_INDY_ALL_MESHES);
    CHECK(SEEN(p, 3) == &own && SEEN(p, 5) == aWhip);
    for (int i = 0; i < 700; i++) ojIndyMeshes_Wear(p, 3, &hat, i & 1);
    CHECK(SEEN(p, 3) == &aHat[1]);
    ojIndyMeshes_Close();
    CHECK(!rdModel3_pfGetMesh);
}

static void poses(void)
{
    static const char* const aNames[] = {"in_stand.key", "in_walk.key", "in_swim.key", "in_gun_stand.key", "in_slide_f.key", "in_slide_b.key"};
    static SithPuppetClass class, other;
    static rdPuppet puppet;
    services.alloc = test_alloc;
    services.free = free;
    services.fileOpen = test_open;
    services.fileClose = test_close;
    services.fileGets = test_line;
    std_g_pHS = pSithHS = &services;
    for (int i = 0; i < 6; i++) { strcpy(aKeys[i].name, aNames[i]); aKeys[i].numFrames = 30; aKeys[i].fps = 15.0; }
    const char* const pFile =
        "# somebody\n"
        "mode=0\n"
        "stand          IN_STAND.key       0x20  1 2\n"
        "walk           in_walk.key        0x0   3 4\n"
        "slidedownfwd   in_slide_f.key     0x1   5 5\n"
        "slidedownback  in_slide_b.key     0x1   5 5\n"
        "somersault     in_walk.key        0x0   3 4\n"
        "\n"
        "mode=1 basedon=0\n"
        "stand          in_gun_stand.key   0x20  1 2\n"
        "slidedownfwd   none               0x0   0 0\n"
        "mode=8\n"
        "walk           in_swim.key        0x0   3 4\n"
        "mode=99\n"
        "walk           in_swim.key        0x0   3 4\n"
        "joints\n"
        "head=3\n"
        "end\n";
    pText = pFile;
    ojIndyPoses_Add(&class, "indy.pup");
    pText = pFile;
    ojIndyPoses_Add(&class, "indy.pup"); // once is enough
    CHECK(pText == pFile);
    ojIndyPoses_Add(&other, "nobody.pup");

    SithThing* p = person(1, 0.0, 0.0, 0.0);
    p->pPuppetClass = &class;
    CHECK(ojIndyPoses_Play(p, 1) == -1); // nothing that could move
    p->renderData.puppet = &puppet;
    CHECK(ojIndyPoses_Play(p, 1) == 1 && puppet.aTracks[1].keyframe == &aKeys[0] && played[0] == 1 && played[1] == 2 && played[2] == 0x20);
    CHECK(ojIndyPoses_IsPlaying(p, 1) && !ojIndyPoses_IsPlaying(p, OJ_INDY_POSE_WALK) && ojIndyPoses_GetLength(p, 1) == 2000);
    CHECK(ojIndyPoses_Play(p, 20) == -1 && ojIndyPoses_Play(p, -1) == -1 && ojIndyPoses_Play(p, 84) == -1);
    ojIndyPoses_Stop(p, 1, 0.1);
    CHECK(!ojIndyPoses_IsPlaying(p, 1));

    // What he holds, and the water
    ojIndyPoses_SetHands(p, 1);
    CHECK(ojIndyPoses_Play(p, 1) == 1 && puppet.aTracks[1].keyframe == &aKeys[3]);
    CHECK(ojIndyPoses_Play(p, OJ_INDY_POSE_WALK) == 1 && puppet.aTracks[1].keyframe == &aKeys[1]); // as with empty hands
    CHECK(ojIndyPoses_Play(p, OJ_INDY_POSE_SLIDE_AHEAD) == -1); // `none`
    ojIndyPoses_SetHands(p, 0);
    p->flags |= SITH_TF_WATER;
    CHECK(ojIndyPoses_Play(p, OJ_INDY_POSE_WALK) == 1 && puppet.aTracks[1].keyframe == &aKeys[2]);
    p->flags &= ~SITH_TF_WATER;
    ojIndyPoses_SetSpeed(p, 0, OJ_INDY_POSE_WALK, 30.0);
    CHECK(ojIndyPoses_GetLength(p, OJ_INDY_POSE_WALK) == 1000);
}

/* Three to four can be walked on, and the next steeper one that a level has can't. */
static void slopes(void)
{
    SithThing* p = person(1, 0.0, 0.0, 0.0);
    static rdPuppet puppet;
    rdVector3 down, uphill = {1.0, 0.0, 0.0}, downhill = {-1.0, 0.0, 0.0};
    p->pPuppetClass = NULL;
    floor_.flags = SITH_SURFACE_FLOOR;
    rdVector_Set3(&floor_.surfaceInfo.face.normal, -0.6, 0.0, 0.8);
    p->attach_flags = SITH_ATTACH_SURFACE;
    p->attachedSurface = &floor_;
    p->physicsParams.height = 0.09;
    hit.type = SITHCOLLISION_WORLD;
    hit.distance = 0.05;
    hit.surface = &floor_;
    CHECK(!ojIndyGround_IsSteep(p, &down) && !ojIndyGround_IsSteepAhead(p, &uphill));
    rdVector_Set3(&floor_.surfaceInfo.face.normal, -sin(40.9 * M_PI / 180.0), 0.0, cos(40.9 * M_PI / 180.0));
    CHECK(ojIndyGround_IsSteep(p, &down) && NEAR(down.x, -cos(40.9 * M_PI / 180.0)) && NEAR(down.z, -sin(40.9 * M_PI / 180.0)));
    CHECK(ojIndyGround_IsSteepAhead(p, &uphill) && !ojIndyGround_IsSteepAhead(p, &downhill));

    // An animal has no pose for it and goes on. Indy slides, as fast as the game's own, facing up or down.
    rdVector_Set3(&p->physicsParams.vel, 0.3, 0.1, 0.0);
    ojIndyGround_Slide(p, STEP);
    CHECK(p->physicsParams.vel.x == 0.3f && p->physicsParams.deltaVelocity.x == 0.0);
    p = person(1, 0.0, 0.0, 0.0);
    p->attach_flags = SITH_ATTACH_SURFACE;
    p->attachedSurface = &floor_;
    static SithPuppetClass class;
    static const char slides[] = "mode=0\nslidedownfwd in_slide_f.key 0x1 5 5\nslidedownback in_slide_b.key 0x1 5 5\njoints\n";
    pText = slides;
    ojIndyPoses_Add(&class, "indy.pup");
    p->pPuppetClass = &class;
    p->renderData.puppet = &puppet;
    rdVector_Set3(&p->orient.lvec, 1.0, 0.0, 0.0); // he wants to go up
    rdVector_Set3(&p->physicsParams.vel, 0.3, 0.1, 0.0);
    rdVector_Scale3(&p->physicsParams.deltaVelocity, &p->physicsParams.vel, STEP);
    ojIndyGround_Slide(p, STEP);
    CHECK(puppet.aTracks[1].keyframe == &aKeys[5] && p->physicsParams.vel.x == 0.0);
    CHECK(NEAR(rdVector_Len3(&p->physicsParams.deltaVelocity) / STEP, 0.449) && p->physicsParams.deltaVelocity.x < 0.0 && NEAR(p->physicsParams.deltaVelocity.y, 0.0));
    played[3] = 0;
    ojIndyGround_Slide(p, STEP);
    CHECK(!played[3]); // the pose goes on
    rdVector_Set3(&floor_.surfaceInfo.face.normal, 0.0, 0.0, 1.0);
    ojIndyGround_Slide(p, STEP);
    CHECK(!ojIndyPoses_IsPlaying(p, OJ_INDY_POSE_SLIDE_BACK));
    p->attach_flags = 0;
    CHECK(!ojIndyGround_IsSteep(p, &down));
    ojIndyPoses_Close();
}

static void animals(void)
{
    SithAIControlBlock* pMind = &sithAI_actors[3];
    SithAIInstinct instinct = {0};
    SithAIInstinctState state = {0};
    SithThing* p = person(1, 0.0, 0.0, 0.0);
    p->actor = pMind;
    pMind->thing = p;
    pMind->moveSpeed = 1.0;
    p->actorParams.maxThrust = 2.0;
    sithTime_g_msecGameTime = 10000;

    // The numbers stand in another order than in Jedi Knight.
    ojIndyMinds_Register();
    CHECK(instincts == 3 && !strcmp(aInstincts[0].pName, "basicfollow") && !strcmp(aInstincts[1].pName, "retreat") && !strcmp(aInstincts[2].pName, "talk"));
    for (int i = 0; i < 16; i++) { instinct.fltArg[i] = 0.5f + (float)i; instinct.intArg[i] = 250 + i; }
    CHECK(aInstincts[0].pfDo(pMind, &instinct, &state, 0, 0) == 1 && got.fltArg[0] == 1.5 && got.fltArg[4] == 5.5 && state.nextUpdate == 10250);
    CHECK(aInstincts[1].pfDo(pMind, &instinct, &state, 0, 0) == 2);
    CHECK(got.fltArg[0] == 1.5 && got.fltArg[1] == 2.5 && got.intArg[2] == 250 && got.fltArg[3] == 3.5); // health, chance, how often, times
    CHECK(aInstincts[2].pfDo(pMind, &instinct, &state, 0, 0) == 3 && got.intArg[0] == 500); // half a second

    // One that doesn't hunt waits until it sees him.
    pMind->flags = SITHAI_MODE_NOCHASING;
    sees = 1;
    CHECK(aInstincts[0].pfDo(pMind, &instinct, &state, 0, 0) == 0 && state.nextUpdate == 11000);
    sees = 0;
    CHECK(aInstincts[0].pfDo(pMind, &instinct, &state, 0, 0) == 1 && state.nextUpdate == 10250);

    // One that is never still goes where it looks and turns on the way, up and down as before.
    rdVector3 push = {0.3, 0.4, 0.2};
    rdVector_Set3(&pMind->movePos, 7.0, 8.0, 9.0);
    CHECK(!ojIndyMinds_Turn(pMind, &push) && push.x == 0.3f);
    ojIndyMinds_SetSubmode(p, 0x20000, 1);
    CHECK(ojIndyMinds_Turn(pMind, &push) == 1 && push.x == 0.0 && push.y == 0.4f && push.z == 0.2f && pMind->goalLVec.y == 8.0);
    push.y = -0.4; // its goal is behind it
    CHECK(ojIndyMinds_Turn(pMind, &push) == 1 && push.y == 0.0);

    // In the air it circles in the meantime. On the ground it rests.
    pMind->flags = 0;
    ojIndyMinds_Glide(pMind, STEP);
    CHECK(p->physicsParams.vel.y == 0.0);
    p->physicsParams.flags |= SITH_PF_FLY;
    for (int i = 0; i < 9 * 150; i++) ojIndyMinds_Glide(pMind, STEP);
    CHECK(isUpright(p) && NEAR(p->orient.lvec.y, 1.0) && rdVector_Len3(&p->physicsParams.vel) < 0.05); // once around in nine seconds
    ojIndyMinds_SetSubmode(p, 0x20000, 0);
    CHECK(!ojIndyMinds_Turn(pMind, &push));
    ojIndyMinds_SetSubmode(p, 0x20000, 1);
    p->signature = 4321; // another one has its place
    CHECK(!ojIndyMinds_Turn(pMind, &push));
    ojIndyMinds_Close();
}

int main(void)
{
    world.aThings = aThings;
    world.aSectors = aSectors;
    sithWorld_g_pCurrentWorld = &world;
    motions();
    looks();
    cameras();
    waits();
    sounds();
    clothes();
    poses();
    slopes();
    animals();
    puts("Infernal Machine scenes, people and animals passed");
    return 0;
}
