/* Pure C public fixture. No LucasArts data or renderer required. */
#include "Indy/indyLevel.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static void put(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
    p[2] = (uint8_t)(value >> 16);
    p[3] = (uint8_t)(value >> 24);
}

enum {
    DESC = 1584, PIXELS = DESC + 136, VERT = PIXELS + 10, UV = VERT + 36,
    ADJOIN = UV + 24, FACE = ADJOIN + 24, CORNERS = FACE + 112 + 4,
    SECTOR = CORNERS + 144, INDICES = SECTOR + 488 + 4, END = INDICES + 24
};

static void fixture(uint8_t *b)
{
    memset(b, 0, END);
    put(b, END);
    memcpy(b + 1220, "ndy\\00_CYN.cnd", 15);
    put(b + 1288, 3);
    put(b + 1292, 0x40000000);
    put(b + 1368, 1);
    put(b + 1384, 3);
    put(b + 1400, 3);
    put(b + 1416, 2);
    put(b + 1424, 2);
    put(b + 1432, 2);
    put(b + 1580, 10);
    memcpy(b + DESC, "demo.mat", 9);
    static const uint32_t fmt[] = {2,2,1,2, 2,16,5,5,5,11,6,1,3,3,3,1,0,7};
    for (size_t i = 0; i < sizeof(fmt)/sizeof(*fmt); ++i) put(b + DESC + 64 + i*4, fmt[i]);
    put(b + VERT + 12, 0x3f800000);
    put(b + VERT + 28, 0x3f800000);
    put(b + CORNERS - 4, 6);
    put(b + INDICES - 4, 6);
    for (unsigned i = 0; i < 2; ++i) {
        put(b + ADJOIN + i*12, i ? 1 : 3);
        put(b + ADJOIN + i*12 + 4, 1-i);
        put(b + FACE + i*56 + 20, i);
        put(b + FACE + i*56 + 48, i ? 0xbf800000 : 0x3f800000);
        put(b + FACE + i*56 + 52, 3);
        put(b + SECTOR + i*244 + 216, i);
        put(b + SECTOR + i*244 + 220, 1);
        put(b + SECTOR + i*244 + 224, 3);
    }
    for (unsigned i = 0; i < 6; ++i) {
        put(b + CORNERS + i*24, i%3);
        put(b + CORNERS + i*24 + 4, i%3);
        put(b + INDICES + i*4, i%3);
    }
}

static uint32_t bits(float value)
{
    uint32_t n;
    memcpy(&n, &value, sizeof(n));
    return n;
}

