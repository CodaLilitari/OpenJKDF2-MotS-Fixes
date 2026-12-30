/* SPDX-License-Identifier: AGPL-3.0-only
 * OpenJedaii integration for Jones3DEX. This unit belongs only to the
 * optional game processes. The regular OpenJedaii player does not link it.
 */
#include "ojIndyRuntime.h"
#include "indyLevel.h"

#include <Jones3D/Main/JonesData.h>
#include <Jones3D/Main/JonesDataLocate.h>
#include <sith/Cog/sithCog.h>
#include <sith/Dss/sithGamesave.h>
#include <sith/Engine/sithCamera.h>
#include <sith/Gameplay/sithPlayer.h>
#include <sith/Gameplay/sithTime.h>
#include <sith/Main/sithMain.h>
#include <sith/World/sithSector.h>
#include <sith/World/sithWorld.h>
#include <std/General/stdDisplay.h>
#include <std/General/stdFnames.h>

#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

static unsigned selected;
static const char *levelFile;
static char levelDigest[JONESDATA_HASH_SIZE];
static int fileRead;
static int shot = -1;
static int probe = -1;
static int loading;
static int view = -1;
static int cog = -1;
static int cogLinks, cogStarted, cogFailed;
static size_t cogSlots, cogRows, cogRefs, cogTotal;
static const SithCog *watchedCog;
static uint64_t cogMessages;
static int observed;
static int loaded;
static int captured;

static int parseIndex(const char *value, int *out)
{
    int n = 0;
    if (*out >= 0 || !value || !*value) return 0;
    for (; *value; ++value) {
        if (*value < '0' || *value > '9' || n > (INT_MAX - (*value - '0')) / 10) return 0;
        n = n * 10 + (*value - '0');
    }
    *out = n;
    return 1;
}

static int invalid(const char *message)
{
    fprintf(stderr, "OpenJedaii Indy: %s\n", message);
    return 0;
}

int ojIndy_RuntimeOptions(int *argc, char **argv, int headless)
{
    int kept = 1, gpu = 0, fixed = 0, runs = 0;
    for (int i = 1; i < *argc; ++i) {
        const char *arg = argv[i];
        const char *next = i + 1 < *argc ? argv[i+1] : NULL;
        if (!strcmp(arg, "--data")) {
            if (!next || !*next) return invalid("--data expects a game directory");
            /* Windowed startup probes the data before JonesBabylon_Run reads
             * --data. Seed that first probe and keep the original pair so
             * a fresh profile and any later reset use the same install. */
            if (!headless) JonesDataLocate_SetDataPath(next);
            argv[kept++] = argv[i];
            argv[kept++] = argv[++i];
        } else if (!strcmp(arg, "--oj-file")) {
            if (levelFile || !next || !*next) return invalid("choose one campaign CND file");
            levelFile = argv[++i];
        } else if (!strcmp(arg, "--oj-level")) {
            if (selected || !(selected = ojIndy_LevelNumber(next)))
                return invalid("choose one campaign CND from -indy --list");
            ++i;
        } else if (!strcmp(arg, "--oj-shot")) {
            if (!parseIndex(next, &shot) || !shot)
                return invalid("--oj-shot expects one positive gameplay frame");
            ++i;
        } else if (!strcmp(arg, "--oj-view")) {
            if (!parseIndex(next, &view) || !view)
                return invalid("--oj-view expects one positive gameplay frame");
            ++i;
        } else if (!strcmp(arg, "--oj-cog-links")) {
            if (cogLinks) return invalid("--oj-cog-links may be requested only once");
            cogLinks = 1;
        } else if (!strcmp(arg, "--oj-cog")) {
            if (!parseIndex(next, &cog))
                return invalid("--oj-cog expects one non-negative world COG index");
            ++i;
        } else if (!strcmp(arg, "--oj-probe")) {
            if (!parseIndex(next, &probe))
                return invalid("--oj-probe expects one non-negative world surface index");
            ++i;
        } else {
            if (!strcmp(arg, "--render")) gpu = next && !strcmp(next, "gpu");
            if (!strcmp(arg, "--load")) {
                if (loading || !next || !*next) return invalid("--load expects one save file");
                loading = 1;
            }
            if (!strcmp(arg, "--fixed-tick")) fixed = 1;
            if (!strcmp(arg, "--runs")) runs = 1;
            argv[kept++] = argv[i];
        }
    }
    if (levelFile && !selected) return invalid("launch the file through the OpenJedaii player");
    if (loading && selected && !levelFile)
        return invalid("choose --load or --level, not both");
    if ((cog >= 0 || cogLinks) && (loading || !selected))
        return invalid("--oj-cog and --oj-cog-links need a fresh --level or --file start");
    if ((shot >= 0 || probe >= 0 || view >= 0 || cog >= 0 || cogLinks) && (!headless || fixed || runs))
        return invalid("gameplay probes require one headless run without --fixed-tick or --runs");
    if (shot >= 0 && !gpu) return invalid("--oj-shot requires --render gpu");
    if (levelFile && !JonesData_Sha256File(levelFile, levelDigest, sizeof(levelDigest)))
        return invalid("cannot identify the selected CND");
    *argc = kept;
    argv[kept] = NULL;
    return 1;
}

