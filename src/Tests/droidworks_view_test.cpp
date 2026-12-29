/* Asset-free regression: DroidWorks' 8-bit screen over a mission drawn by OpenGL.
 *
 * The screen has color 0 where the OpenGL view shows through. Drawing that mixes with the view, and code that
 * copies the screen, gets those pixels in the screen's own palette first. The functions come from the engine's
 * own sources, see run_droidworks_view_test.py.
 */
#undef NDEBUG
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <vector>

#define STD3D_CAN_KEEP_VIEW 1

typedef float flex_t;
struct rdColor24 { uint8_t r, g, b; };
struct dwRect { int16_t left, top, right, bottom; };
struct dwImageDesc { int32_t format; uint16_t width, height; uint8_t bpp; };
struct dwImageBits { dwImageDesc* pDesc; void* pPixels; int32_t stride; };
struct tVBuffer { uint8_t* surface_lock_alloc; };

/* The menu buffer is bigger than the game's 640x480 and its rows are padded. */
enum { WIDTH = 640, HEIGHT = 480, STRIDE = 1000, ROWS = 720, FRAME = 7 };

static std::vector<uint8_t> screen(STRIDE * ROWS), view(WIDTH * HEIGHT * 3);
static rdColor24 stdDisplay_masterPalette[256];
static tVBuffer backBuffer = {screen.data()};
static tVBuffer* dwDisplay_pBackVBuf = &backBuffer;
static bool bViewKept;
static int drops;

static const uint8_t* std3D_GetKeptView() { return bViewKept ? view.data() : NULL; }
static void std3D_DropView() { bViewKept = false; ++drops; }

struct dwImageVBuf
{
    dwImageDesc desc;
    bool Lock(void** ppPixels, int* pStride) { *ppPixels = screen.data(); *pStride = STRIDE; return true; }
    void Unlock() {}
};
static dwImageVBuf screenImage = {{0, 960, ROWS, 1}};
static dwImageVBuf* dwDisplay_pScreenImage = &screenImage;
static dwImageBits bits = {&screenImage.desc, screen.data(), STRIDE};

#include "droidworks_view_production.inc"

/* Color 1 to 216 is a cube with six steps, in an order that depends on `turn`. */
static void setPalette(int turn)
{
    memset(stdDisplay_masterPalette, 0, sizeof(stdDisplay_masterPalette));
    for (int i = 0; i < 216; ++i)
    {
        int n = (i + turn) % 216;
        stdDisplay_masterPalette[i + 1] = {(uint8_t)(n % 6 * 51), (uint8_t)(n / 6 % 6 * 51), (uint8_t)(n / 36 * 51)};
    }
}

static void step(int x, int y, int aOut[3])
{
    aOut[0] = (x + y) % 6;
    aOut[1] = x / 7 % 6;
    aOut[2] = y / 5 % 6;
}

/* The hole in the frame, and unused parts of the buffer that the view does not reach. */
static bool open(int x, int y)
{
    return (x >= 20 && x < 620 && y >= 40 && y < 400) || (x >= 700 && x < 720) || (y >= 500 && y < 520);
}

/* A view with colors close to the cube's, and the screen in front of it. */
static void setUp(int turn)
{
    setPalette(turn);
    for (int y = 0; y < HEIGHT; ++y)
        for (int x = 0; x < WIDTH; ++x)
        {
            int s[3];
            step(x, y, s);
            for (int c = 0; c < 3; ++c)
            {
                int color = s[c] * 51 + (s[0] | s[1] | s[2] ? (x + c) % 3 - 1 : 0);
                view[(y * WIDTH + x) * 3 + c] = (uint8_t)(color < 0 ? 0 : color > 255 ? 255 : color);
            }
        }
    for (int y = 0; y < ROWS; ++y)
        for (int x = 0; x < STRIDE; ++x)
            screen[y * STRIDE + x] = open(x, y) ? 0 : FRAME;
    bViewKept = true;
}

