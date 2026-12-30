/* The packed sounds of an Infernal Machine level, from a made-up file. No LucasArts data needed.
 * With arguments it unpacks every sound in your own archives as well. */
#include "Indy/indySounds.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

enum { ROWS = OJ_INDY_HEADER_SIZE + 8, CAP = 65536, SAMPLES = 5000 };

static uint8_t file[CAP];
static size_t used;

static void put(size_t at, uint32_t v)
{
    CHECK(at + 4 <= CAP);
    for (int i = 0; i < 4; ++i) file[at+i] = (uint8_t)(v >> 8*i);
}
static uint32_t word(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void byte(int v) { CHECK(used < CAP); file[used++] = (uint8_t)v; }

/* What somebody hears: a tone that gets louder, with peaks that no byte can hold. */
static int16_t tone(unsigned i)
{
    const int up[2] = {i / 2048 == 1 ? 6 : 3, i / 2048 == 1 ? 0 : 7};
    if (i % 97 == 5) return (int16_t)(i % 2 ? -32768 : 32767);
    if (i % 31 == 7) return (int16_t)(i*7 + 1);
    return (int16_t)(((int)(i*13 % 255) - 127) * (1 << up[i % 2048 & 1]));
}

/* In blocks of 2,048 samples, as the game's own. */
static void pack(unsigned samples)
{
    const size_t start = used;
    for (int i = 0; i < 10; ++i) byte(0);
    put(start,2*samples);
    byte('W'); byte('V'); byte('S'); byte('M');
    for (unsigned i = 0; i < samples; i += 2048) {
        const int up[2] = {i / 2048 == 1 ? 6 : 3, i / 2048 == 1 ? 0 : 7};
        const size_t block = used;
        byte(0); byte(0); byte(up[0] << 4 | up[1]);
        for (unsigned k = 0; k < 2048 && i+k < samples; ++k) {
            const int v = tone(i+k), small = v >> up[k & 1];
            if (small * (1 << up[k & 1]) == v && small >= -127 && small <= 127) byte(small);
            else { byte(0x80); byte((uint16_t)v >> 8); byte((uint16_t)v & 255); }
        }
        const size_t length = used - block - 2;
        file[block] = (uint8_t)(length >> 8);
        file[block+1] = (uint8_t)length;
    }
}

static size_t where[3]; /* the rows */
static void write(void)
{
    memset(file,0,sizeof(file));
    static const char *const names[] = {"sound\\Hello.wav","sound\\bang.wav","sound\\empty.wav"};
    static const uint32_t samples[] = {SAMPLES,301,0}, rates[] = {22050,11025,22050}, channels[] = {1,2,1};
    put(OJ_INDY_HEADER_SIZE,3);
    const size_t data = ROWS + 3*48;
    used = data;
    for (unsigned i = 0; i < 3; ++i) {
        where[i] = ROWS + 48*i;
        put(where[i]+12,(uint32_t)(used-data));
        for (const char *s = names[i]; *s; ++s) byte(*s);
        byte(0);
    }
    for (unsigned i = 0; i < 3; ++i) {
        put(where[i]+16,(uint32_t)(used-data));
        put(where[i]+24,rates[i]);
        put(where[i]+28,16);
        put(where[i]+32,channels[i]);
        pack(samples[i]);
    }
    put(OJ_INDY_HEADER_SIZE+4,(uint32_t)(used-data));
}

/* From a copy of exactly this size, so that reading past its end is noticed. */
static uint8_t *copy;
static const char *read(size_t bytes, ojIndySounds *out)
{
    free(copy);
    copy = malloc(bytes ? bytes : 1);
    CHECK(copy);
    memcpy(copy,file,bytes);
    return ojIndy_OpenSounds(copy,bytes,out);
}

static void values(void)
{
    ojIndySounds sounds;
    ojIndySound s;
    write();
    CHECK(ojIndy_BankSize(file,used) == used && ojIndy_BankSize(file,used+100) == used);
    CHECK(!read(used,&sounds) && sounds.count == 3);
    ojIndy_GetSound(&sounds,0,&s);
    CHECK(!strcmp(s.name,"sound\\Hello.wav") && s.rate == 22050 && s.channels == 1 && s.samples == SAMPLES);
    int16_t *out = malloc(2*SAMPLES);
    CHECK(out && ojIndy_UnpackSound(&s,out));
    for (unsigned i = 0; i < SAMPLES; ++i) CHECK(out[i] == tone(i));
    ojIndy_GetSound(&sounds,1,&s);
    CHECK(s.rate == 11025 && s.channels == 2 && s.samples == 301 && ojIndy_UnpackSound(&s,out));
    for (unsigned i = 0; i < 301; ++i) CHECK(out[i] == tone(i));
    ojIndy_GetSound(&sounds,2,&s);
    CHECK(!s.samples && ojIndy_UnpackSound(&s,out));
    free(out);
}

static void damage(void)
{
    ojIndySounds sounds;
    ojIndySound s;
    write();
    for (size_t end = 0; end < used; end += end < ROWS + 400 || end + 100 > used ? 1 : 37) CHECK(read(end,&sounds));
    const uint32_t many = 0x7fffffff;
#define REFUSED(where, value) do { write(); put(where,value); CHECK(read(used,&sounds)); } while (0)
    REFUSED(OJ_INDY_HEADER_SIZE,many); REFUSED(OJ_INDY_HEADER_SIZE,UINT32_MAX); REFUSED(OJ_INDY_HEADER_SIZE+4,many);
    REFUSED(where[0]+12,many); REFUSED(where[0]+16,many); REFUSED(where[2]+16,(uint32_t)(used-ROWS-3*48-13));
    REFUSED(where[0]+16,1); REFUSED(where[0]+24,0); REFUSED(where[0]+24,96000); REFUSED(where[0]+28,8);
    REFUSED(where[0]+32,0); REFUSED(where[0]+32,3);
    write(); memset(file+ROWS+3*48,'x',used-ROWS-3*48); CHECK(read(used,&sounds)); /* names without an end */

    /* A block that is broken: what comes before it can be heard, and the rest is silence. */
    int16_t *out = malloc(2*SAMPLES);
    CHECK(out);
    write();
    CHECK(!read(used,&sounds));
    ojIndy_GetSound(&sounds,0,&s);
    const size_t second = (size_t)(s.packed - copy) + 2 + ((size_t)s.packed[0] << 8 | s.packed[1]);
    static const uint8_t lengths[][2] = {{0,0},{0xff,0xff},{0,1},{4,0}};
    for (unsigned i = 0; i < 4; ++i) {
        write();
        file[second] = lengths[i][0];
        file[second+1] = lengths[i][1];
        CHECK(!read(used,&sounds));
        ojIndy_GetSound(&sounds,0,&s);
        memset(out,0x55,2*SAMPLES);
        CHECK(!ojIndy_UnpackSound(&s,out) && out[2047] == tone(2047) && !out[SAMPLES-1]);
    }
    /* More samples than there are, up to the end of the file. */
    write();
    put(where[2]+16,word(file+where[1]+16));
    put(ROWS+3*48+word(file+where[1]+16),2*SAMPLES);
    CHECK(!read(used,&sounds));
    ojIndy_GetSound(&sounds,2,&s);
    CHECK(s.samples == SAMPLES && !ojIndy_UnpackSound(&s,out) && !out[SAMPLES-1]);
    free(out);
}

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
        ojIndySounds sounds;
        CHECK(!ojIndy_OpenSounds(data,e.length,&sounds));
        double seconds = 0;
        for (uint32_t k = 0; k < sounds.count; ++k) {
            ojIndySound s;
            ojIndy_GetSound(&sounds,k,&s);
            int16_t *out = malloc(2*(size_t)s.samples + 1);
            CHECK(out && ojIndy_UnpackSound(&s,out));
            seconds += (double)s.samples / s.channels / s.rate;
            free(out);
        }
        printf("%s: %u sounds, %.0f seconds\n",i ? ojIndy_LevelName(i) : "shared",sounds.count,seconds);
        free(data);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    values();
    damage();
    free(copy);
    for (int i = 1; i < argc; ++i) archive(argv[i]);
    puts("Indy sounds passed");
    return 0;
}
