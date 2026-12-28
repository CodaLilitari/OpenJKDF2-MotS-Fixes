/*
 * OpenJedaii. Read-only Infernal Machine archive and level inspection.
 * Portable C, no engine globals or dependency on the optional game runtime.
 */
#ifndef OPENJEDAII_INDY_LEVEL_H
#define OPENJEDAII_INDY_LEVEL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    OJ_INDY_LEVELS = 17,
    OJ_INDY_HEADER_SIZE = 1568,
    OJ_INDY_GOB_ENTRY_SIZE = 136,
    OJ_INDY_MAX_GOB_FILES = 100000,
    OJ_INDY_MAX_LEVEL = 128 * 1024 * 1024,
    OJ_INDY_SHARED_BIT = 0x8000,
    OJ_INDY_ROUTE_CAP = 256,
    OJ_INDY_NO_SELECTION = -1
};

/* One-based campaign order. In particular 16_JEP precedes 08_TEO. */
const char *ojIndy_LevelName(unsigned number);
unsigned ojIndy_LevelNumber(const char *name);

typedef struct ojIndyEntry {
    uint32_t offset, length;
} ojIndyEntry;

typedef struct ojIndyDirectory {
    ojIndyEntry maps[OJ_INDY_LEVELS];
    ojIndyEntry shared;
} ojIndyDirectory;

/* directory points at the count word. All offsets are relative to the GOB. */
int ojIndy_IndexGob(const uint8_t header[12], uint64_t archiveSize,
                    const uint8_t *directory, size_t directorySize, ojIndyDirectory *out);

typedef struct ojIndyMaterial {
    char name[65];
    uint32_t width, height, cels, mips, bits, alphaBits, alphaShift;
    uint32_t firstByte, pixelBytes, references;
    const char *format;
} ojIndyMaterial;

typedef struct ojIndySurface {
    int32_t material, adjoin, neighbor;
    uint32_t flags, faceFlags, vertices, sector;
    float normal[3];
} ojIndySurface;

typedef struct ojIndyRequest {
    int material; /* local slot, -1 to omit */
    int surface;  /* world surface index, -1 to omit */
    int fromSector, toSector; /* structural reachability, both -1 to omit */
} ojIndyRequest;

typedef struct ojIndyLevel {
    char name[65];
    float gravity;
    uint32_t bytes, sounds, materials, vertices, texVertices, adjoins;
    uint32_t surfaces, sectors, corners, sectorVertices;
    uint32_t models, scripts, cogs, templates, things, pvsBytes;
    uint32_t staticReferences, texturedSurfaces, movingPortals;
    uint32_t geometryEnd;
    int materialIndex, routeHops;
    /* Start to goal, including both ends. routeHops always counts the full
     * route, even if the returned prefix reaches OJ_INDY_ROUTE_CAP. */
    uint32_t routeLength, route[OJ_INDY_ROUTE_CAP];
    uint32_t sharedSlotReferences;
    ojIndyMaterial material;
    ojIndySurface surface;
} ojIndyLevel;

/* NULL on success. On error the result must be discarded. The reader checks the
 * geometry and packed material sections. Counts after geometry come from the
 * header, not from executing COGs or instantiating the world. */
const char *ojIndy_ReadLevel(const uint8_t *data, size_t size, const ojIndyRequest *query,
                             ojIndyLevel *out);

#ifdef __cplusplus
}
#endif
#endif
