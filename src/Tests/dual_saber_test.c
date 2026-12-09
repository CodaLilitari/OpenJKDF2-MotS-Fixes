/* Asset-free host test of the dual-saber helper (src/World/jkPlayer.c) and the
 * keyretarget.dat key swap (src/Engine/sithKeyRetarget.c).
 *
 * run_dual_saber_test.py extracts the production bodies into actual_*.inc and
 * compiles them here with stand-ins for the engine types and services they
 * touch: the hierarchy, meshes, joint matrices, the matrix code (also taken
 * from production, src/Primitives/rdMatrix.c), the config-file reader (the
 * same line rules as stdConffile_ReadLine) and the key loader. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef float flex_t;
typedef struct rdVector3 { flex_t x, y, z; } rdVector3;
typedef struct rdMatrix34 { rdVector3 rvec, lvec, uvec, scale; } rdMatrix34;

typedef struct rdHierarchyNode
{
    char name[32];
    uint32_t meshIdx;
    struct rdHierarchyNode* parent;
    rdVector3 pivot;
    rdMatrix34 posRotMatrix;
} rdHierarchyNode;

typedef struct rdMesh { int numVertices; rdVector3* aVertices; } rdMesh;
typedef struct rdGeoset { uint32_t numMeshes; rdMesh* aMeshes; } rdGeoset;
typedef struct rdModel3
{
    uint32_t numHNodes;
    rdHierarchyNode* aHierarchyNodes;
    uint32_t numGeos;
    rdGeoset aGeos[4];
} rdModel3;

enum { RD_THING_MODEL3 = 1 };
typedef struct rdThing { int type; rdModel3* model3; rdMatrix34* paJointMatrices; } rdThing;

enum { JOINTTYPE_PRIMARYWEAP = 3, JOINTTYPE_SECONDARYWEAP = 4 };
typedef struct SithPuppetClass { int aJoints[10]; } SithPuppetClass;
typedef struct jkPlayerInfo { rdThing rd_thing; } jkPlayerInfo;
typedef struct SithThing
{
    int jkFlags;
    SithPuppetClass* pPuppetClass;
    rdThing renderData;
    jkPlayerInfo* playerInfo;
    struct SithThing* pTemplate;
} SithThing;

enum { JKFLAG_SABERON = 1, JKFLAG_DUALSABERS = 0x10, JKFLAG_REVERSEGRIP = 0x200 };

#define NO_ALIAS
#define MATH_FUNC
#define _strlen strlen
#define __strcmpi strcasecmp
#define stdPlatform_Memcpy32 memcpy

static const rdMatrix34 rdroid_identMatrix34 = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 0}};

static void rdVector_Copy3(rdVector3* d, const rdVector3* s) { *d = *s; }
static rdVector3* rdVector_ScaleAdd3Acc(rdVector3* d, const rdVector3* s, flex_t k)
{ d->x += s->x * k; d->y += s->y * k; d->z += s->z * k; return d; }
static rdVector3* rdVector_Neg3Acc(rdVector3* a) { a->x = -a->x; a->y = -a->y; a->z = -a->z; return a; }
static rdVector3* rdVector_Neg3(rdVector3* d, const rdVector3* s) { d->x = -s->x; d->y = -s->y; d->z = -s->z; return d; }

/* Production matrix code (rdMatrix.c), declared ahead of the helper */
void rdMatrix_BuildTranslate34(rdMatrix34 *mat, const rdVector3 *vec);
void rdMatrix_Copy34(rdMatrix34 *dst, const rdMatrix34 *src);
void rdMatrix_Multiply34(rdMatrix34* NO_ALIAS dest, const rdMatrix34* NO_ALIAS a, const rdMatrix34* NO_ALIAS b);
void rdMatrix_PostMultiply34(rdMatrix34 *a, const rdMatrix34 *b);
void rdMatrix_PostTranslate34(rdMatrix34 *pMat, const rdVector3 *pVec);
#include "actual_matrix.inc"

/* Production dual-saber helper (jkPlayer.c) */
int jkPlayer_HasSecondHilt(SithThing* thing);
flex_t jkPlayer_GetGripOffset(SithThing* thing, int joint);
int jkPlayer_HasReverseGrip(SithThing* thing);
rdMatrix34* jkPlayer_GripMatrix(SithThing* thing, int joint, rdMatrix34* pJointMat, rdMatrix34* pOut);
rdMatrix34* jkPlayer_JointMatrix(SithThing* thing, int joint, rdMatrix34* pOut);
#include "actual_jkplayer.inc"

