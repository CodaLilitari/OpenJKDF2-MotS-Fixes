/* Asset-free regression for the music of DroidWorks' missions.
 *
 * A mission's script names four CD tracks. The game plays one of them at a time and picks the next when it
 * ends. The mixer and the script commands come from the engine's own sources, see
 * run_droidworks_music_test.py. The CD is a small stand-in.
 */
#undef NDEBUG
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <set>
#include <vector>

#define QOL_IMPROVEMENTS
#define PLATFORM_DROIDWORKS

typedef float flex_t;
typedef double flex_d_t;

/* ---- the CD ---- */

static std::set<int> disc;          /* tracks that exist */
static std::vector<int> played;     /* every track that really started */
static int playing, stops, volumeSets;

static int stdMci_Play(uint8_t from, uint8_t to)
{
    assert(from <= to);
    playing = disc.count(from) ? from : 0;
    if (playing) played.push_back(playing);
    return playing != 0;
}
static void stdMci_Stop() { playing = 0; ++stops; }
static int stdMci_CheckStatus() { return playing != 0; }
static void stdMci_SetVolume(flex_t) { ++volumeSets; }

/* ---- what the mixer needs around it ---- */

static int sithSoundMixer_bInitted = 1, sithSoundMixer_bPlayingMci, sithSoundMixer_bIsMuted, sithSoundMixer_dword_835FCC;
static unsigned int sithSoundMixer_trackFrom, sithSoundMixer_trackTo;
static flex_t sithSoundMixer_musicVolume = 1, sithSoundMixer_globalVolume = 1, sithSoundMixer_flt_835FD8, sithTime_g_secGameTime;
static flex_t stdMath_Clamp(flex_t v, flex_t low, flex_t high) { return v < low ? low : v > high ? high : v; }
#define _memcpy memcpy

static int dice;                    /* the next throw */
static int _rand() { return dice; }

struct sithCog { std::vector<int> stack; };
// Added: record what PlaySong passes to the campaign host's music hook.
static std::vector<int> campaignSong;
static void jkCoopShow_Song(const sithCog*, int from, int to, int start)
{
    campaignSong = {from, to, start};
}

static int sithCogExec_PopInt(sithCog* pCog)
{
    assert(!pCog->stack.empty());
    int value = pCog->stack.back();
    pCog->stack.pop_back();
    return value;
}

void sithSoundMixer_StopSong();
void sithSoundMixer_SetMusicVol(flex_t volume);
void sithSoundMixer_ResumeMusic(int bNotInPauseMenu);

#include "droidworks_music_production.inc"

/* ---- helpers ---- */

static void script(void (*pfVerb)(sithCog*), std::vector<int> arguments)
{
    sithCog cog = {arguments};
    pfVerb(&cog);
    assert(cog.stack.empty());
}
static void shuffle(int a, int b, int c, int d) { script(sithCogFunctionSound_ShuffleTracks, {a, b, c, d}); }

/* The game asks every tick, but only every five seconds of game time does the mixer look at the CD. */
static void five_seconds_later()
{
    sithTime_g_secGameTime += 5.01f;
    sithSoundMixer_ResumeMusic(0);
}
static void track_ends() { playing = 0; five_seconds_later(); }

static void reset(std::set<int> tracks)
{
    sithSoundMixer_StopSong();
    disc = tracks;
    played.clear();
    campaignSong.clear();
    dice = stops = 0;
}

static const std::set<int> wholeDisc = {2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13};

/* ---- the tests ---- */

/* Any of the four can come first, and it plays alone. */
static void a_mission_starts_with_one_of_its_four_tracks()
{
    std::set<int> first;
    for (int i = 0; i < 8; i++)
    {
        reset(wholeDisc);
        dice = i;
        shuffle(6, 7, 8, 9);
        assert(played.size() == 1 && playing == played[0]);
        assert(sithSoundMixer_trackFrom == (unsigned)playing && sithSoundMixer_trackTo == (unsigned)playing);
        first.insert(playing);
    }
    assert((first == std::set<int>{6, 7, 8, 9}));
}

