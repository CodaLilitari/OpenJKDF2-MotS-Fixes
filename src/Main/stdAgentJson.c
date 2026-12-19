#include "Main/stdAgentJson.h"
#include <string.h>

typedef struct stdAgentCogFilter {
    int count;
    int wildcard;
    size_t lengths[STDAGENT_MAX_COG_PREFIXES];
    char prefixes[STDAGENT_MAX_COG_PREFIXES][STDAGENT_MAX_COG_PREFIX_LEN + 1];
} stdAgentCogFilter;

static stdAgentCogFilter cogFilter = {
    .count = 1,
    .wildcard = 0,
    .lengths = { 3 },
    .prefixes = { "gb_" },
};

static unsigned char ascii_lower(unsigned char c)
{
    return (c >= 'A' && c <= 'Z') ? (unsigned char)(c - 'A' + 'a') : c;
}

static int prefix_char_valid(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
        || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
}

int stdAgent_SetCogPrefixes(const char* spec)
{
    stdAgentCogFilter parsed;
    memset(&parsed, 0, sizeof(parsed));
    if (!spec || !*spec) {
        parsed.count = 1;
        parsed.lengths[0] = 3;
        memcpy(parsed.prefixes[0], "gb_", 4);
        cogFilter = parsed;
        return 1;
    }
    const char* p = spec;
    while (1) {
        const char* start = p;
        while (*p && *p != ',') ++p;
        size_t len = (size_t)(p - start);
        if (len == 0 || len > STDAGENT_MAX_COG_PREFIX_LEN) return 0;
        if (parsed.count >= STDAGENT_MAX_COG_PREFIXES) return 0;
        if (len == 1 && start[0] == '*') {
            parsed.wildcard = 1;
            parsed.lengths[parsed.count] = 1;
            parsed.prefixes[parsed.count][0] = '*';
            parsed.prefixes[parsed.count][1] = '\0';
            ++parsed.count;
        } else {
            for (size_t i = 0; i < len; ++i) {
                unsigned char c = (unsigned char)start[i];
                if (!prefix_char_valid(c)) return 0;
                parsed.prefixes[parsed.count][i] = (char)ascii_lower(c);
            }
            parsed.prefixes[parsed.count][len] = '\0';
            parsed.lengths[parsed.count] = len;
            ++parsed.count;
        }
        if (!*p) break;
        ++p;
        if (!*p) return 0;
    }
    cogFilter = parsed;
    return 1;
}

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
    size_t baseLen = length - basename;
    if (!baseLen) return 0;
    if (cogFilter.wildcard) return 1;
    const char* base = name + basename;
    for (int i = 0; i < cogFilter.count; ++i) {
        size_t plen = cogFilter.lengths[i];
        if (baseLen < plen) continue;
        int match = 1;
        for (size_t k = 0; k < plen; ++k) {
            if ((char)ascii_lower((unsigned char)base[k]) != cogFilter.prefixes[i][k]) {
                match = 0;
                break;
            }
        }
        if (match) return 1;
    }
    return 0;
}
#endif

/* Restore the Red workspace's PATH and filtered COG observations in the private
   state response. Bounds keep even escaped names within the client's 1 MiB reply. */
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

void stdAgent_JsonPuppetTracks(FILE* file, const rdPuppet* puppet)
{
    fputc('[', file);
    if (puppet) {
        int maxTracks = (int)(sizeof(puppet->aTracks) / sizeof(puppet->aTracks[0]));
        if (RDPUPPET_MAX_TRACKS < maxTracks) maxTracks = RDPUPPET_MAX_TRACKS;
        int emitted = 0;
        for (int i = 0; i < maxTracks; ++i) {
            const rdPuppetTrack* track = &puppet->aTracks[i];
            if (!track->status) continue;
            fprintf(file, "%s{\"slot\":%d,\"key\":", emitted++ ? "," : "", i);
            if (!track->keyframe) {
                fputs("null,\"keyId\":null", file);
            } else {
#ifdef SITH_DEBUG_STRUCT_NAMES
                if (track->keyframe->name[0]) {
                    json_name(file, track->keyframe->name, sizeof(track->keyframe->name));
                } else {
                    fprintf(file, "\"kf%u\"", (unsigned)track->keyframe->id);
                }
#else
                fprintf(file, "\"kf%u\"", (unsigned)track->keyframe->id);
#endif
                fprintf(file, ",\"keyId\":%u", (unsigned)track->keyframe->id);
            }
            fprintf(file, ",\"status\":%u,\"weight\":", (unsigned)track->status);
            json_number(file, (double)track->playSpeed);
            fputs(",\"frame\":", file);
            json_number(file, (double)track->field_120);
            fprintf(file, ",\"lowPriority\":%d,\"highPriority\":%d}", (int)track->lowPri, (int)track->highPri);
        }
    }
    fputc(']', file);
}

