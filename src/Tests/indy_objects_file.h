/* A made-up Infernal Machine file with nothing but objects in it, for the tests of the reader and of what the engine
 * gets from it. No LucasArts data. */
#ifndef INDY_OBJECTS_FILE_H
#define INDY_OBJECTS_FILE_H

#include "Indy/indyObjects.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

enum { START = OJ_INDY_HEADER_SIZE + 20, CAP = 32768 };

static uint8_t file[CAP];
static size_t used;
static ojIndyLevel level;

static void put(size_t at, uint32_t v)
{
    CHECK(at + 4 <= CAP);
    for (int i = 0; i < 4; ++i) file[at+i] = (uint8_t)(v >> 8*i);
}
static void putf(size_t at, float v) { uint32_t n; memcpy(&n,&v,4); put(at,n); }
static void puts4(size_t at, const char *s) { memcpy(file+at,s,strlen(s)); }
static size_t room(size_t bytes) { const size_t at = used; used += bytes; CHECK(used <= CAP); return at; }
static size_t name(const char *s) { const size_t at = room(64); puts4(at,s); return at; }

/* Where the parts begin, for breaking them one by one. */
static struct {
    size_t models, totals, keys, markers, nodes, entries, scripts, cogs, templates, templateCounts, templatePhysics,
           templateActors, weapon, explosion, hint, particles, mind, points, things, thingCounts, frameCounts, frames,
           thingMind, thingPoints, pvs;
} at;

/* A template or an object whose every number is its own. */
static size_t thing(size_t row, const char *base, const char *own, uint32_t type, uint32_t move, uint32_t control)
{
    puts4(row,base);
    puts4(row+64,own);
    for (unsigned i = 0; i < 6; ++i) putf(row+128+4*i,(float)(10+i));
    put(row+156,UINT32_MAX);
    put(row+160,type);
    put(row+164,0x400 + type);
    put(row+168,move);
    put(row+172,control);
    for (unsigned i = 0; i < 4; ++i) putf(row+176+4*i,0.1f*(float)(i+1));
    put(row+208,1500 + type);
    put(row+536,3);
    putf(row+540,0.25f);
    putf(row+544,0.5f);
    return row;
}