/* Every field that a world is built from gets a value of its own. */
static int tables(void)
{
    uint8_t b[END];
    ojIndyLevel r;
    ojIndyTables t;
    fixture(b);
    for (unsigned i = 0; i < 10; ++i) put(b + 1296 + 4*i, bits(10.0f + (float)i));
    put(b + 1336, 1);
    for (unsigned i = 0; i < 6; ++i) put(b + 1340 + 4*i, bits(30.0f + (float)i));
    put(b + UV + 8, bits(0.25f)); put(b + UV + 12, bits(-1.5f));
    put(b + ADJOIN + 8, bits(0.5f));
    put(b + FACE, UINT32_MAX);
    for (unsigned i = 0; i < 4; ++i) put(b + FACE + 4 + 4*i, 0x10 + i);
    for (unsigned i = 0; i < 4; ++i) put(b + FACE + 24 + 4*i, bits(0.1f * (float)i));
    put(b + CORNERS + 24 + 4, UINT32_MAX);
    for (unsigned i = 0; i < 4; ++i) put(b + CORNERS + 24 + 8 + 4*i, bits(0.2f * (float)i));
    put(b + SECTOR + 244, 0x1002);
    for (unsigned i = 0; i < 11; ++i) put(b + SECTOR + 244 + 4 + 4*i, bits(1.0f + (float)i));
    for (unsigned i = 0; i < 12; ++i) put(b + SECTOR + 244 + 84 + 4*i, bits(20.0f + (float)i));
    for (unsigned i = 0; i < 4; ++i) put(b + SECTOR + 244 + 200 + 4*i, bits(40.0f + (float)i));
    CHECK(!ojIndy_OpenLevel(b, END, &r, &t));
    CHECK(r.surfaces == 2 && r.corners == 6 && t.header == b);

    ojIndySurroundings env;
    ojIndy_GetSurroundings(&t, &env);
    CHECK(env.ceilingHeight == 10.0f && env.horizonDistance == 11.0f);
    CHECK(env.horizonOffset[0] == 12.0f && env.horizonOffset[1] == 13.0f);
    CHECK(env.ceilingOffset[0] == 14.0f && env.ceilingOffset[1] == 15.0f);
    CHECK(env.detailDistances[0] == 16.0f && env.detailDistances[3] == 19.0f);
    CHECK(env.fog && env.fogColor[0] == 30.0f && env.fogColor[3] == 33.0f);
    CHECK(env.fogStart == 34.0f && env.fogEnd == 35.0f);

    float xyz[3], uv[2];
    ojIndy_GetVertex(&t, 1, xyz);
    CHECK(xyz[0] == 1.0f && xyz[1] == 0.0f && xyz[2] == 0.0f);
    ojIndy_GetVertex(&t, 2, xyz);
    CHECK(xyz[0] == 0.0f && xyz[1] == 1.0f && xyz[2] == 0.0f);
    ojIndy_GetTexVertex(&t, 1, uv);
    CHECK(uv[0] == 0.25f && uv[1] == -1.5f);

    ojIndyAdjoin a;
    ojIndy_GetAdjoin(&t, 0, &a);
    CHECK(a.flags == 3 && a.mirror == 1 && a.distance == 0.5f);
    ojIndy_GetAdjoin(&t, 1, &a);
    CHECK(a.flags == 1 && a.mirror == 0);

    ojIndyFace f;
    ojIndy_GetFace(&t, 0, &f);
    CHECK(f.material == -1 && f.flags == 0x10 && f.faceFlags == 0x11);
    CHECK(f.geometry == 0x12 && f.light == 0x13 && f.adjoin == 0 && f.corners == 3);
    CHECK(f.extraLight[0] == 0.0f && f.extraLight[3] == 0.1f * 3.0f && f.normal[2] == 1.0f);
    ojIndy_GetFace(&t, 1, &f);
    CHECK(f.material == 0 && f.adjoin == 1 && f.normal[2] == -1.0f);

    ojIndyCorner c;
    ojIndy_GetCorner(&t, 1, &c);
    CHECK(c.vertex == 1 && c.texVertex == -1 && c.light[0] == 0.0f && c.light[3] == 0.2f * 3.0f);
    ojIndy_GetCorner(&t, 5, &c);
    CHECK(c.vertex == 2 && c.texVertex == 2);

    ojIndySector s;
    ojIndy_GetSector(&t, 1, &s);
    CHECK(s.flags == 0x1002 && s.firstFace == 1 && s.faces == 1 && s.vertices == 3);
    CHECK(s.ambientLight[0] == 1.0f && s.ambientLight[3] == 4.0f);
    CHECK(s.extraLight[0] == 5.0f && s.extraLight[3] == 8.0f);
    CHECK(s.tint[0] == 9.0f && s.tint[2] == 11.0f);
    CHECK(s.collideBox[0] == 20.0f && s.collideBox[5] == 25.0f);
    CHECK(s.boundBox[0] == 26.0f && s.boundBox[5] == 31.0f);
    CHECK(s.center[0] == 40.0f && s.center[2] == 42.0f && s.radius == 43.0f);
    CHECK(ojIndy_GetSectorVertex(&t, 4) == 1);

    ojIndyMaterial m;
    CHECK(ojIndy_GetMaterial(&t, 0, 0, &m) == 10);
    CHECK(!strcmp(m.name, "demo.mat") && !strcmp(m.format, "rgba5551"));
    CHECK(m.width == 2 && m.height == 2 && m.cels == 1 && m.mips == 2 && m.bits == 16);
    CHECK(m.firstByte == 0 && m.pixelBytes == 10 && t.pixels == b + PIXELS);
    CHECK(ojIndy_GetMaterial(&t, 0, 4, &m) == 14 && m.firstByte == 4);

    /* Inspecting such a level still works, but no world can be built from it. */
    static const unsigned endless[] = {1296, 1332, 1340, 1360, SECTOR+4, SECTOR+44, SECTOR+84,
        SECTOR+128, SECTOR+244+20};
    for (size_t i = 0; i < sizeof(endless)/sizeof(*endless); ++i) {
        fixture(b);
        put(b + endless[i], 0x7fc00000);
        CHECK(!ojIndy_ReadLevel(b, END, NULL, &r));
        CHECK(ojIndy_OpenLevel(b, END, &r, &t));
    }
    fixture(b);
    put(b + ADJOIN + 8, 0x7f800000);
    CHECK(ojIndy_OpenLevel(b, END, &r, &t));
    CHECK(ojIndy_OpenLevel(b, END - 1, &r, &t));
    CHECK(ojIndy_OpenLevel(b, END, &r, NULL));
    return 0;
}