/* ---- Key swap: the config reader and key loader the production code calls ---- */
typedef struct rdKeyframe { char name[32]; uint32_t namecrc; int loadedFrom; } rdKeyframe;
#define SITH_DEBUG_STRUCT_NAMES
#define STDHASHTABLE_CRC32_KEYS
#define STDCONF_LINEBUFFER_LEN 1024

static char stdConffile_g_aLine[STDCONF_LINEBUFFER_LEN];
static int stdConffile_linenum;
static const char* g_fileName;
static const char* g_fileText;   /* the misc\keyretarget.dat a test gives, or NULL */
static const char* g_cursor;
static int g_opens, g_closes, g_open;
static char g_lastKeyPath[128];
static int g_keyLoads;
static const char* g_missingKey;  /* a key file that "isn't there" */

static int stdConffile_Open(char* pFilename)
{
    if (!g_fileText || strcasecmp(pFilename, "misc\\keyretarget.dat"))
        return 0;
    g_fileName = pFilename;
    g_cursor = g_fileText;
    stdConffile_linenum = 0;
    g_opens++;
    g_open = 1;
    return 1;
}

static void stdConffile_Close(void) { g_closes++; g_open = 0; }

/* stdConffile_ReadLine's rules: lines starting with ';' or '#', and empty
 * lines, are skipped; '#' starts a comment; the line is lowercased */
static int stdConffile_ReadLine(void)
{
    while (g_cursor && *g_cursor)
    {
        const char* end = strchr(g_cursor, '\n');
        size_t len = end ? (size_t)(end - g_cursor) : strlen(g_cursor);
        if (len >= sizeof(stdConffile_g_aLine))
            len = sizeof(stdConffile_g_aLine) - 1;
        memcpy(stdConffile_g_aLine, g_cursor, len);
        stdConffile_g_aLine[len] = 0;
        g_cursor = end ? end + 1 : g_cursor + len;
        stdConffile_linenum++;
        if (!len || stdConffile_g_aLine[0] == ';' || stdConffile_g_aLine[0] == '#' || stdConffile_g_aLine[0] == '\r')
            continue;
        char* comment = strchr(stdConffile_g_aLine, '#');
        if (comment)
            *comment = 0;
        for (char* c = stdConffile_g_aLine; *c; c++)
            if (*c >= 'A' && *c <= 'Z')
                *c = (char)(*c - 'A' + 'a');
        size_t l = strlen(stdConffile_g_aLine);
        if (l && stdConffile_g_aLine[l - 1] == '\r')
            stdConffile_g_aLine[l - 1] = 0;
        return 1;
    }
    return 0;
}

static void stdString_SafeStrCopy(char* d, const char* s, size_t n) { strncpy(d, s, n - 1); d[n - 1] = 0; }
#define stdString_snprintf snprintf
#define _sscanf sscanf
#define _atoi atoi
#define _atof atof
static int g_quiet = 1;
static void stdPlatform_Printf(const char* fmt, ...) { (void)fmt; if (!g_quiet) puts(fmt); }

static uint32_t stdCrc32(const void* buf, size_t size)
{
    uint32_t crc = 0xFFFFFFFFu;
    const uint8_t* p = (const uint8_t*)buf;
    for (size_t i = 0; i < size; i++)
    {
        crc ^= p[i];
        for (int b = 0; b < 8; b++)
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)-(int32_t)(crc & 1));
    }
    return ~crc;
}

/* rdKeyframe_LoadEntry: names the key after its file, as production does */
static int rdKeyframe_LoadEntry(char* pFilename, rdKeyframe* pKeyframe)
{
    const char* base = strrchr(pFilename, '\\');
    base = base ? base + 1 : pFilename;
    g_keyLoads++;
    snprintf(g_lastKeyPath, sizeof(g_lastKeyPath), "%s", pFilename);
    if (g_missingKey && !strcasecmp(base, g_missingKey))
        return 0;
    snprintf(pKeyframe->name, sizeof(pKeyframe->name), "%s", base);
    pKeyframe->namecrc = stdCrc32(base, strlen(base));
    pKeyframe->loadedFrom = 1;
    return 1;
}

