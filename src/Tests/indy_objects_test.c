/* What stands in an Infernal Machine level, read from a made-up file. No LucasArts data needed.
 * With arguments it reads every level in your own archives as well. */
#include "indy_objects_file.h"

/* From a copy of exactly this size, so that reading past its end is noticed. */
static uint8_t *copy;
static const char *read(ojIndyObjects *o)
{
    free(copy);
    copy = malloc(level.bytes);
    CHECK(copy);
    memcpy(copy,file,level.bytes);
    return ojIndy_OpenObjects(copy,level.bytes,&level,o);
}

static int same(const float *v, float first, unsigned count)
{
    for (unsigned i = 0; i < count; ++i)
        if (v[i] != first + (float)i) return 0;
    return 1;
}

static void values(void)
{
    ojIndyObjects o;
    write();
    const char *error = read(&o);
    if (error) fprintf(stderr,"%s\n",error);
    CHECK(!error);
    CHECK(o.aiClasses.count == 1 && !strcmp(ojIndy_GetName(&o.aiClasses,0),"guard.ai"));
    CHECK(o.models.count == 2 && !strcmp(ojIndy_GetName(&o.models,1),"hat.3do"));
    CHECK(o.sprites.count == 1 && !strcmp(ojIndy_GetName(&o.sprites,0),"dust.spr"));
    CHECK(o.puppets.count == 1 && !strcmp(ojIndy_GetName(&o.puppets,0),"indy.pup"));
    CHECK(o.soundClasses.count == 1 && !strcmp(ojIndy_GetName(&o.soundClasses,0),"indy.snd"));
    CHECK(o.scripts.count == 1 && o.cogs.count == 2 && !strcmp(ojIndy_GetName(&o.cogs,1),"lamp.cog"));
    CHECK(o.cogValues.count == 1 && !strcmp(ojIndy_GetName(&o.cogValues,0),"42"));

    ojIndyKey key;
    CHECK(o.keyCount == 2);
    ojIndy_GetKey(&o,0,&key);
    CHECK(!strcmp(key.name,"walk.key") && key.flags == 1 && key.type == 0xffff && key.frames == 30 && key.fps == 15.0f);
    CHECK(key.markers == 2 && key.joints == 5 && key.nodes == 2);
    ojIndy_GetKey(&o,1,&key);
    CHECK(!strcmp(key.name,"stand.key") && key.frames == 1 && key.fps == 30.0f && key.joints == 64 && key.nodes == 1);
    float frame;
    uint32_t what;
    ojIndy_GetKeyMarker(&o,0,&frame,&what);
    CHECK(frame == 3.5f && what == 1);
    ojIndy_GetKeyMarker(&o,1,&frame,&what);
    CHECK(frame == 7.0f && what == 19);
    ojIndyKeyNode node;
    ojIndy_GetKeyNode(&o,1,&node);
    CHECK(!strcmp(node.name,"b") && node.joint == 0 && node.entries == 1);
    ojIndy_GetKeyNode(&o,2,&node);
    CHECK(node.joint == 63 && node.entries == 2);
    ojIndyKeyEntry entry;
    ojIndy_GetKeyEntry(&o,2,&entry);
    CHECK(entry.frame == 12.5f && entry.flags == 2);
    CHECK(same(entry.position,200,3) && same(entry.turn,203,3) && same(entry.move,206,3) && same(entry.spin,209,3));

    ojIndyThingReader reader;
    ojIndyThing t;
    ojIndy_ReadThings(&o.templates,&reader);
    CHECK(ojIndy_NextThing(&reader,&t));
    CHECK(!strcmp(t.base,"none") && !strcmp(t.name,"_actor") && t.type == OJ_INDY_THING_ACTOR && t.flags == 0x402);
    CHECK(same(t.position,10,3) && same(t.turn,13,3) && t.sector == -1 && t.control == OJ_INDY_CONTROL_AI);
    CHECK(t.light[0] == 0.1f && t.light[3] == 0.4f && t.lifetime == 1502 && !strcmp(t.puppet,"indy.pup") && !*t.picture);
    CHECK(t.collide == 3 && t.moveSize == 0.25f && t.collideSize == 0.5f);
    CHECK(t.hasPhysics && t.physics.flags == 0x4a4f && t.physics.mass == 0.0f && t.physics.height == 1.0f);
    CHECK(t.physics.airDrag == 2.0f && t.physics.surfaceDrag == 3.0f && t.physics.staticDrag == 4.0f);
    CHECK(same(t.physics.spin,5,3) && same(t.physics.velocity,8,3) && t.physics.maxSpin == 11.0f);
    CHECK(t.physics.maxVelocity == 12.0f && t.physics.orientSpeed == 13.0f && t.physics.buoyancy == 14.0f);
    CHECK(t.isActor && t.actor.flags == 0x20 && t.actor.health == 0.0f && t.actor.maxHealth == 1.0f);
    CHECK(t.actor.maxThrust == 2.0f && t.actor.maxTurnThrust == 3.0f && t.actor.jumpSpeed == 6.0f);
    CHECK(same(t.actor.eyeOffset,7,3) && t.actor.minHeadPitch == 10.0f && t.actor.maxHeadPitch == 11.0f);
    CHECK(!strcmp(t.actor.weapon,"shot") && !strcmp(t.aiClass,"guard.ai") && t.pointCount == 2);
    float point[3];
    ojIndy_GetPoint(&t,1,point);
    CHECK(same(point,73,3));
    CHECK(ojIndy_NextThing(&reader,&t));
    CHECK(!strcmp(t.base,"_actor") && !strcmp(t.name,"indy") && t.type == OJ_INDY_THING_PLAYER && t.look == OJ_INDY_LOOK_MODEL);
    CHECK(!strcmp(t.picture,"indy.3do") && !strcmp(t.soundClass,"indy.snd") && !strcmp(t.created,"dust") && !strcmp(t.script,"door.cog"));
    CHECK(t.physics.flags == 0x4a50 && t.physics.mass == 1000.0f && t.actor.flags == 0x21 && t.actor.health == 50.0f);
    CHECK(ojIndy_NextThing(&reader,&t));
    CHECK(t.move == OJ_INDY_MOVE_PATH && !t.frameCount && !t.hasPhysics && !t.isActor);
    CHECK(ojIndy_NextThing(&reader,&t) && t.type == OJ_INDY_THING_WEAPON && t.physics.flags == 0x4a51);
    CHECK(t.weapon.flags == 0x300 && !strcmp(t.weapon.hit,"bang") && t.weapon.damage == 7.0f && t.weapon.leastDamage == 3.0f);
    CHECK(t.weapon.damageType == 16 && t.weapon.range == 2.5f);
    CHECK(ojIndy_NextThing(&reader,&t) && t.type == OJ_INDY_THING_EXPLOSION && !t.hasPhysics && !t.aiClass);
    CHECK(t.explosion.flags == 0x105 && t.explosion.damage == 20.0f && t.explosion.damageType == 4 && t.explosion.range == 1.5f);
    CHECK(t.explosion.force == 60.0f && t.explosion.blastTime == 100);
    CHECK(ojIndy_NextThing(&reader,&t) && t.type == OJ_INDY_THING_ITEM && t.physics.flags == 0x4a52);
    CHECK(ojIndy_NextThing(&reader,&t) && t.type == OJ_INDY_THING_PARTICLE && t.particles.flags == 0x11 && t.particles.count == 80);
    CHECK(!strcmp(t.particles.material,"foam.mat") && t.particles.growth == 9.0f && t.particles.least == 0.01f && t.particles.most == 0.1f);
    CHECK(t.particles.size == 0.008f && t.particles.rate == 15.0f && t.particles.pitch == 30.0f && t.particles.yaw == 60.0f);
    CHECK(ojIndy_NextThing(&reader,&t) && t.type == OJ_INDY_THING_HINT);
    CHECK(ojIndy_NextThing(&reader,&t));
    CHECK(t.type == OJ_INDY_THING_POLYLINE && !ojIndy_NextThing(&reader,&t));

    float position[3], turn[3];
    ojIndy_ReadThings(&o.things,&reader);
    CHECK(ojIndy_NextThing(&reader,&t) && t.sector == 1 && t.frameCount == 1);
    ojIndy_GetFrame(&t,0,position,turn);
    CHECK(same(position,0,3) && same(turn,3,3));
    CHECK(ojIndy_NextThing(&reader,&t) && t.sector == 0 && t.isActor && t.physics.flags == 7);
    CHECK(ojIndy_NextThing(&reader,&t) && t.sector == -1 && t.frameCount == 2);
    ojIndy_GetFrame(&t,1,position,turn);
    CHECK(same(position,12,3) && same(turn,15,3));
    CHECK(ojIndy_NextThing(&reader,&t) && t.type == OJ_INDY_THING_FREE && !t.frameCount);
    CHECK(ojIndy_NextThing(&reader,&t) && t.type == OJ_INDY_THING_ACTOR && t.physics.flags == 8 && t.pointCount == 1);
    ojIndy_GetPoint(&t,0,point);
    CHECK(!strcmp(t.aiClass,"GUARD.ai") && same(point,80,3));
    CHECK(!ojIndy_NextThing(&reader,&t));
}

