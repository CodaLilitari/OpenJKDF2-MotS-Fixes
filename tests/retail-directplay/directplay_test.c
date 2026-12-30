// Exercise the OpenJKDF2 provider against a second, game-independent peer.
// The test uses the game's public connection functions and a loopback interface.
#include "types.h"
#include "globals.h"
#include "jk.h"
#include "Main/Main.h"
#include "stdPlatform.h"
#include "Win95/std.h"
#include "Win95/stdComm.h"
#include "Dss/sithMulti.h"
#include "General/stdString.h"
#include <opendplay.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #x); exit(1); \
} } while (0)

static HostServices hs;
// Retail JK application GUID in DirectPlay byte order.
static const uint8_t app[] = {0xc0,0x13,0x06,0xbf,0x79,0xde,0xd0,0x11,
                              0x99,0xc9,0x00,0xa0,0x24,0x76,0xad,0x4b};
static const uint16_t peerName[] = {'P','e','e','r',0};
static const uint16_t password[] = {'j','k',0};

extern char16_t jkGuiMultiplayer_ipText[256];

static int receive(uint32_t* sender, int* packet, int* bytes)
{
    int from = 0;
    *bytes = 2052;
    int code = DirectPlay_Receive(&from, packet, bytes);
    *sender = (uint32_t)from;
    return code;
}

static uint32_t joinHost(odp_context* peer, const jkMultiEntry* host)
{
    odp_session game;
    uint32_t id = 0, added = 0, from;
    int packet[513], len, found = 0, status = ODP_PENDING;
    for (int i = 0; i < 2500; ++i)
    {
        int event = receive(&from, packet, &len);
        CHECK(event == -1 || event == DPSYS_ADDPLAYER);
        if (event == DPSYS_ADDPLAYER) added = from;
        if (!found)
        {
            found = odp_find(peer, "127.0.0.1", app, &game);
            CHECK(found >= 0);
            if (found)
            {
                CHECK(game.max_players == 4 && game.num_players == 1);
                CHECK(game.flags & ODP_PASSWORD_REQUIRED);
                CHECK(!memcmp(game.name, u"Test:JK1MP:m2.jkl", sizeof(u"Test:JK1MP:m2.jkl")));
                CHECK(game.user[0] == (uint32_t)host->checksumSeed);
                CHECK(game.user[1] == MULTIMODEFLAG_TEAMS);
                CHECK(game.user[2] == (4u << 16 | 10u) && game.user[3] == 180);
                CHECK(odp_join_start(peer, game.instance, password, peerName) == ODP_OK);
            }
        }
        else if (status == ODP_PENDING)
        {
            status = odp_join_poll(peer, &id);
            CHECK(status >= 0);
        }
        else
        {
            odp_event e;
            CHECK(odp_poll(peer, &e) == ODP_IDLE);
        }
        if (added && status == ODP_OK)
        {
            CHECK(id == added && id != (uint32_t)stdComm_dplayIdSelf);
            DirectPlay_EnumPlayers(0);
            CHECK(DirectPlay_numPlayers == 2);
            CHECK(id == (uint32_t)DirectPlay_aPlayers[0].dpId ||
                  id == (uint32_t)DirectPlay_aPlayers[1].dpId);
            return id;
        }
        poll(NULL, 0, 2);
    }
    CHECK(0);
    return 0;
}

// Supply the original byte layout at the peer and check both sides independently.
static void exchange(odp_context* peer, uint32_t id, const uint8_t* wire, size_t size,
                     const uint8_t* native, size_t expanded)
{
    uint32_t from;
    int packet[513], bytes;
    CHECK(odp_send(peer, stdComm_dplayIdSelf, wire, size) == ODP_OK);
    for (int i = 0; i < 1000; ++i)
    {
        if (receive(&from, packet, &bytes) == 0)
        {
            CHECK(from == id && bytes == (int)expanded && !memcmp(packet, native, expanded));
            CHECK(DirectPlay_Send(stdComm_dplayIdSelf, from, packet, bytes));
            break;
        }
        poll(NULL, 0, 2);
    }
    for (int i = 0; i < 1000; ++i)
    {
        odp_event event;
        if (odp_poll(peer, &event) == ODP_DATA)
        {
            CHECK(event.player == (uint32_t)stdComm_dplayIdSelf);
            CHECK(event.size == size && !memcmp(event.data, wire, size));
            return;
        }
        poll(NULL, 0, 2);
    }
    CHECK(0);
}

