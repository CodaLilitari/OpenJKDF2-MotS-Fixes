/*
 * OpenJedaii — Infernal Machine v3.
 *
 * These are disk offsets, never addresses in a running SithWorld. In particular
 * the unused pointer fields in the header are four bytes on every host. The
 * format notes and independent readback references are in docs/INDY.md.
 */
#include "indyLevel.h"

#include <stdlib.h>
#include <string.h>

static const char *const missions[OJ_INDY_LEVELS] = {
    "00_cyn.cnd", "01_bab.cnd", "02_riv.cnd", "03_shs.cnd", "05_lag.cnd",
    "06_vol.cnd", "07_tem.cnd", "16_jep.cnd", "08_teo.cnd", "09_olv.cnd",
    "10_sea.cnd", "11_pyr.cnd", "12_sol.cnd", "13_nub.cnd", "14_inf.cnd",
    "15_aet.cnd", "17_pru.cnd"
};

static char lowerAscii(char ch)
{
    return ch >= 'A' && ch <= 'Z' ? (char)(ch + ('a' - 'A')) : ch;
}

static int equals(const char *text, const char *canonical)
{
    while (*text && lowerAscii(*text) == *canonical) { ++text; ++canonical; }
    return !*text && !*canonical;
}

const char *ojIndy_LevelName(unsigned number)
{
    return number > 0 && number <= OJ_INDY_LEVELS ? missions[number - 1] : NULL;
}

unsigned ojIndy_LevelNumber(const char *name)
{
    if (name)
        for (unsigned i = 0; i < OJ_INDY_LEVELS; ++i)
            if (equals(name, missions[i])) return i + 1;
    return 0;
}

static uint32_t u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static float f32(const uint8_t *p)
{
    uint32_t n = u32(p);
    float v;
    memcpy(&v, &n, sizeof(v));
    return v;
}

/* Check IEEE exponent bits even in engine builds with fast math enabled. */
static int finiteFloats(const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; ++i)
        if ((u32(p + i*4) & 0x7f800000u) == 0x7f800000u) return 0;
    return 1;
}

int ojIndy_IndexGob(const uint8_t header[12], uint64_t size,
                    const uint8_t *dir, size_t bytes, ojIndyDirectory *out)
{
    if (!header || !dir || !out || size < 16 || bytes < 4 ||
        memcmp(header, "GOB ", 4) || u32(header + 4) != 20) return 0;
    uint32_t offset = u32(header+8), count = u32(dir);
    if (offset < 12 || offset > size || count > OJ_INDY_MAX_GOB_FILES ||
        bytes != 4 + count * OJ_INDY_GOB_ENTRY_SIZE || bytes > size - offset) return 0;
    memset(out, 0, sizeof(*out));
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t *row = dir + 4 + i*OJ_INDY_GOB_ENTRY_SIZE;
        uint32_t start = u32(row), length = u32(row + 4);
        uint64_t end = (uint64_t)start + length;
        const char *key = (const char *)row + 8;
        if (end > size || (length && (start < 12 || (start < offset+bytes && end > offset))))
            return 0;
        if (!memchr(key, 0, 128)) return 0;
        if (lowerAscii(key[0]) != 'n' || lowerAscii(key[1]) != 'd' ||
            lowerAscii(key[2]) != 'y' || (key[3] != '\\' && key[3] != '/')) continue;
        unsigned level = ojIndy_LevelNumber(key + 4);
        ojIndyEntry *entry;
        if (level) entry = &out->maps[level - 1];
        else if (equals(key+4, "jones3dstatic.cnd")) entry = &out->shared;
        else continue;
        if (entry->length || length < OJ_INDY_HEADER_SIZE || length > OJ_INDY_MAX_LEVEL) return 0;
        entry->offset = start;
        entry->length = length;
    }
    return 1;
}

typedef struct {
    const uint8_t *p;
    size_t left;
} Cursor;

