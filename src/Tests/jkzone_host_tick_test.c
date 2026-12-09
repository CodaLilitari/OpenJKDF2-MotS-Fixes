/* A JK Zone host's own tick rate: jkGuiNetHost_UseJKZoneTick and
 * jkGuiNetHost_KeepJKZoneTick, taken from jkGUINetHost.c by
 * run_jkzone_host_tick_test.py. A desktop host on JK Zone used the original
 * game's 180 ms tick, so it sent its position about 5 times a second where a
 * browser host sends about 50, and browser players drew it about a quarter of
 * a second late. */
#include <assert.h>
#include <stdio.h>

static int stdComm_JKZone_bActive;
static int jkGuiNetHost_tickRate = 180;

/* NATIVE_FUNCTIONS */

static int checks;

/* The host screen as jkGuiNetHost_Show runs it: the tick rate the Advanced
 * screen shows, what it's changed to there (-1 for nothing), and the tick
 * rate the game is hosted with (pMultiEntry->tickRateMs). */
static void HostScreen(int bJKZone, int edit, int wantShown, int wantGame)
{
    stdComm_JKZone_bActive = bJKZone;
    jkGuiNetHost_UseJKZoneTick();
    assert(jkGuiNetHost_tickRate == wantShown);
    if (edit >= 0)
        jkGuiNetHost_tickRate = edit;
    assert(jkGuiNetHost_tickRate == wantGame);
    jkGuiNetHost_KeepJKZoneTick();
    checks += 2;
}

int main(void)
{
    /* The default is the browser build's, under the 100 ms below which every
     * player sends its position about 50 times a second. */
    assert(JKGUINETHOST_JKZONE_TICKRATE == 16);
    assert(jkGuiNetHost_jkzoneTickRate == JKGUINETHOST_JKZONE_TICKRATE);
    checks += 2;

    /* A JK Zone host gets its own tick rate, and the other one is put back. */
    HostScreen(1, -1, 16, 16);
    assert(jkGuiNetHost_tickRate == 180 && jkGuiNetHost_jkzoneTickRate == 16);
    checks++;

    /* A change made on JK Zone is its own. */
    HostScreen(1, 33, 16, 33);
    assert(jkGuiNetHost_tickRate == 180 && jkGuiNetHost_jkzoneTickRate == 33);
    checks++;

    /* Other connections keep the original tick rate, and their changes don't
     * reach JK Zone's. */
    HostScreen(0, -1, 180, 180);
    HostScreen(0, 120, 180, 120);
    assert(jkGuiNetHost_tickRate == 120 && jkGuiNetHost_jkzoneTickRate == 33);
    checks++;

    /* Back on JK Zone, its own is remembered, and the other one stays. */
    HostScreen(1, -1, 33, 33);
    assert(jkGuiNetHost_tickRate == 120 && jkGuiNetHost_jkzoneTickRate == 33);
    checks++;

    /* Keeping twice changes nothing. */
    jkGuiNetHost_KeepJKZoneTick();
    assert(jkGuiNetHost_tickRate == 120 && jkGuiNetHost_jkzoneTickRate == 33);
    checks++;

    printf("jkzone host tick: %d checks passed\n", checks);
    return 0;
}