static void write(void)
{
    memset(file,0,sizeof(file));
    memset(&level,0,sizeof(level));
    used = START;
    put(1440,1);
    name("guard.ai");
    put(1452,2);
    at.models = name("tent.3do");
    name("hat.3do");
    put(1464,1);
    name("dust.spr");

    put(1476,2);
    at.totals = room(12);
    put(at.totals,3); put(at.totals+4,3); put(at.totals+8,6);
    at.keys = room(2*92);
    puts4(at.keys,"walk.key");
    put(at.keys+64,1); put(at.keys+68,0xffff); put(at.keys+72,30); putf(at.keys+76,15.0f);
    put(at.keys+80,2); put(at.keys+84,5); put(at.keys+88,2);
    puts4(at.keys+92,"stand.key");
    put(at.keys+92+72,1); putf(at.keys+92+76,30.0f);
    put(at.keys+92+80,1); put(at.keys+92+84,64); put(at.keys+92+88,1);
    at.markers = room(3*8);
    static const float marks[] = {3.5f,7,0};
    static const uint32_t what[] = {1,19,2};
    for (unsigned i = 0; i < 3; ++i) { putf(at.markers+8*i,marks[i]); put(at.markers+8*i+4,what[i]); }
    at.nodes = room(3*72);
    static const uint32_t joints[] = {4,0,63}, steps[] = {3,1,2};
    for (unsigned i = 0; i < 3; ++i) {
        file[at.nodes+72*i] = (uint8_t)('a'+i);
        put(at.nodes+72*i+64,joints[i]);
        put(at.nodes+72*i+68,steps[i]);
    }
    at.entries = room(6*56);
    static const float when[] = {0,5,12.5f,0,0,1};
    for (unsigned i = 0; i < 6; ++i) {
        putf(at.entries+56*i,when[i]);
        put(at.entries+56*i+4,i & 3);
        for (unsigned k = 0; k < 12; ++k) putf(at.entries+56*i+8+4*k,(float)(100*i+k));
    }

    put(1488,1);
    name("indy.pup");
    put(1500,1);
    name("indy.snd");
    put(1512,1);
    at.scripts = name("door.cog");
    at.cogs = room(8);
    put(at.cogs,2); put(at.cogs+4,1);
    name("door.cog");
    name("lamp.cog");
    name("42");

    level.templates = 9;
    at.templates = room(9*568);
    static const uint32_t kinds[][3] = {{2,1,2},{10,1,1},{7,2,0},{3,1,0},{6,0,6},{5,1,0},{11,0,7},{12,0,0},{14,0,0}};
    static const char *const own[] = {"_actor","indy","tent","shot","bang","coin","smoke","hint","line"};
    for (unsigned i = 0; i < 9; ++i)
        thing(at.templates+568*i,i == 1 ? "_actor" : "none",own[i],kinds[i][0],kinds[i][1],kinds[i][2]);
    puts4(at.templates+280,"indy.pup");
    puts4(at.templates+568+216,"indy.3do");
    puts4(at.templates+568+344,"indy.snd");
    puts4(at.templates+568+408,"dust");
    puts4(at.templates+568+472,"door.cog");
    put(at.templates+568+212,1);
    at.templateCounts = room(44);
    static const uint32_t templateCounts[] = {4,1,0,2,1,1,1,1,1,1,2}; /* the particles come before the hint here */
    for (unsigned i = 0; i < 11; ++i) put(at.templateCounts+4*i,templateCounts[i]);
    at.templatePhysics = room(4*64);
    for (unsigned i = 0; i < 4; ++i) {
        put(at.templatePhysics+64*i,0x4a4f + i);
        for (unsigned k = 0; k < 15; ++k) putf(at.templatePhysics+64*i+4+4*k,(float)(1000*i+k));
    }
    room(4);
    at.templateActors = room(2*284);
    for (unsigned i = 0; i < 2; ++i) {
        put(at.templateActors+284*i,0x20 + i);
        for (unsigned k = 0; k < 18; ++k) putf(at.templateActors+284*i+68+4*k,(float)(50*i+k));
    }
    puts4(at.templateActors+4,"shot");
    at.weapon = room(92);
    put(at.weapon,0x300);
    puts4(at.weapon+4,"bang");
    putf(at.weapon+68,7); putf(at.weapon+72,3); put(at.weapon+80,16); putf(at.weapon+84,2.5f);
    at.explosion = room(1152);
    put(at.explosion,0x105); putf(at.explosion+4,20); put(at.explosion+8,4); putf(at.explosion+12,1.5f);
    putf(at.explosion+16,60); put(at.explosion+20,100);
    room(8);
    at.hint = room(4);
    putf(at.hint,12); /* and after it here */
    at.particles = room(100);
    put(at.particles,0x11);
    static const float cloud[] = {9,0.01f,0.1f,0.008f,15};
    for (unsigned i = 0; i < 5; ++i) putf(at.particles+4+4*i,cloud[i]);
    put(at.particles+24,80); putf(at.particles+28,30); putf(at.particles+32,60);
    puts4(at.particles+36,"foam.mat");
    at.mind = room(68);
    puts4(at.mind,"guard.ai");
    put(at.mind+64,2);
    at.points = room(2*12);
    for (unsigned i = 0; i < 6; ++i) putf(at.points+4*i,(float)(70+i));

    level.things = 5;
    at.things = room(5*568);
    thing(at.things,"tent","tent",7,2,0);
    thing(at.things+568,"indy","indy",10,1,1);
    thing(at.things+2*568,"tent","tent",7,2,0);
    memset(file+at.things+3*568,0,568); /* an empty place */
    thing(at.things+4*568,"_actor","_actor",2,1,2);
    put(at.things+4*568+156,1);
    put(at.things+156,1);
    put(at.things+568+156,0);
    at.thingCounts = room(44);
    static const uint32_t thingCounts[] = {2,2,3,2,0,0,0,0,0,1,1};
    for (unsigned i = 0; i < 11; ++i) put(at.thingCounts+4*i,thingCounts[i]);
    const size_t physics = room(2*64);
    put(physics,7);
    put(physics+64,8);
    at.frameCounts = room(8);
    put(at.frameCounts,1); put(at.frameCounts+4,2);
    at.frames = room(3*24);
    for (unsigned i = 0; i < 3*6; ++i) putf(at.frames+4*i,(float)i);
    room(2*284);
    at.thingMind = room(68);
    puts4(at.thingMind,"GUARD.ai");
    put(at.thingMind+64,1);
    at.thingPoints = room(12);
    for (unsigned i = 0; i < 3; ++i) putf(at.thingPoints+4*i,(float)(80+i));

    at.pvs = room(4 + 5);
    put(at.pvs,5);
    level.pvsBytes = 5;
    level.sectors = 2;
    level.geometryEnd = START;
    level.bytes = (uint32_t)used;
}

#endif