static const uint8_t *take(Cursor *c, uint32_t count, size_t unit)
{
    if (count > c->left / unit) return NULL;
    const uint8_t *result = c->p;
    c->p += count * unit;
    c->left -= count * unit;
    return result;
}

static const char *classify(const uint8_t *info)
{
    uint32_t bpp = u32(info+4), r = u32(info+8), g = u32(info+12), b = u32(info+16);
    uint32_t rs = u32(info+20), gs = u32(info+24), bs = u32(info+28);
    uint32_t alpha = u32(info+44), shift = u32(info+48);
    if (bpp == 8 && !u32(info)) return "indexed";
    if (bpp == 16 && r == 5 && g == 6 && b == 5 && !alpha && rs == 11 && gs == 5 && !bs)
        return "rgb565";
    if (bpp == 16 && r == 5 && g == 5 && b == 5 && alpha == 1) {
        if (rs == 11 && gs == 6 && bs == 1 && !shift) return "rgba5551";
        if (rs == 10 && gs == 5 && !bs && shift == 15) return "argb1555";
    }
    if (bpp == 16 && r == 4 && g == 4 && b == 4 && alpha == 4) {
        if (rs == 12 && gs == 8 && bs == 4 && !shift) return "rgba4444";
        if (rs == 8 && gs == 4 && !bs && shift == 12) return "argb4444";
    }
    return "packed";
}

/* The entire sound bank precedes descriptors. All local textures share a
 * single packed pixel buffer, in slot / cel / mip order. */
typedef struct {
    const uint8_t *descriptors, *pixels;
    uint32_t bytes;
} MaterialTable;

static const char *table(Cursor *c, uint32_t count, MaterialTable *out)
{
    const uint8_t *bank = take(c, 1, 8);
    if (!bank || !take(c, u32(bank), 48) || !take(c, u32(bank+4), 1) || !take(c, 1, 4))
        return "truncated sound bank";
    const uint8_t *length = take(c, 1, 4);
    const uint8_t *descriptors = take(c, count, 136);
    if (!length || !descriptors || count > OJ_INDY_SHARED_BIT) return "invalid material table";
    uint32_t bytes = u32(length);
    const uint8_t *pixels = take(c, bytes, 1);
    if (!pixels) return "truncated material pixels";
    out->descriptors = descriptors;
    out->pixels = pixels;
    out->bytes = bytes;
    return NULL;
}

static void describe(const uint8_t *row, uint32_t firstByte, uint32_t bytes, ojIndyMaterial *m)
{
    memset(m,0,sizeof(*m));
    memcpy(m->name,row,64);
    m->width = u32(row+64); m->height = u32(row+68);
    m->cels = u32(row+72); m->mips = u32(row+76); m->bits = u32(row+84);
    m->alphaBits = u32(row+124); m->alphaShift = u32(row+128);
    m->firstByte = firstByte;
    m->pixelBytes = bytes;
    m->format = bytes ? classify(row+80) : "reference";
}

/* Only for rows that materials() has checked. */
static uint32_t pictureBytes(const uint8_t *row)
{
    uint32_t w = u32(row+64), h = u32(row+68), cels = u32(row+72), levels = u32(row+76), size = 0;
    if (cels)
        for (unsigned mip = 0; mip < levels; ++mip)
            size += (w >> mip) * (h >> mip) * cels * (u32(row+84)/8);
    return size;
}

