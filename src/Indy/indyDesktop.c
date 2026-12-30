/*
 * Desktop entry point for OpenJedaii's Indy profile.
 * Inspect CND data before initializing video. Gameplay runs in a separate
 * application layer with its own Sith ABI, save directory and renderer.
 * --fly and --walk show a level in this engine instead, see indyGame.h.
 */
#include "indyDesktop.h"
#include "indyGame.h"
#include "indyLevel.h"

#include <SDL.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#else
#include <unistd.h>
#include <errno.h>
#endif

enum { PATH_CAP = 4096, ARG_CAP = 128 };
static const char *const banks[] = {"Jones3D.gob", "CD1.gob", "CD2.gob"};

typedef struct {
    const char *data, *file, *level;
    int inspect, list, headless, shared, version, fly, walk, scene, hasView, presses;
    const char *userDir, *shot;
    float view[5];
    ojIndyPress press[OJ_INDY_MAX_PRESSES];
    ojIndyRequest selection;
    const char *args[ARG_CAP];
    int count;
} Request;

typedef struct {
    char file[PATH_CAP];
    ojIndyDirectory index;
    int present;
} Bank;

static int fail(const char *problem)
{
    fprintf(stderr,"OpenJedaii Indy: %s\n",problem);
    return 2;
}

static int number(const char *s, int *out)
{
    if (!s || !*s || *out >= 0) return 0;
    int value = 0;
    for (; *s; ++s) {
        if (*s < '0' || *s > '9' || value > (INT_MAX - (*s-'0'))/10) return 0;
        value = value*10 + (*s-'0');
    }
    *out = value;
    return 1;
}

/* Where the camera stands and looks: X,Y,Z,PITCH,YAW */
static int place(const char *s, float out[5])
{
    for (int i = 0; i < 5; ++i) {
        char *end;
        double value = SDL_strtod(s ? s : "",&end);
        if (!s || end == s || !(value > -100000.0 && value < 100000.0) || *end != (i < 4 ? ',' : 0))
            return 0;
        out[i] = (float)value;
        s = end+1;
    }
    return 1;
}

/* KEY+KEY:FRAMES,KEY:FRAMES... returns how many, 0 if that isn't what it says. */
static int pressList(const char *s, ojIndyPress out[OJ_INDY_MAX_PRESSES])
{
    static const char *const names[] = {"forward","back","left","right","turnleft","turnright",
                                        "lookup","lookdown","up","down","shift","fly","use","wait"};
    int count = 0;
    while (s && count < OJ_INDY_MAX_PRESSES) {
        ojIndyPress press = {0,0};
        do {
            size_t length = strcspn(s,"+:,"), k = 0;
            while (k < SDL_arraysize(names) && (strlen(names[k]) != length || memcmp(names[k],s,length))) ++k;
            if (k == SDL_arraysize(names)) return 0;
            if (k+1 < SDL_arraysize(names)) press.keys |= (uint16_t)(1u << k);
            s += length;
        } while (*s++ == '+');
        if (s[-1] != ':') return 0;
        unsigned frames = 0;
        for (; *s >= '0' && *s <= '9' && frames <= 10000; ++s) frames = frames*10 + (unsigned)(*s-'0');
        if (!frames || frames > 10000 || (*s && *s != ',')) return 0;
        press.frames = (uint16_t)frames;
        out[count++] = press;
        if (!*s++) return count;
    }
    return 0;
}

