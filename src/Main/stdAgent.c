#define _GNU_SOURCE
#include "Main/stdAgent.h"
#ifdef PLATFORM_JKZONE
#include "Platform/Networking/JKZone/stdComm_JKZone.h"
#endif
#include "Main/stdAgentJson.h"
#include "Main/stdAgentSession.h"
#include "SDL2_helper.h"
#include "globals.h"
#include "Main/Main.h"
#ifdef PLATFORM_DROIDWORKS
#include "Dw/dwGuiInGame.h"
#endif
#include "Gui/jkGUIRend.h"
#include "Platform/std3D.h"
#include "Win95/Window.h"
#include "World/sithWorld.h"
#include "World/jkPlayer.h"
#include "Primitives/rdMatrix.h"
#include "Dss/sithMulti.h"
#include "Gameplay/jkCoop.h"
#include "Gameplay/jkRoleplay.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

extern SDL_Window* displayWindow;
static stdAgentSession session = {-1, 0, -1};
static stdAgentInput input;
static int active, quitRequested, pointerReady;
static float pointerX, pointerY;
static stdAgentCommand pendingCapture;
static uint64_t captureDeadline, presentedFrames;
static const char* graphicsBackend = "native";
static stdAgentGraphics graphicsInfo;
static int requestedWidth, requestedHeight;

/* Retail JK 1.01 draws at most 128 sectors and 32 translucent portal faces a
   frame and leaves the rest of the frame black; this engine's limits can be
   higher, so a level that is fine here can fail in retail. Each presented world
   frame's counts are sampled here, read-only, with peaks and the number of
   frames over the retail limits since the level last loaded. */
#define STDAGENT_RETAIL_VISIBLE_SECTORS 128
#define STDAGENT_RETAIL_ALPHA_ADJOINS 32
static struct {
    const void* world;
    uint32_t lastGameTimeMs;
    int unloaded;
    uint64_t frames, framesOverRetailSectors, framesOverRetailAlpha, framesAtEngineLimit;
    int visibleSectors, alphaAdjoins, peakVisibleSectors, peakAlphaAdjoins;
} renderStats;

static void sample_render_stats(void)
{
    SithWorld* world = sithWorld_g_pCurrentWorld;
    if (!(sith_bOpen && sithWorld_bLoaded && world)) { renderStats.unloaded = 1; return; }
    if (Main_bDroidWorks || !jkMain_bLevelActive || jkGuiRend_IsMenuActive()) return;
    /* Start over for another world, after an unload, or when game time runs
       backwards: a reload or a restored save can reuse the world's address. */
    const uint32_t gameTimeMs = sithTime_g_msecGameTime;
    if (renderStats.world != (const void*)world || renderStats.unloaded || gameTimeMs < renderStats.lastGameTimeMs) {
        memset(&renderStats, 0, sizeof(renderStats));
        renderStats.world = world;
    }
    renderStats.lastGameTimeMs = gameTimeMs;
    const int sectors = sithRender_g_numVisibleSectors, alpha = sithRender_numAlphaAdjoins;
    ++renderStats.frames;
    renderStats.visibleSectors = sectors;
    renderStats.alphaAdjoins = alpha;
    if (sectors > renderStats.peakVisibleSectors) renderStats.peakVisibleSectors = sectors;
    if (alpha > renderStats.peakAlphaAdjoins) renderStats.peakAlphaAdjoins = alpha;
    if (sectors > STDAGENT_RETAIL_VISIBLE_SECTORS) ++renderStats.framesOverRetailSectors;
    if (alpha > STDAGENT_RETAIL_ALPHA_ADJOINS) ++renderStats.framesOverRetailAlpha;
    if (sectors >= SITH_MAX_VISIBLE_SECTORS || alpha >= SITH_MAX_VISIBLE_ALPHA_SURFACES) ++renderStats.framesAtEngineLimit;
}

int stdAgent_IsActive(void) { return active; }
int stdAgent_IsQuitRequested(void) { return quitRequested; }
const char* stdAgent_GraphicsBackend(void) { return graphicsBackend; }
const char* stdAgent_ExpectedVideoDriver(void) { return active ? stdAgent_BackendVideoDriver(graphicsBackend) : NULL; }
int stdAgent_IsOffscreen(void) { return active && !strcmp(graphicsBackend, "sdl-offscreen"); }

int stdAgent_RequestedWindowSize(int* width, int* height)
{
    if (!active || requestedWidth <= 0 || requestedHeight <= 0) return 0;
    if (width) *width = requestedWidth;
    if (height) *height = requestedHeight;
    return 1;
}

void stdAgent_ClearGraphics(void) { stdAgent_ClearGraphicsInfo(&graphicsInfo); }