static const char *materials(const uint8_t *data, const MaterialTable *t, ojIndyLevel *r)
{
    uint32_t used = 0;
    for (uint32_t i = 0; i < r->materials; ++i) {
        const uint8_t *d = t->descriptors + i*136;
        uint32_t w = u32(d+64), h = u32(d+68), cels = u32(d+72), levels = u32(d+76);
        uint32_t bits = u32(d+84);
        uint64_t size = 0;
        if (cels && levels) {
            if (w > 65536 || h > 65536 || cels > 65536 || levels > 17 ||
                (bits != 8 && bits != 16 && bits != 24 && bits != 32))
                return "invalid texture layout";
            for (unsigned mip = 0; mip < levels; ++mip) {
                if (!(w >> mip) || !(h >> mip)) return "mip beyond texture dimensions";
                size += (uint64_t)(w >> mip) * (h >> mip) * cels * (bits/8);
            }
            if (size > t->bytes - used) return "material extends beyond pixel table";
        }
        if ((int)i == r->materialIndex) {
            describe(d,(uint32_t)(t->pixels-data)+used,(uint32_t)size,&r->material);
        }
        used += (uint32_t)size;
    }
    return used == t->bytes ? NULL : "material pixel count mismatch";
}

typedef struct {
    const uint8_t *portal, *face, *sector;
    uint32_t *owner;
} Mesh;

static int neighbor(const Mesh *mesh, uint32_t edge)
{
    if (edge == UINT32_MAX) return -1;
    uint32_t mirror = u32(mesh->portal + edge*12 + 4);
    return (int)mesh->owner[mirror];
}

/* Only movement adjoins participate. Script gates, mover positions and
 * collision clearances still need to be checked in the game. */
static int route(const Mesh *mesh, ojIndyLevel *r, uint32_t start, uint32_t goal)
{
    uint32_t *queue = (uint32_t *)calloc(r->sectors, 2*sizeof(*queue));
    if (!queue) return -2;
    uint32_t *parent = queue + r->sectors;
    uint32_t head = 0, tail = 1;
    queue[0] = start;
    parent[start] = start+1; /* zero marks undiscovered vertices */
    while (head < tail && !parent[goal]) {
        uint32_t current = queue[head++];
        const uint8_t *sector = mesh->sector + 244*current;
        uint32_t first = u32(sector+216), count = u32(sector+220);
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t edge = u32(mesh->face + 56*(first+i) + 20);
            if (edge == UINT32_MAX || !(u32(mesh->portal+12*edge) & 2)) continue;
            int next = neighbor(mesh, edge);
            if (parent[next]) continue;
            parent[next] = current+1;
            queue[tail++] = (uint32_t)next;
        }
    }
    uint32_t length = 0;
    if (parent[goal]) {
        /* Reuse the queue for the reverse path. Every sector is visited once. */
        for (uint32_t i = goal; ; i = parent[i]-1) {
            queue[length++] = i;
            if (i == start) break;
        }
        r->routeLength = length < OJ_INDY_ROUTE_CAP ? length : OJ_INDY_ROUTE_CAP;
        for (uint32_t i = 0; i < r->routeLength; ++i)
            r->route[i] = queue[length-1-i];
    }
    free(queue);
    return (int)length-1;
}