#include "actual_keyswap.inc"

/* ------------------------------------------------------------------ checks */
static int g_failures;
#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); g_failures++; } } while (0)
#define NEAR(a, b) (fabs((double)(a) - (double)(b)) < 1e-5)

static rdMatrix34 ident(void) { return rdroid_identMatrix34; }
static rdMatrix34 translate(flex_t x, flex_t y, flex_t z) { rdMatrix34 m = ident(); m.scale.x = x; m.scale.y = y; m.scale.z = z; return m; }

/* A 20-node skeleton like SBX's Kyle: 6 is the left hand, 12 the right, 18 a
 * dummy, 19 the staff's rear-blade socket on the right hand */
#define NN 20
static rdHierarchyNode g_nodes[NN];
static rdMatrix34 g_joints[NN];
static rdVector3 g_handVerts[4] = {{0, -0.002f, 0}, {0, 0.010f, 0}, {0.001f, 0.004f, 0}, {-0.001f, 0.006f, 0}}; /* fist spans y -0.002 .. 0.010 */
static rdVector3 g_hiltVerts[3] = {{0, 0, 0}, {0, -0.024f, 0}, {0, -0.010f, 0}};                                  /* hilt runs y 0 .. -0.024 */
static rdMesh g_meshes[2];
static rdModel3 g_body, g_hilt;
static SithPuppetClass g_pup;
static jkPlayerInfo g_info;
static SithThing g_player;

static void setup(void)
{
    memset(g_nodes, 0, sizeof(g_nodes));
    for (int i = 0; i < NN; i++)
    {
        snprintf(g_nodes[i].name, sizeof(g_nodes[i].name), "node%02d", i);
        g_nodes[i].meshIdx = 0xFFFFFFFFu;
        g_nodes[i].posRotMatrix = ident();
        g_joints[i] = translate((flex_t)i, 0, 0);
    }
    snprintf(g_nodes[6].name, 32, "k_lhand");
    snprintf(g_nodes[12].name, 32, "k_rhand");
    snprintf(g_nodes[19].name, 32, "sbx_rsock");
    g_nodes[6].meshIdx = 0;
    g_nodes[12].meshIdx = 0;
    g_meshes[0].numVertices = 4; g_meshes[0].aVertices = g_handVerts;
    g_meshes[1].numVertices = 3; g_meshes[1].aVertices = g_hiltVerts;
    memset(&g_body, 0, sizeof(g_body));
    g_body.numHNodes = NN; g_body.aHierarchyNodes = g_nodes; g_body.numGeos = 1;
    g_body.aGeos[0].numMeshes = 1; g_body.aGeos[0].aMeshes = &g_meshes[0];
    memset(&g_hilt, 0, sizeof(g_hilt));
    g_hilt.numGeos = 1; g_hilt.aGeos[0].numMeshes = 1; g_hilt.aGeos[0].aMeshes = &g_meshes[1];
    memset(&g_pup, 0, sizeof(g_pup));
    g_pup.aJoints[JOINTTYPE_PRIMARYWEAP] = 12;
    g_pup.aJoints[JOINTTYPE_SECONDARYWEAP] = 6;
    memset(&g_info, 0, sizeof(g_info));
    g_info.rd_thing.model3 = &g_hilt;
    memset(&g_player, 0, sizeof(g_player));
    g_player.jkFlags = JKFLAG_SABERON | JKFLAG_DUALSABERS;
    g_player.pPuppetClass = &g_pup;
    g_player.renderData.type = RD_THING_MODEL3;
    g_player.renderData.model3 = &g_body;
    g_player.renderData.paJointMatrices = g_joints;
    g_player.playerInfo = &g_info;
}

