/*
 * OpenJedaii. What stands in an Infernal Machine level.
 *
 * After the geometry follow lists of names, the animations, the placed COGs, the
 * templates, the objects and the table of what can be seen from where. The sizes
 * were found by reading all levels at hand to their last byte, see docs/INDY.md.
 */
#include "indyObjects.h"
#include "indyBytes.h"

enum {
    NAME = 64, KEY = 92, MARKER = 8, NODE = 72, ENTRY = 56, THING = 568,
    PHYSICS = 64, FRAME = 24, ACTOR = 284,
    TABLES = 11, MOST_JOINTS = 64
};

/* Rows of the tables after a list of things, in their order: physics, number of
 * frames, frames, actors, weapons, explosions, items, particles, hints, minds
 * and the points where those go. */
static const uint16_t rowSizes[TABLES] = {PHYSICS, 4, FRAME, ACTOR, 92, 1152, 8, 100, 4, 68, 12};
enum { T_PHYSICS, T_PATHS, T_FRAMES, T_ACTORS, T_WEAPONS, T_EXPLOSIONS, T_ITEMS, T_PARTICLES, T_HINTS, T_MINDS, T_POINTS };

static int ends(const uint8_t *name)
{
    return memchr(name,0,NAME) != NULL;
}

static const char *takeNames(Cursor *c, uint32_t count, ojIndyNames *out)
{
    const uint8_t *first = take(c,count,NAME);
    if (!first) return "truncated list of names";
    for (uint32_t i = 0; i < count; ++i)
        if (!ends(first + NAME*(size_t)i)) return "a name without an end";
    out->first = (const char *)first;
    out->count = count;
    return NULL;
}

static const char *takeKeys(Cursor *c, uint32_t count, ojIndyObjects *o)
{
    const uint8_t *totals = take(c,3,4);
    if (!totals) return "truncated animations";
    const uint32_t markers = u32(totals), nodes = u32(totals+4), entries = u32(totals+8);
    o->keyCount = count;
    o->keys = take(c,count,KEY);
    o->markers = take(c,markers,MARKER);
    o->nodes = take(c,nodes,NODE);
    o->entries = take(c,entries,ENTRY);
    if (!o->keys || !o->markers || !o->nodes || !o->entries) return "truncated animations";

    uint32_t marker = 0, node = 0, entry = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t *key = o->keys + KEY*(size_t)i;
        const uint32_t frames = u32(key+72), keyMarkers = u32(key+80), joints = u32(key+84), keyNodes = u32(key+88);
        if (!ends(key) || !finiteFloats(key+76,1) || !(f32(key+76) > 0.0f) || !frames || frames > 1000000)
            return "an animation without a length";
        if (joints > MOST_JOINTS || keyNodes > joints || keyMarkers > markers - marker || keyNodes > nodes - node)
            return "an animation with too many parts";
        marker += keyMarkers;
        uint64_t moving = 0;
        for (uint32_t end = node + keyNodes; node < end; ++node) {
            const uint8_t *row = o->nodes + NODE*(size_t)node;
            const uint32_t joint = u32(row+64), rowEntries = u32(row+68);
            if (!ends(row) || joint >= joints || (moving >> joint & 1)) return "an animation of a joint that isn't there";
            moving |= (uint64_t)1 << joint;
            if (!rowEntries || rowEntries > entries - entry) return "an animation without steps";
            const uint8_t *step = o->entries + ENTRY*(size_t)entry;
            entry += rowEntries;
            for (uint32_t k = 0; k < rowEntries; ++k, step += ENTRY)
                if (!finiteFloats(step,1) || !finiteFloats(step+8,12) || f32(step) < 0.0f ||
                    (k && !(f32(step) > f32(step-ENTRY)))) return "animation steps out of order";
        }
    }
    if (marker != markers || node != nodes || entry != entries) return "animation totals disagree";
    return NULL;
}

/* Names inside a thing's row that somebody may read. */
static const uint16_t thingNames[] = {0, 64, 216, 280, 344, 408, 472};