static const char *topology(const ojIndyRequest *q, Mesh *mesh, ojIndyLevel *r)
{
    for (uint32_t i = 0; i < r->adjoins; ++i) {
        const uint8_t *edge = mesh->portal + i*12;
        const uint32_t mirror = u32(edge+4);
        if (mirror >= r->adjoins || mirror == i || u32(mesh->portal+12*mirror+4) != i)
            return "invalid portal mirror";
        mesh->owner[i] = UINT32_MAX;
        if (u32(edge) & 2) ++r->movingPortals;
    }
    uint32_t seen = 0, vertices = 0, corners = 0;
    for (uint32_t i = 0; i < r->sectors; ++i) {
        const uint8_t *sector = mesh->sector + 244*i;
        uint32_t first = u32(sector+216), count = u32(sector+220), points = u32(sector+224);
        if (first != seen || count > r->surfaces - seen || points > r->sectorVertices - vertices ||
            !finiteFloats(sector+200,4)) return "invalid sector range or bounds";
        seen += count;
        vertices += points;
        for (uint32_t j = first; j < seen; ++j) {
            const uint8_t *face = mesh->face + 56*j;
            uint32_t material = u32(face), edge = u32(face+20), n = u32(face+52);
            if (n < 3 || n > r->corners - corners || !finiteFloats(face+24,7))
                return "invalid surface points or lighting";
            corners += n;
            if (material != UINT32_MAX) {
                if (material >= OJ_INDY_SHARED_BIT && material <= 0xffff) {
                    ++r->staticReferences;
                    if (q->surface >= 0 && material == u32(mesh->face + 56*q->surface))
                        ++r->sharedSlotReferences;
                } else if (material >= r->materials) return "material slot outside level";
                ++r->texturedSurfaces;
                if (r->materialIndex >= 0 && material == (uint32_t)r->materialIndex)
                    ++r->material.references;
            }
            if (edge != UINT32_MAX) {
                if (edge >= r->adjoins || mesh->owner[edge] != UINT32_MAX)
                    return "invalid or repeated portal reference";
                mesh->owner[edge] = i;
            }
            if ((int)j == q->surface) {
                ojIndySurface *s = &r->surface;
                s->sector = i;
                s->material = material == UINT32_MAX ? -1 : (int32_t)material;
                s->adjoin = edge == UINT32_MAX ? -1 : (int32_t)edge;
                s->flags = u32(face+4); s->faceFlags = u32(face+8);
                s->vertices = n;
                for (unsigned k = 0; k < 3; ++k) s->normal[k] = f32(face+40+4*k);
            }
        }
    }
    if (seen != r->surfaces || vertices != r->sectorVertices || corners != r->corners)
        return "geometry totals disagree";
    for (uint32_t i = 0; i < r->adjoins; ++i)
        if (mesh->owner[i] == UINT32_MAX) return "portal without a surface";
    if (q->surface >= 0) r->surface.neighbor = neighbor(mesh,(uint32_t)r->surface.adjoin);
    if (q->fromSector >= 0) {
        r->routeHops = route(mesh,r,(uint32_t)q->fromSector,(uint32_t)q->toSector);
        if (r->routeHops < -1) return "out of memory walking portals";
    }
    return NULL;
}

