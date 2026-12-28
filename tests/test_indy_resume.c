/* SPDX-License-Identifier: AGPL-3.0-only */
#include "../tools/indy/ojIndyAwareness.h"
#include "../tools/indy/ojIndyDynamicsIO.h"
#include "../tools/indy/ojIndyRandom.h"
#include "../tools/indy/ojIndyCamera.h"
#include "../tools/indy/ojIndyVector.h"
#include "../tools/indy/ojIndySource.h"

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

static void check_camera(void)
{
    OjView v = {
        .thing = 9, .signature = 42, .flags = OJ_VIEW_ORBIT | OJ_VIEW_FOCUS,
        .yaw = 315, .pitch = -35, .step = 0.034f, .speed = 0.35f,
        .focusTime = 0.034f, .eye = { -0.9f, 1.25f, 4.26f },
        .position = { -0.8f, 1.4f, 4.2f }, .focus = { -0.7f, 1.5f, 4.3f }
    };
    uint8_t wire[OJ_RECORD_HEADER + OJ_VIEW_BYTES], copy[sizeof(wire)];
    assert(!ojView_Encode(&v, wire, sizeof(wire) - 1));
    assert(ojView_Encode(&v, wire, sizeof(wire)) == sizeof(wire));
    assert(!memcmp(wire, "OJCM\x48\0\0\0", OJ_RECORD_HEADER));
    uint8_t *body = wire + OJ_RECORD_HEADER;
    assert(ojResume_U32(body + 8) == 5 && ojResume_U32(body + 12) == 0x439d8000u);
    OjView decoded = {0};
    for (size_t length = 0; length < OJ_VIEW_BYTES; ++length)
        assert(!ojView_Decode(body, length, &decoded));
    assert(!ojView_Decode(body, OJ_VIEW_BYTES + 1, &decoded));
    assert(ojView_Decode(body, OJ_VIEW_BYTES, &decoded));
    assert(ojView_Encode(&decoded, copy, sizeof(copy)) == sizeof(copy));
    assert(!memcmp(wire, copy, sizeof(wire)));
    const uint32_t bad[][2] = {
        {0, 0xffffffffu}, {8, 8}, {12, 0x43b40000u}, {12, 0xbf800000u},
        {16, 0xc2100000u}, {16, 0x424c0000u}, {20, 0x3f800000u},
        {24, 0}, {28, 0xbf800000u}, {32, 0x7f800000u}, {68, 0x7f7fffffu}
    };
    for (unsigned i = 0; i < sizeof(bad)/sizeof(bad[0]); ++i) {
        memcpy(copy, body, OJ_VIEW_BYTES);
        ojResume_Put(copy + bad[i][0], bad[i][1]);
        assert(!ojView_Decode(copy, OJ_VIEW_BYTES, &decoded));
    }
    for (unsigned i = 12; i < OJ_VIEW_BYTES; i += 4) {
        memcpy(copy, body, OJ_VIEW_BYTES);
        ojResume_Put(copy + i, 0x7fc00000u);
        assert(!ojView_Decode(copy, OJ_VIEW_BYTES, &decoded));
    }
    assert(decoded.yaw == 315 && decoded.pitch == -35);
}

static int find_component(const void *p, const char *name)
{
    (void)p;
    if (!strcmp(name, "red")) return 0;
    if (!strcmp(name, "green2")) return 1;
    if (!strcmp(name, "_blue")) return 2;
    if (!strcmp(name, "oversize")) return 65536;
    return -1;
}

static bool read_component(const void *p, unsigned id, float *result)
{
    if (!p || id >= 3) return false;
    *result = ((const float *)p)[id];
    return true;
}