static void hostGame(void)
{
    jkMultiEntry game = {
        .serverName = u"Test", .episodeGobName = "JK1MP", .mapJklFname = "m4.jkl",
        .wPassword = u"jk", .maxPlayers = 4, .maxRank = 4,
        .multiModeFlags = MULTIMODEFLAG_TEAMS, .tickRateMs = 180
    };
    CHECK(!stdComm_CreatePlayer(&game) && stdComm_bIsServer && stdComm_dplayIdSelf);
    CHECK(DirectPlay_SetSessionFlagidk(0));
    DirectPlay_SetSessionDesc("m2.jkl", 4);
    CHECK(DirectPlay_SetSessionFlagidk(1));
    odp_context* peer = odp_create();
    CHECK(peer);
    uint32_t id = joinHost(peer, &game);

    // One active slot, one empty slot, followed by five signed team scores.
    const uint8_t roster[61] = {
        32,0,0x34,0x12, 1,0,0,0, 6,5,4,3, 2,0, 7,0,0,0, 6,5,4,3, 'A',0,
        [38]=2, 1,0,2,0,2,0,0xff,0xff, 2,0,0,0, 0,0,1,0,0xff,0xff,0,0,0,0
    };
    const uint8_t decoded[62] = {
        32,0,0x34,0x12, 1,0,0,0, 6,5,4,3, 2,0, 7,0,0,0, 6,5,4,3, 'A',0,
        [38]=1,0,2,0,2,0, 2,0,0xff,0xff, 2,0,0,0, 0,0,1,0,0xff,0xff,0,0,0,0
    };
    exchange(peer, id, roster, sizeof(roster), decoded, sizeof(decoded));
    const uint8_t saber[46] = {49,0,0x78,0x56, [40]=1,0,2,0,0xfe,0xff};
    const uint8_t wide[52] = {49,0,0x78,0x56, [40]=1,0,0,0,2,0,0,0,0xfe,0xff,0xff,0xff};
    exchange(peer, id, saber, sizeof(saber), wide, sizeof(wide));
    const uint8_t ack[] = {40,0,0,0,0x78,0x56};
    exchange(peer, id, ack, sizeof(ack), ack, sizeof(ack));
    odp_close(peer);
    int packet[513], bytes, event = -1;
    uint32_t from;
    for (int i = 0; i < 1000 && event == -1; ++i)
    {
        event = receive(&from, packet, &bytes);
        poll(NULL, 0, 2);
    }
    CHECK(event == 2 && from == id);
    DirectPlay_EnumPlayers(0);
    CHECK(DirectPlay_numPlayers == 1);
    stdComm_Close();
    CHECK(!stdComm_bIsServer && !stdComm_dplayIdSelf);
    puts("Passed discovery, join, roster and saber translation, ACK and departure.");
}

extern char** environ;

// A second process, so that it can end the way a crash does.
static int guestProcess(void)
{
    odp_context* peer = odp_create();
    odp_session game;
    uint32_t id;
    int found = 0;
    for (int i = 0; i < 2500 && !found; ++i)
    {
        found = odp_find(peer, "127.0.0.1", app, &game);
        poll(NULL, 0, 2);
    }
    CHECK(found == 1);
    CHECK(odp_join(peer, game.instance, password, peerName, &id) == ODP_OK);
    for (;;)
    {
        odp_event event;
        while (odp_poll(peer, &event) != ODP_IDLE) {}
        poll(NULL, 0, 5);
    }
}

static uint32_t awaitEvent(int expected)
{
    int packet[513], bytes;
    uint32_t from;
    for (int i = 0; i < 4000; ++i)
    {
        int event = receive(&from, packet, &bytes);
        if (event != -1)
        {
            CHECK(event == expected);
            return from;
        }
        poll(NULL, 0, 2);
    }
    CHECK(0);
    return 0;
}

// The game keeps serving the session while it waits.
static void quiet(int ms)
{
    int packet[513], bytes;
    uint32_t from;
    for (int i = 0; i < ms; i += 2)
    {
        CHECK(receive(&from, packet, &bytes) == -1);
        poll(NULL, 0, 2);
    }
}