static int parse(Request *r, int argc, char **argv)
{
    r->selection.material = r->selection.surface = -1;
    r->selection.fromSector = r->selection.toSector = -1;
    r->count = 1;
    for (int i = 2; i < argc; ++i) {
        const char *arg = argv[i];
        const char *value = i+1 < argc ? argv[i+1] : NULL;
        if (!strcmp(arg,"--data")) {
            if (!value || !*value || r->data) return 0;
            r->data = argv[++i];
        } else if (!strcmp(arg,"--file")) {
            if (!value || !*value || r->file) return 0;
            r->file = argv[++i];
        } else if (!strcmp(arg,"--level")) {
            if (r->level || !ojIndy_LevelNumber(value)) return 0;
            r->level = ojIndy_LevelName(ojIndy_LevelNumber(argv[++i]));
        } else if (!strcmp(arg,"--inspect")) r->inspect = 1;
        else if (!strcmp(arg,"--shared")) r->shared = 1;
        else if (!strcmp(arg,"--list")) r->list = 1;
        else if (!strcmp(arg,"--headless")) r->headless = 1;
        else if (!strcmp(arg,"--fly")) r->fly = 1;
        else if (!strcmp(arg,"--walk")) r->walk = 1;
        else if (!strcmp(arg,"--scene")) r->scene = 1;
        else if (!strcmp(arg,"--view")) {
            if (r->hasView || !place(value,r->view)) return 0;
            r->hasView = 1;
            ++i;
        } else if (!strcmp(arg,"--shot")) {
            if (!value || !*value || r->shot) return 0;
            r->shot = argv[++i];
        } else if (!strcmp(arg,"--press")) {
            if (r->presses || !(r->presses = pressList(value,r->press))) return 0;
            ++i;
        } else if (!strcmp(arg,"--user-dir")) {
            if (!value || !*value || r->userDir) return 0;
            r->userDir = argv[++i];
        }
        else if (!strcmp(arg,"--material")) {
            if (!number(value,&r->selection.material)) return 0;
            ++i;
        } else if (!strcmp(arg,"--surface")) {
            if (!number(value,&r->selection.surface)) return 0;
            ++i;
        } else if (!strcmp(arg,"--route")) {
            if (i+2 >= argc || !number(value,&r->selection.fromSector) ||
                !number(argv[i+2],&r->selection.toSector)) return 0;
            i += 2;
        } else {
            /* Runtime options remain separate arguments. Never build a shell
             * command or choose a program from the game data directory. */
            if (r->count >= ARG_CAP-10 || !strcmp(arg,"--oj-level") || !strcmp(arg,"--oj-file"))
                return 0;
            if (!strcmp(arg,"--version")) r->version = 1;
            r->args[r->count++] = arg;
        }
    }
    if (r->list && (r->inspect || r->level || r->file)) return 0;
    if (r->file && (r->level || (!r->inspect && !r->data))) return 0;
    if (r->shared && (r->level || r->file || !r->inspect)) return 0;
    if ((r->list || r->inspect) && ((!r->data && !r->file) || r->count != 1 || r->headless ||
                                    r->fly || r->walk || r->userDir)) return 0;
    if (r->fly && r->walk) return 0;
    if (r->fly || r->walk ? !r->data || r->headless || r->version : r->hasView || r->shot) return 0;
    if (r->presses && !r->shot) return 0;
    if (r->scene && (!r->walk || !r->shot || r->hasView)) return 0;
    if (!r->inspect && (r->selection.material >= 0 || r->selection.surface >= 0 ||
                        r->selection.fromSector >= 0)) return 0;
    return 1;
}

static uint32_t word(const uint8_t *p)
{
    return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int readAt(SDL_IOStream *stream, uint64_t offset, void *target, size_t amount)
{
    return SDL_SeekIO(stream,(Sint64)offset,SDL_IO_SEEK_SET) == (Sint64)offset &&
           SDL_ReadIO(stream,target,amount) == amount;
}

static int readIndex(Bank *bank)
{
    SDL_IOStream *stream = SDL_IOFromFile(bank->file,"rb");
    if (!stream) return 0;
    int ok = 0;
    uint8_t h[12], n[4];
    Sint64 size = SDL_GetIOSize(stream);
    if (size >= 16 && readAt(stream,0,h,12) && word(h+8) <= (uint64_t)size-4 &&
        readAt(stream,word(h+8),n,4) && word(n) <= OJ_INDY_MAX_GOB_FILES) {
        size_t bytes = 4 + (size_t)word(n)*OJ_INDY_GOB_ENTRY_SIZE;
        uint8_t *dir = (uint8_t *)malloc(bytes);
        if (dir && readAt(stream,word(h+8),dir,bytes))
            ok = ojIndy_IndexGob(h,(uint64_t)size,dir,bytes,&bank->index);
        free(dir);
    }
    SDL_CloseIO(stream);
    return ok;
}

static SDL_EnumerationResult SDLCALL findBank(void *context, const char *dir, const char *filename)
{
    Bank *set = (Bank *)context;
    for (int i = 0; i < 3; ++i) {
        if (SDL_strcasecmp(filename,banks[i])) continue;
        if (set[i].present || SDL_snprintf(set[i].file,PATH_CAP,"%s%s",dir,filename) >= PATH_CAP)
            return SDL_ENUM_FAILURE;
        set[i].present = 1;
    }
    return SDL_ENUM_CONTINUE;
}

static int locate(const char *root, Bank *set)
{
    static const char *const folders[] = {"","/Resource","/resource","/RESOURCE"};
    char dir[PATH_CAP];
    for (size_t j = 0; j < sizeof(folders)/sizeof(*folders); ++j) {
        SDL_PathInfo info;
        if (SDL_snprintf(dir,sizeof(dir),"%s%s",root,folders[j]) >= PATH_CAP) return 0;
        if (!SDL_GetPathInfo(dir,&info) || info.type != SDL_PATHTYPE_DIRECTORY) continue;
        if (!SDL_EnumerateDirectory(dir,findBank,set)) return 0;
        if (!set[0].present && !set[1].present && !set[2].present) continue;
        for (int i = 0; i < 3; ++i)
            if (set[i].present && !readIndex(&set[i])) return 0;
        return 1;
    }
    return 0;
}

static void jsonString(const char *s)
{
    putchar('"');
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p) {
        if (*p == '"' || *p == '\\') putchar('\\');
        if (*p < 32 || *p >= 127) printf("\\u%04x",(unsigned)*p);
        else putchar(*p);
    }
    putchar('"');
}

