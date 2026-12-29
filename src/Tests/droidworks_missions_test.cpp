/* Asset-free regressions for DroidWorks: cameras, winning, painting, and the script commands for beams and catapults.
 *
 * The functions come from the engine's own sources, see run_droidworks_missions_test.py. Everything
 * around them is a small stand-in.
 */
#undef NDEBUG
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

#define DW_CAMERA 1
#define SITH_ASSERTREL(x) assert(x)

typedef float flex_t;
typedef flex_t cog_flex_t;
struct rdVector3 { flex_t x, y, z; };
struct rdMatrix34 { rdVector3 rvec, lvec, uvec, scale; };
struct tVBuffer { uint8_t aPixels[16]; };
struct rdCanvas { tVBuffer* pVBuffer; tVBuffer* d3d_vbuf; };
struct rdCamera { rdCanvas* pCanvas; };
struct SithWorld;
struct SithSector { SithWorld* pWorld; };
struct SithThing { rdVector3 position; rdMatrix34 orient; SithSector* sector; };
struct SithWorld { SithThing* pCameraFocusThing; };
struct SithCamera
{
    uint32_t type, dword4;
    SithThing* pPrimaryFocusThing;
    SithThing* pSecondaryFocusThing;
    SithSector* sector;
    rdMatrix34 orient;
    rdVector3 lookPos, lookPYR;
    struct rdCamera rdCamera;
};

static SithWorld* sithWorld_g_pCurrentWorld;

/* ---- the cameras ---- */

static int Main_bDroidWorks = 1, Main_bDwCompat = 1;
static SithCamera sithCamera_g_aCameras[8];
static SithCamera* sithCamera_g_pCurCamera;
static int sithCamera_g_stateFlags, sithCamera_g_bCurCameraSet, sithCamera_g_curCycleCamNum;
static rdMatrix34 sithCamera_idleCamOrient;
static flex_t sithTime_g_frameTimeFlex;
static flex_t dwCamera_curYaw, dwCamera_curPitch, dwCamera_aYawOffsets[9], dwCamera_aPitchOffsets[8];
static int cameraUpdates;

static void sithControl_ForgetView() {}
static void rdCamera_SetCurrent(rdCamera*) {}
static void rdCamera_Update(rdMatrix34*) {}
static void rdMatrix_Copy34(rdMatrix34* pOut, const rdMatrix34* pIn) { *pOut = *pIn; }
static void rdMatrix_PostRotate34(rdMatrix34*, rdVector3*) {}
static void rdMatrix_ExtractAngles34(rdMatrix34*, rdVector3*) {}
static void rdVector_Zero3(rdVector3* pOut) { *pOut = rdVector3(); }
static void rdVector_Copy3(rdVector3* pOut, const rdVector3* pIn) { *pOut = *pIn; }

/* Looks for a free place from the camera's sector on, so that has to belong to the level being played. */
static void dwCamera_Update(SithCamera* pCamera)
{
    assert(pCamera->sector && pCamera->sector->pWorld == sithWorld_g_pCurrentWorld);
    ++cameraUpdates;
}
static void sithCamera_Update(SithCamera* pCamera)
{
    if (pCamera->type == 0x100)
        dwCamera_Update(pCamera);
}

/* ---- mission goals ---- */

struct dwString { uint32_t length, capacity; char* pBuffer; };
struct dwListNode { dwListNode* pNext; dwListNode* pPrev; void* pData; };
struct dwMission { dwListNode* pObjectives; };

static flex_t aInventory[64];
static flex_t sithInventory_GetInventory(SithThing*, int bin)
{
    assert(bin >= 0 && bin < 64);
    return aInventory[bin];
}

/* ---- the workshop's paint tool ---- */

enum { MASK_COLOR = 57, PAINT = 83, SHADED = 200 };

struct dwPoint { int16_t x, y; };
struct dwWidgetMsg { int code; void* pSender; int32_t param; void* pTarget; };
struct rdMesh;
struct rdFace;
struct rdRaycastHit { rdMesh* pMesh; rdFace* pFace; flex_t distance; };

static tVBuffer screen;
static rdCanvas canvas = {&screen, NULL};
static rdCamera* rdCamera_g_pCurCamera;
static int lightingMode, softwareDraws;
static bool bSoftware;
static std::vector<int> messages;

static void drawPart(uint8_t color)
{
    if (!bSoftware) return; /* the workshop's 8-bit screen only gets what is drawn in software */
    memset(screen.aPixels, color, sizeof(screen.aPixels));
    ++softwareDraws;
}

