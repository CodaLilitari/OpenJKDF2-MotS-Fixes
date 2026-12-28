/* SPDX-License-Identifier: AGPL-3.0-only */
#include "../tools/indy/ojIndyAwareness.h"
#include "../tools/indy/ojIndyRandom.h"

#include <assert.h>
#include <stdio.h>

static void check_wire(const OjResumeRecord *record, const uint8_t *expected, size_t size)
{
    uint8_t bytes[OJ_RECORD_HEADER + OJ_FIRE_BYTES] = {0};
    assert(!ojResume_Encode(record, bytes, size - 1));
    assert(ojResume_Encode(record, bytes, sizeof(bytes)) == size);
    assert(!memcmp(bytes, expected, size));
    assert(ojResume_U32(bytes + 4) == size - OJ_RECORD_HEADER);

    OjResumeRecord copy = {.thing = -1};
    for (size_t length = 0; length < size - OJ_RECORD_HEADER; ++length) {
        assert(!ojResume_Decode(bytes, bytes + OJ_RECORD_HEADER, length, &copy));
        assert(copy.thing == -1);
    }
    assert(!ojResume_Decode(bytes, bytes + OJ_RECORD_HEADER, size - OJ_RECORD_HEADER + 1, &copy));
    assert(ojResume_Decode(bytes, bytes + OJ_RECORD_HEADER, size - OJ_RECORD_HEADER, &copy));
    memset(bytes, 0, sizeof(bytes));
    assert(ojResume_Encode(&copy, bytes, sizeof(bytes)) == size);
    assert(!memcmp(bytes, expected, size));
}

static void reject_word(const uint8_t *record, size_t offset, uint32_t bad)
{
    uint8_t data[OJ_FIRE_BYTES];
    unsigned size = ojResume_Size(record);
    assert(offset + 4 <= size);
    memcpy(data, record + OJ_RECORD_HEADER, size);
    ojResume_Put(data + offset, bad);
    OjResumeRecord copy = {.thing = -1};
    assert(!ojResume_Decode(record, data, size, &copy));
    assert(copy.thing == -1);
}

static void check_perception(void)
{
    /* One idle timer and one queued sound. The source's thing ID can also
     * be absent, in which case there is no signature to apply. */
    const uint8_t wire[] = {
        'O','J','A','I', 72,0,0,0,
        0xff,0x20,0,0x80, 0xf4,1,0,0, 1,0,0,0, 1,0,0,0, 8,7,0,0,
        0x23,1,0,0, 17,0,0,0, 0x41,0x24,0,0, 2,0,0,0, 3,0,0,0,
        42,0,0,0, 0x1a,1,0,0, 7,0,0,0, 3,0,0,0,
        0,0,0,0xbf, 0,0,0x80,0x3e, 0,0,0x80,0x3f, 0,0,0x40,0x40
    };
    OjAwareness a = {
        .random = 0x800020ffu, .elapsed = 500, .frame = 1800, .actors = 1, .sounds = 1,
        .actor = {{ 0x123, 17, 0x2441, 2, 3 }},
        .sound = {{ 42, 0x11a, 7, 3, {-0.5f, 0.25f, 1.0f}, 3.0f }}
    };
    uint8_t data[OJ_AWARE_BYTES + OJ_RECORD_HEADER];
    assert(!ojAware_Encode(&a, data, sizeof(wire)-1));
    assert(ojAware_Encode(&a, data, sizeof(data)) == sizeof(wire));
    assert(!memcmp(data, wire, sizeof(wire)));
    OjAwareness out = { .elapsed = 42 };
    const uint8_t *payload = wire + OJ_RECORD_HEADER;
    size_t n = sizeof(wire) - OJ_RECORD_HEADER;
    for (size_t len = 0; len < n; ++len) {
        assert(!ojAware_Decode(payload, len, &out));
        assert(out.elapsed == 42);
    }
    assert(!ojAware_Decode(payload, n+1, &out));
    assert(ojAware_Decode(payload, n, &out));
    assert(ojAware_Encode(&out, data, sizeof(data)) == sizeof(wire));
    assert(!memcmp(data, wire, sizeof(wire)));
    const uint32_t bad[][2] = {
        {4,501}, {8,UINT32_MAX}, {12,OJ_MAX_SOUNDS+1}, {20,UINT32_MAX},
        {32,4}, {36,4},
        {40,UINT32_MAX}, {44,UINT32_MAX}, {52,4}, {56,0x7fc00000},
        {60,0xff800000}, {64,0x7f800000}, {68,0}, {68,0x7f800000}, {68,0x7f7fffff}
    };
    for (size_t i = 0; i < sizeof(bad)/sizeof(*bad); ++i) {
        memcpy(data, payload, n);
        ojResume_Put(data + bad[i][0], bad[i][1]);
        assert(!ojAware_Decode(data, n, &out));
    }
    a.actors = 2;
    a.actor[1] = a.actor[0];
    assert(!ojAware_Encode(&a, data, sizeof(data)));
    a.actors = OJ_MAX_ACTORS;
    a.sounds = OJ_MAX_SOUNDS;
    for (uint32_t i = 0; i < a.actors; ++i) a.actor[i] = (OjActorState){i, i+1, 17, 1, 0};
    for (uint32_t i = 0; i < a.sounds; ++i)
        a.sound[i] = (OjNoise){i, UINT32_MAX, 0, i%4, {0,0,0}, 1.5f};
    assert(ojAware_Encode(&a, data, sizeof(data)) == sizeof(data));
    assert(ojAware_Decode(data+OJ_RECORD_HEADER, OJ_AWARE_BYTES, &out));
    assert(out.actors == a.actors && out.sounds == a.sounds);
    a.sounds++;
    assert(!ojAware_Encode(&a, data, sizeof(data)));
    a = (OjAwareness){0};
    assert(ojAware_Encode(&a, data, sizeof(data)) == 28);
    assert(ojAware_Decode(data+OJ_RECORD_HEADER, 20, &out));
    assert(out.actors == 0 && out.sounds == 0 && out.random == 0 && out.elapsed == 0);
}

