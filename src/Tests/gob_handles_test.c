/*
 * run_gob_handles_test.py puts the production jkRes_FileOpen and jkRes_FileClose
 * in the place marked below. A GOB has 16 handles, and the game asks for jk_.cd
 * at every movie whose file is missing. stdGob_FileOpen serves loose files from
 * resource/ as well, so it is found through the episode's GOB first and then as
 * the loose file itself. Neither may stay open.
 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define LEC_PATH_SEPARATOR_CHR '/'
#define HANDLES 16

typedef intptr_t stdFile_t;
typedef struct { int bUsed; } GobFileHandle;
typedef struct { const char *aFiles[4]; GobFileHandle aHandles[HANDLES]; } Gob;
typedef struct { char name[128]; int32_t numGobs; Gob *gobs[4]; } jkResGobDirectory;
typedef struct { jkResGobDirectory aGobDirectories[5]; } jkRes;
typedef struct
{
    int32_t bOpened;
    char fpath[128];
    int32_t useLowLevel;
    stdFile_t fsHandle;
    GobFileHandle *gobHandle;
} jkResFile;
typedef struct
{
    stdFile_t (*fileOpen)(const char *, const char *);
    int (*fileClose)(stdFile_t);
} HostServices;

static jkRes jkRes_gCtx;
static jkResFile jkRes_aFiles[32];
static char jkRes_idkGobPath[128];

static const char *loose[] = {"resource/jk_.cd", "resource/both.mat", "episode/JK1/both.mat", "mods.txt"};
static int looseOpen[4];

static stdFile_t low_open(const char *path, const char *mode)
{
    (void)mode;
    for (int i = 0; i < 4; ++i)
        if (!strcmp(path, loose[i])) {
            ++looseOpen[i];
            return i + 1;
        }
    return 0;
}

static int low_close(stdFile_t file)
{
    assert(file >= 1 && file <= 4 && looseOpen[file - 1] > 0);
    --looseOpen[file - 1];
    return 0;
}

static HostServices lowLevel = {low_open, low_close};
static HostServices *pLowLevelHS = &lowLevel;

static GobFileHandle *stdGob_FileOpen(Gob *gob, const char *name)
{
    int found = 0;
    for (int i = 0; i < 4 && gob->aFiles[i]; ++i)
        found |= !strcmp(gob->aFiles[i], name);
    for (int i = 0; found && i < HANDLES; ++i)
        if (!gob->aHandles[i].bUsed) {
            gob->aHandles[i].bUsed = 1;
            return &gob->aHandles[i];
        }
    return NULL;
}

static void stdGob_FileClose(GobFileHandle *handle)
{
    assert(handle && handle->bUsed);
    handle->bUsed = 0;
}

#define stdString_snprintf snprintf
static void stdString_SafeStrCopy(char *out, const char *in, size_t size)
{
    snprintf(out, size, "%s", in);
}

int jkRes_FileClose(stdFile_t fd);

/* NATIVE_FUNCTIONS */

static int in_use(const Gob *gob)
{
    int count = 0;
    for (int i = 0; i < HANDLES; ++i)
        count += gob->aHandles[i].bUsed;
    return count;
}

static int loose_in_use(void)
{
    return looseOpen[0] + looseOpen[1] + looseOpen[2] + looseOpen[3];
}

int main(void)
{
    static Gob episode = {.aFiles = {"jk_.cd", "cog/lift.cog", "both.mat"}};
    static Gob resource = {.aFiles = {"jk_.cd", "cog/lift.cog", "saber.mat"}};

    strcpy(jkRes_gCtx.aGobDirectories[1].name, "episode/JK1");
    jkRes_gCtx.aGobDirectories[1].numGobs = 1;
    jkRes_gCtx.aGobDirectories[1].gobs[0] = &episode;
    strcpy(jkRes_gCtx.aGobDirectories[3].name, "resource");
    jkRes_gCtx.aGobDirectories[3].numGobs = 1;
    jkRes_gCtx.aGobDirectories[3].gobs[0] = &resource;

    /* Three times as many missing movies as a GOB has handles. */
    for (int movie = 0; movie < 3 * HANDLES; ++movie) {
        stdFile_t cd = jkRes_FileOpen("jk_.cd", "rb");
        assert(cd && jkRes_aFiles[cd - 1].useLowLevel); /* the loose file is the one that is read, as before */
        assert(!strcmp(jkRes_aFiles[cd - 1].fpath, "resource/jk_.cd"));
        assert(in_use(&episode) == 0 && loose_in_use() == 1);
        jkRes_FileClose(cd);
        assert(in_use(&episode) == 0 && in_use(&resource) == 0 && loose_in_use() == 0);

        /* A script inside of the GOB, while the level itself is being read from it. */
        stdFile_t script = jkRes_FileOpen("cog/lift.cog", "r");
        assert(script && !jkRes_aFiles[script - 1].useLowLevel);
        assert(in_use(&episode) == 1 && in_use(&resource) == 0);
        jkRes_FileClose(script);
    }

    /* Two loose files of the same name: the first one has to be closed too. */
    stdFile_t both = jkRes_FileOpen("both.mat", "rb");
    assert(both && looseOpen[2] == 0 && looseOpen[1] == 1 && in_use(&episode) == 0);
    jkRes_FileClose(both);
    assert(loose_in_use() == 0);

    /* Nothing found: nothing taken. */
    assert(!jkRes_FileOpen("nowhere.mat", "rb"));
    for (int i = 0; i < 32; ++i)
        assert(!jkRes_aFiles[i].bOpened);
    assert(in_use(&episode) == 0 && in_use(&resource) == 0 && loose_in_use() == 0);

    puts("gob handles: ok");
    return 0;
}