static void report(const ojIndyLevel *r, const ojIndyRequest *q, const char *source,
                   const char *sharedSource)
{
    printf("{\"game\":\"indy\",\"version\":3,\"level\":");
    jsonString(r->name);
    printf(",\"source\":");
    jsonString(source);
    printf(",\"bytes\":%u,\"gravity\":%.9g,\"geometryEnd\":%u,"
           "\"materials\":%u,\"vertices\":%u,\"uvs\":%u,\"sectors\":%u,\"surfaces\":%u,"
           "\"corners\":%u,\"adjoins\":%u,\"moveAdjoins\":%u,\"sharedMaterialReferences\":%u,"
           "\"header\":{\"models\":%u,\"cogScripts\":%u,\"cogs\":%u,\"templates\":%u,"
           "\"things\":%u,\"pvsBytes\":%u}",
           r->bytes,(double)r->gravity,r->geometryEnd,r->materials,r->vertices,r->texVertices,
           r->sectors,r->surfaces,r->corners,r->adjoins,r->movingPortals,r->staticReferences,
           r->models,r->scripts,r->cogs,r->templates,r->things,r->pvsBytes);
    if (r->materialIndex >= 0) {
        const ojIndyMaterial *m = &r->material;
        printf(",\"material\":{\"slot\":%d,\"name\":",r->materialIndex);
        jsonString(m->name);
        printf(",\"world\":");
        jsonString(sharedSource ? "jones3dstatic.cnd" : r->name);
        printf(",\"source\":");
        jsonString(sharedSource ? sharedSource : source);
        printf(",\"format\":\"%s\",\"width\":%u,\"height\":%u,\"cels\":%u,\"mips\":%u,"
               "\"bits\":%u,\"alphaBits\":%u,\"alphaShift\":%u,\"offset\":%u,"
               "\"bytes\":%u,\"references\":%u}",m->format,m->width,m->height,m->cels,
               m->mips,m->bits,m->alphaBits,m->alphaShift,m->firstByte,m->pixelBytes,m->references);
    }
    if (q->surface >= 0) {
        const ojIndySurface *s = &r->surface;
        if (s->material >= OJ_INDY_SHARED_BIT)
            printf(",\"sharedSlot\":%d",s->material-OJ_INDY_SHARED_BIT);
        printf(",\"surface\":{\"index\":%d,\"sector\":%u,\"material\":%d,\"adjoin\":%d,"
               "\"neighbor\":%d,\"flags\":%u,\"faceFlags\":%u,\"vertices\":%u,"
               "\"normal\":[%.9g,%.9g,%.9g]}",q->surface,s->sector,s->material,s->adjoin,
               s->neighbor,s->flags,s->faceFlags,s->vertices,(double)s->normal[0],
               (double)s->normal[1],(double)s->normal[2]);
    }
    if (q->fromSector >= 0) {
        printf(",\"route\":{\"from\":%d,\"to\":%d,\"moveAdjoinHops\":%d,"
               "\"reachable\":%s,\"sectors\":[",q->fromSector,q->toSector,r->routeHops,
               r->routeHops < 0 ? "false" : "true");
        for (uint32_t i = 0; i < r->routeLength; ++i)
            printf("%s%u",i ? "," : "",r->route[i]);
        printf("],\"truncated\":%s}",r->routeHops >= OJ_INDY_ROUTE_CAP ? "true" : "false");
    }
    puts("}");
}