static const char *walk(const uint8_t *data, size_t size, const ojIndyRequest *query,
                        ojIndyLevel *r, ojIndyTables *t)
{
    static const ojIndyRequest nothing = {-1,-1,-1,-1};
    const ojIndyRequest *q = query ? query : &nothing;
    if (!data || !r || size < OJ_INDY_HEADER_SIZE || size > OJ_INDY_MAX_LEVEL ||
        u32(data) != size || u32(data+1288) != 3 || !finiteFloats(data+1292,1))
        return "invalid CND v3 header, gravity or length";
    memset(r,0,sizeof(*r));
    r->routeHops = -1;
    r->materialIndex = q->material;
    size_t nameLength = 0;
    for (unsigned i = 1220; i < 1284 && data[i]; ++i) {
        char ch = (char)data[i];
        if (ch == '\\' || ch == '/') nameLength = 0;
        else r->name[nameLength++] = lowerAscii(ch);
    }
    r->name[nameLength] = 0;
    if (!nameLength || !memchr(data+1220, 0, 64)) return "invalid CND name";
    r->bytes = (uint32_t)size;
    r->gravity = f32(data+1292);
    r->sounds = u32(data+1364);
    r->materials = u32(data+1368);
    r->vertices = u32(data+1384);
    r->texVertices = u32(data+1400);
    r->adjoins = u32(data+1416);
    r->surfaces = u32(data+1424);
    r->sectors = u32(data+1432);
    r->models = u32(data+1452);
    r->scripts = u32(data+1512);
    r->cogs = u32(data+1524);
    r->templates = u32(data+1536);
    r->things = u32(data+1548);
    r->pvsBytes = u32(data+1560);
    if (q->surface < -1 || q->material < -1 || q->fromSector < -1 || q->toSector < -1 ||
        (q->fromSector < 0) != (q->toSector < 0) ||
        (q->surface >= 0 && (uint32_t)q->surface >= r->surfaces) ||
        (q->material >= 0 && (uint32_t)q->material >= r->materials) ||
        (q->fromSector >= 0 && ((uint32_t)q->fromSector >= r->sectors ||
                                (uint32_t)q->toSector >= r->sectors)))
        return "selection outside level";
    Cursor c = {data+OJ_INDY_HEADER_SIZE, size-OJ_INDY_HEADER_SIZE};
    MaterialTable mat;
    const char *error = table(&c,r->materials,&mat);
    if (error) return error;
    const uint8_t *xyz = take(&c,r->vertices,12);
    const uint8_t *uv = take(&c,r->texVertices,8);
    Mesh mesh;
    mesh.portal = take(&c,r->adjoins,12);
    mesh.face = take(&c,r->surfaces,56);
    const uint8_t *word = take(&c,1,4);
    if (!xyz || !uv || !mesh.portal || !mesh.face || !word || r->adjoins > r->surfaces ||
        !finiteFloats(xyz,3*r->vertices) || !finiteFloats(uv,2*r->texVertices))
        return "invalid geometry or adjoin tables";
    r->corners = u32(word);
    const uint8_t *corners = take(&c,r->corners,24);
    mesh.sector = take(&c,r->sectors,244);
    word = take(&c,1,4);
    if (!corners || !mesh.sector || !word) return "truncated corners or sectors";
    r->sectorVertices = u32(word);
    const uint8_t *indices = take(&c,r->sectorVertices,4);
    if (!indices || c.left < r->pvsBytes) return "truncated sector references or PVS";
    r->geometryEnd = (uint32_t)(size-c.left);
    for (uint32_t i = 0; i < r->corners; ++i) {
        const uint8_t *v = corners + i*24;
        uint32_t tex = u32(v+4);
        if (u32(v) >= r->vertices || (tex != UINT32_MAX && tex >= r->texVertices) ||
            !finiteFloats(v+8,4)) return "invalid corner reference or lighting";
    }
    for (uint32_t i = 0; i < r->sectorVertices; ++i)
        if (u32(indices+i*4) >= r->vertices) return "invalid sector vertex";
    if (q->surface >= 0 && q->material == -1) {
        uint32_t slot = u32(mesh.face + 56*q->surface);
        if (slot < r->materials) r->materialIndex = (int)slot;
    }
    error = materials(data,&mat,r);
    if (error) return error;
    mesh.owner = (uint32_t *)calloc(r->adjoins ? r->adjoins : 1,sizeof(*mesh.owner));
    if (!mesh.owner) return "out of memory mapping portals";
    error = topology(q,&mesh,r);
    free(mesh.owner);
    t->header = data;
    t->descriptors = mat.descriptors;
    t->pixels = mat.pixels;
    t->vertices = xyz;
    t->texVertices = uv;
    t->adjoins = mesh.portal;
    t->faces = mesh.face;
    t->corners = corners;
    t->sectors = mesh.sector;
    t->sectorVertices = indices;
    return error;
}

const char *ojIndy_ReadLevel(const uint8_t *data, size_t size, const ojIndyRequest *query,
                             ojIndyLevel *r)
{
    ojIndyTables unused;
    return walk(data,size,query,r,&unused);
}

const char *ojIndy_OpenLevel(const uint8_t *data, size_t size, ojIndyLevel *r, ojIndyTables *t)
{
    if (!t) return "no room for the level's tables";
    const char *error = walk(data,size,NULL,r,t);
    if (error) return error;
    if (!finiteFloats(data+1296,10) || !finiteFloats(data+1340,6))
        return "invalid sky, detail distances or fog";
    for (uint32_t i = 0; i < r->adjoins; ++i)
        if (!finiteFloats(t->adjoins + 12*i + 8,1)) return "invalid portal distance";
    for (uint32_t i = 0; i < r->sectors; ++i) {
        const uint8_t *sector = t->sectors + 244*i;
        if (!finiteFloats(sector+4,11) || !finiteFloats(sector+84,12))
            return "invalid sector light or box";
    }
    return NULL;
}

