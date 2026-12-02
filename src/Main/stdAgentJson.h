#ifndef STDAGENTJSON_H
#define STDAGENTJSON_H

#include "types.h"
#include <stdio.h>
#include <math.h>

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

void stdAgent_JsonWorldObservations(FILE* file, const SithWorld* world);

#endif