static void listLevels(const Bank set[3])
{
    int count = 0;
    printf("{\"game\":\"indy\",\"levels\":[");
    for (unsigned i = 0; i < OJ_INDY_LEVELS; ++i) {
        int copies = 0;
        for (unsigned j = 0; j < 3; ++j) {
            const ojIndyEntry *e = &set[j].index.maps[i];
            if (!e->length) continue;
            if (!copies) printf("%s{\"number\":%u,\"level\":\"%s\",\"sources\":[",
                                count++ ? "," : "",i+1,ojIndy_LevelName(i+1));
            printf("%s{\"archive\":\"%s\",\"offset\":%u,\"bytes\":%u}",
                   copies++ ? "," : "",banks[j],e->offset,e->length);
        }
        if (copies) printf("]}");
    }
    printf("],\"count\":%d,\"shared\":[",count);
    int shared = 0;
    for (unsigned i = 0; i < 3; ++i) {
        const ojIndyEntry *e = &set[i].index.shared;
        if (e->length)
            printf("%s{\"archive\":\"%s\",\"offset\":%u,\"bytes\":%u}",
                   shared++ ? "," : "",banks[i],e->offset,e->length);
    }
    puts("]}");
}

/* The whole file, for the caller to free. */
static const char *loadWorld(const Bank set[3], const char *file, unsigned mission,
                             uint8_t **bytes, uint32_t *size, const char **source)
{
    const char *path = file;
    *source = "file";
    uint32_t offset = 0, length = 0;
    if (!path) {
        if (mission > OJ_INDY_LEVELS) return "unknown mission";
        for (unsigned j = 0; j < 3; ++j) {
            ojIndyEntry e = mission ? set[j].index.maps[mission-1] : set[j].index.shared;
            if (!e.length) continue;
            path = set[j].file;
            *source = banks[j];
            offset = e.offset;
            length = e.length;
            break;
        }
        if (!path) return "selected CND not found in game archives";
    }
    SDL_IOStream *stream = SDL_IOFromFile(path,"rb");
    if (!stream) return "cannot open level source";
    Sint64 whole = SDL_GetIOSize(stream);
    if (file && whole >= OJ_INDY_HEADER_SIZE && whole <= OJ_INDY_MAX_LEVEL)
        length = (uint32_t)whole;
    uint8_t *data = length ? (uint8_t *)malloc(length) : NULL;
    int complete = data && readAt(stream,offset,data,length);
    SDL_CloseIO(stream);
    if (!complete) {
        free(data);
        return "invalid or incomplete level file";
    }
    *bytes = data;
    *size = length;
    return NULL;
}

static const char *readWorld(const Bank set[3], const char *file, unsigned mission,
                             const ojIndyRequest *selection, ojIndyLevel *world, const char **source)
{
    const char *name = mission ? ojIndy_LevelName(mission) : "jones3dstatic.cnd";
    uint8_t *data = NULL;
    uint32_t length = 0;
    const char *error = loadWorld(set,file,mission,&data,&length,source);
    if (!error) error = ojIndy_ReadLevel(data,length,selection,world);
    free(data);
    if (!error && !file && strcmp(name,world->name)) return "CND header and directory disagree";
    return error;
}