/* Observe the normal loader once. A later quickload or level transition
 * must never substitute its slot for a missing one in the opening world. */
void ojIndy_CogRange(size_t count, size_t *first, size_t *end)
{
    *first = *end = 0;
    if ((cog < 0 && !cogLinks) || cogStarted) return;
    cogStarted = 1;
    cogSlots = count;
    if (cog >= 0 && (size_t)cog >= count) {
        fprintf(stderr, "\nOpenJedaii Indy: --oj-cog %d outside world with %" PRIu64 " slots\n",
                cog, (uint64_t)count);
        cogFailed = 1;
        return;
    }
    if (cogLinks && count > 1024) {
        invalid("--oj-cog-links exceeds 1024 slots, select one with --oj-cog");
        cogFailed = 1;
        return;
    }
    *first = cogLinks ? 0 : (size_t)cog;
    *end = cogLinks ? count : *first + 1;
}

/* Parameter indices include all nonlocal declarations. Only these four
 * kinds have a world index. Registration is observed at the insertion
 * point, independently of whether the mask can match a sender. */
void ojIndy_CogRef(size_t slot, size_t parameter, const SithCogSymbolRef *ref,
                   const SithCogSymbol *symbol, size_t added)
{
    const char *kind;
    switch (ref->type) {
        case SITHCOG_SYM_REF_THING:   kind = "thing"; break;
        case SITHCOG_SYM_REF_SECTOR:  kind = "sector"; break;
        case SITHCOG_SYM_REF_SURFACE: kind = "surface"; break;
        case SITHCOG_SYM_REF_COG:     kind = "cog"; break;
        default: return;
    }
    if (cogFailed) return;
    if (parameter >= SITHCOGSCRIPT_MAXSYMREFS || added > 1 || cogTotal >= 8192) {
        invalid("invalid COG observation or more than 8192 indexed references");
        cogFailed = 1;
        return;
    }
    fprintf(stderr, "\nOpenJedaii cog-ref slot=%u parameter=%u kind=%s value=%d "
                    "linkId=%d mask=%u registered=%u\n",
            (unsigned)slot, (unsigned)parameter, kind, symbol->value.val.intValue, ref->linkId,
            (unsigned)ref->mask, (unsigned)added);
    ++cogRefs;
    ++cogTotal;
}