static const char *takeThings(Cursor *c, uint32_t count, uint32_t sectors, ojIndyThings *out)
{
    const uint8_t *tables[TABLES];
    uint32_t sizes[TABLES], expected[TABLES] = {0};
    out->count = count;
    out->rows = take(c,count,THING);
    const uint8_t *counts = take(c,TABLES,4);
    if (!out->rows || !counts) return "truncated objects";
    for (unsigned i = 0; i < TABLES; ++i) {
        sizes[i] = u32(counts + 4*i);
        tables[i] = take(c,sizes[i],rowSizes[i]);
        if (!tables[i]) return "truncated details of objects";
    }

    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t *row = out->rows + THING*(size_t)i;
        const uint32_t type = u32(row+160), move = u32(row+168);
        for (size_t k = 0; k < sizeof(thingNames)/sizeof(*thingNames); ++k)
            if (!ends(row + thingNames[k])) return "an object's name without an end";
        if (type > OJ_INDY_THING_POLYLINE || move > OJ_INDY_MOVE_PATH) return "an unknown kind of object";
        if (!finiteFloats(row+128,6) || !finiteFloats(row+176,4) || !finiteFloats(row+540,2))
            return "an object with an endless size or place";
        const int32_t sector = (int32_t)u32(row+156);
        if (sector < -1 || (sector >= 0 && (uint32_t)sector >= sectors)) return "an object in a room that isn't there";
        expected[T_PHYSICS] += move == OJ_INDY_MOVE_PHYSICS;
        expected[T_PATHS] += move == OJ_INDY_MOVE_PATH;
        expected[T_ACTORS] += type == OJ_INDY_THING_ACTOR || type == OJ_INDY_THING_PLAYER;
        expected[T_WEAPONS] += type == OJ_INDY_THING_WEAPON;
        expected[T_EXPLOSIONS] += type == OJ_INDY_THING_EXPLOSION;
        expected[T_ITEMS] += type == OJ_INDY_THING_ITEM;
        expected[T_PARTICLES] += type == OJ_INDY_THING_PARTICLE;
        expected[T_HINTS] += type == OJ_INDY_THING_HINT;
        expected[T_MINDS] += u32(row+172) == OJ_INDY_CONTROL_AI;
    }
    uint32_t frames = 0, points = 0;
    for (uint32_t i = 0; i < sizes[T_PATHS]; ++i) {
        const uint32_t n = u32(tables[T_PATHS] + 4*(size_t)i);
        if (n > sizes[T_FRAMES] - frames) return "a path with too many frames";
        frames += n;
    }
    for (uint32_t i = 0; i < sizes[T_MINDS]; ++i) {
        const uint32_t n = u32(tables[T_MINDS] + 68*(size_t)i + 64);
        if (n > sizes[T_POINTS] - points) return "an actor with too many points to go to";
        points += n;
    }
    expected[T_FRAMES] = frames;
    expected[T_POINTS] = points;
    for (unsigned i = 0; i < TABLES; ++i)
        if (sizes[i] != expected[i]) return "details of objects don't fit";
    if (!finiteFloats(tables[T_FRAMES],6*(size_t)frames)) return "an endless path";
    for (uint32_t i = 0; i < sizes[T_PHYSICS]; ++i)
        if (!finiteFloats(tables[T_PHYSICS] + PHYSICS*(size_t)i + 4,15)) return "endless physics";
    for (uint32_t i = 0; i < sizes[T_ACTORS]; ++i)
        if (!finiteFloats(tables[T_ACTORS] + ACTOR*(size_t)i + 68,18)) return "an actor with endless numbers";
    out->physics = tables[T_PHYSICS];
    out->frameCounts = tables[T_PATHS];
    out->frames = tables[T_FRAMES];
    out->actors = tables[T_ACTORS];
    return NULL;
}

const char *ojIndy_OpenObjects(const uint8_t *data, size_t size, const ojIndyLevel *level, ojIndyObjects *o)
{
    memset(o,0,sizeof(*o));
    if (size != level->bytes || level->geometryEnd > size) return "not the level that was opened";
    Cursor c = {data + level->geometryEnd, size - level->geometryEnd};
    const char *error = takeNames(&c,u32(data+1440),&o->aiClasses);
    if (!error) error = takeNames(&c,u32(data+1452),&o->models);
    if (!error) error = takeNames(&c,u32(data+1464),&o->sprites);
    if (!error) error = takeKeys(&c,u32(data+1476),o);
    if (!error) error = takeNames(&c,u32(data+1488),&o->puppets);
    if (!error) error = takeNames(&c,u32(data+1500),&o->soundClasses);
    if (!error) error = takeNames(&c,u32(data+1512),&o->scripts);
    if (error) return error;
    const uint8_t *cogs = take(&c,2,4);
    if (!cogs) return "truncated list of placed COGs";
    error = takeNames(&c,u32(cogs),&o->cogs);
    if (!error) error = takeNames(&c,u32(cogs+4),&o->cogValues);
    if (!error) error = takeThings(&c,level->templates,level->sectors,&o->templates);
    if (!error) error = takeThings(&c,level->things,level->sectors,&o->things);
    if (error) return error;
    const uint8_t *seen = take(&c,1,4);
    if (!seen || u32(seen) != level->pvsBytes) return "the table of what can be seen has another size";
    o->pvs = take(&c,level->pvsBytes,1);
    return o->pvs && !c.left ? NULL : "bytes left over at the end of the level";
}