struct dwPartNode
{
    void* pPart;
    std::vector<int> painted;

    void UpdateTransform() { assert(lightingMode == 0); drawPart(MASK_COLOR); }
    void Draw() { assert(lightingMode == 3); drawPart(SHADED); }
    void CollectContacts(int matchColor, int newColor) { painted.push_back(matchColor); painted.push_back(newColor); }
};

struct dwImageVBuf
{
    bool Lock(void** ppPixels, int* pStride) { *ppPixels = screen.aPixels; *pStride = 4; return true; }
    void Unlock() {}
};
static dwImageVBuf screenImage;
static dwImageVBuf* dwDisplay_pScreenImage = &screenImage;

struct dwWorkshopDroidEditor
{
    uint8_t paintColorIdx;
    rdCamera camera;
    rdMatrix34 viewMat;
    dwPartNode* pUnderPointer;

    dwPartNode* RaycastPickNode(dwPoint*, rdRaycastHit*) { return pUnderPointer; }
    int PaintPickedPart(dwPoint* pPt);
};

static int rdGetRenterOptions() { return 0x100; }
static void rdSetGeometryMode(int) {}
static void rdSetLightingMode(int mode) { lightingMode = mode; }
static void rdAdvanceFrame() {}
static void rdFinishFrame() {}
static void stdDisplay_VBufferFill(tVBuffer*, int, void*) {}
static void dwWidget_DispatchMsg(dwWidgetMsg* pMsg, void*) { messages.push_back(pMsg->code); }
static void dwSound_PlayRestart(const char*) {}
static rdCanvas* dwGui3DView_BeginSwRender(int* pSavedAccel)
{
    assert(!bSoftware);
    bSoftware = true;
    *pSavedAccel = 1;
    return &canvas;
}
static void dwGui3DView_EndSwRender(rdCanvas* pSwCanvas, int savedAccel)
{
    assert(bSoftware && pSwCanvas == &canvas && savedAccel == 1);
    bSoftware = false;
}

/* ---- script commands ---- */

struct Value { flex_t number; SithThing* pThing; };
struct sithCog { std::vector<Value> stack; std::vector<rdVector3> vectors = {}; };
struct tDwLaser
{
    uint32_t id;
    SithThing* pOwner;
    SithThing* pTarget;
    flex_t width;
    struct { struct { int32_t solidColor; } header; } texinfo;
};
static const rdVector3 rdroid_zeroVector3 = {0, 0, 0};

static std::vector<tDwLaser> lasers;

static Value pop(sithCog* pCog)
{
    assert(!pCog->stack.empty());
    Value value = pCog->stack.back();
    pCog->stack.pop_back();
    return value;
}
static flex_t sithCogExec_PopFlex(sithCog* pCog) { return pop(pCog).number; }
static int sithCogExec_PopInt(sithCog* pCog) { return (int)pop(pCog).number; }
static SithThing* sithCogExec_PopThing(sithCog* pCog) { return pop(pCog).pThing; }
static void sithCogExec_PushInt(sithCog* pCog, int value) { pCog->stack.push_back({(flex_t)value, NULL}); }
static void sithCogExec_PushVector(sithCog* pCog, const rdVector3* pValue) { pCog->vectors.push_back(*pValue); }

static void rdVector_Sub3(rdVector3* pOut, const rdVector3* pA, const rdVector3* pB)
{
    *pOut = {pA->x - pB->x, pA->y - pB->y, pA->z - pB->z};
}
static void rdVector_Scale3Acc(rdVector3* pOut, flex_t scale)
{
    *pOut = {pOut->x * scale, pOut->y * scale, pOut->z * scale};
}
static flex_t rdVector_Normalize3Acc(rdVector3* pOut)
{
    flex_t length = sqrtf(pOut->x * pOut->x + pOut->y * pOut->y + pOut->z * pOut->z);
    if (length != 0) rdVector_Scale3Acc(pOut, 1 / length);
    return length;
}
static flex_t stdMath_Sqrt(flex_t value) { return value < 0 ? 0 : sqrtf(value); }