void ojIndy_CogDone(size_t slot, const SithCog *instance, size_t parameters)
{
    if (cogFailed) return;
    if (parameters > SITHCOGSCRIPT_MAXSYMREFS || cogRefs > parameters) {
        invalid("inconsistent COG parameter count");
        cogFailed = 1;
        return;
    }
    const char *name = instance->pScript->aName;
    fprintf(stderr, "\nOpenJedaii cog slot=%u worldSlots=%" PRIu64 " nameHex=", (unsigned)slot, (uint64_t)cogSlots);
    for (size_t i = 0; i < sizeof(instance->pScript->aName) && name[i]; ++i)
        fprintf(stderr, "%02x", (unsigned)(unsigned char)name[i]);
    fprintf(stderr, " parameters=%u references=%u\n", (unsigned)parameters, (unsigned)cogRefs);
    ++cogRows;
    cogRefs = 0;
    if (cog >= 0 && slot == (size_t)cog) watchedCog = instance;
}

/* Count every accepted handler, including nested sends, but never let a
 * per-frame message flood the log. Resuming a sleeping handler is not entry. */
void ojIndy_CogHandler(const SithCog *instance)
{
    if (!watchedCog || instance != watchedCog) return;
    if (++cogMessages <= 32)
        fprintf(stderr, "\nOpenJedaii handler slot=%d timeMs=%" PRIu32 " message=%d address=%" PRIu64
                        " sender=%d:%d source=%d:%d linkId=%d\n",
                cog, (uint32_t)sithTime_g_msecGameTime, (int)instance->execMsgType,
                (uint64_t)instance->execPos, (int)instance->senderType, (int)instance->senderIdx,
                (int)instance->sourceType, (int)instance->sourceIdx, (int)instance->linkId);
}

void ojIndy_CogStop(void)
{
    watchedCog = NULL;
}

unsigned ojIndy_StartLevel(void)
{
    /* A loose CND can accompany a save. Retain its logical mission for
     * JonesFile, but start through the restore path to keep the inventory. */
    return loading ? 0 : selected;
}

int ojIndy_CheckSaveLevel(const char *name)
{
    if (loading && levelFile && ojIndy_LevelNumber(name) != selected)
        return invalid("the save and the selected CND belong to different missions");
    return 1;
}

/* The active override follows the mission, not the name of its export.
 * Stock includes later missions when playing on from a custom level. */
const char *ojIndy_LevelDigest(const char *name)
{
    return levelFile && ojIndy_LevelNumber(name) == selected ? levelDigest : NULL;
}

int ojIndy_CheckEdit(void)
{
    char current[JONESDATA_HASH_SIZE];
    if (!levelFile) return 1;
    return (JonesData_Sha256File(levelFile, current, sizeof(current)) &&
            !strcmp(current, levelDigest)) ||
           invalid("the CND changed during play. Reopen the original export");
}

int ojIndy_LoadSave(void)
{
    return loading;
}

/* The game recognizes a level-start restore by its filename prefix.
 * Its helper strips DOS separators only. Keep the path intact for I/O. */
const char *ojIndy_SaveName(const char *path)
{
    if (!path) return "";
    const char *name = stdFnames_FindMedName(path);
    const char *slash = strrchr(name, '/');
    return slash ? slash + 1 : name;
}

/* Override exactly one game-relative resource, even when a different loose
 * copy is present in the working directory. Keep the logical filename on
 * the game handle so saves, COGs and resource names retain their identity. */
static int isMissionPath(const char *path)
{
    return path && (path[0] == 'n' || path[0] == 'N') &&
           (path[1] == 'd' || path[1] == 'D') && (path[2] == 'y' || path[2] == 'Y') &&
           (path[3] == '/' || path[3] == '\\') && ojIndy_LevelNumber(path+4) == selected;
}

const char *ojIndy_LevelFile(const char *path, const char *mode)
{
    return levelFile && !strcmp(mode,"rb") && isMissionPath(path) ? levelFile : NULL;
}

/* JonesFile calls this only after reading a disk handle, never a GOB.
 * Preflight inspection in the player cannot produce this signal. */