/* 0x45EC05: the next one is none, one or two places further, so a track can come twice in a row. */
static void the_next_track_comes_from_the_same_four()
{
    reset(wholeDisc);
    shuffle(10, 11, 12, 13);
    std::vector<int> order;
    int tracks[4] = {13, 12, 11, 10}; /* as they leave the stack */
    int at = 0;
    assert(playing == tracks[at]);
    for (int throwing : {1, 2, 0, 5, 1, 1, 2, 3, 4, 2})
    {
        five_seconds_later();         /* still playing: nothing changes */
        assert(playing == tracks[at] && played.size() == order.size() + 1);
        dice = throwing;
        track_ends();
        at = (at + throwing % 3) % 4;
        order.push_back(playing);
        assert(playing == tracks[at] && played.size() == order.size() + 1);
    }
    assert((std::set<int>(order.begin(), order.end()) == std::set<int>{10, 11, 12, 13}));
}

/* Someone may have only a few of the tracks. The others of the group fill in, never one of another mission. */
static void missing_tracks_stay_within_the_group()
{
    reset({2, 3, 7, 12});
    for (int i = 0; i < 4; i++)
    {
        dice = i;
        shuffle(6, 7, 8, 9);
        assert(playing == 7);
        track_ends();
        assert(playing == 7);
    }

    reset({2, 3});
    shuffle(6, 7, 8, 9);
    assert(!playing && played.empty() && !sithSoundMixer_bPlayingMci);
    five_seconds_later();             /* and it does not keep trying */
    assert(!playing && played.empty());

    /* Numbers that no CD has end the music that was playing. */
    reset(wholeDisc);
    shuffle(2, 3, 4, 5);
    shuffle(0, -1, 256, 1000);
    assert(!playing && played.size() == 1 && !sithSoundMixer_bPlayingMci);
}

/* playsong(0, 0, 0) makes room for a talk. The script asks for the tracks again when it is over. */
static void a_talk_stops_the_music_until_the_script_asks_again()
{
    reset(wholeDisc);
    shuffle(2, 3, 4, 5);
    assert(playing);
    script(sithCogFunctionSound_PlaySong, {0, 0, 0});
    assert((campaignSong == std::vector<int>{0, 0, 0}));
    assert(!playing);
    five_seconds_later();
    assert(!playing && played.size() == 1);
    shuffle(2, 3, 4, 5);
    assert(playing >= 2 && playing <= 5 && played.size() == 2);
}

static void turning_the_volume_up_again_goes_on_with_the_group()
{
    reset(wholeDisc);
    shuffle(6, 7, 8, 9);
    sithSoundMixer_UpdateMusicVolume(0);
    assert(!playing && sithSoundMixer_bIsMuted);
    five_seconds_later();
    assert(!playing);
    dice = 1;
    sithSoundMixer_UpdateMusicVolume(0.5f);
    assert(playing >= 6 && playing <= 9 && played.size() == 2);

    /* A mission that starts without volume begins its music when there is some. */
    reset(wholeDisc);
    sithSoundMixer_UpdateMusicVolume(0);
    shuffle(10, 11, 12, 13);
    assert(!playing);
    sithSoundMixer_UpdateMusicVolume(1);
    assert(playing >= 10 && playing <= 13);
}

/* Jedi Knight and MotS name a range and where to begin. That plays on as before, also after a shuffle. */
static void a_range_of_tracks_plays_as_before()
{
    reset(wholeDisc);
    shuffle(6, 7, 8, 9);
    played.clear();
    script(sithCogFunctionSound_PlaySong, {3, 5, 2}); /* playsong(start, to, from) */
    assert((campaignSong == std::vector<int>{2, 5, 3}));
    assert(sithSoundMixer_trackFrom == 2 && sithSoundMixer_trackTo == 5 && playing == 3);
    dice = 2;
    track_ends();
    assert(playing == 2);             /* from the beginning of the range */
    sithSoundMixer_UpdateMusicVolume(0);
    sithSoundMixer_UpdateMusicVolume(1);
    assert(playing == 2 && (played == std::vector<int>{3, 2, 2}));
}

int main()
{
    a_mission_starts_with_one_of_its_four_tracks();
    the_next_track_comes_from_the_same_four();
    missing_tracks_stay_within_the_group();
    a_talk_stops_the_music_until_the_script_asks_again();
    turning_the_volume_up_again_goes_on_with_the_group();
    a_range_of_tracks_plays_as_before();
    puts("DroidWorks music: four tracks per mission, gaps, talks, volume and ordinary ranges passed");
    return 0;
}