static void floats(const uint8_t *p, float *out, unsigned count)
{
    for (unsigned i = 0; i < count; ++i) out[i] = f32(p + 4*i);
}

void ojIndy_GetSurroundings(const ojIndyTables *t, ojIndySurroundings *out)
{
    const uint8_t *h = t->header;
    out->ceilingHeight = f32(h+1296);
    out->horizonDistance = f32(h+1300);
    floats(h+1304,out->horizonOffset,2);
    floats(h+1312,out->ceilingOffset,2);
    floats(h+1320,out->detailDistances,4);
    out->fog = u32(h+1336) != 0;
    floats(h+1340,out->fogColor,4);
    out->fogStart = f32(h+1356);
    out->fogEnd = f32(h+1360);
}

void ojIndy_GetVertex(const ojIndyTables *t, uint32_t index, float out[3])
{
    floats(t->vertices + 12*(size_t)index,out,3);
}

void ojIndy_GetTexVertex(const ojIndyTables *t, uint32_t index, float out[2])
{
    floats(t->texVertices + 8*(size_t)index,out,2);
}

void ojIndy_GetAdjoin(const ojIndyTables *t, uint32_t index, ojIndyAdjoin *out)
{
    const uint8_t *row = t->adjoins + 12*(size_t)index;
    out->flags = u32(row);
    out->mirror = u32(row+4);
    out->distance = f32(row+8);
}

/* An unused reference has all bits set on disk. */
static int32_t reference(const uint8_t *p)
{
    uint32_t value = u32(p);
    return value == UINT32_MAX ? -1 : (int32_t)value;
}

void ojIndy_GetFace(const ojIndyTables *t, uint32_t index, ojIndyFace *out)
{
    const uint8_t *row = t->faces + 56*(size_t)index;
    out->material = reference(row);
    out->flags = u32(row+4);
    out->faceFlags = u32(row+8);
    out->geometry = u32(row+12);
    out->light = u32(row+16);
    out->adjoin = reference(row+20);
    floats(row+24,out->extraLight,4);
    floats(row+40,out->normal,3);
    out->corners = u32(row+52);
}

void ojIndy_GetCorner(const ojIndyTables *t, uint32_t index, ojIndyCorner *out)
{
    const uint8_t *row = t->corners + 24*(size_t)index;
    out->vertex = u32(row);
    out->texVertex = reference(row+4);
    floats(row+8,out->light,4);
}

void ojIndy_GetSector(const ojIndyTables *t, uint32_t index, ojIndySector *out)
{
    const uint8_t *row = t->sectors + 244*(size_t)index;
    out->flags = u32(row);
    floats(row+4,out->ambientLight,4);
    floats(row+20,out->extraLight,4);
    floats(row+36,out->tint,3);
    floats(row+84,out->collideBox,6);
    floats(row+108,out->boundBox,6);
    floats(row+200,out->center,3);
    out->radius = f32(row+212);
    out->firstFace = u32(row+216);
    out->faces = u32(row+220);
    out->vertices = u32(row+224);
}

uint32_t ojIndy_GetSectorVertex(const ojIndyTables *t, uint32_t index)
{
    return u32(t->sectorVertices + 4*(size_t)index);
}

uint32_t ojIndy_GetMaterial(const ojIndyTables *t, uint32_t index, uint32_t previousEnd, ojIndyMaterial *out)
{
    const uint8_t *row = t->descriptors + 136*(size_t)index;
    uint32_t bytes = pictureBytes(row);
    describe(row,previousEnd,bytes,out);
    return previousEnd + bytes;
}