static void check_game_random(void)
{
    const int expected[] = {41, 18467, 6334, 26500, 19169};
    ojIndy_Seed(1);
    for (size_t i = 0; i < sizeof(expected)/sizeof(*expected); ++i)
        assert(ojIndy_Rand() == expected[i]);
    uint32_t saved = ojIndy_RandomState();
    int a = ojIndy_Rand(), b = ojIndy_Rand();
    ojIndy_Seed(saved);
    assert(ojIndy_Rand() == a);
    assert(ojIndy_Rand() == b);
    ojIndy_Seed(0);
    assert(ojIndy_RandomState() == 0);
    assert(ojIndy_Rand() == 38);
}

int main(void)
{
    check_game_random();
    check_perception();
    static const uint8_t cart[] = {
        'O','J','M','C', 12,0,0,0, 0x23,0x01,0,0, 0x78,0x56,0x34,0xf2, 0,0,0xb0,0x40
    };
    static const uint8_t attack[] = {
        'O','J','A','F', 32,0,0,0, 42,0,0,0, 17,0,0,0, 0x98,0,0,0, 1,0,0,0,
        0,0,0,0xbf, 0,0,0x80,0x3e, 0,0,0x40,0x40, 0,0,0,0x3f
    };
    const OjResumeRecord car = {.thing = 0x123, .signature = 0xf2345678u, .kind = OJ_CART, .drag = 5.5f};
    const OjResumeRecord fire = {
        .thing = 42, .signature = 17, .flags = 0x98, .weapon = 1, .dot = -0.5f,
        .minimum = 0.25f, .maximum = 3, .error = 0.5f
    };
    static const uint8_t projectile[] = {
        'O','J','W','P', 16,0,0,0, 11,0,0,0, 8,0,0,0, 12,0,0,0, 0x11,0x22,0x33,0xff
    };
    OjResumeRecord shot = {
        .kind = OJ_PROJECTILE, .thing = 11, .signature = 8, .owner = 12, .ownerSignature = 0xff332211u
    };
    check_wire(&shot, projectile, sizeof(projectile));
    reject_word(projectile, 8, 11); /* self-parent */
    reject_word(projectile, 8, UINT32_MAX);
    shot.kind = (OjResumeKind)99;
    assert(!ojResume_Valid(&shot));
    check_wire(&car, cart, sizeof(cart));
    check_wire(&fire, attack, sizeof(attack));

    assert(!ojResume_Size((const uint8_t *)"WSLT"));
    assert(!ojResume_Size((const uint8_t *)"HEAL"));
    assert(!ojResume_Size((const uint8_t *)"OJ??"));
    reject_word(cart, 0, UINT32_MAX);
    reject_word(cart, 8, 0xbf800000u); /* negative drag */
    reject_word(cart, 8, 0x7f800000u);
    reject_word(attack, 8, 0x90); /* missing delayed-fire bit */
    reject_word(attack, 8, 0x1008); /* unknown flag */
    reject_word(attack, 12, 4); /* no fifth weapon */
    reject_word(attack, 16, 0x40000000u); /* cosine outside [-1, 1] */
    reject_word(attack, 20, 0x40800000u); /* minimum exceeds maximum */
    for (size_t i = 16; i < OJ_FIRE_BYTES; i += 4)
        reject_word(attack, i, 0x7fc00000u);
    puts("Indy resume records passed");
    return 0;
}
