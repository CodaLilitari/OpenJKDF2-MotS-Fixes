#include "Main/stdAgentJson.h"
#include <string.h>

#if defined(SITH_DEBUG_STRUCT_NAMES) && !defined(COG_CRC32_SYMBOL_NAMES)
static int observable_script(const SithCogScript* script)
{
    const char* name = script->aName;
    size_t basename = 0;
    size_t length = 0;
    while (length < sizeof(script->aName) && name[length]) {
        if (name[length] == '/' || name[length] == '\\') basename = length + 1;
        ++length;
    }
    return length - basename >= 3 && !memcmp(name + basename, "gb_", 3);
}
#endif

/* Restore the Red workspace's PATH and gb_* observations in the private state
   response. Bounds keep even escaped names within the client's 1 MiB reply. */
void stdAgent_JsonWorldObservations(FILE* file, const SithWorld* world)
{
    int npaths = 0;
    fputs(",\"paths\":[", file);
    if (world && world->aThings) {
        for (int i = 0; i < world->numThingsLoaded && npaths < 32; ++i) {
            const SithThing* thing = &world->aThings[i];
            if (thing->type == SITH_THING_FREE || thing->moveType != SITH_MT_PATH) continue;
            fprintf(file, "%s{\"idx\":%u,\"signature\":%u,\"position\":", npaths++ ? "," : "",
                    thing->idx, thing->signature);
            json_vector(file, &thing->position);
            fputs(",\"lvec\":", file); json_vector(file, &thing->orient.lvec);
            fprintf(file, ",\"trackFlags\":%d,\"curframe\":%d,\"progress\":",
                    (int)thing->trackParams.flags, thing->curframe);
            json_number(file, thing->field_24C);
            fputc('}', file);
        }
    }

    fputs("],\"cogs\":[", file);
#if defined(SITH_DEBUG_STRUCT_NAMES) && !defined(COG_CRC32_SYMBOL_NAMES)
    int ncogs = 0;
    if (world && world->aCogs) {
        for (int i = 0; i < world->numCogs && i < world->sizeCogs && ncogs < 32; ++i) {
            const sithCog* cog = &world->aCogs[i];
            const SithCogSymbolTable* table = cog->pSymbolTable;
            if (!cog->pScript || !table || !table->aSymbols || !observable_script(cog->pScript)) continue;
            fprintf(file, "%s{\"index\":%d,\"script\":", ncogs++ ? "," : "", i);
            json_name(file, cog->pScript->aName, sizeof(cog->pScript->aName));
            fputs(",\"symbols\":{", file);
            int nsymbols = 0;
            for (uint32_t j = 0; j < table->numUsedSymbols && j < table->tableSize && nsymbols < 64; ++j) {
                const SithCogSymbol* symbol = &table->aSymbols[j];
                if (symbol->val.type != SITHCOG_VALUE_INT && symbol->val.type != SITHCOG_VALUE_FLOAT) continue;
                if (!symbol->pName || strlen(symbol->pName) > 63) continue;
                if (nsymbols++) fputc(',', file);
                json_name(file, symbol->pName, 63);
                fputc(':', file);
                if (symbol->val.type == SITHCOG_VALUE_INT) fprintf(file, "%d", (int)symbol->val.data[0]);
                else json_number(file, symbol->val.dataAsFloat[0]);
            }
            fputs("}}", file);
        }
    }
#endif
    fputc(']', file);
}