int stdAgent_ParseBackend(const char* env, const char** outBackend)
{
    if (outBackend) *outBackend = "native";
    if (!env) return 1;
    if (!strcmp(env, "native")) return 1;
#ifdef __linux__
    if (!strcmp(env, "xvfb")) {
        if (outBackend) *outBackend = "xvfb";
        return 1;
    }
    if (!strcmp(env, "sdl-offscreen")) {
        if (outBackend) *outBackend = "sdl-offscreen";
        return 1;
    }
#endif
    return 0;
}

const char* stdAgent_BackendVideoDriver(const char* backend)
{
    if (!backend) return NULL;
    if (!strcmp(backend, "sdl-offscreen")) return "offscreen";
    if (!strcmp(backend, "xvfb")) return "x11";
    return NULL;
}

static int parse_bounded_int(const char* text, int minVal, int maxVal, int* out)
{
    if (!text || !*text) return 0;
    int value = 0;
    for (const char* p = text; *p; ++p) {
        if (*p < '0' || *p > '9') return 0;
        int digit = *p - '0';
        if (value > (maxVal - digit) / 10) return 0;
        value = value * 10 + digit;
    }
    if (value < minVal || value > maxVal) return 0;
    *out = value;
    return 1;
}

int stdAgent_ParseWindowSize(const char* widthEnv, const char* heightEnv, int* outWidth, int* outHeight)
{
    if (outWidth) *outWidth = 0;
    if (outHeight) *outHeight = 0;
    if ((widthEnv && !*widthEnv) || (heightEnv && !*heightEnv)) return 0;
    int hasW = widthEnv != NULL;
    int hasH = heightEnv != NULL;
    if (!hasW && !hasH) return 1;
    if (!hasW || !hasH) return 0;
    int w = 0, h = 0;
    if (!parse_bounded_int(widthEnv, 640, 4096, &w)
        || !parse_bounded_int(heightEnv, 480, 2160, &h)) return 0;
    if (outWidth) *outWidth = w;
    if (outHeight) *outHeight = h;
    return 1;
}

static int graphics_string_valid(const char* value, size_t capacity)
{
    if (!value || !*value) return 0;
    for (size_t i = 0; i < capacity; ++i) {
        unsigned char c = (unsigned char)value[i];
        if (!c) return 1;
        if (c < 32 || c > 126) return 0;
    }
    return 0;
}

static int sdl_version_valid(const char* value, size_t capacity)
{
    if (!graphics_string_valid(value, capacity)) return 0;
    for (int component = 0; component < 3; ++component) {
        if (*value < '0' || *value > '9') return 0;
        do { ++value; } while (*value >= '0' && *value <= '9');
        if (component < 2) {
            if (*value++ != '.') return 0;
        } else if (*value) {
            return 0;
        }
    }
    return 1;
}

void stdAgent_ClearGraphicsInfo(stdAgentGraphics* info)
{
    if (info) memset(info, 0, sizeof(*info));
}

int stdAgent_RecordGraphicsInfo(stdAgentGraphics* info, const char* backend,
    const char* driver, const char* sdlVersion, const char* vendor,
    const char* renderer, const char* glVersion)
{
    if (!info) return 0;
    stdAgent_ClearGraphicsInfo(info);
    const char* expected = stdAgent_BackendVideoDriver(backend);
    if (!backend || !*backend
        || !graphics_string_valid(driver, sizeof(info->driver))
        || (expected && strcmp(driver, expected))
        || !sdl_version_valid(sdlVersion, sizeof(info->sdlVersion))
        || !graphics_string_valid(vendor, sizeof(info->vendor))
        || !graphics_string_valid(renderer, sizeof(info->renderer))
        || !graphics_string_valid(glVersion, sizeof(info->glVersion)))
        return 0;
    strcpy(info->driver, driver);
    strcpy(info->sdlVersion, sdlVersion);
    strcpy(info->vendor, vendor);
    strcpy(info->renderer, renderer);
    strcpy(info->glVersion, glVersion);
    info->ready = 1;
    return 1;
}

void stdAgent_JsonGraphics(FILE* file, const char* backend, const stdAgentGraphics* info)
{
    if (!info || !info->ready || !backend || !*backend) {
        fputs("null", file);
        return;
    }
    fputs("{\"schemaVersion\":1,\"requestedBackend\":", file);
    json_name(file, backend, 32);
    fputs(",\"sdlVideoDriver\":", file);
    json_name(file, info->driver, sizeof(info->driver));
    fputs(",\"sdlVersion\":", file);
    json_name(file, info->sdlVersion, sizeof(info->sdlVersion));
    fputs(",\"glVendor\":", file);
    json_name(file, info->vendor, sizeof(info->vendor));
    fputs(",\"glRenderer\":", file);
    json_name(file, info->renderer, sizeof(info->renderer));
    fputs(",\"glVersion\":", file);
    json_name(file, info->glVersion, sizeof(info->glVersion));
    fputc('}', file);
}
