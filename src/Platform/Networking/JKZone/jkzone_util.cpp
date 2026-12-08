#include "jkzone_util.h"

#include <chrono>
#include <mutex>
#include <random>
#include <string.h>

namespace jkzone {

uint64_t NowMs()
{
    using namespace std::chrono;
    return (uint64_t)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

double NowMsPrecise()
{
    using namespace std::chrono;
    static const steady_clock::time_point start = steady_clock::now();
    return duration<double, std::milli>(steady_clock::now() - start).count();
}

// ---------------------------------------------------------------------------
// Hex

std::string ToHex(const void* pData, size_t len)
{
    static const char digits[] = "0123456789abcdef";
    const uint8_t* p = (const uint8_t*)pData;
    std::string out;
    out.resize(len * 2);
    for (size_t i = 0; i < len; i++)
    {
        out[i * 2] = digits[p[i] >> 4];
        out[i * 2 + 1] = digits[p[i] & 0xF];
    }
    return out;
}

int HexNibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool FromHex(const char* pHex, void* pOut, size_t len)
{
    uint8_t* p = (uint8_t*)pOut;
    for (size_t i = 0; i < len; i++)
    {
        if (!pHex[i * 2] || !pHex[i * 2 + 1])
            return false;
        int hi = HexNibble(pHex[i * 2]);
        int lo = HexNibble(pHex[i * 2 + 1]);
        if (hi < 0 || lo < 0)
            return false;
        p[i] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}

bool IsHex(const std::string& s)
{
    for (char c : s)
        if (HexNibble(c) < 0)
            return false;
    return true;
}

// ---------------------------------------------------------------------------
// Base64

static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string Base64Encode(const void* pData, size_t len)
{
    const uint8_t* p = (const uint8_t*)pData;
    std::string out;
    out.reserve((len + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 2 < len; i += 3)
    {
        uint32_t v = (p[i] << 16) | (p[i + 1] << 8) | p[i + 2];
        out += kB64[(v >> 18) & 63];
        out += kB64[(v >> 12) & 63];
        out += kB64[(v >> 6) & 63];
        out += kB64[v & 63];
    }
    if (i + 1 == len)
    {
        uint32_t v = p[i] << 16;
        out += kB64[(v >> 18) & 63];
        out += kB64[(v >> 12) & 63];
        out += "==";
    }
    else if (i + 2 == len)
    {
        uint32_t v = (p[i] << 16) | (p[i + 1] << 8);
        out += kB64[(v >> 18) & 63];
        out += kB64[(v >> 12) & 63];
        out += kB64[(v >> 6) & 63];
        out += '=';
    }
    return out;
}

bool Base64Decode(const std::string& in, std::string& out)
{
    int8_t map[256];
    memset(map, -1, sizeof(map));
    for (int i = 0; i < 64; i++)
        map[(uint8_t)kB64[i]] = (int8_t)i;

    out.clear();
    out.reserve(in.size() / 4 * 3);
    uint32_t acc = 0;
    int bits = 0;
    size_t n = in.size();
    while (n && in[n - 1] == '=')
        n--;
    for (size_t i = 0; i < n; i++)
    {
        int8_t v = map[(uint8_t)in[i]];
        if (v < 0)
            return false;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8)
        {
            bits -= 8;
            out += (char)((acc >> bits) & 0xFF);
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// SHA-1 (FIPS 180-4), only for Sec-WebSocket-Accept.

static uint32_t Rol(uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }

void Sha1(const void* pData, size_t len, uint8_t out[20])
{
    uint32_t h0 = 0x67452301, h1 = 0xEFCDAB89, h2 = 0x98BADCFE, h3 = 0x10325476, h4 = 0xC3D2E1F0;
    const uint8_t* p = (const uint8_t*)pData;
    uint64_t bitLen = (uint64_t)len * 8;

    // The message, a 1 bit, zeros, then its length: whole 64-byte blocks.
    size_t total = ((len + 8) / 64 + 1) * 64;
    std::string msg((const char*)p, len);
    msg += (char)0x80;
    msg.resize(total - 8, 0);
    for (int i = 7; i >= 0; i--)
        msg += (char)((bitLen >> (i * 8)) & 0xFF);

    for (size_t off = 0; off < total; off += 64)
    {
        uint32_t w[80];
        const uint8_t* b = (const uint8_t*)msg.data() + off;
        for (int i = 0; i < 16; i++)
            w[i] = ((uint32_t)b[i * 4] << 24) | ((uint32_t)b[i * 4 + 1] << 16) | ((uint32_t)b[i * 4 + 2] << 8) | b[i * 4 + 3];
        for (int i = 16; i < 80; i++)
            w[i] = Rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);

        uint32_t a = h0, bb = h1, c = h2, d = h3, e = h4;
        for (int i = 0; i < 80; i++)
        {
            uint32_t f, k;
            if (i < 20) { f = (bb & c) | (~bb & d); k = 0x5A827999; }
            else if (i < 40) { f = bb ^ c ^ d; k = 0x6ED9EBA1; }
            else if (i < 60) { f = (bb & c) | (bb & d) | (c & d); k = 0x8F1BBCDC; }
            else { f = bb ^ c ^ d; k = 0xCA62C1D6; }
            uint32_t t = Rol(a, 5) + f + e + k + w[i];
            e = d;
            d = c;
            c = Rol(bb, 30);
            bb = a;
            a = t;
        }
        h0 += a; h1 += bb; h2 += c; h3 += d; h4 += e;
    }

    uint32_t hs[5] = {h0, h1, h2, h3, h4};
    for (int i = 0; i < 5; i++)
    {
        out[i * 4] = (uint8_t)(hs[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(hs[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(hs[i] >> 8);
        out[i * 4 + 3] = (uint8_t)hs[i];
    }
}

// ---------------------------------------------------------------------------
// SHA-256 (FIPS 180-4), streaming, for map and mod fingerprints.

static const uint32_t kSha256K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

static uint32_t Ror(uint32_t v, int n) { return (v >> n) | (v << (32 - n)); }

static void Sha256Block(uint32_t h[8], const uint8_t* b)
{
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
        w[i] = ((uint32_t)b[i * 4] << 24) | ((uint32_t)b[i * 4 + 1] << 16) | ((uint32_t)b[i * 4 + 2] << 8) | b[i * 4 + 3];
    for (int i = 16; i < 64; i++)
    {
        uint32_t s0 = Ror(w[i - 15], 7) ^ Ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = Ror(w[i - 2], 17) ^ Ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], bb = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; i++)
    {
        uint32_t S1 = Ror(e, 6) ^ Ror(e, 11) ^ Ror(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = hh + S1 + ch + kSha256K[i] + w[i];
        uint32_t S0 = Ror(a, 2) ^ Ror(a, 13) ^ Ror(a, 22);
        uint32_t maj = (a & bb) ^ (a & c) ^ (bb & c);
        uint32_t t2 = S0 + maj;
        hh = g; g = f; f = e; e = d + t1; d = c; c = bb; bb = a; a = t1 + t2;
    }
    h[0] += a; h[1] += bb; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
}

Sha256::Sha256()
{
    static const uint32_t init[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                     0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(h, init, sizeof(h));
    total = 0;
    bufLen = 0;
}

void Sha256::Update(const void* pData, size_t len)
{
    const uint8_t* p = (const uint8_t*)pData;
    total += len;
    if (bufLen)
    {
        size_t take = 64 - bufLen < len ? 64 - bufLen : len;
        memcpy(buf + bufLen, p, take);
        bufLen += take;
        p += take;
        len -= take;
        if (bufLen == 64)
        {
            Sha256Block(h, buf);
            bufLen = 0;
        }
    }
    while (len >= 64)
    {
        Sha256Block(h, p);
        p += 64;
        len -= 64;
    }
    if (len)
    {
        memcpy(buf, p, len);
        bufLen = len;
    }
}

void Sha256::Final(uint8_t out[32])
{
    uint64_t bits = total * 8;
    uint8_t pad = 0x80;
    Update(&pad, 1);
    uint8_t zero = 0;
    while (bufLen != 56)
        Update(&zero, 1);
    uint8_t lenBytes[8];
    for (int i = 0; i < 8; i++)
        lenBytes[i] = (uint8_t)(bits >> (56 - i * 8));
    Update(lenBytes, 8);
    for (int i = 0; i < 8; i++)
    {
        out[i * 4] = (uint8_t)(h[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(h[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(h[i] >> 8);
        out[i * 4 + 3] = (uint8_t)h[i];
    }
}

void Sha256::Hash(const void* pData, size_t len, uint8_t out[32])
{
    Sha256 s;
    s.Update(pData, len);
    s.Final(out);
}

// ---------------------------------------------------------------------------
// UTF-8 / UTF-16

std::string Utf16ToUtf8(const uint16_t* pIn, size_t maxUnits)
{
    std::string out;
    for (size_t i = 0; i < maxUnits && pIn[i]; i++)
    {
        uint32_t cp = pIn[i];
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < maxUnits && pIn[i + 1] >= 0xDC00 && pIn[i + 1] <= 0xDFFF)
        {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (pIn[i + 1] - 0xDC00);
            i++;
        }
        else if (cp >= 0xD800 && cp <= 0xDFFF)
        {
            cp = 0xFFFD;
        }
        if (cp < 0x80)
            out += (char)cp;
        else if (cp < 0x800)
        {
            out += (char)(0xC0 | (cp >> 6));
            out += (char)(0x80 | (cp & 0x3F));
        }
        else if (cp < 0x10000)
        {
            out += (char)(0xE0 | (cp >> 12));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
        }
        else
        {
            out += (char)(0xF0 | (cp >> 18));
            out += (char)(0x80 | ((cp >> 12) & 0x3F));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
        }
    }
    return out;
}

void Utf8ToUtf16(const std::string& in, uint16_t* pOut, size_t maxUnits)
{
    if (!maxUnits)
        return;
    size_t o = 0;
    const uint8_t* p = (const uint8_t*)in.data();
    size_t n = in.size();
    for (size_t i = 0; i < n && o + 1 < maxUnits;)
    {
        uint32_t cp;
        uint8_t c = p[i];
        int extra;
        if (c < 0x80) { cp = c; extra = 0; }
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
        else { cp = 0xFFFD; extra = 0; }
        i++;
        for (int k = 0; k < extra; k++)
        {
            if (i >= n || (p[i] & 0xC0) != 0x80) { cp = 0xFFFD; break; }
            cp = (cp << 6) | (p[i] & 0x3F);
            i++;
        }
        if (cp >= 0x10000)
        {
            if (o + 2 >= maxUnits)
                break;
            cp -= 0x10000;
            pOut[o++] = (uint16_t)(0xD800 + (cp >> 10));
            pOut[o++] = (uint16_t)(0xDC00 + (cp & 0x3FF));
        }
        else
        {
            pOut[o++] = (uint16_t)cp;
        }
    }
    pOut[o] = 0;
}

// ---------------------------------------------------------------------------

void RandomBytes(void* pOut, size_t len)
{
    // Called from the network thread and the game's.
    static std::mutex lock;
    std::lock_guard<std::mutex> hold(lock);
    static std::mt19937_64 rng((uint64_t)std::random_device{}() ^ (NowMs() * 0x9E3779B97F4A7C15ull));
    uint8_t* p = (uint8_t*)pOut;
    for (size_t i = 0; i < len; i++)
        p[i] = (uint8_t)(rng() & 0xFF);
}

} // namespace jkzone
