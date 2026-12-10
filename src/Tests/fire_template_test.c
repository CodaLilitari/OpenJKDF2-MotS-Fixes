/* This local, asset-free regression calls the actual internal firing lookup. */
#include <stdint.h>
#include <stddef.h>

typedef struct { int placeholder; } SithThing;
typedef struct { SithThing* aThingTemplates; int numThingTemplates; } SithWorld;
#include <stdio.h>

SithWorld* sithWorld_g_pCurrentWorld;
SithWorld* sithWorld_g_pStaticWorld;

#include "fire_template_functions.inc"

static int checks;
static int expect(int16_t encoded, int16_t scaleFlags, SithThing* wanted, const char* label)
{
    ++checks;
    if (sithDSSThing_GetFireTemplate(encoded, scaleFlags) == wanted)
        return 0;
    fprintf(stderr, "Unexpected projectile template for %s\n", label);
    return 1;
}

int main(void)
{
    SithThing levelTemplates[4] = {0};
    SithThing staticTemplates[3] = {0};
    SithWorld levelWorld = {0}, staticWorld = {0};
    levelWorld.aThingTemplates = levelTemplates;
    levelWorld.numThingTemplates = 4;
    staticWorld.aThingTemplates = staticTemplates;
    staticWorld.numThingTemplates = 3;
    sithWorld_g_pCurrentWorld = &levelWorld;
    sithWorld_g_pStaticWorld = &staticWorld;
    int fails = 0;
    fails += expect(-1, 0, NULL, "absent projectile");
    fails += expect(0, 0, NULL, "reserved local slot zero");
    fails += expect(1, 0, &levelTemplates[1], "ordinary level template");
    fails += expect(2, 0, &levelTemplates[2], "local slot shared numerically with static world");
    fails += expect(3, 0, &levelTemplates[3], "last local slot");
    fails += expect(4, 0, NULL, "outside local table");
    fails += expect((int16_t)0x8000u, SITH_FIRE_SYNC_STATIC_TEMPLATE, &staticTemplates[0], "first populated static template");
    fails += expect((int16_t)0x8001u, SITH_FIRE_SYNC_STATIC_TEMPLATE | 0x30, &staticTemplates[1], "second static slot");
    fails += expect((int16_t)0x8002u, SITH_FIRE_SYNC_STATIC_TEMPLATE, &staticTemplates[2], "last static slot");
    fails += expect((int16_t)0x8003u, SITH_FIRE_SYNC_STATIC_TEMPLATE, NULL, "outside static table");
    fails += expect(-1, SITH_FIRE_SYNC_STATIC_TEMPLATE, NULL, "absent opted-in projectile");
    fails += expect(2, SITH_FIRE_SYNC_STATIC_TEMPLATE | 0x30, &levelTemplates[2], "ordinary template with opt-in");
    fails += expect((int16_t)0x8000u, 0, NULL, "first static slot without opt-in");
    fails += expect((int16_t)0x8001u, 0x30, NULL, "legacy broadcast helper");
    fails += expect((int16_t)0x8002u, 0, NULL, "unflagged static template");

    fails += expect((int16_t)0x8001u, -1, NULL, "legacy all-bits flags");
    fails += expect((int16_t)0x8001u, (int16_t)0xc030u, NULL, "negative high byte with tag bit set");
    fails += expect((int16_t)0x8001u, 0x4130, NULL, "unrelated combined high byte");
    fails += expect(2, -1, &levelTemplates[2], "ordinary template with legacy all-bits flags");
    for (int low = 0; low <= 0xff; ++low)
        fails += expect((int16_t)0x8001u, SITH_FIRE_SYNC_STATIC_TEMPLATE | low,
                        &staticTemplates[1], "opted-in static template with original low byte");

    sithWorld_g_pStaticWorld = NULL;
    fails += expect((int16_t)0x8001u, SITH_FIRE_SYNC_STATIC_TEMPLATE, NULL, "unloaded static world");
    sithWorld_g_pCurrentWorld = NULL;
    fails += expect(1, 0, NULL, "unloaded level world");
    printf("%d/%d asset-free firing template checks passed\n", checks - fails, checks);
    return fails ? 1 : 0;
}
