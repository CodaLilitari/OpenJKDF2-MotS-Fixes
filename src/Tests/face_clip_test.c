/* The clipper for lit faces cuts a face against one side of the view after the
   other and swaps source and destination in between. It did that with 32-bit
   variables: right as long as both lay within the same two gigabytes, a wild
   pointer otherwise. Where the system loads the program decides, so the game
   crashed about once in five hundred starts, on the first face that was cut. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

typedef float flex_t;
typedef double flex_d_t;
typedef struct rdVector2 { flex_t x, y; } rdVector2;
typedef struct rdVector3 { flex_t x, y, z; } rdVector3;
#define NO_ALIAS
#define STD_ARRAYLEN(a) (sizeof(a) / sizeof((a)[0]))
#define RD_ASSERTREL(cond) ((void)0)
#define _memcpy memcpy
/* NATIVE_FRUSTUM */

static int rdClip_g_faceStatus;
static rdVector3 *pSourceVert, *pDestVert, workVerts[32];
static flex_t *pSourceIVert, *pDestIVert, workIVerts[32];

/* NATIVE_FUNCTIONS */

static void* page_near(uintptr_t at)
{
#ifdef _WIN32
    return VirtualAlloc((void*)at, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
    void* p = mmap((void*)at, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    return p == MAP_FAILED ? NULL : p;
#endif
}

typedef struct Face { rdVector3 at[32]; flex_t light[32]; } Face;

static int cut(Face* f)
{
    /* The view opens by one to every side for each step ahead. The face stands two ahead and is six wide and high. */
    rdClipFrustum view;
    memset(&view, 0, sizeof(view));
    view.bClipFar = 1; view.nearPlane = 0.1f; view.farPlane = 10;
    view.nearLeft = -1; view.right = 1; view.nearTop = 1; view.bottom = -1;
    view.farLeft = -1; view.farTop = 1;
    static const rdVector3 corners[4] = {{-3, 2, -3}, {3, 2, -3}, {3, 2, 3}, {-3, 2, 3}};
    static const flex_t light[4] = {0, 0.6f, 1, 0.4f};
    memcpy(f->at, corners, sizeof(corners)); memcpy(f->light, light, sizeof(light));
    return rdClip_Face3GS(&view, f->at, f->light, 4);
}

static int check(const char* what, Face* f, const Face* expected, int number)
{
    printf("  %s: face at %p, work buffer at %p\n", what, (void*)f, (void*)workVerts); fflush(stdout);
    const int n = cut(f);
    if (n != number || memcmp(f->at, expected->at, (size_t)n * sizeof(rdVector3)) || memcmp(f->light, expected->light, (size_t)n * sizeof(flex_t))) {
        printf("FAIL: %s: %d corners, or other ones than for a face close by\n", what, n);
        return 1;
    }
    return 0;
}

int main(void)
{
    static Face near_;
    const int n = cut(&near_);
    if (n != 4) { printf("FAIL: the face close by was cut to %d corners\n", n); return 1; }
    for (int i = 0; i < n; ++i) {
        const rdVector3 v = near_.at[i];
        if ((v.x != 2 && v.x != -2) || (v.z != 2 && v.z != -2) || v.y != 2) { printf("FAIL: corner %d at %g %g %g\n", i, v.x, v.y, v.z); return 1; }
    }

    const uintptr_t work = (uintptr_t)workVerts;
    int failed = 0, tried = 0;
#if UINTPTR_MAX > 0xffffffffu
    /* The same upper half of the address, but on the other side of the two gigabytes. */
    Face* other = page_near((work ^ 0x80000000u) & ~(uintptr_t)0xffff);
    if (other && (((uintptr_t)other ^ work) >> 31) != 0) { failed |= check("across two gigabytes", other, &near_, n); ++tried; }
    /* And another upper half altogether, like that of the heap or the stack. */
    Face* far_ = page_near((uintptr_t)0x200000000u);
    if (far_ && ((uintptr_t)far_ >> 32) != (work >> 32)) { failed |= check("across four gigabytes", far_, &near_, n); ++tried; }
    if (!tried) { printf("FAIL: found no place far enough away\n"); return 1; }
#else
    (void)work; (void)check; (void)page_near;
#endif
    if (failed) return 1;
    printf("PASS: a face is cut alike wherever it lies (%d places)\n", tried);
    return 0;
}