static tDwLaser* dwLaser_Add(SithWorld* pWorld, SithThing* pOwner, SithThing* pTarget, int color, flex_t width)
{
    assert(pWorld == sithWorld_g_pCurrentWorld && pOwner);
    lasers.push_back({(uint32_t)lasers.size() + 1, pOwner, pTarget, width, {{color}}});
    return &lasers.back();
}
static tDwLaser* dwLaser_FindByThing(SithWorld*, SithThing* pThing)
{
    for (tDwLaser& laser : lasers)
        if (laser.pOwner == pThing) return &laser;
    return NULL;
}
static tDwLaser* dwLaser_FindById(SithWorld*, uint32_t id)
{
    for (tDwLaser& laser : lasers)
        if (laser.id == id) return &laser;
    return NULL;
}
static void dwLaser_Remove(SithWorld*, tDwLaser* pLaser) { lasers.erase(lasers.begin() + (pLaser - lasers.data())); }

/* ---- what Jedi Knight adds to the commands with -dwCompat ---- */

static int Main_bMotsCompat;
static void* sithCog_g_pSymbolTable;
static std::vector<std::string> registered;
static void sithCog_RegisterFunction(void*, void (*)(sithCog*), const char* pName) { registered.push_back(pName); }
static void sithCog_AddIntSymbol(void*, int, const char*) {}
static void jkRoleplay_RegisterCogVerbs() {}

#include "droidworks_missions_production.inc"

/* A mission that is given up leaves the follow camera current. The next one still needs its reset. */
static void every_mission_starts_with_its_own_camera()
{
    SithWorld worlds[3] = {};
    SithSector sectors[3] = {};
    SithThing droids[3] = {};
    for (int i = 0; i < 3; ++i)
    {
        sectors[i].pWorld = &worlds[i];
        droids[i].sector = &sectors[i];
        droids[i].position.x = (flex_t)(i + 1);
        worlds[i].pCameraFocusThing = &droids[i];
        sithWorld_g_pCurrentWorld = &worlds[i];
        if (i == 2) /* the scripts end a mission with another camera, one that ranks higher here */
        {
            sithCamera_g_aCameras[2].dword4 = 9;
            sithCamera_g_pCurCamera = &sithCamera_g_aCameras[2];
        }

        cameraUpdates = 0;
        sithCamera_ResetAllCameras();
        assert(sithCamera_g_pCurCamera == &sithCamera_g_aCameras[7] && cameraUpdates > 0);
        assert(sithCamera_g_aCameras[7].sector == &sectors[i]);
        assert(sithCamera_g_aCameras[7].pPrimaryFocusThing == &droids[i]);

        /* Selecting it again while it is current changes nothing. */
        sithCamera_g_aCameras[7].lookPYR.x = 12.0f;
        assert(sithCamera_SetCurrentCamera(&sithCamera_g_aCameras[7]));
        assert(sithCamera_g_aCameras[7].lookPYR.x == 12.0f);
    }
    sithWorld_g_pCurrentWorld = NULL;
}

/* A script points camera 2 at a thing. Without a second thing to stand at, it looks from where the camera
 * before it was. Its own place can be from the level before. */
static void the_scripted_camera_takes_over_from_the_last_one()
{
    SithWorld worlds[2] = {};
    SithSector sectors[2] = {};
    SithThing droid = {}, crate = {};
    SithCamera* const pFollow = &sithCamera_g_aCameras[7];
    SithCamera* const pScripted = &sithCamera_g_aCameras[2];

    sectors[0].pWorld = &worlds[0];
    sectors[1].pWorld = &worlds[1];
    droid.sector = &sectors[1];
    worlds[1].pCameraFocusThing = &droid;
    sithWorld_g_pCurrentWorld = &worlds[1];
    pScripted->dword4 = pFollow->dword4 = 0;
    sithCamera_ResetAllCameras();
    pScripted->sector = &sectors[0]; /* the drop-off level, which is gone */
    pScripted->lookPos = {9, 9, 9};
    pFollow->orient.rvec = {1, 2, 3};
    pFollow->lookPos = {4, 5, 6};
    pFollow->lookPYR = {7, 8, 9};

    sithCamera_SetCameraFocus(pScripted, &crate, NULL);
    assert(sithCamera_SetCurrentCamera(pScripted) && sithCamera_g_pCurCamera == pScripted);
    assert(pScripted->sector == &sectors[1] && pScripted->pPrimaryFocusThing == &crate);
    assert(!memcmp(&pScripted->orient.rvec, &pFollow->orient.rvec, sizeof(rdVector3)));
    assert(!memcmp(&pScripted->lookPos, &pFollow->lookPos, sizeof(rdVector3)));
    assert(!memcmp(&pScripted->lookPYR, &pFollow->lookPYR, sizeof(rdVector3)));

    /* Selecting it once more keeps its place. Jedi Knight's own camera 2 is not touched. */
    assert(sithCamera_SetCurrentCamera(pScripted) && pScripted->lookPos.y == 5);
    sithCamera_g_pCurCamera = pFollow;
    pScripted->sector = &sectors[0];
    Main_bDwCompat = 0;
    assert(sithCamera_SetCurrentCamera(pScripted) && pScripted->sector == &sectors[0]);
    Main_bDwCompat = 1;
    sithWorld_g_pCurrentWorld = NULL;
}

