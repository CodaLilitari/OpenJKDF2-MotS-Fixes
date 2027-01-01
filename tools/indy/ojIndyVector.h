/* SPDX-License-Identifier: AGPL-3.0-only
 * Indy COG vector literals. The compiler and VM exchange three opaque
 * 32-bit words. A finite float keeps its exact bits. One reserved range
 * outside the finite values denotes local symbol indices. These tags never
 * enter floating-point arithmetic, the VM stack, game state or save files.
 */
#ifndef OPENJEDAII_INDY_VECTOR_H
#define OPENJEDAII_INDY_VECTOR_H

#include <float.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define OJ_VECTOR_LOCAL UINT32_C(0x7fc10000)

typedef int (*OjVectorFind)(const void *table, const char *name);
typedef bool (*OjVectorRead)(const void *table, unsigned id, float *result);

static inline bool ojVector_Finite(uint32_t word)
{
    return (word & UINT32_C(0x7f800000)) != UINT32_C(0x7f800000);
}

static inline bool ojVector_NameStart(char c)
{
    return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static inline const char *ojVector_Spaces(const char *s)
{
    return s + strspn(s, " \t\r\n\f\v");
}

/* Parse exactly three components inside single quotes. A comma may replace
 * or accompany whitespace at either separator. Failure produces no partial
 * value, even when the third component or closing quote is missing. */
static inline bool ojVector_Compile(const char *s, const void *table, OjVectorFind find,
                                    uint32_t out[3])
{
    _Static_assert(sizeof(float) == sizeof(uint32_t) && FLT_RADIX == 2 &&
                   FLT_MANT_DIG == 24 && FLT_MAX_EXP == 128, "binary32 required");
    uint32_t words[3];
    if (!s || *s++ != '\'') return false;
    for (unsigned i = 0; i < 3; ++i) {
        const char *p = ojVector_Spaces(s);
        if (i && *p == ',') p = ojVector_Spaces(p + 1);
        else if (i && p == s) return false;
        if (ojVector_NameStart(*p)) {
            char name[64];
            size_t n = 0;
            do {
                char c = *p++;
                if (n >= sizeof(name) - 1) return false;
                name[n++] = (c >= 'A' && c <= 'Z') ? (char)(c + 'a' - 'A') : c;
            } while (ojVector_NameStart(*p) || (*p >= '0' && *p <= '9'));
            name[n] = '\0';
            int id = find ? find(table, name) : -1;
            if (id < 0 || id > UINT16_MAX) return false;
            words[i] = OJ_VECTOR_LOCAL | (uint32_t)id;
            s = p;
        } else {
            if (!(*p >= '0' && *p <= '9') && *p != '.' && *p != '+' && *p != '-') return false;
            char *end;
            float value = strtof(p, &end);
            if (end == p) return false;
            memcpy(&words[i], &value, sizeof(value));
            if (!ojVector_Finite(words[i])) return false;
            s = end;
        }
    }
    if (strcmp(ojVector_Spaces(s), "'")) return false;
    memcpy(out, words, sizeof(words));
    return true;
}

/* Resolve names at execution, after the level supplies each instance's
 * arguments. Do not bake the script defaults into the shared program. */
static inline bool ojVector_Evaluate(const uint32_t words[3], const void *table,
                                     OjVectorRead readValue, float out[3])
{
    float values[3];
    for (unsigned i = 0; i < 3; ++i) {
        uint32_t word = words[i];
        if ((word & UINT32_C(0xffff0000)) == OJ_VECTOR_LOCAL) {
            if (!readValue || !readValue(table, word & UINT16_MAX, &values[i])) return false;
            memcpy(&word, &values[i], sizeof(word));
        } else {
            memcpy(&values[i], &word, sizeof(word));
        }
        if (!ojVector_Finite(word)) return false;
    }
    memcpy(out, values, sizeof(values));
    return true;
}
#endif