static int inspect(const Request *request)
{
    Bank set[3] = {0};
    if (request->data && !locate(request->data,set)) return fail("no readable Infernal Machine archive set");
    if (request->list) {
        listLevels(set);
        return 0;
    }
    unsigned mission = request->shared ? 0 : (request->level ? ojIndy_LevelNumber(request->level) : 1);
    const char *source, *sharedSource = NULL;
    ojIndyLevel world;
    const char *error = readWorld(set,request->file,mission,&request->selection,&world,&source);
    if (error) return fail(error);
    if (!strcmp(world.name,"jones3dstatic.cnd")) sharedSource = source;
    if (request->data && !sharedSource && request->selection.surface >= 0 &&
        world.materialIndex < 0 && world.surface.material >= OJ_INDY_SHARED_BIT) {
        /* Static slots use a second world. The reference count still belongs
         * to the selected level, while pixel offsets belong to the static CND. */
        ojIndyRequest query = {world.surface.material - OJ_INDY_SHARED_BIT,-1,-1,-1};
        ojIndyLevel shared;
        error = readWorld(set,NULL,0,&query,&shared,&sharedSource);
        if (error) return fail(error);
        world.material = shared.material;
        world.materialIndex = query.material;
        world.material.references = world.sharedSlotReferences;
    }
    report(&world,&request->selection,source,sharedSource);
    return 0;
}

int ojIndy_EnterFolder(const char *path)
{
#ifdef _WIN32
    wchar_t *wide = (wchar_t *)SDL_iconv_string("UTF-16LE","UTF-8",path,SDL_strlen(path)+1);
    const int entered = wide && !_wchdir(wide);
    SDL_free(wide);
    return entered;
#else
    return !chdir(path);
#endif
}

static int isAbsolute(const char *path)
{
#ifdef _WIN32
    return path[0] == '/' || path[0] == '\\' || (path[0] && path[1] == ':');
#else
    return path[0] == '/';
#endif
}

/* The whole path of a name on the command line. */
static int whole(char *out, size_t size, const char *path)
{
    char *here = SDL_GetCurrentDirectory();
    const int length = SDL_snprintf(out,size,"%s%s",isAbsolute(path) || !here ? "" : here,path);
    SDL_free(here);
    return length < (int)size;
}

/* The levels are read before the settings folder becomes the working folder, so
 * that relative names on the command line keep their meaning. */
static int inEngine(const Request *r, int argc, char **argv)
{
    Bank set[3] = {0};
    ojIndyGameRequest game;
    SDL_zero(game);
    if (!locate(r->data,set)) return fail("no readable Infernal Machine archive set");

    const char *source;
    uint32_t size = 0;
    const char *error = loadWorld(set,r->file,r->level ? ojIndy_LevelNumber(r->level) : 1,&game.pLevel,&size,&source);
    game.levelSize = size;
    if (!error) error = loadWorld(set,NULL,0,&game.pShared,&size,&source);
    game.sharedSize = size;
    for (int i = 0; i < 3 && !error; ++i)
        if (set[i].present && !whole(game.aArchives[i],sizeof(game.aArchives[i]),set[i].file))
            error = "the game folder's name is too long";
    if (!error && r->shot) {
        if (!whole(game.shotPath,sizeof(game.shotPath),r->shot)) error = "the picture's name is too long";
        else if (SDL_GetPathInfo(game.shotPath,NULL)) error = "the picture exists already";
    }
    if (!error) {
        char *profile = r->userDir ? NULL : SDL_GetPrefPath("OpenJedaii","IndyEngine");
        const char *folder = r->userDir ? r->userDir : profile;
        if (!folder || !whole(game.folder,sizeof(game.folder),folder) || !ojIndy_EnterFolder(game.folder))
            error = "cannot open the settings folder";
        SDL_free(profile);
    }
    if (error) {
        free(game.pLevel);
        free(game.pShared);
        return fail(error);
    }
    game.bWalk = r->walk;
    game.bScene = r->scene;
    game.bHasView = r->hasView;
    memcpy(game.view,r->view,sizeof(game.view));
    game.numPresses = r->presses;
    memcpy(game.aPresses,r->press,sizeof(game.aPresses));
    ojIndyGame_Request(&game);

    /* The engine reads the same command line. Leave it the options that are not ours. */
    for (int i = 1; i < argc; ++i) {
        int ours = 1;
        for (int j = 1; j < r->count; ++j)
            if (r->args[j] == argv[i]) ours = 0;
        if (ours) argv[i] = "";
    }
    return -1;
}