int main(void)
{
    uint8_t b[END], header[] = { 'G','O','B',' ',20,0,0,0,12,0,0,0 };
    uint8_t dir[4 + 136*2] = {0};
    ojIndyDirectory index;
    ojIndyLevel r;
    ojIndyRequest q = {-1,0,0,1};
    for (unsigned i = 1; i <= OJ_INDY_LEVELS; ++i)
        CHECK(ojIndy_LevelNumber(ojIndy_LevelName(i)) == i);
    CHECK(!ojIndy_LevelName(0) && !ojIndy_LevelName(18));
    CHECK(ojIndy_LevelNumber("16_JEP.CND") == 8);
    CHECK(!ojIndy_LevelNumber("../00_cyn.cnd") && !ojIndy_LevelNumber(NULL));

    put(dir, 1);
    put(dir+4, 288); put(dir+8, END);
    memcpy(dir+12, "ndy/00_cyn.cnd", 15);
    CHECK(ojIndy_IndexGob(header, 288+END, dir, 140, &index));
    CHECK(index.maps[0].offset == 288 && index.maps[0].length == END);
    CHECK(!ojIndy_IndexGob(header, 287+END, dir, 140, &index));
    CHECK(!ojIndy_IndexGob(header, 288+END, dir, 139, &index));
    put(dir+4, 100);
    CHECK(!ojIndy_IndexGob(header, 288+END, dir, 140, &index));
    put(dir+4, 288); put(dir, 2);
    memcpy(dir+140,dir+4,136);
    CHECK(!ojIndy_IndexGob(header, 288+END, dir, sizeof(dir), &index));

    fixture(b);
    CHECK(!ojIndy_ReadLevel(b,END,&q,&r));
    CHECK(!strcmp(r.name,"00_cyn.cnd") && r.gravity == 2.0f);
    CHECK(r.geometryEnd == END && r.routeHops == 1 && r.movingPortals == 1);
    CHECK(r.routeLength == 2 && r.route[0] == 0 && r.route[1] == 1);
    CHECK(r.materialIndex == 0 && r.material.references == 2);
    CHECK(r.surface.sector == 0 && r.surface.neighbor == 1);
    CHECK(!strcmp(r.material.format, "rgba5551") && r.material.firstByte == PIXELS);
    CHECK(r.material.pixelBytes == 10 && r.material.alphaShift == 0);
    q.fromSector = 1; q.toSector = 0;
    CHECK(!ojIndy_ReadLevel(b,END,&q,&r) && r.routeHops == -1);
    CHECK(!r.routeLength);
    q.toSector = 1;
    CHECK(!ojIndy_ReadLevel(b,END,&q,&r) && r.routeHops == 0 && r.routeLength == 1 && r.route[0] == 1);
    q.surface = 2;
    CHECK(ojIndy_ReadLevel(b,END,&q,&r));
    q.surface = -1; q.material = 1;
    CHECK(ojIndy_ReadLevel(b,END,&q,&r));
    q.material = 0;
    CHECK(!ojIndy_ReadLevel(b,END,&q,&r));
    for (unsigned i = 4; i < END; ++i) {
        put(b,i);
        CHECK(ojIndy_ReadLevel(b,i,&q,&r));
    }
    static const unsigned corrupt[] = {0,1288,1292,1368,1384,1400,1416,1424,1432,1560,
        1568,1572,1580,DESC+64,DESC+68,DESC+72,DESC+76,DESC+84,VERT,UV,ADJOIN+4,
        FACE+52,CORNERS-4,CORNERS,SECTOR+216,SECTOR+220,SECTOR+224,INDICES-4,INDICES};
    for (size_t i = 0; i < sizeof(corrupt)/sizeof(*corrupt); ++i) {
        fixture(b);
        put(b+corrupt[i],0x7fffffff);
        if (!ojIndy_ReadLevel(b,END,&q,&r)) {
            fprintf(stderr,"unexpected success at %u\n",corrupt[i]);
            return 1;
        }
    }
    fixture(b); put(b + ADJOIN + 4,0);
    CHECK(ojIndy_ReadLevel(b,END,&q,&r));
    fixture(b); put(b + FACE,0x8002);
    q.material = -1; q.surface = 0;
    CHECK(!ojIndy_ReadLevel(b,END,&q,&r) && r.staticReferences == 1 && r.materialIndex == -1);
    CHECK(r.sharedSlotReferences == 1);
    put(b + FACE + 56,0x8002);
    CHECK(!ojIndy_ReadLevel(b,END,&q,&r) && r.sharedSlotReferences == 2);
    fixture(b); memset(b + 1220,'x',64);
    CHECK(ojIndy_ReadLevel(b,END,&q,&r));
    fixture(b); put(b + FACE+56+20,0);
    CHECK(ojIndy_ReadLevel(b,END,&q,&r));
    if (tables()) return 1;
    puts("Indy GOB, CND, materials and directional portal checks passed");
    return 0;
}