static void refusals(void)
{
    ojIndyObjects o;
    /* Cut short anywhere, and with something added. */
    write();
    for (uint32_t end = START; end < used; ++end) {
        level.bytes = end;
        CHECK(read(&o));
    }
    level.bytes = (uint32_t)used + 1;
    CHECK(read(&o));

    const uint32_t many = 0x7fffffff, endless = 0x7fc00000;
#define REFUSED(where, value) do { write(); put(where,value); CHECK(read(&o)); } while (0)
    static const unsigned counts[] = {1440,1452,1464,1476,1488,1500,1512};
    for (size_t i = 0; i < sizeof(counts)/sizeof(*counts); ++i) {
        REFUSED(counts[i],many);
        REFUSED(counts[i],UINT32_MAX);
        REFUSED(counts[i],0);
    }
    write(); memset(file+at.models,'x',64); CHECK(read(&o));
    write(); memset(file+at.scripts,'x',64); CHECK(read(&o));

    REFUSED(at.totals,many); REFUSED(at.totals+4,2); REFUSED(at.totals+8,5); REFUSED(at.totals+8,7);
    REFUSED(at.keys+72,0); REFUSED(at.keys+72,many); REFUSED(at.keys+76,0); REFUSED(at.keys+76,endless); REFUSED(at.keys+76,0xbf800000);
    REFUSED(at.keys+80,1); REFUSED(at.keys+80,many); REFUSED(at.keys+84,65); REFUSED(at.keys+84,1); REFUSED(at.keys+88,3); REFUSED(at.keys+88,many);
    write(); memset(file+at.keys,'x',64); CHECK(read(&o));
    write(); memset(file+at.nodes,'x',64); CHECK(read(&o));
    REFUSED(at.markers,endless); REFUSED(at.markers+16,endless);
    REFUSED(at.nodes+64,5); REFUSED(at.nodes+64,0); REFUSED(at.nodes+68,0); REFUSED(at.nodes+68,many);
    REFUSED(at.entries,endless); REFUSED(at.entries,0xbf800000); REFUSED(at.entries+56,0); REFUSED(at.entries+56+8,endless); REFUSED(at.entries+52,endless);

    REFUSED(at.cogs,many); REFUSED(at.cogs+4,many); REFUSED(at.cogs,1);
    static const uint16_t names[] = {0,64,216,280,344,408,472};
    for (size_t i = 0; i < sizeof(names)/sizeof(*names); ++i) {
        write();
        memset(file+at.things+568+names[i],'x',64);
        CHECK(read(&o));
    }
    REFUSED(at.things+128,endless); REFUSED(at.things+148,endless); REFUSED(at.things+176,endless); REFUSED(at.things+544,endless);
    REFUSED(at.things+156,2); REFUSED(at.things+156,0xfffffffe); REFUSED(at.things+160,15); REFUSED(at.things+168,3);
    REFUSED(at.things+160,5); REFUSED(at.things+160,2); REFUSED(at.things+168,1); REFUSED(at.things+172,2); /* the details don't fit any more */
    for (unsigned i = 0; i < 11; ++i) { REFUSED(at.templateCounts+4*i,many); REFUSED(at.thingCounts+4*i,many); }
    REFUSED(at.frameCounts,2); REFUSED(at.frameCounts,0); REFUSED(at.frameCounts,many); REFUSED(at.frames+4,endless);
    REFUSED(at.templatePhysics+60,endless); REFUSED(at.templateActors+68,endless); REFUSED(at.templateActors+136,endless);
    REFUSED(at.weapon+68,endless); REFUSED(at.weapon+84,endless); REFUSED(at.explosion+4,endless); REFUSED(at.explosion+16,endless);
    REFUSED(at.particles+4,endless); REFUSED(at.particles+20,endless); REFUSED(at.particles+32,endless);
    REFUSED(at.mind+64,1); REFUSED(at.mind+64,3); REFUSED(at.mind+64,many); REFUSED(at.points+20,endless);
    REFUSED(at.thingMind+64,0); REFUSED(at.thingMind+64,2); REFUSED(at.thingPoints,endless);
    static const char *const ends[] = {"weapon","particles","mind","actor"};
    for (unsigned i = 0; i < 4; ++i) {
        write();
        memset(file+(i == 0 ? at.weapon+4 : i == 1 ? at.particles+36 : i == 2 ? at.mind : at.templateActors+4),'x',64);
        if (!read(&o)) { fprintf(stderr,"a name without an end: %s\n",ends[i]); exit(1); }
    }
    REFUSED(at.pvs,4); REFUSED(at.pvs,many);
    write(); level.templates++; CHECK(read(&o));
    write(); level.things = UINT32_MAX; CHECK(read(&o));
    write(); level.pvsBytes = 4; CHECK(read(&o));
    write(); level.geometryEnd = (uint32_t)used+1; CHECK(read(&o));
    write(); CHECK(ojIndy_OpenObjects(file,used-1,&level,&o));

    /* A level without anything in it. */
    memset(file,0,sizeof(file));
    memset(&level,0,sizeof(level));
    used = START;
    room(12 + 8 + 44 + 44 + 4);
    level.geometryEnd = START;
    level.bytes = (uint32_t)used;
    CHECK(!read(&o) && !o.models.count && !o.keyCount && !o.things.count);
}