static void test_second_hilt(void)
{
    setup();
    CHECK(jkPlayer_HasSecondHilt(&g_player) == 1);            /* twin stance: second weapon on the left hand */
    g_player.jkFlags = JKFLAG_SABERON;
    CHECK(jkPlayer_HasSecondHilt(&g_player) == 0);            /* one saber */
    g_player.jkFlags = JKFLAG_SABERON | JKFLAG_DUALSABERS;
    g_pup.aJoints[JOINTTYPE_SECONDARYWEAP] = 19;
    CHECK(jkPlayer_HasSecondHilt(&g_player) == 0);            /* staff: the far blade is on a socket, no hilt there */
    g_pup.aJoints[JOINTTYPE_SECONDARYWEAP] = 12;
    CHECK(jkPlayer_HasSecondHilt(&g_player) == 0);            /* both on one joint */
    g_pup.aJoints[JOINTTYPE_SECONDARYWEAP] = 40;
    CHECK(jkPlayer_HasSecondHilt(&g_player) == 0);            /* past the model's nodes */
    g_pup.aJoints[JOINTTYPE_SECONDARYWEAP] = 6;
    snprintf(g_nodes[6].name, 32, "K_LHAND");
    CHECK(jkPlayer_HasSecondHilt(&g_player) == 1);            /* names are compared without case */
    g_player.pPuppetClass = NULL;
    CHECK(jkPlayer_HasSecondHilt(&g_player) == 0);
}

static void test_grip(void)
{
    rdMatrix34 out, joint;
    setup();
    /* Fist middle 0.004; hilt middle -0.012: slid 0.004 - (-0.012) = 0.016,
     * then capped at the hilt's length (0.024) */
    CHECK(NEAR(jkPlayer_GetGripOffset(&g_player, 6), 0.016));
    joint = translate(1, 2, 3);
    rdMatrix34* p = jkPlayer_GripMatrix(&g_player, 6, &joint, &out);
    CHECK(p == &out);
    CHECK(NEAR(out.scale.x, 1) && NEAR(out.scale.y, 2.016) && NEAR(out.scale.z, 3));
    CHECK(NEAR(out.lvec.y, 1) && NEAR(out.rvec.x, 1));         /* not turned */

    /* Reverse grip: turned end over end about the fist's middle (rvec and lvec
     * negated), its origin at (low + high) - offset along the hand */
    g_player.jkFlags |= JKFLAG_REVERSEGRIP;
    CHECK(jkPlayer_HasReverseGrip(&g_player) == 1);
    p = jkPlayer_GripMatrix(&g_player, 6, &joint, &out);
    CHECK(p == &out);
    CHECK(NEAR(out.scale.y, 2 + (-0.002 + 0.010) - 0.016));
    CHECK(NEAR(out.lvec.y, -1) && NEAR(out.rvec.x, -1) && NEAR(out.uvec.z, 1));

    /* The reverse grip needs both flags */
    g_player.jkFlags = JKFLAG_SABERON | JKFLAG_REVERSEGRIP;
    CHECK(jkPlayer_HasReverseGrip(&g_player) == 0);
    /* One saber: no offset, the joint itself */
    CHECK(NEAR(jkPlayer_GetGripOffset(&g_player, 12), 0));
    CHECK(jkPlayer_GripMatrix(&g_player, 12, &joint, &out) == &joint);
    /* No hand mesh to go by: no offset */
    g_player.jkFlags = JKFLAG_SABERON | JKFLAG_DUALSABERS;
    g_nodes[6].meshIdx = 7;
    CHECK(NEAR(jkPlayer_GetGripOffset(&g_player, 6), 0));
    g_nodes[6].meshIdx = 0;
    /* A long fist offset is capped at the hilt's own length */
    g_handVerts[1].y = 0.090f;
    CHECK(NEAR(jkPlayer_GetGripOffset(&g_player, 6), 0.024));
    g_handVerts[1].y = 0.010f;
}