int stdAgent_RecordGraphics(const char* driver, const char* sdlVersion,
    const char* vendor, const char* renderer, const char* glVersion)
{
    if (!active) { stdAgent_ClearGraphics(); return 0; }
    return stdAgent_RecordGraphicsInfo(&graphicsInfo, graphicsBackend, driver, sdlVersion, vendor, renderer, glVersion);
}

static int option(const char* arg, const char* name)
{ return (arg[0] == '-' || arg[0] == '/') && !strcasecmp(arg+1, name); }

static stdAgentNetwork network;
static int droidFailed;
static char droidMission[28]; // 31-byte world filename, less ".jkl".

const char* stdAgent_DroidMission(void)
{
    return active && droidMission[0] ? droidMission : NULL;
}

void stdAgent_FailDroidMission(void)
{
    if (!stdAgent_DroidMission()) return;
    droidFailed = 1;
    g_should_exit = 1;
}

int stdAgent_DroidMissionFailed(void) { return droidFailed; }

static int droid_options(int argc, char** argv)
{
#ifndef PLATFORM_DROIDWORKS
    (void)argc;
    (void)argv;
    return 0;
#else
    // Only a staged, named mission with the disposable Agent profile. Never
    // route JK autostart, multiplayer or a path override through dwMain.
    if (getenv("OPENJKDF2_DW_INSTALL_PATH") || getenv("OPENJKDF2_DW_SOURCE_PATH") ||
        getenv("DW_AUTO_MISSION") || getenv("DW_AUTO_WORKSHOP") || getenv("OPENDROIDWORKS_ROOT")) return 0;
    for (int i = 1; i < argc; ++i) {
        if (option(argv[i], "agent") || option(argv[i], "droidworks") || option(argv[i], "windowGUI")) continue;
        if (!option(argv[i], "map") || ++i >= argc || droidMission[0]) return 0;
        const char* name = argv[i];
        size_t len = strspn(name, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-");
        if (!len || name[0] == '-' || len >= sizeof(droidMission) || strcasecmp(name + len, ".jkl")) return 0;
        memcpy(droidMission, name, len);
        droidMission[len] = '\0';
    }
    return droidMission[0] != 0;
#endif
}

const stdAgentNetwork* stdAgent_Network(void)
{
    return active && (network.port || network.jkzone) ? &network : NULL;
}

// GNS remains loopback only. The live test is a distinct, explicit mode
// with a fixed relay and a fresh password on a two-seat campaign room.
#ifdef PLATFORM_JKZONE
static int zone_options(int host)
{
    const char *name = getenv("OPENJKDF2_AGENT_ZONE_NAME");
    const char *pw = getenv("OPENJKDF2_AGENT_ZONE_PASSWORD");
    const char *id = getenv("OPENJKDF2_AGENT_ZONE_ROOM");
    const char *direct = getenv("OPENJKDF2_JKZONE_DIRECT");
    const char *lobby = getenv("OPENJKDF2_JKZONE");
    const char *campaign = getenv("OPENJKDF2_COOP_RELAY");
    const char *hex = "0123456789abcdef";
    if (!name || strncmp(name, "Coop test ", 10) || strlen(name) != 18 || strspn(name+10, hex) != 8 ||
        !pw || strlen(pw) != 16 || strspn(pw, hex) != 16 ||
        !direct || strcmp(direct, "0") || !lobby || strcmp(lobby, "wss://jediknight.zone/relay") ||
        !campaign || strcmp(campaign, lobby)) return 0;
    if (host) return !id || !*id;
    return id && *id && strlen(id) <= 10 && strspn(id, "0123456789") == strlen(id)
        && strtoll(id, NULL, 10) > 0 && strtoll(id, NULL, 10) <= INT32_MAX;
}
#endif
static int parse_network(const char* value)
{
#if defined(PLATFORM_GNS)
#ifdef PLATFORM_JKZONE
    if (!strcmp(value, "jkzone-host") || !strcmp(value, "jkzone-client")) {
        int host = !strcmp(value, "jkzone-host");
        if (!zone_options(host)) return 0;
        network = (stdAgentNetwork){host, 1, 0, 1};
        return 1;
    }
#endif
    const char* colon = strchr(value, ':');
    if (!colon || !colon[1] || strlen(colon + 1) > 5) return 0;
    unsigned int port = 0;
    for (const char* p = colon + 1; *p; ++p) {
        if (*p < '0' || *p > '9') return 0;
        port = port * 10 + (*p - '0');
    }
    if (port < 1024 || port > 65535) return 0;
    const struct { const char* prefix; int host, coop; } modes[] = {
        {"coop-host:", 1, 1}, {"coop-client:", 0, 1},
        {"multiplayer-host:", 1, 0}, {"multiplayer-client:", 0, 0},
    };
    for (size_t i = 0; i < sizeof(modes)/sizeof(*modes); ++i) {
        if (!strncmp(value, modes[i].prefix, strlen(modes[i].prefix))) {
            network = (stdAgentNetwork){modes[i].host, modes[i].coop, (uint16_t)port, 0};
            return 1;
        }
    }
#endif
    return 0;
}

int stdAgent_Init(int argc, char** argv)
{
    network = (stdAgentNetwork){0};
    active = 0;
    graphicsBackend = "native";
    requestedWidth = 0;
    requestedHeight = 0;
    stdAgent_ClearGraphics();
    stdAgent_SetCogPrefixes(NULL);

    int requested = 0, autostart = 0, singleplayer = 0, multiplayer = 0, startupPath = 0;
    droidMission[0] = 0;
    droidFailed = 0;
    int droid = 0;
    for (int i = 1; i < argc; ++i) {
        if (option(argv[i], "agent")) ++requested;
        if (option(argv[i], "droidworks")) ++droid;
    }
    if (!requested) return 1;
    if (requested != 1 || droid > 1 || (droid && !droid_options(argc, argv))) return 0;
#if defined(RENDER_GL11)
    return 0;
#endif
    const char* incompatible[] = {"capture", "renderprobe", "headless", "dedicatedServer", "droidworksCompat", "dwCompat", "character"};
    size_t argumentBytes = 0;
    for (int i = 1; i < argc; ++i) {
        argumentBytes += strlen(argv[i]) + 1;
        if (argumentBytes >= 1024) return 0;
        for (size_t j = 0; j < sizeof(incompatible)/sizeof(incompatible[0]); ++j)
            if (option(argv[i], incompatible[j])) return 0;
        if (option(argv[i], "path")) {
            if (++startupPath != 1 || i+1 >= argc || !stdAgent_StartupPathValid(argv[i+1])) return 0;
        }
        if (option(argv[i], "autostart")) ++autostart;
        if (option(argv[i], "mp") || option(argv[i], "multiplayer")) ++multiplayer;
        if (option(argv[i], "sp") || option(argv[i], "singleplayer")) singleplayer = 1;
    }
    const char* capture = getenv("OPENJKDF2_CAPTURE_REQUEST");
    if (capture && *capture) return 0;
    const char* pair = getenv("OPENJKDF2_AGENT_NETWORK");
    if (pair && *pair) {
        if (autostart != 1 || multiplayer != 1 || singleplayer || !parse_network(pair)) return 0;
    } else if (multiplayer || (autostart && !singleplayer)) return 0;
    const char* backend = "native";
    if (!stdAgent_ParseBackend(getenv("OPENJKDF2_AGENT_BACKEND"), &backend)) return 0;
    if (!stdAgent_SetCogPrefixes(getenv("OPENJKDF2_AGENT_COG_PREFIXES"))) return 0;
    int reqW = 0, reqH = 0;
    if (!stdAgent_ParseWindowSize(getenv("OPENJKDF2_AGENT_WIDTH"), getenv("OPENJKDF2_AGENT_HEIGHT"), &reqW, &reqH)) {
        stdAgent_SetCogPrefixes(NULL);
        return 0;
    }
    int previousId = session.lastId;
    const char* directory = getenv("OPENJKDF2_AGENT_DIR");
    if (!(droid ? stdAgent_OpenDroidSession(&session, directory) : stdAgent_OpenSession(&session, directory))) {
        stdAgent_SetCogPrefixes(NULL);
        return 0;
    }
    session.lastId = previousId; // Keep the command sequence across ordinary in-process mod restarts.
    graphicsBackend = backend;
    requestedWidth = reqW;
    requestedHeight = reqH;
    active = 1;
    fprintf(stderr, "agent: private local command channel enabled (backend=%s); normal real-time gameplay\n", graphicsBackend);
    return 1;
}

int stdAgent_KeyDown(int scancode, int physicalDown)
{
    return physicalDown || (active && scancode > 0 && scancode < 256 && input.keys[scancode]);
}

uint32_t stdAgent_MouseButtons(uint32_t physicalButtons)
{
    if (active) for (int button = 1; button <= 5; ++button)
        if (input.buttons[button]) physicalButtons |= SDL_BUTTON_MASK(button);
    return physicalButtons;
}

static int key_event(int scancode, int down)
{
    SDL_Event event = {0};
    event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    event.key.timestamp = SDL_GetTicksNS();
    event.key.windowID = displayWindow ? SDL_GetWindowID(displayWindow) : 0;
    event.key.which = STDAGENT_KEYBOARD_ID;
    event.key.scancode = (SDL_Scancode)scancode;
    event.key.key = SDL_GetKeyFromScancode((SDL_Scancode)scancode, SDL_KMOD_NONE, false);
    event.key.down = down != 0;
    return SDL_PushEvent(&event);
}

static int button_event(int button, int down)
{
    SDL_Event event = {0};
    event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    event.button.timestamp = SDL_GetTicksNS();
    event.button.windowID = displayWindow ? SDL_GetWindowID(displayWindow) : 0;
    event.button.button = (unsigned char)button;
    event.button.down = down != 0;
    event.button.clicks = 1;
    event.button.x = pointerX; event.button.y = pointerY;
    return SDL_PushEvent(&event);
}

static void release_input(void)
{
    for (int key = 1; key < 256; ++key) if (input.keys[key]) key_event(key, 0);
    for (int button = 1; button <= 5; ++button) if (input.buttons[button]) button_event(button, 0);
    stdAgent_ClearInput(&input);
    /* Preserve any real held buttons if a queue is full during release. */
    float x, y;
    uint32_t buttons = SDL_GetMouseState(&x, &y);
    Window_bMouseLeft = !!(buttons & SDL_BUTTON_LMASK);
    Window_bMouseRight = !!(buttons & SDL_BUTTON_RMASK);
}

void stdAgent_Shutdown(void)
{
    active = 0;
    stdAgent_ClearGraphics();
    stdAgent_ClearInput(&input);
    stdAgent_CloseSession(&session);
}

static void respond(const stdAgentCommand* command, const char* result, const char* error)
{
    if (!stdAgent_Respond(&session, command, result, error)) {
        fprintf(stderr, "agent: response could not be published; releasing local input and disabling channel\n");
        release_input(); stdAgent_Shutdown();
    }
}

static int array_member(const void* entry, const void* array, size_t count, size_t stride)
{
    if (!entry || !array || !count || count > SIZE_MAX/stride) return 0;
    uintptr_t value = (uintptr_t)entry, begin = (uintptr_t)array;
    return value >= begin && value-begin < count*stride && (value-begin)%stride == 0;
}

/* Player names are bounded UTF-16 arrays. Preserve valid surrogate pairs and
   replace isolated units so the reply also round-trips through UTF-8 clients. */
static void json_network_name(FILE* file, const char16_t* name, size_t capacity)
{
    fputc('"', file);
    for (size_t i = 0; i < capacity && name[i]; ++i) {
        unsigned c = name[i];
        if (c >= 0xd800 && c <= 0xdbff && i + 1 < capacity
            && name[i+1] >= 0xdc00 && name[i+1] <= 0xdfff) {
            fprintf(file, "\\u%04x\\u%04x", c, (unsigned)name[++i]);
        } else if (c >= 0xd800 && c <= 0xdfff) fputs("\\ufffd", file);
        else if (c < 32 || c >= 127 || c == '"' || c == '\\') fprintf(file, "\\u%04x", c);
        else fputc((int)c, file);
    }
    fputc('"', file);
}

static void json_network(FILE* file, const SithWorld* world)
{
    const int coop = jkCoop_IsActive();
    fprintf(file, ",\"network\":{\"role\":\"%s\",\"coop\":%s",
        sithNet_isServer ? "host" : "client", coop ? "true" : "false");
#ifdef PLATFORM_JKZONE
    if (stdComm_JKZone_bActive)
        fprintf(file, ",\"transport\":\"jkzone\",\"roomId\":%d", stdComm_JKZone_RoomId());
    else
#endif
        fputs(",\"transport\":\"gns\"", file);
    fprintf(file, ",\"synchronizing\":%s", (g_submodeFlags & 8u) ? "true" : "false");
    if (coop)
        fprintf(file, ",\"coopRules\":%u,\"coopDifficulty\":%d", (unsigned)jkCoop_GetRules(), jkCoop_GetDifficulty());
    else fputs(",\"coopRules\":null,\"coopDifficulty\":null", file);

    /* A slot with bit 0 set is connected. Unlike the co-op gameplay helpers
       we report the actual count, including zero while waiting for a join. */
    fputs(",\"roster\":[", file);
    uint32_t limit = jkPlayer_maxPlayers;
    if (limit > JKPLAYER_NUM_INFOS) limit = JKPLAYER_NUM_INFOS;
    int connected = 0, local = -1;
    for (uint32_t i = 0; i < limit; ++i) {
        const SithPlayer* slot = &jkPlayer_playerInfos[i];
        if ((i == 0 && jkGuiNetHost_bIsDedicated) || !(slot->flags & 1u)) continue;
        if (slot == sithPlayer_g_pLocalPlayer) local = (int)i;
        fprintf(file, "%s{\"index\":%u,\"name\":", connected ? "," : "", (unsigned)i);
        ++connected;
        json_network_name(file, slot->player_name, sizeof(slot->player_name)/sizeof(slot->player_name[0]));
        fprintf(file, ",\"score\":%d", slot->score);

        /* Player records can survive a level transition. Only read an actor
           in the current world that still belongs to this connected slot. */
        const SithThing* actor = slot->pLocalPlayer;
        if (world && world->numThingsLoaded > 0
            && array_member(actor, world->aThings, (size_t)world->numThingsLoaded, sizeof(SithThing))
            && actor->type == SITH_THING_PLAYER && actor->actorParams.pPlayer == slot) {
            fprintf(file, ",\"thingId\":%u,\"position\":", (unsigned)actor->idx);
            json_vector(file, &actor->position);
            fputs(",\"orientationPYR\":", file);
            const rdMatrix34* pose = &actor->orient;
            if (isfinite(pose->lvec.x) && isfinite(pose->lvec.y) && isfinite(pose->lvec.z)
                && isfinite(pose->rvec.x) && isfinite(pose->rvec.y) && isfinite(pose->rvec.z)) {
                rdVector3 angles = {0};
                rdMatrix_ExtractAngles34(pose, &angles);
                json_vector(file, &angles);
            } else fputs("null", file);
            const double health = actor->actorParams.health;
            fputs(",\"health\":", file); json_number(file, health);
            /* Mirror jkCoop_IsThingAlivePlayer, including remote invulnerability. */
            const int alive = !(actor->flags & (SITH_TF_DEAD | SITH_TF_DESTROYED | SITH_TF_DISABLED))
                && !(actor->actorParams.flags & SITH_AF_FALLKILLED)
                && ((actor->flags & SITH_TF_INVULN) || health > 0.0);
            fprintf(file, ",\"alive\":%s", !isfinite(health) ? "null" : (alive ? "true" : "false"));
        } else {
            fputs(",\"thingId\":null,\"position\":null,\"orientationPYR\":null,\"health\":null,\"alive\":null", file);
        }
        fputc('}', file);
    }
    fprintf(file, "],\"connectedCount\":%d,\"localPlayerIndex\":", connected);
    if (local >= 0) fprintf(file, "%d", local); else fputs("null", file);
    fputc('}', file);
}

static void state_response(const stdAgentCommand* command, uint64_t now)
{
    char* text = NULL; size_t size = 0;
    FILE* file = open_memstream(&text, &size);
    if (!file) { respond(command, NULL, "cannot allocate state response"); return; }
    SithWorld* world = sithWorld_g_pCurrentWorld;
    int level = jkMain_bLevelActive;
#ifdef PLATFORM_DROIDWORKS
    // dwMain replaces jkMain. The mission screen can exist while the world
    // is still opening, so a screen pointer alone cannot authorize a read.
    if (Main_bDroidWorks)
        level = dwGuiInGame_pActive && g_sithMode && sith_bOpen && sithWorld_bLoaded && world;
#endif
    int worldReady = sith_bOpen && sithWorld_bLoaded && level && world;
    int menu = Main_bDroidWorks ? !level : jkGuiRend_IsMenuActive();
    int windowW = 0, windowH = 0, drawableW = 0, drawableH = 0;
    if (displayWindow) {
        SDL_GetWindowSize(displayWindow, &windowW, &windowH);
        SDL_GetWindowSizeInPixels(displayWindow, &drawableW, &drawableH);
    }
    fprintf(file, "{\"monotonicMs\":%llu,\"renderedFrame\":%llu,\"guiState\":%d,\"menuActive\":%s,\"levelActive\":%s,\"worldLoaded\":%s,\"multiplayer\":%s,\"gameTimeMs\":%u,\"paused\":%s,\"windowSize\":[%d,%d],\"drawableSize\":[%d,%d],\"pointer\":[%.0f,%.0f],\"heldKeys\":[",
        (unsigned long long)now, (unsigned long long)presentedFrames, jkSmack_currentGuiState,
        menu ? "true" : "false", level ? "true" : "false",
        sithWorld_bLoaded ? "true" : "false", sithNet_isMulti ? "true" : "false",
        sithTime_g_msecGameTime, sithTime_g_bPaused ? "true" : "false",
        windowW, windowH, drawableW, drawableH, (double)pointerX, (double)pointerY);
    int first = 1;
    for (int key = 1; key < 256; ++key) if (input.keys[key]) { fprintf(file, "%s%d", first ? "" : ",", key); first = 0; }
    fputs("],\"heldButtons\":[", file); first = 1;
    for (int button = 1; button <= 5; ++button) if (input.buttons[button]) { fprintf(file, "%s%d", first ? "" : ",", button); first = 0; }
    fputs("],\"world\":", file);
    SithThing* player = Main_bDroidWorks
        ? (worldReady ? world->pLocalPlayer : NULL) : sithPlayer_g_pLocalPlayerThing;
    if (worldReady) {
        json_name(file, world->map_jkl_fname, sizeof(world->map_jkl_fname));
        fprintf(file, ",\"thingCapacity\":%d,\"sectorCount\":%d", world->numThingsLoaded, world->numSectors);
    } else fputs("null,\"thingCapacity\":null,\"sectorCount\":null", file);
    if (Main_bDroidWorks) {
        fputs(",\"droidworks\":{\"mission\":", file);
        json_name(file, droidMission, sizeof(droidMission));
        fputs(",\"gravity\":", file);
        if (worldReady) json_number(file, world->gravity); else fputs("null", file);
        fputc('}', file);
    }
    stdAgent_JsonWorldObservations(file, worldReady && !sithNet_isMulti ? world : NULL);
    if (sithNet_isMulti) json_network(file, worldReady ? world : NULL);
    /* The last presented world frame's draw counts and their peaks since this
       world loaded, against retail JK 1.01's limits and this build's own. */
    if (worldReady && renderStats.world == (const void*)world && renderStats.frames) {
        fprintf(file, ",\"render\":{\"frames\":%llu,\"visibleSectors\":%d,\"alphaAdjoins\":%d,\"peakVisibleSectors\":%d,"
            "\"peakAlphaAdjoins\":%d,\"framesOverRetailSectors\":%llu,\"framesOverRetailAlpha\":%llu,\"framesAtEngineLimit\":%llu,"
            "\"retailLimits\":{\"visibleSectors\":%d,\"alphaAdjoins\":%d},\"engineLimits\":{\"visibleSectors\":%d,\"alphaAdjoins\":%d}}",
            (unsigned long long)renderStats.frames, renderStats.visibleSectors, renderStats.alphaAdjoins,
            renderStats.peakVisibleSectors, renderStats.peakAlphaAdjoins,
            (unsigned long long)renderStats.framesOverRetailSectors, (unsigned long long)renderStats.framesOverRetailAlpha,
            (unsigned long long)renderStats.framesAtEngineLimit,
            STDAGENT_RETAIL_VISIBLE_SECTORS, STDAGENT_RETAIL_ALPHA_ADJOINS,
            (int)SITH_MAX_VISIBLE_SECTORS, (int)SITH_MAX_VISIBLE_ALPHA_SURFACES);
    } else fputs(",\"render\":null", file);
    fputs(",\"player\":", file);
    /* Loads and modal GUI draws can reenter the event pump. Never follow a
       previous world's player pointer, even if it has not yet been cleared. */
    if (worldReady && world->numThingsLoaded > 0
        && array_member(player, world->aThings, (size_t)world->numThingsLoaded, sizeof(SithThing))
        && player->type == SITH_THING_PLAYER) {
        int sector = -1;
        if (world->numSectors > 0 && array_member(player->sector, world->aSectors, (size_t)world->numSectors, sizeof(SithSector)))
            sector = (int)(((uintptr_t)player->sector - (uintptr_t)world->aSectors)/sizeof(SithSector));
        fprintf(file, "{\"thingId\":%u,\"signature\":%u,\"sector\":%d,\"position\":", player->idx, player->signature, sector);
        json_vector(file, &player->position);
        /* The player's sector light: a model is lit by its sector's ambient, so a
           level whose rooms bake to different ambients shows it here. */
        if (sector >= 0) {
            const SithSector* room = &world->aSectors[sector];
            fputs(",\"sectorLight\":{\"ambient\":", file); json_number(file, room->ambientLight);
            fputs(",\"extraLight\":", file); json_number(file, room->extraLight);
            fputs(",\"tint\":", file); json_vector(file, &room->tint);
            fputc('}', file);
        } else fputs(",\"sectorLight\":null", file);
        fputs(",\"velocity\":", file);
        if (player->moveType == SITH_MT_PHYSICS) json_vector(file, &player->physicsParams.vel); else fputs("null", file);
        fputs(",\"health\":", file); json_number(file, player->actorParams.health);
        fputs(",\"headPYR\":", file); json_vector(file, &player->actorParams.headPYR);
        /* The body's own pitch, yaw and roll in degrees, as JKL thing orientations
           write them: yaw 0 looks along +y and a positive yaw turns left. */
        rdVector3 bodyPYR;
        rdMatrix_ExtractAngles34(&player->orient, &bodyPYR);
        fputs(",\"orientationPYR\":", file); json_vector(file, &bodyPYR);
        // The selected inventory bin, first-person mesh and saber blade can
        // change independently. Observe the same local slot as jkPlayer_DrawPov.
        const jkPlayerInfo* view = !Main_bDroidWorks && (unsigned)playerThingIdx < JKPLAYER_NUM_INFOS
            ? &playerThings[playerThingIdx] : NULL;
        if (view && view->actorThing == player) {
            const rdModel3* model = view->povModel.type == RD_THING_MODEL3 ? view->povModel.model3 : NULL;
            fputs(",\"povModel\":", file);
            if (model) json_name(file, model->filename, sizeof(model->filename));
            else fputs("null", file);
            fprintf(file, ",\"saberOn\":%s,\"saberLength\":", (player->jkFlags & JKFLAG_SABERON) ? "true" : "false");
            json_number(file, view->polyline.length);
        } else fputs(",\"povModel\":null,\"saberOn\":null,\"saberLength\":null", file);
        /* Read-only inventory: the selected weapon bin and the amount in every
           registered bin, keyed by bin number (items.dat). The same rule as the
           player thing applies: only follow a player record inside the table. */
        SithPlayer* info = player->actorParams.pPlayer;
        if (array_member(info, jkPlayer_playerInfos, JKPLAYER_NUM_INFOS, sizeof(SithPlayer))) {
            if (Main_bDroidWorks) {
                // DroidWorks displays battery charge in inventory bin 20.
                fputs(",\"battery\":", file); json_number(file, info->aItems[20].amount);
                fputs(",\"batteryMax\":", file); json_number(file, sithInventory_g_aTypes[20].max);
                fputs(",\"weapon\":null,\"inventory\":{", file);
            } else fprintf(file, ",\"weapon\":%d,\"inventory\":{", info->curWeaponID);
            int firstBin = 1;
            const int bins = (int)(sizeof(info->aItems)/sizeof(info->aItems[0])) < SITHBIN_NUMBINS
                ? (int)(sizeof(info->aItems)/sizeof(info->aItems[0])) : SITHBIN_NUMBINS;
            for (int bin = 0; bin < bins; ++bin) {
                if (!(sithInventory_g_aTypes[bin].flags & SITHINVENTORY_TYPE_REGISTERED)) continue;
                fprintf(file, "%s\"%d\":", firstBin ? "" : ",", bin);
                json_number(file, info->aItems[bin].amount);
                firstBin = 0;
            }
            fputc('}', file);
        } else fputs(",\"weapon\":null,\"inventory\":null", file);
        fputs(",\"puppetTracks\":", file);
        stdAgent_JsonPuppetTracks(file, !sithNet_isMulti ? player->renderData.puppet : NULL);
        fputc('}', file);
    } else fputs("null", file);
    /* OpenJKDF2 Roleplay Mod telemetry snapshot */
    if (Main_bDroidWorks) fputs(",\"roleplay\":null", file);
    else {
        jkRpTelemetry rp;
        jkRoleplay_GetTelemetry(&rp);
        fprintf(file, ",\"roleplay\":{\"pose\":%d,\"poseName\":", rp.pose);
        json_name(file, rp.poseName ? rp.poseName : "none", 32);
        fprintf(file, ",\"targetThing\":%d,\"targetModel\":", rp.targetThing);
        json_name(file, rp.targetModel, sizeof(rp.targetModel));
        fprintf(file, ",\"walkMode\":%s,\"holstered\":%s,\"peaceMode\":%s,\"orbitCam\":%s,\"photoMode\":%s,\"seatedArmed\":%s,\"headYaw\":",
            rp.walkMode ? "true" : "false",
            rp.holstered ? "true" : "false",
            rp.peaceMode ? "true" : "false",
            rp.orbitCam ? "true" : "false",
            rp.photoMode ? "true" : "false",
            rp.seatedArmed ? "true" : "false");
        json_number(file, rp.headYaw);
        fputs(",\"timeOfDay\":", file);
        json_number(file, rp.timeOfDay);
        fprintf(file, ",\"credits\":%d,\"rpName\":", rp.credits);
        json_name(file, rp.rpName, sizeof(rp.rpName));
        fputs(",\"rpTitle\":", file);
        json_name(file, rp.rpTitle, sizeof(rp.rpTitle));
        fputs(",\"promptText\":", file);
        json_name(file, rp.promptText, sizeof(rp.promptText));
        fputs(",\"lastNotice\":", file);
        json_name(file, rp.lastNotice, sizeof(rp.lastNotice));
        fputc('}', file);
    }
    fputs(",\"graphics\":", file);
    stdAgent_JsonGraphics(file, graphicsBackend, &graphicsInfo);
    fputc('}', file);
    int failed = ferror(file);
    if (fclose(file)) failed = 1;
    respond(command, failed ? NULL : text, failed ? "cannot serialize state" : NULL);
    free(text);
}

void stdAgent_Poll(void)
{
    if (!active) return;
    uint64_t now = SDL_GetTicks();
    if (!pointerReady) { SDL_GetMouseState(&pointerX, &pointerY); pointerReady = 1; }
    const int blockNetworkInput = sithNet_isMulti && (!stdAgent_Network() || (g_submodeFlags & 8u));
    if (stdAgent_InputExpired(&input, now) || (blockNetworkInput && input.leaseUntilMs)) release_input();
    if (pendingCapture.id) {
        if (now >= captureDeadline) {
            respond(&pendingCapture, NULL, "capture timed out waiting for a completed frame");
            memset(&pendingCapture, 0, sizeof(pendingCapture));
        }
        return;
    }
    stdAgentCommand command; const char* error;
    int received = stdAgent_Receive(&session, &command, &error);
    if (!received) return;
    if (received < 0) {
        respond(&command, NULL, error);
        if (received == -2 && active) { release_input(); stdAgent_Shutdown(); }
        return;
    }
    if (command.verb == STDAGENT_PING) {
        char pingResult[192];
        snprintf(pingResult, sizeof(pingResult),
            "{\"protocol\":\"openjkdf2-agent-v1\",\"leaseMs\":2000,\"maxCaptureWaitMs\":10000,\"backend\":\"%s\"}",
            graphicsBackend);
        respond(&command, pingResult, NULL); return;
    }
    if (command.verb == STDAGENT_STATE) { state_response(&command, now); return; }
    if (command.verb == STDAGENT_RELEASE || command.verb == STDAGENT_QUIT) {
        release_input();
        respond(&command, "{\"released\":true}", NULL);
        if (command.verb == STDAGENT_QUIT) { quitRequested = 1; g_should_exit = 1; }
        return;
    }
    if (command.verb == STDAGENT_CAPTURE) {
        pendingCapture = command; captureDeadline = now + 10000; return;
    }
    if (Main_bDroidWorks && (command.verb == STDAGENT_RPCMD || command.verb == STDAGENT_TEXT)) {
        respond(&command, NULL, "DroidWorks accepts key, mouse and button input only"); return;
    }
    if (blockNetworkInput || (sithNet_isMulti && command.verb == STDAGENT_RPCMD)) {
        respond(&command, NULL, "input unavailable for this network session"); return;
    }
    if (command.verb == STDAGENT_TEXT) {
        stdAgent_ApplyInput(&input, &command, now);
        /* A character shortcut may open a modal menu. Publish acceptance before
           entering its message loop so the client can send the next command. */
        respond(&command, "{\"accepted\":true}", NULL);
        if (!active) return;
        for (size_t i = 0; command.text[i] && !quitRequested; ++i)
            Window_msg_main_handler(g_hWnd, WM_CHAR, (unsigned char)command.text[i], 0);
        return;
    }
    if (command.verb == STDAGENT_RPCMD) {
        int ok = jkRoleplay_ExecCommand(command.text);
        respond(&command, ok ? "{\"accepted\":true,\"executed\":true}" : "{\"accepted\":true,\"executed\":false}", NULL);
        return;
    }
    int accepted = 1;
    if (command.verb == STDAGENT_KEY && input.keys[command.a] != command.b)
        accepted = key_event(command.a, command.b);
    else if (command.verb == STDAGENT_BUTTON && input.buttons[command.a] != command.b)
        accepted = button_event(command.a, command.b);
    else if (command.verb == STDAGENT_MOUSE) {
        int width = 1, height = 1;
        if (displayWindow) SDL_GetWindowSize(displayWindow, &width, &height);
        pointerX = fmaxf(0, fminf((float)(width-1), pointerX + command.a));
        pointerY = fmaxf(0, fminf((float)(height-1), pointerY + command.b));
        SDL_Event event = {0}; event.type = SDL_EVENT_MOUSE_MOTION;
        event.motion.timestamp = SDL_GetTicksNS();
        event.motion.windowID = displayWindow ? SDL_GetWindowID(displayWindow) : 0;
        event.motion.state = stdAgent_MouseButtons(0);
        event.motion.x = pointerX; event.motion.y = pointerY;
        event.motion.xrel = (float)command.a; event.motion.yrel = (float)command.b;
        accepted = SDL_PushEvent(&event);
    }
    if (accepted) stdAgent_ApplyInput(&input, &command, now);
    else release_input();
    respond(&command, "{\"accepted\":true}", accepted ? NULL : "SDL input queue rejected the event");
}

void stdAgent_BeforeSwap(void)
{
    if (!active) return;
    ++presentedFrames;
    sample_render_stats();
    if (!pendingCapture.id) return;
    unsigned char* pixels = NULL; int width = 0, height = 0;
    int ok = 0;
#if !defined(RENDER_GL11)
    ok = std3D_ReadWindowRgb(&pixels, &width, &height);
#endif
    if (ok) ok = stdAgent_WriteFrame(&session, pendingCapture.id, pixels, width, height);
    free(pixels);
    char result[256];
    snprintf(result, sizeof(result), "{\"file\":\"frame-%d.ppm\",\"width\":%d,\"height\":%d,\"renderedFrame\":%llu,\"monotonicMs\":%llu}",
        pendingCapture.id, width, height, (unsigned long long)presentedFrames, (unsigned long long)SDL_GetTicks());
    respond(&pendingCapture, result, ok ? NULL : "cannot capture composed frame or exclusively create image");
    memset(&pendingCapture, 0, sizeof(pendingCapture));
}