static void returningGuest(const char* program)
{
    jkMultiEntry game = {
        .serverName = u"Test", .episodeGobName = "JK1MP", .mapJklFname = "m2.jkl",
        .wPassword = u"jk", .maxPlayers = 4, .maxRank = 4, .tickRateMs = 180
    };
    char* arguments[] = {(char*)program, "guest", NULL};
    pid_t child;
    int status;
    CHECK(!stdComm_CreatePlayer(&game) && stdComm_bIsServer);
    CHECK(!posix_spawn(&child, program, NULL, NULL, arguments, environ));
    uint32_t first = awaitEvent(DPSYS_ADDPLAYER);
    quiet(100);
    CHECK(!kill(child, SIGKILL) && waitpid(child, &status, 0) == child && WIFSIGNALED(status));
    // Restarting a game takes longer than this.
    quiet(2200);
    DirectPlay_EnumPlayers(0);
    CHECK(DirectPlay_numPlayers == 2);
    CHECK(!posix_spawn(&child, program, NULL, NULL, arguments, environ));
    CHECK(awaitEvent(2) == first); // the same as an ordinary departure
    uint32_t second = awaitEvent(DPSYS_ADDPLAYER);
    CHECK(second && second != first);
    DirectPlay_EnumPlayers(0);
    CHECK(DirectPlay_numPlayers == 2);
    CHECK(second == (uint32_t)DirectPlay_aPlayers[0].dpId || second == (uint32_t)DirectPlay_aPlayers[1].dpId);
    kill(child, SIGKILL);
    waitpid(child, &status, 0);
    stdComm_Close();
    puts("Passed crash and return on the same address.");
}

// stdComm_Open waits for admission. Run the reference host on its own thread
// during this call and return the context to the main thread before sending.
static void* serve(void* arg)
{
    for (int i = 0; i < 3000; ++i)
    {
        odp_event event;
        if (odp_poll(arg, &event) == ODP_PLAYER_JOINED) return arg;
        poll(NULL, 0, 2);
    }
    return NULL;
}

static void joinGame(void)
{
    odp_context* peer = odp_create();
    odp_session game = {
        .name = {'T','e','s','t',':','J','K','1','M','P',':','m','4','.','j','k','l',0},
        .max_players = 4, .user = {0xec69d903u, MULTIMODEFLAG_TEAMS, 0x4000a, 180}
    };
    uint32_t id = 0;
    memcpy(game.application, app, sizeof(app));
    CHECK(odp_host(peer, &game, password, peerName, &id) == ODP_OK);
    memcpy(jkGuiMultiplayer_ipText, u"127.0.0.1", sizeof(u"127.0.0.1"));
    CHECK(!stdComm_OpenConnection((void*)(intptr_t)1) && stdComm_bDirectPlay);
    for (int i = 0; i < 1500 && !dplay_dword_55D618; ++i)
    {
        odp_event evt;
        odp_poll(peer, &evt);
        CHECK(!stdComm_EnumSessions(0, NULL));
        poll(NULL, 0, 2);
    }
    CHECK(dplay_dword_55D618 == 1);
    const jkMultiEntry* listing = &jkGuiMultiplayer_aEntries[0];
    CHECK(!memcmp(listing->serverName, u"Test", sizeof(u"Test")));
    CHECK(!strcmp(listing->episodeGobName, "JK1MP") && !strcmp(listing->mapJklFname, "m4.jkl"));
    CHECK(listing->maxPlayers == 4 && listing->numPlayers == 1 && listing->maxRank == 4);
    CHECK(listing->field_E0 == 10 && listing->tickRateMs == 180);
    CHECK(listing->sessionFlags & ODP_PASSWORD_REQUIRED);
    CHECK(listing->multiModeFlags == MULTIMODEFLAG_TEAMS);
    CHECK((uint32_t)listing->checksumSeed == game.user[0]);

    pthread_t thread;
    void* joined = NULL;
    CHECK(!pthread_create(&thread, NULL, serve, peer));
    CHECK(!stdComm_Open(0, u"jk"));
    CHECK(!pthread_join(thread, &joined) && joined == peer);
    CHECK(odp_players(peer, NULL, 0) == 2);
    CHECK(!stdComm_bIsServer && stdComm_dplayIdSelf && (uint32_t)stdComm_dplayIdSelf != id);
    CHECK((uint32_t)jkGuiMultiplayer_checksumSeed == game.user[0]);
    DirectPlay_EnumPlayers(0);
    CHECK(DirectPlay_numPlayers == 2);
    // Three occupied slots have the same name. The first has left with
    // a negative score. The second is us. The game can hear about a third
    // before DirectPlay does. Neither name nor absence from the current
    // player list identifies a previous incarnation of our own player.
    uint8_t roster[117] = {
        32,0,0x43,0x21, [12]=4,0, 6,0,0,0, 0,0,0,0, 'P','e','e','r',
        [38]=2, 0,0,1,0,1,0,0xff,0xff, 7,0,0,0, 0,0,0,0, 'P','e','e','r',
        [71]=3, 2,0,0,0,0,0,2,0, 7,0,0,0, 0x7f,0,0,0x80, 'P','e','e','r',
        [104]=2, 1,0,0,0,0,0,1,0, 2,0,0,0
    };
    uint8_t decoded[120] = {
        32,0,0x43,0x21, [12]=4,0, 6,0,0,0, 0,0,0,0, 'P','e','e','r',
        [38]=0,0,1,0,1,0, 2,0,0xff,0xff, 7,0,0,0, 0,0,0,0, 'P','e','e','r',
        [72]=2,0,0,0,0,0, 3,0,2,0, 7,0,0,0, 0x7f,0,0,0x80, 'P','e','e','r',
        [106]=1,0,0,0,0,0, 2,0,1,0, 2,0,0,0
    };
    memcpy(roster + 8, &id, 4);
    memcpy(decoded + 8, &id, 4);
    memcpy(roster + 51, &stdComm_dplayIdSelf, 4);
    memcpy(decoded + 52, &stdComm_dplayIdSelf, 4);
    exchange(peer, id, roster, sizeof(roster), decoded, sizeof(decoded));

    // Nonzero base radius adds the two texture names to this saber update.
    const uint8_t saber[118] = {49,0,1,0, [26]=0x80,0x3f, [48]='S', [80]='T', [112]=1,0,2,0,0xfe,0xff};
    const uint8_t wide[124] = {49,0,1,0, [26]=0x80,0x3f, [48]='S', [80]='T', [112]=1,0,0,0,2,0,0,0,0xfe,0xff,0xff,0xff};
    exchange(peer, id, saber, sizeof(saber), wide, sizeof(wide));
    stdComm_Close();
    odp_close(peer);
    puts("Passed reverse join, checksum seed, same-name score slots and extended saber update.");
}