static void test_joint_matrix(void)
{
    rdMatrix34 out;
    static rdHierarchyNode baseNodes[NN];
    static rdModel3 baseModel;
    static SithThing tpl;
    setup();
    /* A joint the model has: its own matrix */
    CHECK(jkPlayer_JointMatrix(&g_player, 19, &out) == &g_joints[19]);
    /* A skin made on the original skeleton has 18 nodes: 18 and 19 come from
     * the template's model, set on their parent found by name */
    g_body.numHNodes = 18;
    CHECK(jkPlayer_JointMatrix(&g_player, 19, &out) == NULL);   /* no template model */
    memcpy(baseNodes, g_nodes, sizeof(baseNodes));
    baseNodes[19].parent = &baseNodes[12];
    baseNodes[19].pivot = (rdVector3){0, 0, 0};
    baseNodes[19].posRotMatrix = translate(0, 0.05f, 0);
    baseNodes[19].posRotMatrix.rvec.x = -1; baseNodes[19].posRotMatrix.lvec.y = -1; /* turned about */
    memset(&baseModel, 0, sizeof(baseModel));
    baseModel.numHNodes = NN; baseModel.aHierarchyNodes = baseNodes;
    memset(&tpl, 0, sizeof(tpl));
    tpl.renderData.type = RD_THING_MODEL3; tpl.renderData.model3 = &baseModel;
    g_player.pTemplate = &tpl;
    g_joints[12] = translate(1, 2, 3);
    rdMatrix34* p = jkPlayer_JointMatrix(&g_player, 19, &out);
    CHECK(p == &out);
    if (p)
    {
        CHECK(NEAR(out.scale.x, 1) && NEAR(out.scale.y, 2.05) && NEAR(out.scale.z, 3));
        CHECK(NEAR(out.lvec.y, -1) && NEAR(out.rvec.x, -1));
    }
    /* The parent's pivot is taken off in the parent's frame, after the node's
     * own turn and offset, as rdThing_AccumulateMatrices does */
    g_nodes[12].pivot = (rdVector3){0, 0.01f, 0};
    p = jkPlayer_JointMatrix(&g_player, 19, &out);
    CHECK(p && NEAR(out.scale.y, 2.05 - 0.01));
    g_nodes[12].pivot = (rdVector3){0, 0, 0};
    /* A parent the skin doesn't have */
    snprintf(g_nodes[12].name, 32, "renamed");
    CHECK(jkPlayer_JointMatrix(&g_player, 19, &out) == NULL);
    snprintf(g_nodes[12].name, 32, "k_rhand");
    /* Past the template's nodes too */
    CHECK(jkPlayer_JointMatrix(&g_player, 25, &out) == NULL);
    CHECK(jkPlayer_JointMatrix(&g_player, -1, &out) == NULL);
}

static const char* SBX_RECIPE =
    "# SBX Special Edition. Only OpenJKDF2 builds with key retargeting (JKWeb) read this file.\n"
    "#\n"
    "section: retarget\n"
    "source 3do\\ky.3do retail\n"
    "target 3do\\ky.3do retail\n"
    "bones 1\n"
    "@0      @0           ref\n"
    "end\n"
    "\n"
    "section: own\n"
    "keys 1\n"
    "sbx_twin.key      sbx_twin0.key\n"
    "end\n";

static void load(const char* recipe) { g_fileText = recipe; sithKeyRetarget_Reset(); }