size_t ojIndy_LevelRead(const char *path, size_t bytes)
{
    if (levelFile && !fileRead && bytes && isMissionPath(path)) {
        fileRead = 1;
        fprintf(stderr, "OpenJedaii file read level=%s\n", ojIndy_LevelName(selected));
    }
    return bytes;
}

/* A one-millisecond startup yield resumes strictly after its deadline.
 * At t=1 the level-start save would send user0 to a still-sleeping master.
 * In Canyonlands the startup then resumes after the intro, addresses five
 * destroyed plates and switches the player back to the cinematic camera.
 * Keep the save pending across this boundary. Do not change COG sleep
 * semantics, intentional long sleeps, ordinary saves, or restores. */
int ojIndy_DeferStartSave(void)
{
    if (sithTime_g_msecGameTime > 1) return 0;
    const char *path = NULL;
    if (sithGamesave_GetState(&path) != SITHGAMESAVE_SAVE || !path) return 0;
    const SithCog *master = sithCog_g_pMasterCog;
    if (!master || master->execMsgType != SITHCOG_MSG_STARTUP ||
        master->status != SITHCOG_STATUS_SLEEPING || master->statusParams[0] != 1) return 0;
    const char *prefix = sithGetAutoSaveFilePrefix();
    const char *name = ojIndy_SaveName(path);
    if (!prefix || !*prefix || strncmp(name, prefix, strlen(prefix))) return 0;
    if (view >= 0)
        fprintf(stderr, "OpenJedaii startup pending at %u ms, deferring level-start autosave\n",
                (unsigned)sithTime_g_msecGameTime);
    return 1;
}

/* The live world may have loaded a static material or resolved a duplicate
 * name. Report what was actually bound to this face, including its size.
 * Encode the filename as bytes so a mod cannot split a record over lines. */
static int observeSurface(const SithWorld *world, size_t frame)
{
    if (!world->aSurfaces || (size_t)probe >= world->numSurfaces)
        return invalid("surface probe is out of range in the loaded world");
    const rdFace *face = &world->aSurfaces[probe].face;
    const rdMaterial *mat = face->pMaterial;
    fprintf(stderr, "OpenJedaii probe frame=%" PRIu64 " surface=%d material=%d width=%u height=%u "
                    "cels=%" PRIu64 " cel=%d nameHex=",
            (uint64_t)frame, probe, mat ? mat->num : -1, mat ? mat->width : 0u,
            mat ? mat->height : 0u, mat ? (uint64_t)mat->numCels : 0, face->matCelNum);
    if (mat) {
        for (size_t i = 0; i < sizeof(mat->aName) && mat->aName[i]; ++i)
            fprintf(stderr, "%02x", (unsigned)(unsigned char)mat->aName[i]);
    }
    fputc('\n', stderr);
    return 1;
}

/* Emit one snapshot at a requested gameplay frame. A visited surface can
 * still be clipped or occluded, so this is not proof of visible pixels. */
static int observeView(const SithWorld *world, size_t frame, int drewScene)
{
    const SithThing *p = sithPlayer_g_pLocalPlayerThing;
    const SithCamera *cam = sithCamera_g_pCurCamera;
    int index = -1;
    if (!p || !cam) return invalid("no player or camera at the requested frame");
    for (int i = 0; i < 7; ++i)
        if (cam == &sithCamera_g_aCameras[i]) index = i;
    int visited = -1;
    if (probe >= 0 && (size_t)probe < world->numSurfaces && world->aSurfaces)
        visited = drewScene && world->aSurfaces[probe].renderTick == sithMain_g_curRenderTick;
    fprintf(stderr, "OpenJedaii view frame=%" PRIu64 " camera=%d sector=%d playerSector=%d "
                    "controlsDisabled=%d "
                    "invisible=%d thingDisabled=%d visited=%d pos=%.6f,%.6f,%.6f forward=%.6f,%.6f,%.6f\n",
            (uint64_t)frame, index, cam->pSector ? sithSector_GetSectorIndex(cam->pSector) : -1,
            p->pInSector ? sithSector_GetSectorIndex(p->pInSector) : -1,
            !!(p->thingInfo.actorInfo.flags & SITH_AF_CONTROLSDISABLED),
            !!(p->flags & SITH_TF_INVISIBLE), !!(p->flags & SITH_TF_DISABLED), visited,
            (double)cam->orient.dvec.x, (double)cam->orient.dvec.y, (double)cam->orient.dvec.z,
            (double)cam->orient.lvec.x, (double)cam->orient.lvec.y, (double)cam->orient.lvec.z);
    observed = 1;
    return 1;
}

