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

/* The tables of an accepted level, for building a world from it. They point
 * into the caller's bytes and need them to stay. The getters below take indices
 * that are in range for the same level. */
typedef struct ojIndyTables {
    const uint8_t *header, *descriptors, *pixels;
    const uint8_t *vertices, *texVertices, *adjoins, *faces, *corners, *sectors, *sectorVertices;
} ojIndyTables;

/* Sky, detail distances and fog, as the level's header has them. */
typedef struct ojIndySurroundings {
    float ceilingHeight, horizonDistance;
    float horizonOffset[2], ceilingOffset[2], detailDistances[4];
    int fog;
    float fogColor[4], fogStart, fogEnd;
} ojIndySurroundings;

typedef struct ojIndyAdjoin {
    uint32_t flags, mirror;
    float distance;
} ojIndyAdjoin;

/* material is a slot of this level, one of the shared world with
 * OJ_INDY_SHARED_BIT set, or -1. adjoin is -1 on a solid face. */
typedef struct ojIndyFace {
    int32_t material, adjoin;
    uint32_t flags, faceFlags, geometry, light, corners;
    float extraLight[4], normal[3];
} ojIndyFace;

typedef struct ojIndyCorner {
    uint32_t vertex;
    int32_t texVertex; /* -1 for none */
    float light[4];
} ojIndyCorner;

typedef struct ojIndySector {
    uint32_t flags, firstFace, faces, vertices;
    float ambientLight[4], extraLight[4], tint[3];
    float lampPosition[3], lampLight[3], lampReach; /* for the objects in it, on top of the light from everywhere */
    float collideBox[6], boundBox[6], center[3], radius;
} ojIndySector;

/* Like ojIndy_ReadLevel, and also hands out the tables. Numbers that only a
 * world needs, such as the sky and the sectors' light, are checked here too. */
const char *ojIndy_OpenLevel(const uint8_t *data, size_t size, ojIndyLevel *out, ojIndyTables *tables);

void ojIndy_GetSurroundings(const ojIndyTables *t, ojIndySurroundings *out);
void ojIndy_GetVertex(const ojIndyTables *t, uint32_t index, float out[3]);
void ojIndy_GetTexVertex(const ojIndyTables *t, uint32_t index, float out[2]);
void ojIndy_GetAdjoin(const ojIndyTables *t, uint32_t index, ojIndyAdjoin *out);
void ojIndy_GetFace(const ojIndyTables *t, uint32_t index, ojIndyFace *out);
void ojIndy_GetCorner(const ojIndyTables *t, uint32_t index, ojIndyCorner *out);
void ojIndy_GetSector(const ojIndyTables *t, uint32_t index, ojIndySector *out);
uint32_t ojIndy_GetSectorVertex(const ojIndyTables *t, uint32_t index);

/* All pictures share one block, in slot order. Pass the end of the previous
 * material (0 for the first) and get this one's end. out->firstByte counts
 * from the start of the block. */
uint32_t ojIndy_GetMaterial(const ojIndyTables *t, uint32_t index, uint32_t previousEnd, ojIndyMaterial *out);

#ifdef __cplusplus
}
#endif
#endif