static int play(Request *r)
{
    char program[PATH_CAP];
    const char *folder = SDL_GetBasePath();
    if (!folder || SDL_snprintf(program,sizeof(program),"%sindy/OpenJedaii-Indy%s%s",
        folder, r->headless ? "-headless" : "",
#ifdef _WIN32
        ".exe"
#else
        ""
#endif
        ) >= PATH_CAP) return fail("cannot locate runtime directory");
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(program,&info) || info.type != SDL_PATHTYPE_FILE)
        return fail("install the optional OpenJedaii Indy runtime beside the player in indy/ (see docs/INDY.md)");
    if (r->file) {
        /* The CND header chooses the mission. A filename from an editor,
         * including an arbitrary Save As name, must never select a world. */
        ojIndyLevel edited;
        const char *source;
        const char *error = readWorld(NULL,r->file,0,NULL,&edited,&source);
        if (error) return fail(error);
        unsigned level = ojIndy_LevelNumber(edited.name);
        if (!level) return fail("only a campaign CND can be playtested");
        r->level = ojIndy_LevelName(level);
        r->args[r->count++] = "--oj-file";
        r->args[r->count++] = r->file;
    }
    r->args[0] = program;
    if (r->data) {
        r->args[r->count++] = "--data";
        r->args[r->count++] = r->data;
    }
    if (r->level) {
        r->args[r->count++] = "--oj-level";
        r->args[r->count++] = r->level;
    }
    /* Keep the user's standalone Jones installation and the JK profile
     * separate. Agents supply a new explicit directory for each run. */
    char *profile = NULL;
    if (!r->userDir && !r->version) {
        profile = SDL_GetPrefPath("OpenJedaii",r->file ? "IndyTest" : "Indy");
        if (!profile) return fail(SDL_GetError());
    }
    if (r->userDir || profile) {
        r->args[r->count++] = "--user-dir";
        r->args[r->count++] = r->userDir ? r->userDir : profile;
    }
    r->args[r->count] = NULL;
#ifdef _WIN32
    SDL_Process *process = SDL_CreateProcess(r->args,false);
    SDL_free(profile);
    if (!process) return fail(SDL_GetError());
    int status;
    int completed = SDL_WaitProcess(process,true,&status);
    SDL_DestroyProcess(process);
    return completed && status >= 0 ? status : fail("Indy runtime did not exit normally");
#else
    /* Preserve the PID, stdio and process group the agent owns. */
    execv(program,(char *const *)r->args);
    int reason = errno;
    SDL_free(profile);
    return fail(strerror(reason));
#endif
}

int ojIndy_TryMain(int argc, char **argv)
{
    if (argc < 2 || (strcmp(argv[1],"-indy") && strcmp(argv[1],"--indy"))) return -1;
    if (argc == 3 && !strcmp(argv[2],"--help")) {
        puts("OpenJedaii -indy [--data GAME_DIR] [--level NAME.cnd | --file COPY.cnd] [--user-dir DIR] [--headless] [game options]\n"
             "  -indy --data GAME_DIR --file COPY.cnd [--headless] [game options]\n"
             "  -indy (--walk | --fly) --data GAME_DIR [--level NAME.cnd | --file COPY.cnd] [--view X,Y,Z,PITCH,YAW]\n"
             "        [--shot NEW.png [--press KEY[+KEY]:FRAMES[,...]] [--scene]] [--user-dir DIR] [graphics options]\n"
             "  -indy --data GAME_DIR --list\n"
             "  -indy --inspect (--file COPY.cnd [--data GAME_DIR] | --data GAME_DIR [--level NAME.cnd | --shared])\n"
             "        [--surface INDEX] [--material SLOT] [--route FROM TO]\n"
             "  -indy --headless --data GAME_DIR --level NAME.cnd --frames N --state FILE\n"
             "        [--oj-probe SURFACE] [--oj-cog INDEX] [--oj-cog-links] [--oj-view FRAME] [--render gpu --oj-shot FRAME]\n"
             "Inspection, --walk and --fly are built in. Play and headless simulation require the optional indy/ runtime.");
        return 0;
    }
    Request r = {0};
    if (!parse(&r,argc,argv)) return fail("invalid arguments, see -indy --help");
    if (r.fly || r.walk) return inEngine(&r,argc,argv);
    return r.inspect || r.list ? inspect(&r) : play(&r);
}
