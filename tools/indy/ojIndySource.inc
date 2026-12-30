/* SPDX-License-Identifier: AGPL-3.0-only
 * Used in sithGamesave.c before a deferred load is armed and again on
 * the opened save, before closing the current world or applying indices.
 */
#include "ojIndyRuntime.h"
#include "ojIndySource.h"

static bool ojSource_Check(tFileHandle fh, const NdsHeader *header, bool restoring)
{
    if (!memchr(header->aLevelFilename, '\0', sizeof(header->aLevelFilename))) return false;
    const char *level = header->aLevelFilename;
    const char *digest = ojIndy_LevelDigest(level);
    if (digest && !ojIndy_CheckEdit()) return false;

    /* The last block has a fixed size so this needs no second DSS parser.
     * The regular reader still owns the optional trailer and its fallback. */
    if (!sith_g_pHS || !sith_g_pHS->pFileTell || !sith_g_pHS->pFileRead ||
        !sith_g_pHS->pFileSeek) return false;
    int pos = sith_g_pHS->pFileTell(fh);
    if (pos < 0 || sith_g_pHS->pFileSeek(fh, 0, 2)) return false;
    int end = sith_g_pHS->pFileTell(fh);
    uint8_t tail[OJ_SOURCE_BYTES];
    if (end < pos || end - pos < OJ_SOURCE_BYTES ||
        sith_g_pHS->pFileSeek(fh, end - OJ_SOURCE_BYTES, 0) ||
        sith_g_pHS->pFileRead(fh, tail, sizeof(tail)) != sizeof(tail) ||
        sith_g_pHS->pFileSeek(fh, pos, 0)) return false;

    switch (ojSource_Match(tail, digest)) {
    case OJ_SOURCE_UNKNOWN:
        if (restoring && digest)
            SITHLOG_WARNING("RESTORE: older save has no CND identity, check the original export.\n");
        return true;
    case OJ_SOURCE_MATCH:
        return true;
    case OJ_SOURCE_MISMATCH:
        SITHLOG_ERROR("RESTORE: saved CND differs from the selected level. Use the original export or stock world.\n");
        return false;
    default:
        SITHLOG_ERROR("RESTORE: invalid saved CND identity.\n");
        return false;
    }
}
