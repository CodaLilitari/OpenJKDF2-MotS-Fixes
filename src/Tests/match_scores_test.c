// What comes after a level: single player's own score screen, with its Force stars, or
// straight on to the next level after an ordinary match, in both games. A Co-op level's
// end is run_coop_test.py's. Run by run_mots_play_test.py, with the engine's own
// jkMain_EndLevelScreenShow.
#include <stdio.h>
#include <stdlib.h>
enum { JK_EPISODE_SINGLEPLAYER = 1, JK_EPISODE_MULTIPLAYER = 2, SITHBIN_NEW_STARS = 16, SITHBIN_SPEND_STARS = 17, JK_GAMEMODE_MAIN = 3 };
static struct { int type; } jkEpisode_mLoad;
static int Main_bMotsCompat, jkSmack_gameMode, jkSmack_stopTick, jkSmack_nextGuiState, jkGuiRend_menuNestDepth, jkGuiRend_bStateChangePending;
static float jkMain_dword_552B98;
static int stars, answer, tallies, forces, levels;
static void stdControl_SetActivation(int on) { (void)on; }
static int jkGuiSingleTally_Show(void) { ++tallies; return answer; }
static double sithPlayer_GetInvItemAmount(int bin) { return bin == SITHBIN_SPEND_STARS ? stars : 0; }
static int jkGuiForce_Show(int a, float b, float c, int d, int e, int f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; ++forces; return 1; }
static void jkPlayer_idkEndLevel(void) {}
static void jkMain_StartNextLevelInEpisode(int a, int b) { (void)a; (void)b; ++levels; }
// What only Co-op asks for.
enum { JK_COOP_STAGE_TALLY, JK_COOP_STAGE_FORCE };
static int Main_bHeadless;
static int sithMulti_IsCoop(void) { return 0; }
enum { JK_COOP_STEP_RESULTS = 1 };
static void jkCoop_IntermissionBegin(int step, int s) { (void)step; (void)s; }
static void jkCoop_SetLocalReady(int r, int s) { (void)r; (void)s; }
static void jkCoop_IntermissionEnd(void) {}
static void jkCoopLoadout_Keep(void) {}
static int jkCoop_RunIntermissionReady(int step) { (void)step; return 0; }
static void sithMulti_Shutdown(void) {}
#include "end-level.inc"
static int checks;
#define CHECK(c) do { ++checks; if (!(c)) { fprintf(stderr, "FAIL match_scores_test line %d: %s (MotS %d, episode %d, mode %d, stars %d, answer %d)\n", __LINE__, #c, Main_bMotsCompat, jkEpisode_mLoad.type, jkSmack_gameMode, stars, answer); exit(1); } } while (0)
int main(void)
{
    for (int game = 0; game < 2; ++game)
        for (int type = JK_EPISODE_SINGLEPLAYER; type <= JK_EPISODE_MULTIPLAYER; ++type)
            for (int mode = 0; mode <= 2; mode += 2)
                for (stars = 0; stars < 2; ++stars)
                    for (answer = -1; answer <= 1; answer += 2)
                    {
                        Main_bMotsCompat = game;
                        jkEpisode_mLoad.type = type;
                        jkSmack_gameMode = mode;
                        tallies = forces = levels = jkSmack_nextGuiState = 0;
                        jkMain_EndLevelScreenShow(0, 0);
                        int match = type == JK_EPISODE_MULTIPLAYER && mode == 2;
                        CHECK(tallies == !match);
                        CHECK(forces == (!match && answer != -1 && stars));
                        CHECK(levels == (match || answer != -1));
                        CHECK((jkSmack_nextGuiState == JK_GAMEMODE_MAIN) == !levels);
                    }
    printf("match scores: %d checks passed\n", checks);
    return 0;
}