const char *ojIndy_GetName(const ojIndyNames *names, uint32_t index)
{
    return names->first + NAME*(size_t)index;
}

void ojIndy_GetKey(const ojIndyObjects *o, uint32_t index, ojIndyKey *out)
{
    const uint8_t *row = o->keys + KEY*(size_t)index;
    out->name = (const char *)row;
    out->flags = u32(row+64);
    out->type = u32(row+68);
    out->frames = u32(row+72);
    out->fps = f32(row+76);
    out->markers = u32(row+80);
    out->joints = u32(row+84);
    out->nodes = u32(row+88);
}

void ojIndy_GetKeyNode(const ojIndyObjects *o, uint32_t index, ojIndyKeyNode *out)
{
    const uint8_t *row = o->nodes + NODE*(size_t)index;
    out->name = (const char *)row;
    out->joint = u32(row+64);
    out->entries = u32(row+68);
}

void ojIndy_GetKeyEntry(const ojIndyObjects *o, uint32_t index, ojIndyKeyEntry *out)
{
    const uint8_t *row = o->entries + ENTRY*(size_t)index;
    out->frame = f32(row);
    out->flags = u32(row+4);
    floats(row+8,out->position,3);
    floats(row+20,out->turn,3);
    floats(row+32,out->move,3);
    floats(row+44,out->spin,3);
}

void ojIndy_ReadThings(const ojIndyThings *things, ojIndyThingReader *reader)
{
    memset(reader,0,sizeof(*reader));
    reader->things = things;
}

static void getPhysics(const uint8_t *row, ojIndyPhysics *out)
{
    out->flags = u32(row);
    out->mass = f32(row+4);
    out->height = f32(row+8);
    out->airDrag = f32(row+12);
    out->surfaceDrag = f32(row+16);
    out->staticDrag = f32(row+20);
    floats(row+24,out->spin,3);
    floats(row+36,out->velocity,3);
    out->maxSpin = f32(row+48);
    out->maxVelocity = f32(row+52);
    out->orientSpeed = f32(row+56);
    out->buoyancy = f32(row+60);
}

static void getActor(const uint8_t *row, ojIndyActor *out)
{
    out->flags = u32(row);
    out->health = f32(row+68);
    out->maxHealth = f32(row+72);
    out->maxThrust = f32(row+76);
    out->maxTurnThrust = f32(row+80);
    out->jumpSpeed = f32(row+92);
    floats(row+96,out->eyeOffset,3);
    out->minHeadPitch = f32(row+108);
    out->maxHeadPitch = f32(row+112);
}

int ojIndy_NextThing(ojIndyThingReader *r, ojIndyThing *out)
{
    const ojIndyThings *t = r->things;
    if (r->next >= t->count) return 0;
    const uint8_t *row = t->rows + THING*(size_t)r->next++;
    memset(out,0,sizeof(*out));
    out->base = (const char *)row;
    out->name = (const char *)row+64;
    floats(row+128,out->position,3);
    floats(row+140,out->turn,3);
    out->sector = (int32_t)u32(row+156);
    out->type = u32(row+160);
    out->flags = u32(row+164);
    out->move = u32(row+168);
    out->control = u32(row+172);
    floats(row+176,out->light,4);
    out->lifetime = u32(row+208);
    out->look = u32(row+212);
    out->picture = (const char *)row+216;
    out->puppet = (const char *)row+280;
    out->soundClass = (const char *)row+344;
    out->created = (const char *)row+408;
    out->script = (const char *)row+472;
    out->collide = u32(row+536);
    out->moveSize = f32(row+540);
    out->collideSize = f32(row+544);
    if (out->move == OJ_INDY_MOVE_PHYSICS) {
        out->hasPhysics = 1;
        getPhysics(t->physics + PHYSICS*(size_t)r->physics++,&out->physics);
    } else if (out->move == OJ_INDY_MOVE_PATH) {
        out->frames = t->frames + FRAME*(size_t)r->frames;
        out->frameCount = u32(t->frameCounts + 4*(size_t)r->paths++);
        r->frames += out->frameCount;
    }
    if (out->type == OJ_INDY_THING_ACTOR || out->type == OJ_INDY_THING_PLAYER) {
        out->isActor = 1;
        getActor(t->actors + ACTOR*(size_t)r->actors++,&out->actor);
    }
    return 1;
}

void ojIndy_GetFrame(const ojIndyThing *thing, uint32_t index, float position[3], float turn[3])
{
    floats(thing->frames + FRAME*(size_t)index,position,3);
    floats(thing->frames + FRAME*(size_t)index + 12,turn,3);
}