static int saveFrame(size_t frame)
{
    char path[48];
    snprintf(path, sizeof(path), "frame-%" PRIu64 ".bmp", (uint64_t)frame);
    /* Never silently accept or replace an earlier capture. */
    FILE *reservation = fopen(path, "wbx");
    if (!reservation) return invalid("gameplay capture path exists or is not writable");
    if (fclose(reservation) != 0 || stdDisplay_SaveScreen(path) != 0)
        return invalid("gameplay capture failed");
    captured = 1;
    fprintf(stderr, "OpenJedaii capture frame=%" PRIu64 " file=%s\n", (uint64_t)frame, path);
    return 1;
}

/* Called at the gameplay present site only. The renderer also presents
 * loading maps, movies and menu frames, all outside this counter. */
int ojIndy_AfterPresent(size_t frame, int drewScene, int presentResult)
{
    int due = shot > 0 && frame == (size_t)shot;
    int sample = view > 0 && frame == (size_t)view;
    if ((loaded || (!selected && probe < 0 && view < 0 && !loading)) && !due && !sample) return 1;
    const SithWorld *world = sithWorld_g_pCurrentWorld;
    if (!world || !memchr(world->aName, 0, sizeof(world->aName)))
        return invalid("no active world at gameplay frame");
    unsigned level = ojIndy_LevelNumber(ojIndy_SaveName(world->aName));
    int first = !loaded;
    if (first) {
        if (levelFile && !fileRead) return invalid("the game did not read the selected CND file");
        if (selected && level != selected) return invalid("loaded a different world than requested");
        fprintf(stderr, "OpenJedaii world frame=%" PRIu64 " level=%s "
                        "sectors=%" PRIu64 " surfaces=%" PRIu64 "\n",
                (uint64_t)frame, level ? ojIndy_LevelName(level) : "custom",
                (uint64_t)world->numSectors, (uint64_t)world->numSurfaces);
        loaded = 1;
    }
    if (probe >= 0 && ((first && shot < 0) || due) && !observeSurface(world, frame)) return 0;
    if (sample && !observeView(world, frame, drewScene)) return 0;
    if (!due) return 1;
    if (!drewScene || presentResult) return invalid("requested gameplay frame was not drawn and presented");
    return saveFrame(frame);
}

int ojIndy_Finish(int result)
{
    if (!result && (cog >= 0 || cogLinks) &&
        (cogFailed || !cogStarted || cogRows != (cogLinks ? cogSlots : 1))) {
        if (!cogFailed) invalid("no complete COG observation in the opening world");
        return 2;
    }
    if (!result && ((shot >= 0 && !captured) || (view >= 0 && !observed) ||
                    ((selected || loading || probe >= 0) && !loaded))) {
        invalid("run ended before the requested world or gameplay frame");
        return 2;
    }
    if (!result && cogLinks)
        fprintf(stderr, "\nOpenJedaii links worldSlots=%u references=%u\n", (unsigned)cogRows, (unsigned)cogTotal);
    if (!result && cog >= 0)
        fprintf(stderr, "\nOpenJedaii handlers slot=%d total=%" PRIu64 "\n", cog, cogMessages);
    return result;
}
