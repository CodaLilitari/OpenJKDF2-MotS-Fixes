/* Competitive joins announce each player's current look via jkDSS_idk4.
 * The spectator feed sends a targeted copy via jkDSS_SendPlayerLooksTo.
 * Exercise both paths with the current production functions.
 *
 * Targeted sends:
 *  1. Normal JK1 player (saber materials initialized): sends DSS_SABERINFO3
 *     and DSS_SABERINFO2 targeted strictly to idTo, then restores sendTo = -1.
 *  2. Normal MotS player: sends DSS_SABERINFO3 and MotS DSS_SABERINFO2 to idTo.
 *  3. CTF player under MULTIMODEFLAG_20 whose host-side saber materials are NULL
 *     (only ctf_main.cog SetThingModel ran): sends DSS_SABERINFO3 AND falls back
 *     to sithDSSThing_SetModel(pThing, idTo) so team models (kyX0.3do / kyU0.3do)
 *     still reach the spectator feed.
 *  4. Partial saber materials (only one of side/tip set): falls back safely to
 *     sithDSSThing_SetModel without dereferencing NULL.
 *  5. Missing playerInfo with valid model3: falls back to sithDSSThing_SetModel.
 *  6. NULL pThing or NULL model3: safe no-op with zero sends. */

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define JKM_PARAMS 1

typedef struct rdMaterial {
    char mat_fpath[32];
} rdMaterial;

typedef struct rdModel3 {
    char filename[32];
} rdModel3;

typedef struct rdFace {
    rdMaterial *material;
} rdFace;

typedef struct rdPolyLine {
    rdFace face;
    rdFace tipFace;
} rdPolyLine;

typedef struct jkPlayerInfo {
    rdPolyLine polyline;
} jkPlayerInfo;

typedef struct SithThing {
    uint32_t guid;
    jkPlayerInfo *playerInfo;
    struct {
        rdModel3 *model3;
    } renderData;
} SithThing;

static int Main_bMotsCompat = 0;
static int jkDSS_looksSendTo = -1;

static int g_sentSaberInfo2Count = 0;
static int g_sentSaberInfo2Target = -999;
static int g_sentSaberInfoCount = 0;
static int g_sentSaberInfoTarget = -999;
static int g_sentSaberInfoMotsCount = 0;
static int g_sentSaberInfoMotsTarget = -999;
static int g_sentSaberInfoMotsPers = -999;
static int g_sentSetModelCount = 0;
static int g_sentSetModelTarget = -999;
static const char *g_sentSetModelName = NULL;

static void ResetLog(void)
{
    g_sentSaberInfo2Count = 0;
    g_sentSaberInfo2Target = -999;
    g_sentSaberInfoCount = 0;
    g_sentSaberInfoTarget = -999;
    g_sentSaberInfoMotsCount = 0;
    g_sentSaberInfoMotsTarget = -999;
    g_sentSaberInfoMotsPers = -999;
    g_sentSetModelCount = 0;
    g_sentSetModelTarget = -999;
    g_sentSetModelName = NULL;
}

static void jkDSS_SendSetSaberInfo2(SithThing *pThing)
{
    assert(pThing != NULL && pThing->playerInfo != NULL);
    g_sentSaberInfo2Count++;
    g_sentSaberInfo2Target = jkDSS_looksSendTo;
}

static void jkDSS_SendSetSaberInfo(SithThing *pThing)
{
    assert(pThing != NULL && pThing->playerInfo != NULL);
    assert(pThing->playerInfo->polyline.face.material != NULL);
    assert(pThing->playerInfo->polyline.tipFace.material != NULL);
    g_sentSaberInfoCount++;
    g_sentSaberInfoTarget = jkDSS_looksSendTo;
}

static void jkDSS_SendSetSaberInfoMots(SithThing *pThing, int personality)
{
    assert(pThing != NULL && pThing->playerInfo != NULL);
    assert(pThing->playerInfo->polyline.face.material != NULL);
    assert(pThing->playerInfo->polyline.tipFace.material != NULL);
    g_sentSaberInfoMotsCount++;
    g_sentSaberInfoMotsTarget = jkDSS_looksSendTo;
    g_sentSaberInfoMotsPers = personality;
}

static void sithDSSThing_SetModel(SithThing *pThing, int idTo)
{
    assert(pThing != NULL && pThing->renderData.model3 != NULL);
    g_sentSetModelCount++;
    g_sentSetModelTarget = idTo;
    g_sentSetModelName = pThing->renderData.model3->filename;
}

/* Only a running level is in scope. Sending a level transition here is a failure. */
static SithThing *sithPlayer_g_pLocalPlayerThing;
static int sithNet_isServer, sithMulti_quitGameState, jkDSS_bLookPending;
static struct { int personality; } jkGuiMultiplayer_mpcInfo;
static struct { int level; } episode;
static struct { uint8_t pktData[4]; struct { int flag_maybe, cogMsgId, msg_size; } netMsg; } sithComm_netMsgTmp;
#define sithMulti_IsCoop() 0
#define jkDSS_SendEndLevelEx(...) assert(0)
#define jkEpisode_GetCurrentEpisodeEntry(...) (&episode)
#define DSS_ENDLEVEL 0
#define sithComm_SendMsgToPlayer(...) assert(0)
#define sithMulti_QuitGame(...) assert(0)

/* NATIVE_FUNCTIONS */