static void check_vectors(void)
{
    uint32_t words[3];
    float v[3];
    const char *equivalent[] = {"'-.25 2 1e-2'", "'-.25,2,1e-2'", "'  -.25 , 2\t+1e-2 '"};
    const float expected[] = {-0.25f, 2.0f, 0.01f};
    for (size_t i = 0; i < sizeof(equivalent) / sizeof(*equivalent); ++i) {
        assert(ojVector_Compile(equivalent[i], NULL, NULL, words));
        assert(!memcmp(words, expected, sizeof(words)));
        assert(ojVector_Evaluate(words, NULL, NULL, v));
        assert(!memcmp(v, expected, sizeof(v)));
    }
    float first[] = {0.3f, 0.3f, 0.2f};
    float second[] = {0.4f, 0.8f, 0.5f};
    assert(ojVector_Compile("'RED, Green2, _blue'", NULL, find_component, words));
    assert(ojVector_Evaluate(words, first, read_component, v));
    assert(!memcmp(v, first, sizeof(v)));
    assert(ojVector_Evaluate(words, second, read_component, v));
    assert(!memcmp(v, second, sizeof(v)));
    assert(ojVector_Compile("'_blue, 0 -1.0'", NULL, find_component, words));
    assert(ojVector_Evaluate(words, first, read_component, v));
    assert(v[0] == first[2] && v[1] == 0 && v[2] == -1);
    const char *bad[] = {NULL, "", "''", "'1,2'", "'1 2 3", "'1 2 3 4'", "'1 2 3'x",
                         "'1,,2,3'", "'1-2 3'", "'1,2,3,'", "'unknown 0 0'", "'oversize 0 0'",
                         "'1 2 +inf'", "'1 2 -nan'", "'1 2 1e99'",
                         "'abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyzabcdefghijkl 1 2'"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); ++i) {
        uint32_t before[3];
        memcpy(before, words, sizeof(before));
        assert(!ojVector_Compile(bad[i], NULL, find_component, words));
        assert(!memcmp(before, words, sizeof(before)));
    }
    words[2] = OJ_VECTOR_LOCAL | 3;
    assert(!ojVector_Evaluate(words, first, read_component, v));
    words[2] = UINT32_C(0x7fc00000);
    assert(!ojVector_Evaluate(words, first, read_component, v));
    words[2] = OJ_VECTOR_LOCAL | 1;
    uint32_t inf = UINT32_C(0x7f800000);
    memcpy(&first[1], &inf, sizeof(inf));
    assert(!ojVector_Evaluate(words, first, read_component, v));
    assert(!ojVector_Evaluate(words, NULL, NULL, v));
    assert(v[0] == first[2] && v[1] == 0 && v[2] == -1);
}

static void check_level_source(void)
{
    static const char a[] = "1234567890abcdef1234567890abcdef1234567890abcdef1234567890abcdef";
    static const char b[] = "1234567890abcdef1234567890abcdef1234567890abcdef1234567890abcde0";
    uint8_t tail[OJ_SOURCE_BYTES] = {0};
    assert(ojSource_Match(tail, NULL) == OJ_SOURCE_UNKNOWN);
    assert(ojSource_Match(tail, a) == OJ_SOURCE_UNKNOWN);
    assert(!ojSource_Encode(tail, ""));
    assert(!ojSource_Encode(tail, "bad"));
    assert(ojSource_Encode(tail, NULL));
    assert(!memcmp(tail, "OJLV\x40\0\0\0", 8));
    assert(ojSource_Match(tail, NULL) == OJ_SOURCE_MATCH);
    assert(ojSource_Match(tail, a) == OJ_SOURCE_MISMATCH);
    tail[9] = '1';
    assert(ojSource_Match(tail, NULL) == OJ_SOURCE_INVALID);
    assert(ojSource_Encode(tail, a));
    assert(!memcmp(tail + 8, a, 64));
    assert(ojSource_Match(tail, a) == OJ_SOURCE_MATCH);
    assert(ojSource_Match(tail, NULL) == OJ_SOURCE_MISMATCH);
    assert(ojSource_Match(tail, b) == OJ_SOURCE_MISMATCH);
    tail[7] = 1;
    assert(ojSource_Match(tail, a) == OJ_SOURCE_INVALID);
    tail[7] = 0;
    tail[OJ_SOURCE_BYTES - 1] = 'x';
    assert(ojSource_Match(tail, a) == OJ_SOURCE_INVALID);
    assert(!ojSource_Encode(tail, "1234567890abcdef1234567890abcdef1234567890abcdef1234567890abcdez"));
}

