#define _GNU_SOURCE
#include "Main/stdAgentJson.h"
#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static char* serialize(const SithWorld* world)
{
    char* text = NULL;
    size_t size = 0;
    FILE* file = open_memstream(&text, &size);
    assert(file);
    stdAgent_JsonWorldObservations(file, world);
    assert(!fclose(file));
    return text;
}

static int occurrences(const char* text, const char* key)
{
    int n = 0;
    while ((text = strstr(text, key)) != NULL) { ++n; text += strlen(key); }
    return n;
}

int main(void)
{
    char* text = serialize(NULL);
    assert(!strcmp(text, ",\"paths\":[],\"cogs\":[]"));
    free(text);

    static SithWorld world;
    static SithThing things[35];
    static sithCog cogs[35];
    static SithCogScript script, other;
    static SithCogSymbol symbols[67];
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

    text = serialize(&world);
    assert(!strcmp(text, ",\"paths\":[{\"idx\":2,\"signature\":7,\"position\":[4,0,0],\"lvec\":[0,1,0],"
                         "\"trackFlags\":0,\"curframe\":3,\"progress\":0.5}],\"cogs\":[{\"index\":1,"
                         "\"script\":\"gb_test.cog\",\"symbols\":{\"x\\u0022y\":-2,\"time\":null,\"ready\":1.25}}]"));
    free(text);

    strcpy(script.aName, "sub/gb_test.cog");
    strcpy(other.aName, "gb_ignored/other.cog");
    text = serialize(&world);
    assert(occurrences(text, "\"index\":") == 1 && strstr(text, "sub/gb_test.cog"));
    free(text);
    strcpy(script.aName, "nested\\gb_test.cog");
    text = serialize(&world);
    assert(occurrences(text, "\"index\":") == 1 && strstr(text, "nested\\u005cgb_test.cog"));
    free(text);

    world.numThingsLoaded = world.sizeCogs = 35;
    table.numUsedSymbols = table.tableSize = 67;
    char names[67][8];
    for (unsigned i = 0; i < 67; ++i) {
        snprintf(names[i], sizeof(names[i]), "var%u", i);
        symbols[i].pName = names[i]; symbols[i].val.type = SITHCOG_VALUE_INT;
    }
    text = serialize(&world);
    assert(occurrences(text, "\"idx\":") == 32 && occurrences(text, "\"index\":") == 32);
    assert(occurrences(text, "\"var63\":") == 32 && !strstr(text, "\"var64\":"));
    free(text);
    puts("agent world observations passed");
    return 0;
}