static void checkScreen(const dwRect& filled)
{
    for (int y = 0; y < ROWS; ++y)
        for (int x = 0; x < STRIDE; ++x)
        {
            uint8_t color = screen[y * STRIDE + x];
            bool bFilled = x < WIDTH && x >= filled.left && x < filled.right
                && y < HEIGHT && y >= filled.top && y < filled.bottom;
            if (!open(x, y)) { assert(color == FRAME); continue; }
            if (!bFilled) { assert(color == 0); continue; }

            int s[3];
            step(x, y, s);
            if (!(s[0] | s[1] | s[2])) { assert(color == 0); continue; } /* black already looks right */
            assert(color != 0);
            const rdColor24& c = stdDisplay_masterPalette[color];
            assert(c.r == s[0] * 51 && c.g == s[1] * 51 && c.b == s[2] * 51);
        }
}

static void fills_only_the_open_pixels()
{
    for (int turn : {0, 91, 91, 5}) /* each palette has its own indices for the same colors */
    {
        setUp(turn);
        dwRect box = {100, 60, 300, 90};
        dwDisplay_FillOpenPixels(&bits, &box);
        checkScreen(box);
    }

    setUp(5);
    dwRect outside = {-30, 380, 900, 700};
    dwDisplay_FillOpenPixels(&bits, &outside);
    checkScreen(outside);

    setUp(5);
    dwRect nothing = {50, 50, 50, 90};
    dwDisplay_FillOpenPixels(&bits, &nothing);
    checkScreen(nothing);
}

static void gives_single_pixels()
{
    setUp(17);
    uint8_t* pFrame = &screen[10 * STRIDE + 10];
    assert(dwDisplay_Under(&bits, pFrame) == FRAME);

    for (int x = 599; x < 606; ++x)
    {
        uint8_t* pPixel = &screen[399 * STRIDE + x];
        dwRect one = {(int16_t)x, 399, (int16_t)(x + 1), 400};
        assert(*pPixel == 0);
        uint8_t color = dwDisplay_Under(&bits, pPixel);
        assert(color == *pPixel);
        std::vector<uint8_t> single = screen;
        setUp(17);
        dwDisplay_FillOpenPixels(&bits, &one);
        checkScreen(one);
        assert(single == screen);
        setUp(17);
    }
}

static void leaves_the_rest_alone()
{
    dwRect all = {0, 0, WIDTH, HEIGHT};

    /* software, or no mission */
    setUp(0);
    bViewKept = false;
    std::vector<uint8_t> before = screen;
    dwDisplay_FillOpenPixels(&bits, &all);
    assert(dwDisplay_Under(&bits, &screen[50 * STRIDE + 50]) == 0 && screen == before);

    /* a picture that is not the screen */
    setUp(0);
    std::vector<uint8_t> other(64 * 64);
    dwImageDesc desc = {0, 64, 64, 1};
    dwImageBits otherBits = {&desc, other.data(), 64};
    dwRect small = {0, 0, 64, 64};
    dwDisplay_FillOpenPixels(&otherBits, &small);
    assert(dwDisplay_Under(&otherBits, &other[70]) == 0 && other == std::vector<uint8_t>(64 * 64));
}

static void flattens_the_view_before_a_copy()
{
    setUp(3);
    drops = 0;
    dwDisplay_FlattenView();
    checkScreen({0, 0, WIDTH, HEIGHT});
    assert(drops == 1 && !bViewKept);

    /* A second time there is nothing left to do. */
    std::vector<uint8_t> before = screen;
    dwDisplay_FlattenView();
    assert(screen == before);
}

int main()
{
    fills_only_the_open_pixels();
    gives_single_pixels();
    leaves_the_rest_alone();
    flattens_the_view_before_a_copy();
    puts("DroidWorks view: open pixels, single pixels, other pictures and copies passed");
    return 0;
}