static void check_slots(void)
{
    /* Two free indices and two particles missing from the main save. */
    const OjSlots before = { .worldSize = 12, .count = 4,
        .stack = {{4, 35}, {8, 1}, {10, 0}, {6, 0}} };
    static const uint8_t wire[] = {
        'O','J','S','L',20,0,0,0, 12,0,0,0, 4,0,35,0, 8,0,1,0, 10,0,0,0, 6,0,0,0
    };
    uint8_t buf[sizeof(wire)];
    OjSlots slots;
    OjSlotTimers timers = {0};
    assert(ojSlots_Encode(&before, buf, sizeof(buf) - 1) == 0);
    assert(ojSlots_Encode(&before, buf, sizeof(buf)) == sizeof(wire));
    assert(!memcmp(buf, wire, sizeof(wire)));
    assert(!ojSlots_Decode(buf + 8, sizeof(buf) - 9, &slots));
    assert(ojSlots_Decode(buf + 8, sizeof(buf) - 8, &slots));
    size_t ids[] = {10, 8, 6, 4};
    assert(!ojSlots_Apply(&slots, 13, ids, 4, &timers));
    assert(!ojSlots_Apply(&slots, 12, ids, 3, &timers));
    ids[1] = 5; /* An occupied slot cannot join the free pool. */
    assert(!ojSlots_Apply(&slots, 12, ids, 4, &timers));
    assert(ids[0] == 10 && ids[1] == 5 && timers.end == 0);
    ids[1] = 8;
    assert(ojSlots_Apply(&slots, 12, ids, 4, &timers));
    assert(ids[3] == 6 && timers.end == 9);
    ojSlots_Tick(&timers, 4, 34, ids, 4); /* Expire, then release next tick. */
    assert(timers.wait[4] == 1 && ids[3] == 6);
    ojSlots_Tick(&timers, 8, 34, ids, 4);
    assert(ids[3] == 8 && timers.end == 5);
    ojSlots_Tick(&timers, 4, 34, ids, 4);
    assert(ids[3] == 4 && ids[2] == 8 && timers.end == 0);
    assert(ojSlots_Apply(&slots, 12, ids, 4, &timers));
    ojSlots_Forget(&timers, ids[1]); /* Under pressure even held slots can be used. */
    ojSlots_Tick(&timers, 8, 34, ids, 1);
    assert(ids[0] == 4 && timers.end == 5);

    buf[16] = 4;
    assert(!ojSlots_Decode(buf + 8, sizeof(buf) - 8, &slots)); /* Duplicate. */
    buf[16] = 12;
    assert(!ojSlots_Decode(buf + 8, sizeof(buf) - 8, &slots)); /* Out of range. */
    buf[16] = 8;
    buf[15] = 255;
    assert(!ojSlots_Decode(buf + 8, sizeof(buf) - 8, &slots)); /* Excessive hold. */
    memcpy(buf, wire, sizeof(buf));
    buf[26] = 2;
    assert(!ojSlots_Decode(buf + 8, sizeof(buf) - 8, &slots)); /* Hold above ordinary slots. */

    slots.worldSize = OJ_SLOT_LIMIT;
    slots.count = OJ_SLOT_LIMIT;
    for (size_t i = 0; i < slots.count; ++i)
        slots.stack[i] = (OjSlot){(uint16_t)i, i < OJ_EFFECT_LIMIT ? OJ_MAX_WAIT : 0};
    assert(ojSlots_Valid(&slots));
    slots.stack[OJ_EFFECT_LIMIT].wait = 1;
    assert(!ojSlots_Valid(&slots));
    slots.count = OJ_SLOT_LIMIT + 1;
    assert(!ojSlots_Valid(&slots));
    slots.count = 0;
    assert(ojSlots_Encode(&slots, buf, sizeof(buf)) == 12);
    assert(ojSlots_Decode(buf + 8, 4, &slots) && !slots.count);
    assert(ojSlots_Apply(&slots, OJ_SLOT_LIMIT, NULL, 0, &timers));
    assert(timers.end == 0);
}

static void check_key_rates(void)
{
    OjRates rates = { .count = 2, .keys = {
        {7, 30, 50, "local.key"}, {0x8007, 21, 15, "static.key"} } };
    OjRates out;
    uint8_t bytes[OJ_RATES_BYTES + OJ_RECORD_HEADER];
    size_t n = ojRates_Encode(&rates, bytes, sizeof(bytes));
    assert(n == 12 + 2 * OJ_RATE_BYTES && !memcmp(bytes, "OJKF", 4));
    assert(ojResume_U32(bytes + 4) == n - 8);
    assert(!ojRates_Decode(bytes + 8, n - 9, &out));
    assert(ojRates_Decode(bytes + 8, n - 8, &out));
    assert(out.count == 2 && out.keys[0].index == 7 && out.keys[0].initial == 30 &&
           out.keys[0].fps == 50 && !strcmp(out.keys[1].name, "static.key"));
    ojResume_Put(bytes + 12 + OJ_RATE_BYTES, 7);
    assert(!ojRates_Decode(bytes + 8, n - 8, &out));
    assert(ojRates_Encode(&rates, bytes, sizeof(bytes)) == n);
    ojResume_Put(bytes + 20, 0x7fc00000u); /* NaN */
    assert(!ojRates_Decode(bytes + 8, n - 8, &out));
    rates.keys[0].fps = 0;
    assert(!ojRates_Encode(&rates, bytes, sizeof(bytes)));
    rates.keys[0].fps = 50;
    memset(rates.keys[0].name, 'x', sizeof(rates.keys[0].name));
    assert(!ojRates_Encode(&rates, bytes, sizeof(bytes)));
    rates.count = 0;
    assert(ojRates_Encode(&rates, bytes, sizeof(bytes)) == 12);
    assert(ojRates_Decode(bytes + 8, 4, &out) && out.count == 0);
}

int main(void)
{
    check_slots();
    check_key_rates();
    check_level_source();
    check_vectors();
    check_camera();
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