static void test_key_swap(void)
{
    rdKeyframe kf;
    char path[128];

    load(SBX_RECIPE);
    CHECK(sithKeyRetarget_FindSwap("sbx_twin.key") && !strcmp(sithKeyRetarget_FindSwap("sbx_twin.key"), "sbx_twin0.key"));
    CHECK(sithKeyRetarget_FindSwap("SBX_TWIN.KEY") != NULL);      /* scripts name keys in any case */
    CHECK(sithKeyRetarget_FindSwap("sbx_twin0.key") == NULL);
    CHECK(sithKeyRetarget_FindSwap("@0") == NULL);                /* the retarget section swaps nothing */
    CHECK(g_opens == 1 && g_closes == 1 && !g_open);              /* read once per world, and closed */

    /* The key loads from the swapped file, under the name it was asked for */
    memset(&kf, 0, sizeof(kf));
    snprintf(path, sizeof(path), "3do\\key\\%s", "sbx_twin.key");
    CHECK(sithKeyRetarget_LoadEntry("sbx_twin.key", path, &kf) == 1);
    CHECK(!strcmp(g_lastKeyPath, "3do\\key\\sbx_twin0.key"));
    CHECK(!strcmp(kf.name, "sbx_twin.key"));
    CHECK(kf.namecrc == stdCrc32("sbx_twin.key", strlen("sbx_twin.key")));
    /* Any other key loads from its own file */
    memset(&kf, 0, sizeof(kf));
    CHECK(sithKeyRetarget_LoadEntry("kystand1.key", "3do\\key\\kystand1.key", &kf) == 1);
    CHECK(!strcmp(g_lastKeyPath, "3do\\key\\kystand1.key") && !strcmp(kf.name, "kystand1.key"));
    /* A swap whose file is missing falls back to the key's own file */
    g_missingKey = "sbx_twin0.key";
    memset(&kf, 0, sizeof(kf));
    CHECK(sithKeyRetarget_LoadEntry("sbx_twin.key", "3do\\key\\sbx_twin.key", &kf) == 1);
    CHECK(!strcmp(g_lastKeyPath, "3do\\key\\sbx_twin.key") && !strcmp(kf.name, "sbx_twin.key"));
    g_missingKey = NULL;

    /* Each world reads the recipe again */
    int opens = g_opens;
    sithKeyRetarget_Reset();
    CHECK(sithKeyRetarget_FindSwap("sbx_twin.key") != NULL && g_opens == opens + 1);

    /* No recipe, or one JKWeb rejects: nothing is swapped */
    load(NULL);
    CHECK(sithKeyRetarget_FindSwap("sbx_twin.key") == NULL);
    load("section: own\nkeys 1\nsbx_twin.key sbx_twin0.key\nend\n");                         /* no source, target or bones */
    CHECK(sithKeyRetarget_FindSwap("sbx_twin.key") == NULL);
    load("source 3do\\ky.3do retail\ntarget 3do\\ky.3do retail\nbones 1\n@0 @0 ref\nend\n"
         "section: own\nkeys 1\nsbx_twin.key sbx_twin0.key\nend\nsomething else\n");        /* a line JKWeb can't read */
    CHECK(sithKeyRetarget_FindSwap("sbx_twin.key") == NULL && !g_open);
    load("source 3do\\ky.3do retail\ntarget 3do\\ky.3do retail\nbones 1\n@0 @0 sideways\nend\n"
         "section: own\nkeys 1\nsbx_twin.key sbx_twin0.key\nend\n");                         /* an unknown bone mode */
    CHECK(sithKeyRetarget_FindSwap("sbx_twin.key") == NULL);
    load("source 3do\\ky.3do retail\ntarget 3do\\ky.3do retail\nbones 1\n@0 @0 ref\nend\n"
         "section: own\nkeys 2\nsbx_twin.key sbx_twin0.key\nend\n");                         /* fewer keys than it says */
    CHECK(sithKeyRetarget_FindSwap("sbx_twin.key") == NULL);
    load("source 3do\\ky.3do retail\ntarget 3do\\ky.3do retail\nbones 1\n@0 @0 ref\nend\n"
         "section: own\nkeys 1\nrt_x.key x.key steady 0.5\nend\n");                          /* "steady" isn't allowed in own */
    CHECK(sithKeyRetarget_FindSwap("rt_x.key") == NULL);

    /* Own keys JKWeb changes as it builds them (a speed, upper, legs) stay
     * their own files here; an explicit speed of 1 changes nothing */
    load("source 3do\\ky.3do retail\ntarget 3do\\ky.3do retail\nbones 1\n@0 @0 ref\nend\n"
         "section: own\nkeys 5\n"
         "a.key a0.key 1.5\n"
         "b.key b0.key upper\n"
         "c.key c0.key 1 legs ls_walk.key\n"
         "d.key d0.key 1\n"
         "e.key e0.key\n"
         "end\n");
    CHECK(sithKeyRetarget_FindSwap("a.key") == NULL);
    CHECK(sithKeyRetarget_FindSwap("b.key") == NULL);
    CHECK(sithKeyRetarget_FindSwap("c.key") == NULL);
    CHECK(sithKeyRetarget_FindSwap("d.key") && !strcmp(sithKeyRetarget_FindSwap("d.key"), "d0.key"));
    CHECK(sithKeyRetarget_FindSwap("e.key") && !strcmp(sithKeyRetarget_FindSwap("e.key"), "e0.key"));
    /* Retarget-section keys are never swapped (JKWeb would build them) */
    load("source 3do\\bo.3do retail\ntarget 3do\\ky.3do retail\nbones 1\ntorso k_torso ref\nkeys 1\nrt_bochop.key bochop.key\nend\n");
    CHECK(sithKeyRetarget_FindSwap("rt_bochop.key") == NULL);
}

int main(void)
{
    test_second_hilt();
    test_grip();
    test_joint_matrix();
    test_key_swap();
    if (g_failures)
    {
        fprintf(stderr, "%d check(s) failed\n", g_failures);
        return 1;
    }
    puts("PASS dual-saber helper: second hilt, grip offset, reverse grip, missing joints, key swap");
    return 0;
}
