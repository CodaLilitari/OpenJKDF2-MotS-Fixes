#ifndef _JKBOTBRAINMODEL_H
#define _JKBOTBRAINMODEL_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* Portable BrainStore edge-model artifact: SHA-256, strict text parsing and
 * logistic inference for the ADJOIN_EDGE_V1 format exported by bots.brain.
 * Feature order: distance, dz, abs_dz, mode, from_water, to_water,
 * dest_item, base_cost, degree_from, degree_to. Engine-free on purpose so
 * native/tests can compile it standalone on every target (incl. WASM). */
#define JKBOT_BRAIN_EDGE_FEATURES 10

typedef struct jkBotBrainEdgeModel {
    float centers[JKBOT_BRAIN_EDGE_FEATURES];
    float scales[JKBOT_BRAIN_EDGE_FEATURES];
    float weights[JKBOT_BRAIN_EDGE_FEATURES];
    float bias;
    int loaded;
    char digest[65];
} jkBotBrainEdgeModel;

typedef struct jkBotBrainSha {
    uint32_t state[8];
    uint64_t bitlen;
    uint8_t data[64];
    uint32_t datalen;
} jkBotBrainSha;

static uint32_t jkBrain_Rotr(uint32_t x, unsigned n) { return (x >> n) | (x << (32 - n)); }