int main(int argc, char** argv)
{
    if (argc > 1 && !strcmp(argv[1], "guest")) return guestProcess();
    stdInitServices(&hs);
    hs.debugPrint = hs.messagePrint = hs.errorPrint = stdConsolePrintf;
    pHS = std_g_pHS = rdroid_g_pHS = &hs;
    stdStartup(&hs);
    CHECK(stdComm_Startup());
    CHECK(jkGuiMultiplayer_numConnections == 2 && !stdComm_bDirectPlay);
    CHECK(!memcmp(jkGuiMultiplayer_aConnections[0].name, u"Valve GNS", sizeof(u"Valve GNS")));
    const char16_t retail[] = u"DirectPlay TCP/IP (retail JK)";
    CHECK(!memcmp(jkGuiMultiplayer_aConnections[1].name, retail, sizeof(retail)));
    CHECK(!stdComm_OpenConnection((void*)(intptr_t)1) && stdComm_bDirectPlay);
    memcpy(jkPlayer_playerShortName, u"Test", sizeof(u"Test"));
    hostGame();
    stdComm_CloseConnection();
    CHECK(!stdComm_OpenConnection(NULL) && !stdComm_bDirectPlay);
    stdComm_CloseConnection();
    joinGame();
    stdComm_CloseConnection();
    CHECK(!stdComm_OpenConnection((void*)(intptr_t)1) && stdComm_bDirectPlay);
    returningGuest(argv[0]);
    stdComm_CloseConnection();
    CHECK(!stdComm_OpenConnection(NULL) && !stdComm_bDirectPlay);
    stdComm_CloseConnection();
    stdComm_Shutdown();
    Main_bMotsCompat = 1;
    CHECK(stdComm_Startup());
    CHECK(jkGuiMultiplayer_numConnections == 1 && !stdComm_bDirectPlay);
    CHECK(!memcmp(jkGuiMultiplayer_aConnections[0].name, u"Valve GNS", sizeof(u"Valve GNS")));
    stdComm_Shutdown();
    puts("Passed default provider, switch back to GNS and MotS exclusion.");
    return 0;
}