static void goals_count_by_rank_and_inventory()
{
    struct { uint8_t rank; uint32_t bin; } aLines[] = {{0, 1}, {0, 20}, {1, 3}};
    dwMissionObjective goals[3];
    dwListNode nodes[3], sentinel;
    dwMission mission = {&sentinel};
    SithThing droid = {};

    memset((void*)goals, 0xff, sizeof(goals)); /* flags left over, text pointers that match no rank */
    sentinel.pNext = sentinel.pPrev = &sentinel;
    for (int i = 0; i < 3; ++i)
    {
        goals[i].code = aLines[i].rank;
        goals[i].param = aLines[i].bin;
        nodes[i].pData = &goals[i];
        nodes[i].pPrev = sentinel.pPrev;
        nodes[i].pNext = &sentinel;
        sentinel.pPrev->pNext = &nodes[i];
        sentinel.pPrev = &nodes[i];
    }

    memset(aInventory, 0, sizeof(aInventory));
    assert(!dwMission_CheckObjectives(&mission, 0, &droid));
    assert(!goals[0].bFlag && !goals[1].bFlag && !goals[2].bFlag);

    aInventory[1] = 1.0f;
    assert(!dwMission_CheckObjectives(&mission, 0, &droid));
    assert(goals[0].bFlag == 1 && !goals[1].bFlag && !goals[2].bFlag);

    aInventory[20] = 1.0f;
    assert(dwMission_CheckObjectives(&mission, 0, &droid));
    assert(goals[0].bFlag == 1 && goals[1].bFlag == 1 && !goals[2].bFlag);

    /* The next rank has goals of its own. */
    assert(!dwMission_CheckObjectives(&mission, 1, &droid));
    assert(!goals[0].bFlag && !goals[1].bFlag && !goals[2].bFlag);
    aInventory[3] = 1.0f;
    assert(dwMission_CheckObjectives(&mission, 1, &droid) && goals[2].bFlag == 1);
}

/* The color under the pointer comes from the part's mask, drawn unlit where the screen can be read. */
static void painting_picks_the_color_of_the_part()
{
    dwPartNode part = {};
    dwWorkshopDroidEditor editor = {};
    dwPoint point = {2, 1};

    editor.camera.pCanvas = &canvas;
    rdCamera_g_pCurCamera = &editor.camera;
    editor.paintColorIdx = PAINT;
    memset(screen.aPixels, 3, sizeof(screen.aPixels)); /* the workshop's background */

    assert(!editor.PaintPickedPart(&point) && messages.empty()); /* no part there */

    editor.pUnderPointer = &part;
    assert(editor.PaintPickedPart(&point));
    assert(part.painted == std::vector<int>({MASK_COLOR, PAINT}));
    assert(messages == std::vector<int>({0x7d0, 0x7d6}));
    assert(!bSoftware && softwareDraws == 2 && screen.aPixels[6] == SHADED); /* the screen shows the part again */
}

static void run(const char* pName, sithCog* pCog)
{
    for (const Verb& verb : aVerbs)
    {
        if (strcmp(verb.pName, pName)) continue;
        verb.pfRun(pCog);
        return;
    }
    assert(!"the command is not registered");
}