static uint32_t word(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static void archive(const char *path)
{
    FILE *f = fopen(path,"rb");
    uint8_t head[12], n[4];
    CHECK(f && fread(head,1,12,f) == 12 && !fseek(f,(long)word(head+8),SEEK_SET) && fread(n,1,4,f) == 4);
    const size_t bytes = 4 + (size_t)word(n)*OJ_INDY_GOB_ENTRY_SIZE;
    uint8_t *dir = malloc(bytes);
    CHECK(dir && !fseek(f,(long)word(head+8),SEEK_SET) && fread(dir,1,bytes,f) == bytes && !fseek(f,0,SEEK_END));
    ojIndyDirectory index;
    CHECK(ojIndy_IndexGob(head,(uint64_t)ftell(f),dir,bytes,&index));
    free(dir);
    for (unsigned i = 0; i <= OJ_INDY_LEVELS; ++i) {
        const ojIndyEntry e = i ? index.maps[i-1] : index.shared;
        if (!e.length) continue;
        uint8_t *data = malloc(e.length);
        CHECK(data && !fseek(f,(long)e.offset,SEEK_SET) && fread(data,1,e.length,f) == e.length);
        ojIndyTables tables;
        ojIndyObjects o;
        const char *error = ojIndy_OpenLevel(data,e.length,&level,&tables);
        if (!error) error = ojIndy_OpenObjects(data,e.length,&level,&o);
        printf("%s: %s", i ? ojIndy_LevelName(i) : "shared", error ? error : "read");
        if (!error) printf(", %u models, %u animations, %u templates, %u objects",
                           o.models.count,o.keyCount,o.templates.count,o.things.count);
        puts("");
        CHECK(!error);
        free(data);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    values();
    refusals();
    free(copy);
    for (int i = 1; i < argc; ++i) archive(argv[i]);
    puts("Indy names, animations, templates and objects passed");
    return 0;
}
