#ifndef STDAGENTJSON_H
#define STDAGENTJSON_H

#include "types.h"
#include <stdio.h>
#include <math.h>

#define STDAGENT_MAX_COG_PREFIXES 16
#define STDAGENT_MAX_COG_PREFIX_LEN 32

typedef struct stdAgentGraphics {
    int ready;
    char driver[32];
    char sdlVersion[32];
    char vendor[256];
    char renderer[256];
    char glVersion[256];
} stdAgentGraphics;

static inline void json_number(FILE* file, double value)
{ if (isfinite(value)) fprintf(file, "%.9g", value); else fputs("null", file); }

static inline void json_vector(FILE* file, const rdVector3* vector)
{
    fputc('[', file); json_number(file, vector->x); fputc(',', file);
    json_number(file, vector->y); fputc(',', file); json_number(file, vector->z); fputc(']', file);
}

static inline void json_name(FILE* file, const char* name, size_t capacity)
{
    fputc('"', file);
    for (size_t i = 0; i < capacity && name[i]; ++i) {
        unsigned char c = (unsigned char)name[i];
        if (c < 32 || c >= 127 || c == '"' || c == '\\') fprintf(file, "\\u%04x", c);
        else fputc(c, file);
    }
    fputc('"', file);
}

int stdAgent_SetCogPrefixes(const char* spec);
void stdAgent_JsonWorldObservations(FILE* file, const SithWorld* world);
void stdAgent_JsonPuppetTracks(FILE* file, const rdPuppet* puppet);

int stdAgent_ParseBackend(const char* env, const char** outBackend);
const char* stdAgent_BackendVideoDriver(const char* backend);
int stdAgent_ParseWindowSize(const char* widthEnv, const char* heightEnv, int* outWidth, int* outHeight);
void stdAgent_ClearGraphicsInfo(stdAgentGraphics* info);
int stdAgent_RecordGraphicsInfo(stdAgentGraphics* info, const char* backend,
    const char* driver, const char* sdlVersion, const char* vendor,
    const char* renderer, const char* glVersion);
void stdAgent_JsonGraphics(FILE* file, const char* backend, const stdAgentGraphics* info);

#endif
