/* SPDX-License-Identifier: AGPL-3.0-only
 * The last J3EX record identifies the selected world, independently of
 * the save's name or location. Older players skip it like any unknown tag.
 */
#ifndef OPENJEDAII_INDY_SOURCE_H
#define OPENJEDAII_INDY_SOURCE_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum { OJ_SOURCE_BYTES = 72, OJ_SOURCE_DIGITS = 64 };

typedef enum {
    OJ_SOURCE_UNKNOWN, OJ_SOURCE_MATCH, OJ_SOURCE_MISMATCH, OJ_SOURCE_INVALID
} OjSourceResult;

static inline bool ojSource_Encode(uint8_t out[OJ_SOURCE_BYTES], const char *digest)
{
    if (digest && (strlen(digest) != OJ_SOURCE_DIGITS ||
                   strspn(digest, "0123456789abcdef") != OJ_SOURCE_DIGITS)) return false;
    memset(out, 0, OJ_SOURCE_BYTES);
    memcpy(out, "OJLV", 4);
    out[4] = OJ_SOURCE_DIGITS;
    if (digest) memcpy(out + 8, digest, OJ_SOURCE_DIGITS);
    return true;
}

static inline OjSourceResult ojSource_Match(const uint8_t tail[OJ_SOURCE_BYTES], const char *digest)
{
    if (memcmp(tail, "OJLV", 4)) return OJ_SOURCE_UNKNOWN;
    uint8_t expected[OJ_SOURCE_BYTES];
    if (!ojSource_Encode(expected, digest) || memcmp(tail + 4, expected + 4, 4))
        return OJ_SOURCE_INVALID;
    for (unsigned i = 8; i < OJ_SOURCE_BYTES; ++i) {
        uint8_t c = tail[i];
        if (tail[8] == 0 ? c != 0 : !(('0' <= c && c <= '9') || ('a' <= c && c <= 'f')))
            return OJ_SOURCE_INVALID;
    }
    return memcmp(tail, expected, OJ_SOURCE_BYTES) ? OJ_SOURCE_MISMATCH : OJ_SOURCE_MATCH;
}
#endif
