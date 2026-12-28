/* SPDX-License-Identifier: AGPL-3.0-only */
#include "../tools/indy/ojIndyResume.h"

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

int main(void)
{
    static const uint8_t cart[] = {
        'O','J','M','C', 12,0,0,0, 0x23,0x01,0,0, 0x78,0x56,0x34,0xf2, 0,0,0xb0,0x40
    };
    static const uint8_t attack[] = {
        'O','J','A','F', 32,0,0,0, 42,0,0,0, 17,0,0,0, 0x98,0,0,0, 1,0,0,0,
        0,0,0,0xbf, 0,0,0x80,0x3e, 0,0,0x40,0x40, 0,0,0,0x3f
    };
    const OjResumeRecord car = {.thing = 0x123, .signature = 0xf2345678u, .cart = true, .drag = 5.5f};
    const OjResumeRecord fire = {
        .thing = 42, .signature = 17, .flags = 0x98, .weapon = 1, .dot = -0.5f,
        .minimum = 0.25f, .maximum = 3, .error = 0.5f
    };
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