int main(void)
{
    rdMaterial sideMat = {"sabergreen0.mat"};
    rdMaterial tipMat = {"sabergreen1.mat"};
    rdModel3 redModel = {"kyX0.3do"};
    rdModel3 goldModel = {"kyU0.3do"};
    jkPlayerInfo info;
    SithThing player;
    int checks = 0;

    /* 1. JK1 player with initialized saber materials */
    memset(&info, 0, sizeof(info));
    memset(&player, 0, sizeof(player));
    Main_bMotsCompat = 0;
    info.polyline.face.material = &sideMat;
    info.polyline.tipFace.material = &tipMat;
    player.guid = 0x1001;
    player.playerInfo = &info;
    player.renderData.model3 = &redModel;
    ResetLog();
    jkDSS_SendPlayerLooksTo(&player, 42);
    assert(g_sentSaberInfo2Count == 1 && g_sentSaberInfo2Target == 42);
    assert(g_sentSaberInfoCount == 1 && g_sentSaberInfoTarget == 42);
    assert(g_sentSaberInfoMotsCount == 0);
    assert(g_sentSetModelCount == 0);
    assert(jkDSS_looksSendTo == -1);
    checks += 5;

    /* 2. MotS player with initialized saber materials */
    Main_bMotsCompat = 1;
    ResetLog();
    jkDSS_SendPlayerLooksTo(&player, 77);
    assert(g_sentSaberInfo2Count == 1 && g_sentSaberInfo2Target == 77);
    assert(g_sentSaberInfoMotsCount == 1 && g_sentSaberInfoMotsTarget == 77 && g_sentSaberInfoMotsPers == 0);
    assert(g_sentSaberInfoCount == 0);
    assert(g_sentSetModelCount == 0);
    assert(jkDSS_looksSendTo == -1);
    checks += 5;

    /* The live join callback broadcasts the local player's approved costume.
     * A guest awaiting confirmation must not replace it with a default. */
    sithPlayer_g_pLocalPlayerThing = &player;
    for (sithNet_isServer = 0; sithNet_isServer <= 1; ++sithNet_isServer)
    {
        for (Main_bMotsCompat = 0; Main_bMotsCompat <= 1; ++Main_bMotsCompat)
        {
            jkGuiMultiplayer_mpcInfo.personality = 3;
            jkDSS_bLookPending = 0;
            ResetLog();
            assert(jkDSS_idk4() == 1);
            assert(g_sentSaberInfo2Count == 1 && g_sentSaberInfo2Target == -1);
            assert(g_sentSaberInfoCount == !Main_bMotsCompat);
            assert(g_sentSaberInfoMotsCount == Main_bMotsCompat);
            assert(Main_bMotsCompat ? g_sentSaberInfoMotsTarget == -1 && g_sentSaberInfoMotsPers == 3
                                    : g_sentSaberInfoTarget == -1);
            checks += 5;
        }
    }
    sithNet_isServer = 0;
    Main_bMotsCompat = 0;
    jkDSS_bLookPending = 1;
    ResetLog();
    assert(jkDSS_idk4() == 1);
    assert(g_sentSaberInfo2Count == 1 && g_sentSaberInfo2Target == -1);
    assert(g_sentSaberInfoCount == 0 && g_sentSaberInfoMotsCount == 0);
    checks += 3;

    /* 3. CTF remote player (MULTIMODEFLAG_20 skipped DSS_SABERINFO1 -> NULL materials) */
    Main_bMotsCompat = 0;
    info.polyline.face.material = NULL;
    info.polyline.tipFace.material = NULL;
    player.renderData.model3 = &goldModel;
    ResetLog();
    jkDSS_SendPlayerLooksTo(&player, 99);
    assert(g_sentSaberInfo2Count == 1 && g_sentSaberInfo2Target == 99);
    assert(g_sentSaberInfoCount == 0 && g_sentSaberInfoMotsCount == 0);
    assert(g_sentSetModelCount == 1 && g_sentSetModelTarget == 99);
    assert(strcmp(g_sentSetModelName, "kyU0.3do") == 0);
    assert(jkDSS_looksSendTo == -1);
    checks += 5;

    /* 4. Partial saber materials (only side set, tip NULL) -> falls back to SetModel */
    info.polyline.face.material = &sideMat;
    info.polyline.tipFace.material = NULL;
    player.renderData.model3 = &redModel;
    ResetLog();
    jkDSS_SendPlayerLooksTo(&player, 55);
    assert(g_sentSaberInfo2Count == 1 && g_sentSaberInfo2Target == 55);
    assert(g_sentSaberInfoCount == 0);
    assert(g_sentSetModelCount == 1 && g_sentSetModelTarget == 55);
    assert(strcmp(g_sentSetModelName, "kyX0.3do") == 0);
    assert(jkDSS_looksSendTo == -1);
    checks += 5;

    /* 5. NULL playerInfo with valid model3 -> falls back cleanly to SetModel */
    player.playerInfo = NULL;
    ResetLog();
    jkDSS_SendPlayerLooksTo(&player, 12);
    assert(g_sentSaberInfo2Count == 0 && g_sentSaberInfoCount == 0);
    assert(g_sentSetModelCount == 1 && g_sentSetModelTarget == 12);
    assert(strcmp(g_sentSetModelName, "kyX0.3do") == 0);
    assert(jkDSS_looksSendTo == -1);
    checks += 4;

    /* 6. NULL pThing or NULL model3 -> safe no-op */
    ResetLog();
    jkDSS_SendPlayerLooksTo(NULL, 12);
    player.renderData.model3 = NULL;
    player.playerInfo = &info;
    jkDSS_SendPlayerLooksTo(&player, 12);
    assert(g_sentSaberInfo2Count == 0 && g_sentSaberInfoCount == 0 && g_sentSetModelCount == 0);
    assert(jkDSS_looksSendTo == -1);
    checks += 2;

    printf("late join looks: %d checks passed\n", checks);
    return 0;
}