static void scripts_can_draw_beams()
{
    SithWorld world = {};
    SithThing crane = {}, hook = {}, lamp = {};
    sithWorld_g_pCurrentWorld = &world;

    /* id = addbeam(crane, hook, 113, 0.005); the arguments lie on the stack in this order */
    sithCog cog = {{{0, &crane}, {0, &hook}, {113, NULL}, {0.005f, NULL}}};
    run("addbeam", &cog);
    assert(cog.stack.size() == 1 && sithCogExec_PopInt(&cog) == 1);
    assert(lasers[0].pOwner == &crane && lasers[0].pTarget == &hook && lasers[0].texinfo.header.solidColor == 113 && lasers[0].width == 0.005f);

    cog.stack = {{0, &lamp}, {17, NULL}, {0.01f, NULL}};
    run("addlaser", &cog);
    assert(cog.stack.size() == 1 && sithCogExec_PopInt(&cog) == 2);
    assert(lasers[1].pOwner == &lamp && !lasers[1].pTarget && lasers[1].texinfo.header.solidColor == 17 && lasers[1].width == 0.01f);

    cog.stack = {{0, &lamp}};
    run("getlaserid", &cog);
    assert(sithCogExec_PopInt(&cog) == 2);

    cog.stack = {{1, NULL}};
    run("getlasercolor", &cog);
    assert(cog.stack.size() == 1 && sithCogExec_PopInt(&cog) == 113);

    cog.stack = {{2, NULL}};
    run("removelaser", &cog);
    assert(cog.stack.empty() && lasers.size() == 1 && lasers[0].id == 1);

    /* Things that are gone and ids nobody has. */
    cog.stack = {{0, &lamp}};
    run("getlaserid", &cog);
    assert(sithCogExec_PopInt(&cog) == -1);
    cog.stack = {{0, NULL}, {17, NULL}, {0.01f, NULL}};
    run("addlaser", &cog);
    assert(sithCogExec_PopInt(&cog) == -1);
    cog.stack = {{0, &crane}, {0, NULL}, {17, NULL}, {0.01f, NULL}};
    run("addbeam", &cog);
    assert(sithCogExec_PopInt(&cog) == -1);
    cog.stack = {{-1, NULL}};
    run("removelaser", &cog);
    assert(cog.stack.empty() && lasers.size() == 1);
    cog.stack = {{2, NULL}};
    run("getlasercolor", &cog);
    assert(sithCogExec_PopInt(&cog) == -1);
}

static rdVector3 launch(flex_t weight, SithThing* pStart, SithThing* pEnd, flex_t power)
{
    /* velocity = computecatapultvelocity(weight, start, end, power) */
    sithCog cog = {{{weight, NULL}, {0, pStart}, {0, pEnd}, {power, NULL}}};
    run("computecatapultvelocity", &cog);
    assert(cog.stack.empty() && cog.vectors.size() == 1);
    return cog.vectors[0];
}

/* The arm works like a spring: its length times the root of power by weight, along the arm. */
static void catapults_throw_along_their_arm()
{
    SithThing start = {}, end = {};
    start.position = {1, 5, 2};
    end.position = {1, 2, 6}; /* 5 long */

    rdVector3 velocity = launch(50, &start, &end, 200);
    assert(velocity.x == 0 && fabsf(velocity.y + 6) < 1e-4f && fabsf(velocity.z - 8) < 1e-4f);
    velocity = launch(200, &start, &end, 200); /* four times the weight, half the speed */
    assert(fabsf(velocity.y + 3) < 1e-4f && fabsf(velocity.z - 4) < 1e-4f);

    /* An arm without length, things that are gone, and no weight throw nothing. */
    for (const rdVector3& none : {launch(50, &start, &start, 200), launch(50, NULL, &end, 200),
                                  launch(50, &start, NULL, 200), launch(0, &start, &end, 200)})
        assert(none.x == 0 && none.y == 0 && none.z == 0);
}

/* A name that comes a second time replaces the first. Empty stand-ins for the lasers may only fill a gap. */
static void jedi_knight_keeps_the_real_laser_commands()
{
    auto times = [](const char* pName)
    {
        int count = 0;
        for (const std::string& name : registered) count += name == pName;
        return count;
    };
    registered.clear();
    jkCog_RegisterVerbs();
    assert(times("dwGetActivateBin") == 1);
    for (const Verb& verb : aVerbs)
        assert(!times(verb.pName));

    registered.clear();
    jkCog_RegisterVerbsWithoutLasers(); /* a build that has none */
    for (const char* pName : {"addlaser", "addbeam", "removelaser", "getlaserid"})
        assert(times(pName) == 1);

    registered.clear();
    Main_bDwCompat = 0;
    jkCog_RegisterVerbsWithoutLasers();
    assert(!times("addlaser") && !times("dwGetActivateBin"));
    Main_bDwCompat = 1;
}

int main()
{
    every_mission_starts_with_its_own_camera();
    the_scripted_camera_takes_over_from_the_last_one();
    goals_count_by_rank_and_inventory();
    painting_picks_the_color_of_the_part();
    scripts_can_draw_beams();
    catapults_throw_along_their_arm();
    jedi_knight_keeps_the_real_laser_commands();
    puts("DroidWorks missions: cameras, goals, paint, beam and catapult commands passed");
    return 0;
}