static void jkBrain_ShaTransform(jkBotBrainSha *ctx, const uint8_t *data)
{
    static const uint32_t k[64] = {
        0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
        0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
        0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
        0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
        0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
        0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
        0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
        0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u};
    uint32_t m[64];
    for (int i = 0; i < 16; ++i)
        m[i] = ((uint32_t)data[i * 4] << 24) | ((uint32_t)data[i * 4 + 1] << 16) |
               ((uint32_t)data[i * 4 + 2] << 8) | (uint32_t)data[i * 4 + 3];
    for (int i = 16; i < 64; ++i) {
        uint32_t s0 = jkBrain_Rotr(m[i - 15], 7) ^ jkBrain_Rotr(m[i - 15], 18) ^ (m[i - 15] >> 3);
        uint32_t s1 = jkBrain_Rotr(m[i - 2], 17) ^ jkBrain_Rotr(m[i - 2], 19) ^ (m[i - 2] >> 10);
        m[i] = m[i - 16] + s0 + m[i - 7] + s1;
    }
    uint32_t a = ctx->state[0], b = ctx->state[1], c = ctx->state[2], d = ctx->state[3];
    uint32_t e = ctx->state[4], f = ctx->state[5], g = ctx->state[6], h = ctx->state[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t s1 = jkBrain_Rotr(e, 6) ^ jkBrain_Rotr(e, 11) ^ jkBrain_Rotr(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = h + s1 + ch + k[i] + m[i];
        uint32_t s0 = jkBrain_Rotr(a, 2) ^ jkBrain_Rotr(a, 13) ^ jkBrain_Rotr(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = s0 + maj;
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    ctx->state[0] += a; ctx->state[1] += b; ctx->state[2] += c; ctx->state[3] += d;
    ctx->state[4] += e; ctx->state[5] += f; ctx->state[6] += g; ctx->state[7] += h;
}

static void jkBotBrain_Sha256(const void *data, size_t len, uint8_t out[32])
{
    jkBotBrainSha ctx = {{0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,
                          0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u}, 0, {0}, 0};
    const uint8_t *p = (const uint8_t *)data;
    if (!p) { memset(out, 0, 32); return; }
    for (size_t i = 0; i < len; ++i) {
        ctx.data[ctx.datalen++] = p[i];
        if (ctx.datalen == 64) {
            jkBrain_ShaTransform(&ctx, ctx.data);
            ctx.bitlen += 512;
            ctx.datalen = 0;
        }
    }
    uint64_t totalBits = ctx.bitlen + (uint64_t)ctx.datalen * 8u;
    ctx.data[ctx.datalen++] = 0x80u;
    if (ctx.datalen > 56) {
        while (ctx.datalen < 64) ctx.data[ctx.datalen++] = 0;
        jkBrain_ShaTransform(&ctx, ctx.data);
        memset(ctx.data, 0, 64);
        ctx.datalen = 0;
    }
    while (ctx.datalen < 56) ctx.data[ctx.datalen++] = 0;
    for (int i = 7; i >= 0; --i) ctx.data[ctx.datalen++] = (uint8_t)(totalBits >> (i * 8));
    jkBrain_ShaTransform(&ctx, ctx.data);
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 4; ++j) out[i * 4 + j] = (uint8_t)(ctx.state[i] >> (24 - j * 8));
}

static void jkBotBrain_Sha256Hex(const void *data, size_t len, char outHex[65])
{
    uint8_t hash[32];
    jkBotBrain_Sha256(data, len, hash);
    static const char digits[] = "0123456789abcdef";
    for (int i = 0; i < 32; ++i) {
        outHex[2 * i] = digits[hash[i] >> 4];
        outHex[2 * i + 1] = digits[hash[i] & 15];
    }
    outHex[64] = '\0';
}

/* Parse an ADJOIN_EDGE_V1 artifact whose exact bytes hash to expectedHex.
 * ``text`` must be NUL-terminated at text[len]. On any defect *out is left
 * cleared and 0 is returned. */
static int jkBotBrain_ParseEdgeModel(const char *text, size_t len,
                                      const char *expectedHex,
                                      jkBotBrainEdgeModel *out)
{
    if (!text || !out) return 0;
    memset(out, 0, sizeof(*out));
    if (expectedHex) {
        char digest[65];
        if (strlen(expectedHex) != 64) return 0;
        jkBotBrain_Sha256Hex(text, len, digest);
        if (strcmp(digest, expectedHex)) return 0;
        memcpy(out->digest, digest, sizeof(out->digest));
    }
    const char *header = "ADJOIN_EDGE_V1";
    size_t hlen = strlen(header);
    if (len <= hlen || strncmp(text, header, hlen) ||
        !isspace((unsigned char)text[hlen])) { memset(out, 0, sizeof(*out)); return 0; }
    char *end = NULL;
    const char *cursor = text + hlen;
    long count = strtol(cursor, &end, 10);
    if (end == cursor || count != JKBOT_BRAIN_EDGE_FEATURES) {
        memset(out, 0, sizeof(*out)); return 0;
    }
    cursor = end;
    float *fields[3] = {out->centers, out->scales, out->weights};
    for (int group = 0; group < 3; ++group)
        for (int i = 0; i < JKBOT_BRAIN_EDGE_FEATURES; ++i) {
            double value = strtod(cursor, &end);
            if (end == cursor || !isfinite(value) || (group == 1 && value <= 0)) {
                memset(out, 0, sizeof(*out)); return 0;
            }
            fields[group][i] = (float)value;
            cursor = end;
        }
    double bias = strtod(cursor, &end);
    if (end == cursor || !isfinite(bias)) { memset(out, 0, sizeof(*out)); return 0; }
    cursor = end;
    while (*cursor && isspace((unsigned char)*cursor)) ++cursor;
    if (*cursor) { memset(out, 0, sizeof(*out)); return 0; }
    out->bias = (float)bias;
    out->loaded = 1;
    return 1;
}

static float jkBotBrain_EdgeSuccess(const jkBotBrainEdgeModel *model,
                                     const float features[JKBOT_BRAIN_EDGE_FEATURES])
{
    if (!model || !model->loaded || !features) return 0.5f;
    float score = model->bias;
    for (int i = 0; i < JKBOT_BRAIN_EDGE_FEATURES; ++i) {
        if (!isfinite(features[i])) return 0.5f;
        score += model->weights[i] * (features[i] - model->centers[i]) / model->scales[i];
    }
    if (score > 30.0f) score = 30.0f;
    else if (score < -30.0f) score = -30.0f;
    return 1.0f / (1.0f + expf(-score));
}
#endif

