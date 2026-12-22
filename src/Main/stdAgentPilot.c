/* Two-player campaign pilot for agent builds. See docs/CAMPAIGN_PILOT.md. */
#include "Main/stdAgentPilot.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "SDL2_helper.h"

#include "Main/jkMain.h"
#include "Main/stdAgent.h"
#include "Gameplay/sithPlayer.h"
#include "World/jkPlayer.h"
#include "World/sithWorld.h"
#include "jk.h"

static int mode = -1; /* 0 off, 1 survey, 2 play */
static const char* arg;

static void configure(void)
{
    const char* v = getenv("OPENJKDF2_PILOT");
    mode = 0;
    if (!stdAgent_IsActive() || !v) return;
    if (!strncmp(v, "survey:", 7)) { mode = 1; arg = v + 7; }
    else if (!strncmp(v, "play:", 5)) { mode = 2; arg = v + 5; }
}

int stdAgentPilot_IsActive(void) { if (mode < 0) configure(); return mode > 0; }
int stdAgentPilot_SkipDraw(void) { return stdAgentPilot_IsActive(); }

void stdAgentPilot_Frame(void)
{
    if (!stdAgentPilot_IsActive()) return;
    if (mode == 1) {
        static int settle;
        if (!jkMain_bLevelActive || !sithWorld_g_pCurrentWorld || !sithPlayer_g_pLocalPlayerThing || !sithPlayer_g_pLocalPlayerThing->sector) return;
        if (++settle < 30) return;
        int ok = stdAgentSurvey_Run(arg);
        fflush(NULL);
        _Exit(ok ? 0 : 3);
    }
}
