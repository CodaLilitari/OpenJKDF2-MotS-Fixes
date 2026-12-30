/*
 * OpenJedaii. The sounds in an Infernal Machine level.
 *
 * They stand right behind the header. A row says where the name is and where the
 * sound itself: how long it is when unpacked, six bytes whose meaning we don't
 * need, four letters and then blocks of up to 2,048 samples. A block starts with
 * its length and two numbers of bits, and a sample is one byte, moved up by one
 * of the two in turns. One that doesn't fit is written out behind the byte 0x80.
 * Found by unpacking the 4,352 sounds of the retail levels to their last byte.
 */
#include "indySounds.h"
#include "indyBytes.h"

enum { ROW = 48, NAMES_END = 256, HEAD = 14, BLOCK_SAMPLES = 2048 };

size_t ojIndy_BankSize(const uint8_t *data, size_t size)
{
    if (size < OJ_INDY_HEADER_SIZE + 8) return 0;
    const uint64_t rows = (uint64_t)u32(data+OJ_INDY_HEADER_SIZE)*ROW, bytes = u32(data+OJ_INDY_HEADER_SIZE+4);
    return rows + bytes > size - OJ_INDY_HEADER_SIZE - 8 ? 0 : (size_t)(OJ_INDY_HEADER_SIZE + 8 + rows + bytes);
}

const char *ojIndy_OpenSounds(const uint8_t *data, size_t size, ojIndySounds *out)
{
    memset(out,0,sizeof(*out));
    if (!ojIndy_BankSize(data,size)) return "truncated sound bank";
    out->count = u32(data+OJ_INDY_HEADER_SIZE);
    out->bytes = u32(data+OJ_INDY_HEADER_SIZE+4);
    out->rows = data + OJ_INDY_HEADER_SIZE + 8;
    out->data = out->rows + ROW*(size_t)out->count;
    for (uint32_t i = 0; i < out->count; ++i) {
        const uint8_t *row = out->rows + ROW*(size_t)i;
        const uint32_t name = u32(row+12), start = u32(row+16), rate = u32(row+24), channels = u32(row+32);
        if (name >= out->bytes || !memchr(out->data+name,0,out->bytes-name < NAMES_END ? out->bytes-name : NAMES_END))
            return "a sound's name without an end";
        if (start > out->bytes || out->bytes - start < HEAD || memcmp(out->data+start+10,"WVSM",4) ||
            u32(row+28) != 16 || rate < 4000 || rate > 48000 || channels < 1 || channels > 2 ||
            u32(out->data+start) > 64u*1024*1024) return "a sound of an unknown kind";
    }
    return NULL;
}

void ojIndy_GetSound(const ojIndySounds *s, uint32_t index, ojIndySound *out)
{
    const uint8_t *row = s->rows + ROW*(size_t)index;
    const uint32_t start = u32(row+16);
    out->name = (const char *)s->data + u32(row+12);
    out->rate = u32(row+24);
    out->channels = u32(row+32);
    out->samples = (u32(s->data+start)+1)/2;
    out->packed = s->data + start + HEAD;
    out->packedBytes = s->bytes - start - HEAD; /* what is left of the bank, its blocks say where it ends */
}

int ojIndy_UnpackSound(const ojIndySound *sound, int16_t *out)
{
    const uint8_t *p = sound->packed, *const end = p + sound->packedBytes;
    uint32_t done = 0;
    while (done < sound->samples && end - p >= 3) {
        const uint32_t length = (uint32_t)p[0] << 8 | p[1];
        if (!length || length > (size_t)(end - p) - 2) break;
        const uint8_t *const stop = p + 2 + length;
        const int up[2] = {p[2] >> 4, p[2] & 15};
        p += 3;
        for (uint32_t i = 0; p < stop && i < BLOCK_SAMPLES && done < sound->samples; ++i) {
            int32_t value = (int8_t)*p++;
            if (value != -128) {
                value *= 1 << up[i & 1];
                if (value > 32767) value = 32767;
                if (value < -32768) value = -32768;
            } else {
                if (stop - p < 2) break;
                value = (int16_t)((uint16_t)p[0] << 8 | p[1]);
                p += 2;
            }
            out[done++] = (int16_t)value;
        }
        if (p != stop) break;
    }
    const int whole = done == sound->samples;
    memset(out+done,0,2*(size_t)(sound->samples-done));
    return whole;
}
