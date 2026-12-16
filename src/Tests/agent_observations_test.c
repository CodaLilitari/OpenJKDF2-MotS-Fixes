#define _GNU_SOURCE
#include "Main/stdAgentJson.h"
#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static char* serialize_world(const SithWorld* world)
{
    char* text = NULL;
    size_t size = 0;
    FILE* file = open_memstream(&text, &size);
    assert(file);
    stdAgent_JsonWorldObservations(file, world);
    assert(!fclose(file));
    return text;
}

static char* serialize_puppet(const rdPuppet* puppet)
{
    char* text = NULL;
    size_t size = 0;
    FILE* file = open_memstream(&text, &size);
    assert(file);
    stdAgent_JsonPuppetTracks(file, puppet);
    assert(!fclose(file));
    return text;
}

static char* serialize_graphics(const char* backend, const stdAgentGraphics* info)
{
    char* text = NULL;
    size_t size = 0;
    FILE* file = open_memstream(&text, &size);
    assert(file);
    stdAgent_JsonGraphics(file, backend, info);
    assert(!fclose(file));
    return text;
}

static int occurrences(const char* text, const char* key)
{
    int n = 0;
    while ((text = strstr(text, key)) != NULL) { ++n; text += strlen(key); }
    return n;
}

static void test_world_and_cog_prefixes(void)
{
    assert(stdAgent_SetCogPrefixes(NULL));
    char* text = serialize_world(NULL);
    assert(!strcmp(text, ",\"paths\":[],\"cogs\":[]"));
    free(text);

    static SithWorld world;
    static SithThing things[35];
    static sithCog cogs[35];
    static SithCogScript script, other, custom;
    static SithCogSymbol symbols[67];
    memset(&world, 0, sizeof(world));
    memset(things, 0, sizeof(things));
    memset(cogs, 0, sizeof(cogs));
    memset(&script, 0, sizeof(script));
    memset(&other, 0, sizeof(other));
    memset(&custom, 0, sizeof(custom));
    memset(symbols, 0, sizeof(symbols));

    SithCogSymbolTable table = {.aSymbols = symbols, .numUsedSymbols = 6, .tableSize = 5};
    world.aThings = things; world.numThingsLoaded = 3;
    for (unsigned i = 1; i < 35; ++i) {
        things[i].type = SITH_THING_COG;
        things[i].moveType = SITH_MT_PATH;
        things[i].idx = i;
    }
    things[1].moveType = SITH_MT_PHYSICS;
    things[2].signature = 7; things[2].position.x = 4;
    things[2].orient.lvec.y = 1; things[2].curframe = 3; things[2].field_24C = 0.5f;
    strcpy(script.aName, "gb_test.cog"); strcpy(other.aName, "unrelated.cog");
    world.aCogs = cogs; world.numCogs = 35; world.sizeCogs = 2;
    for (unsigned i = 0; i < 35; ++i) { cogs[i].pScript = &script; cogs[i].pSymbolTable = &table; }
    cogs[0].pScript = &other;
    symbols[0].pName = "x\"y"; symbols[0].val.type = SITHCOG_VALUE_INT; symbols[0].val.data[0] = -2;
    symbols[1].pName = "time"; symbols[1].val.type = SITHCOG_VALUE_FLOAT; symbols[1].val.dataAsFloat[0] = NAN;
    symbols[2].pName = "vec"; symbols[2].val.type = SITHCOG_VALUE_VECTOR;
    symbols[3].val.type = SITHCOG_VALUE_INT;
    symbols[4].pName = "ready"; symbols[4].val.type = SITHCOG_VALUE_FLOAT; symbols[4].val.dataAsFloat[0] = 1.25f;
    symbols[5].pName = "outside"; symbols[5].val.type = SITHCOG_VALUE_INT;

    text = serialize_world(&world);
    assert(!strcmp(text, ",\"paths\":[{\"idx\":2,\"signature\":7,\"position\":[4,0,0],\"lvec\":[0,1,0],"
                         "\"trackFlags\":0,\"curframe\":3,\"progress\":0.5}],\"cogs\":[{\"index\":1,"
                         "\"script\":\"gb_test.cog\",\"symbols\":{\"x\\u0022y\":-2,\"time\":null,\"ready\":1.25}}]"));
    free(text);

    strcpy(script.aName, "sub/gb_test.cog");
    strcpy(other.aName, "gb_ignored/other.cog");
    text = serialize_world(&world);
    assert(occurrences(text, "\"index\":") == 1 && strstr(text, "sub/gb_test.cog"));
    free(text);
    strcpy(script.aName, "nested\\gb_test.cog");
    text = serialize_world(&world);
    assert(occurrences(text, "\"index\":") == 1 && strstr(text, "nested\\u005cgb_test.cog"));
    free(text);

    /* Case-insensitive basename match with default gb_ filter. */
    strcpy(script.aName, "sub/GB_Upper.cog");
    strcpy(other.aName, "GB_IGNORED/other.cog");
    text = serialize_world(&world);
    assert(occurrences(text, "\"index\":") == 1 && strstr(text, "sub/GB_Upper.cog"));
    free(text);

    /* Custom multi-prefix list (case-insensitive, subdirectory basename only). */
    assert(stdAgent_SetCogPrefixes("01_,mots-,lvl.2"));
    world.sizeCogs = 3;
    strcpy(cogs[0].pScript->aName, "01_ignored/door.cog");
    strcpy(script.aName, "sub/MOTS-Lift.cog");
    strcpy(custom.aName, "nested\\LVL.2_boss.cog");
    cogs[1].pScript = &script;
    cogs[2].pScript = &custom;
    text = serialize_world(&world);
    assert(occurrences(text, "\"index\":") == 2);
    assert(strstr(text, "sub/MOTS-Lift.cog") && strstr(text, "nested\\u005cLVL.2_boss.cog"));
    assert(!strstr(text, "01_ignored/door.cog"));
    free(text);

    /* Invalid filters must be rejected without disturbing the active filter. */
    const char* invalid[] = {
        ",", "gb_,", ",gb_", "gb_,,01_", " gb_", "gb_ ", "gb_\t",
        "**", "a*", "*a", "*,bad!", "sub/gb_", "sub\\gb_", "gb_!",
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", /* 33 chars */
        "a,b,c,d,e,f,g,h,i,j,k,l,m,n,o,p,q"  /* 17 tokens */
    };
    for (size_t i = 0; i < sizeof(invalid)/sizeof(invalid[0]); ++i) {
        assert(!stdAgent_SetCogPrefixes(invalid[i]));
    }
    text = serialize_world(&world);
    assert(occurrences(text, "\"index\":") == 2);
    free(text);

    /* Boundary lengths: 16 tokens and 32-char token succeed. */
    assert(stdAgent_SetCogPrefixes("a,b,c,d,e,f,g,h,i,j,k,l,m,n,o,p"));
    assert(stdAgent_SetCogPrefixes("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));

    /* Wildcard matches all non-empty basenames, ignores empty basename. */
    assert(stdAgent_SetCogPrefixes("*"));
    strcpy(other.aName, "gb_ignored/other.cog");
    strcpy(script.aName, "dir/");
    strcpy(custom.aName, "anything.cog");
    text = serialize_world(&world);
    assert(occurrences(text, "\"index\":") == 2);
    assert(strstr(text, "gb_ignored/other.cog") && strstr(text, "anything.cog"));
    free(text);

    /* Hard caps (32 COGs, 64 symbols, 63-byte symbol name) under "*". */
    strcpy(script.aName, "lvl_door.cog");
    for (unsigned i = 0; i < 35; ++i) cogs[i].pScript = &script;
    world.numThingsLoaded = world.sizeCogs = 35;
    table.numUsedSymbols = table.tableSize = 67;
    char names[67][70];
    for (unsigned i = 0; i < 67; ++i) {
        snprintf(names[i], sizeof(names[i]), "var%u", i);
        symbols[i].pName = names[i]; symbols[i].val.type = SITHCOG_VALUE_INT;
    }
    memset(names[0], 's', 63); names[0][63] = '\0'; /* 63 bytes: accepted */
    memset(names[1], 'x', 64); names[1][64] = '\0'; /* 64 bytes: omitted */
    text = serialize_world(&world);
    assert(occurrences(text, "\"idx\":") == 32 && occurrences(text, "\"index\":") == 32);
    assert(occurrences(text, names[0]) == 32 && !strstr(text, names[1]));
    assert(occurrences(text, "\"var64\":") == 32 && !strstr(text, "\"var65\":"));
    free(text);

    /* Empty string restores default gb_ filter. */
    assert(stdAgent_SetCogPrefixes(""));
    world.sizeCogs = 2;
    strcpy(other.aName, "unrelated.cog");
    strcpy(script.aName, "gb_restored.cog");
    cogs[0].pScript = &other;
    cogs[1].pScript = &script;
    table.numUsedSymbols = table.tableSize = 1;
    symbols[0].pName = "ok"; symbols[0].val.data[0] = 1;
    text = serialize_world(&world);
    assert(occurrences(text, "\"index\":") == 1 && strstr(text, "gb_restored.cog"));
    free(text);
}

static void test_puppet_tracks(void)
{
    char* text = serialize_puppet(NULL);
    assert(!strcmp(text, "[]"));
    free(text);

    rdPuppet puppet;
    memset(&puppet, 0, sizeof(puppet));
    text = serialize_puppet(&puppet);
    assert(!strcmp(text, "[]"));
    free(text);

    rdKeyframe kf1, kf2, kf3;
    memset(&kf1, 0, sizeof(kf1));
    memset(&kf2, 0, sizeof(kf2));
    memset(&kf3, 0, sizeof(kf3));
    kf1.id = 12;
    kf2.id = 99;
    kf3.id = 7;
#ifdef SITH_DEBUG_STRUCT_NAMES
    strcpy(kf1.name, "ky_stand.key");
    kf2.name[0] = '\0'; /* Empty name falls back to kf99 */
    strcpy(kf3.name, "ky\"walk\\1.key");
#endif

    puppet.aTracks[0].status = 0; /* Inactive: omitted */
    puppet.aTracks[0].keyframe = &kf1;

    puppet.aTracks[1].status = 3;
    puppet.aTracks[1].keyframe = &kf1;
    puppet.aTracks[1].playSpeed = 1.0f;
    puppet.aTracks[1].field_120 = 4.25f;
    puppet.aTracks[1].lowPri = 0;
    puppet.aTracks[1].highPri = 2;

    puppet.aTracks[2].status = 5;
    puppet.aTracks[2].keyframe = NULL;
    puppet.aTracks[2].playSpeed = NAN;
    puppet.aTracks[2].field_120 = INFINITY;
    puppet.aTracks[2].lowPri = -1;
    puppet.aTracks[2].highPri = 4;

    puppet.aTracks[3].status = 0x23;
    puppet.aTracks[3].keyframe = &kf3;
    puppet.aTracks[3].playSpeed = 0.5f;
    puppet.aTracks[3].field_120 = 0.0f;
    puppet.aTracks[3].lowPri = 1;
    puppet.aTracks[3].highPri = 3;

    text = serialize_puppet(&puppet);
#ifdef SITH_DEBUG_STRUCT_NAMES
    assert(!strcmp(text,
        "[{\"slot\":1,\"key\":\"ky_stand.key\",\"keyId\":12,\"status\":3,\"weight\":1,\"frame\":4.25,\"lowPriority\":0,\"highPriority\":2},"
        "{\"slot\":2,\"key\":null,\"keyId\":null,\"status\":5,\"weight\":null,\"frame\":null,\"lowPriority\":-1,\"highPriority\":4},"
        "{\"slot\":3,\"key\":\"ky\\u0022walk\\u005c1.key\",\"keyId\":7,\"status\":35,\"weight\":0.5,\"frame\":0,\"lowPriority\":1,\"highPriority\":3}]"));
#else
    assert(!strcmp(text,
        "[{\"slot\":1,\"key\":\"kf12\",\"keyId\":12,\"status\":3,\"weight\":1,\"frame\":4.25,\"lowPriority\":0,\"highPriority\":2},"
        "{\"slot\":2,\"key\":null,\"keyId\":null,\"status\":5,\"weight\":null,\"frame\":null,\"lowPriority\":-1,\"highPriority\":4},"
        "{\"slot\":3,\"key\":\"kf7\",\"keyId\":7,\"status\":35,\"weight\":0.5,\"frame\":0,\"lowPriority\":1,\"highPriority\":3}]"));
#endif
    free(text);

    /* Empty name fallback and full 32-byte non-NUL-terminated name stay in bounds. */
    memset(&puppet, 0, sizeof(puppet));
    puppet.aTracks[0].status = 1;
    puppet.aTracks[0].keyframe = &kf2;
#ifdef SITH_DEBUG_STRUCT_NAMES
    memset(kf3.name, 'K', sizeof(kf3.name));
#endif
    puppet.aTracks[1].status = 1;
    puppet.aTracks[1].keyframe = &kf3;
    text = serialize_puppet(&puppet);
    assert(strstr(text, "\"key\":\"kf99\",\"keyId\":99"));
#ifdef SITH_DEBUG_STRUCT_NAMES
    assert(strstr(text, "\"key\":\"KKKKKKKKKKKKKKKKKKKKKKKKKKKKKKKK\""));
#endif
    free(text);
}

static void test_backend_and_graphics(void)
{
    const char* backend = NULL;
    assert(stdAgent_ParseBackend(NULL, &backend) && !strcmp(backend, "native"));
    assert(stdAgent_BackendVideoDriver(backend) == NULL);
    assert(stdAgent_ParseBackend("native", &backend) && !strcmp(backend, "native"));
#ifdef __linux__
    assert(stdAgent_ParseBackend("xvfb", &backend) && !strcmp(backend, "xvfb"));
    assert(!strcmp(stdAgent_BackendVideoDriver(backend), "x11"));
    assert(stdAgent_ParseBackend("sdl-offscreen", &backend) && !strcmp(backend, "sdl-offscreen"));
    assert(!strcmp(stdAgent_BackendVideoDriver(backend), "offscreen"));
#else
    assert(!stdAgent_ParseBackend("xvfb", &backend));
    assert(!stdAgent_ParseBackend("sdl-offscreen", &backend));
#endif
    const char* badBackends[] = {"", "auto", "offscreen", "SDL-OFFSCREEN", "xvfb,native", "../xvfb"};
    for (size_t i = 0; i < sizeof(badBackends)/sizeof(badBackends[0]); ++i)
        assert(!stdAgent_ParseBackend(badBackends[i], &backend));

    int w = -1, h = -1;
    assert(stdAgent_ParseWindowSize(NULL, NULL, &w, &h) && w == 0 && h == 0);
    assert(stdAgent_ParseWindowSize("640", "480", &w, &h) && w == 640 && h == 480);
    assert(stdAgent_ParseWindowSize("1024", "768", &w, &h) && w == 1024 && h == 768);
    assert(stdAgent_ParseWindowSize("4096", "2160", &w, &h) && w == 4096 && h == 2160);
    assert(!stdAgent_ParseWindowSize("1024", NULL, &w, &h));
    assert(!stdAgent_ParseWindowSize(NULL, "768", &w, &h));
    assert(!stdAgent_ParseWindowSize("", "768", &w, &h));
    assert(!stdAgent_ParseWindowSize("1024", "", &w, &h));
    assert(!stdAgent_ParseWindowSize("639", "480", &w, &h));
    assert(!stdAgent_ParseWindowSize("4097", "768", &w, &h));
    assert(!stdAgent_ParseWindowSize("1024", "479", &w, &h));
    assert(!stdAgent_ParseWindowSize("1024", "2161", &w, &h));
    assert(!stdAgent_ParseWindowSize("-1024", "768", &w, &h));
    assert(!stdAgent_ParseWindowSize("1024x", "768", &w, &h));
    assert(!stdAgent_ParseWindowSize("999999999999999999999", "768", &w, &h));

    stdAgentGraphics g;
    stdAgent_ClearGraphicsInfo(&g);
    char* text = serialize_graphics("sdl-offscreen", &g);
    assert(!strcmp(text, "null"));
    free(text);
    text = serialize_graphics("sdl-offscreen", NULL);
    assert(!strcmp(text, "null"));
    free(text);

    assert(!stdAgent_RecordGraphicsInfo(&g, "sdl-offscreen", "x11", "3.4.12", "Mesa", "llvmpipe", "4.5"));
    assert(!stdAgent_RecordGraphicsInfo(&g, "sdl-offscreen", "offscreen", "3.4.x", "Mesa", "llvmpipe", "4.5"));
    assert(!stdAgent_RecordGraphicsInfo(&g, "sdl-offscreen", "offscreen", "3.4.12.1", "Mesa", "llvmpipe", "4.5"));
    assert(!stdAgent_RecordGraphicsInfo(&g, "sdl-offscreen", "offscreen", "3.4.12", "", "llvmpipe", "4.5"));
    assert(!stdAgent_RecordGraphicsInfo(&g, "sdl-offscreen", "offscreen", "3.4.12", "Mesa", "bad\nline", "4.5"));
    char longStr[257];
    memset(longStr, 'A', 256); longStr[256] = '\0';
    assert(!stdAgent_RecordGraphicsInfo(&g, "sdl-offscreen", "offscreen", "3.4.12", "Mesa", longStr, "4.5"));
    longStr[255] = '\0';
    assert(stdAgent_RecordGraphicsInfo(&g, "sdl-offscreen", "offscreen", "3.4.12", "Mesa", longStr, "4.5") && g.ready);

    /* Failed refresh invalidates previous state so stale graphics cannot be reported. */
    assert(!stdAgent_RecordGraphicsInfo(&g, "sdl-offscreen", "wayland", "3.4.12", "Mesa", "llvmpipe", "4.5") && !g.ready);
    text = serialize_graphics("sdl-offscreen", &g);
    assert(!strcmp(text, "null"));
    free(text);

    assert(stdAgent_RecordGraphicsInfo(&g, "sdl-offscreen", "offscreen", "3.4.12", "Mesa", "quoted \"GPU\" \\ test", "4.5") && g.ready);
    text = serialize_graphics("sdl-offscreen", &g);
    assert(!strcmp(text,
        "{\"schemaVersion\":1,\"requestedBackend\":\"sdl-offscreen\",\"sdlVideoDriver\":\"offscreen\","
        "\"sdlVersion\":\"3.4.12\",\"glVendor\":\"Mesa\",\"glRenderer\":\"quoted \\u0022GPU\\u0022 \\u005c test\",\"glVersion\":\"4.5\"}"));
    free(text);

    stdAgent_ClearGraphicsInfo(&g);
    text = serialize_graphics("sdl-offscreen", &g);
    assert(!strcmp(text, "null"));
    free(text);
}

int main(void)
{
    test_world_and_cog_prefixes();
    test_puppet_tracks();
    test_backend_and_graphics();
    puts("agent world, puppet, COG filter, and graphics observations passed");
    return 0;
}
