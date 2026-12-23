/*
 * run_cog_locality_test.py supplies the extracted production includes below.
 * Minimal structs and loader/executor/network stubs isolate class binding and
 * message routing; they do not model the production ABI or execute game scripts.
 * Debug-name printing and real multiplayer delivery are outside this harness;
 * Co-op KILLED and USER0 routing are verified alongside the locality matrix.
 * The runner also checks an old-inversion mutation of the case.
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "production_constants.h"

#define SITH_ASSERTREL assert

/* These member names must match the fields used by the production functions. */
typedef struct
{
    uint32_t trigId;
    uint32_t trigPc;
    uint32_t field_8;
} sithCogTrigger;

typedef struct
{
    uint32_t numHandlers;
    sithCogTrigger aHandlers[3];
} SithCogScript;

typedef struct sithCog
{
    SithCogScript *pScript;
    uint32_t flags;
    uint32_t trigId;
    int32_t idx;
    int32_t senderId;
    int32_t senderRef;
    int32_t senderType;
    int32_t sourceIdx;
    int32_t sourceType;
    cog_flex_t params[4];
    cog_flex_t returnValue;
} sithCog;

typedef struct
{
    sithCog *pCog;
    uint32_t flags;
    int32_t idx;
    int32_t moveType;
    int32_t type;
} SithThing;

typedef struct
{
    int32_t numThings;
    SithThing *aThings;
} SithWorld;

typedef struct
{
    const char *value;
} CogArgument;

static int Main_bMotsCompat;
static int sithNet_isMulti;
static int sithNet_isServer;
static int sithMulti_multiModeFlags;
static int sithNet_serverNetId = 123;
static sithCog *sithCog_g_pMasterCog;
static SithThing *sithPlayer_g_pLocalPlayerThing;
/* 98 is a lift, 97 an actor. */
static SithThing level_things[100] = {[97] = {.idx = 97, .moveType = 1}, [98] = {.idx = 98, .moveType = SITH_MT_PATH}};
static SithWorld level = {99, level_things};
static SithWorld *sithWorld_g_pCurrentWorld = &level;
static sithCog *loaded_cog;

static int sithMulti_IsCoop(void)
{
    return sithNet_isMulti && ((sithMulti_multiModeFlags & MULTIMODEFLAG_COOP) != 0);
}

static unsigned assertion_count;
static unsigned dispatch_case_count;
static unsigned binding_case_count;
static const char *current_case = "setup";
static int current_mode;
static int current_network;
static int current_message;
static int current_api;
static int current_guard;

static void check(int condition, const char *expression, int line)
{
    ++assertion_count;
    if (!condition)
    {
        fprintf(
            stderr,
            "FAIL %s line %d: %s [mots=%d net=%d msg=%d api=%d guard=%d]\n",
            current_case,
            line,
            expression,
            current_mode,
            current_network,
            current_message,
            current_api,
            current_guard);
        exit(1);
    }
}

#define CHECK(expression) check((expression), #expression, __LINE__)

typedef struct
{
    unsigned execution_count;
    unsigned forward_count;
    unsigned handler_index;
    sithCog *cog;
    int message;
    int sender_type;
    int sender_index;
    int source_type;
    int source_index;
    int link_id;
    int target_net_id;
    cog_flex_t params[4];
} DispatchObservation;

static DispatchObservation observation;

static sithCog *sithCog_Load(const char *name)
{
    CHECK(strcmp(name, "fixture.cog") == 0);
    return loaded_cog;
}

static void sithCogExec_ExecuteMessage(sithCog *cog, uint32_t handler_index)
{
    ++observation.execution_count;
    observation.cog = cog;
    observation.handler_index = handler_index;
    cog->returnValue = 42.25f;
}

static void sithDSSCog_SendMessage(
    sithCog *cog,
    int message,
    int sender_type,
    int sender_index,
    int source_type,
    int source_index,
    int link_id,
    cog_flex_t param0,
    cog_flex_t param1,
    cog_flex_t param2,
    cog_flex_t param3,
    int target_net_id)
{
    ++observation.forward_count;
    observation.cog = cog;
    observation.message = message;
    observation.sender_type = sender_type;
    observation.sender_index = sender_index;
    observation.source_type = source_type;
    observation.source_index = source_index;
    observation.link_id = link_id;
    observation.params[0] = param0;
    observation.params[1] = param1;
    observation.params[2] = param2;
    observation.params[3] = param3;
    observation.target_net_id = target_net_id;
}

/* Only the switch shell is a test wrapper; its case is extracted verbatim. */
static int bind_class(SithThing *pThing, CogArgument *arg)
{
    sithCog *pCog;
    int result = 0;

    switch (THINGPARAM_COG)
    {
#ifdef OLD_INVERSION
#include "thingparam_cog_old_inversion.inc"
#else
#include "thingparam_cog.inc"
#endif
    }

    return result;
}

static SithCogScript kyle, mara, prison, kylesFirst, marasFirst, forceWell, shaft;
static void* sithCog_g_pHashtable;
static int multi_value;

static void* stdHashtbl_Find(void* table, const char* name)
{
    (void)table;
    if (strcmp(name, "kyle_m.cog") == 0) return &kyle;
    if (strcmp(name, "mara_m.cog") == 0) return &mara;
    if (strcmp(name, "s2l4_endlevel.cog") == 0) return &prison;
    if (strcmp(name, "s1l1_endlevel.cog") == 0) return &kylesFirst;
    if (strcmp(name, "s2l1_endlevel.cog") == 0) return &marasFirst;
    if (strcmp(name, "force_well.cog") == 0) return &forceWell;
    if (strcmp(name, "s4l1_fly.cog") == 0) return &shaft;
    return NULL;
}

static void sithCogExec_PushInt(sithCog* cog, int value)
{
    (void)cog;
    multi_value = value;
}

#include "sithCog_IsCoopPlayerInit.inc"
#include "sithCog_IsCoopLoadoutTimer.inc"
#include "sithCog_IsCoopForceWell.inc"
#include "sithCog_IsCoopOwnWeight.inc"
#include "sithCog_CoopVictim.inc"
#include "sithCog_IsCoopEcho.inc"
#include "sithCogFunction_IsMulti.inc"
#include "sithCog_SendMessage.inc"
#include "sithCog_SendMessageEx.inc"

typedef struct
{
    const char *name;
    uint32_t input_flags;
    uint32_t mots_flags;
    uint32_t jk_flags;
} FlagExpectation;

/* Explicit semantic expectations include deliberately declared SERVER|LOCAL. */
static const FlagExpectation flag_expectations[] =
{
    {
        "default",
        0,
        SITH_COG_CLASS | SITH_COG_LOCAL,
        SITH_COG_CLASS | SITH_COG_LOCAL
    },
    {
        "server",
        SITH_COG_SERVER,
        SITH_COG_SERVER | SITH_COG_CLASS,
        SITH_COG_SERVER | SITH_COG_CLASS | SITH_COG_LOCAL
    },
    {
        "local",
        SITH_COG_LOCAL,
        SITH_COG_LOCAL | SITH_COG_CLASS,
        SITH_COG_LOCAL | SITH_COG_CLASS
    },
    {
        "server+local",
        SITH_COG_SERVER | SITH_COG_LOCAL,
        SITH_COG_SERVER | SITH_COG_LOCAL | SITH_COG_CLASS,
        SITH_COG_SERVER | SITH_COG_LOCAL | SITH_COG_CLASS
    },
    {
        "nosync",
        SITHCOG_NOSYNC,
        SITHCOG_NOSYNC | SITH_COG_CLASS | SITH_COG_LOCAL,
        SITHCOG_NOSYNC | SITH_COG_CLASS | SITH_COG_LOCAL
    },
    {
        "server+nosync",
        SITH_COG_SERVER | SITHCOG_NOSYNC,
        SITH_COG_SERVER | SITHCOG_NOSYNC | SITH_COG_CLASS,
        SITH_COG_SERVER | SITHCOG_NOSYNC | SITH_COG_CLASS | SITH_COG_LOCAL
    },
    {
        "global+debug",
        SITH_COG_GLOBAL | SITH_COG_DEBUG,
        SITH_COG_GLOBAL | SITH_COG_DEBUG | SITH_COG_CLASS | SITH_COG_LOCAL,
        SITH_COG_GLOBAL | SITH_COG_DEBUG | SITH_COG_CLASS | SITH_COG_LOCAL
    },
    {
        "server+global+debug",
        SITH_COG_SERVER | SITH_COG_GLOBAL | SITH_COG_DEBUG,
        SITH_COG_SERVER | SITH_COG_GLOBAL | SITH_COG_DEBUG | SITH_COG_CLASS,
        SITH_COG_SERVER | SITH_COG_GLOBAL | SITH_COG_DEBUG | SITH_COG_CLASS | SITH_COG_LOCAL
    }
};

static const int messages[] =
{
    SITH_MESSAGE_NEWPLAYER,
    SITH_MESSAGE_TIMER,
    SITH_MESSAGE_PULSE,
    SITH_MESSAGE_STARTUP,
    SITH_MESSAGE_SHUTDOWN,
    SITH_MESSAGE_DAMAGED
};

enum
{
    DROP,
    EXECUTE,
    FORWARD
};

enum
{
    NETWORK_SINGLEPLAYER,
    NETWORK_HOST,
    NETWORK_CLIENT,
    NETWORK_COUNT
};

enum
{
    GUARD_ACTIVE,
    GUARD_DISABLED,
    GUARD_PAUSED,
    GUARD_EMPTY_HANDLERS,
    GUARD_MISSING_HANDLER,
    GUARD_COUNT
};

/* Rows: network mode, then absent/present LOCAL. Columns follow messages[]. */
static const int expected_routes[NETWORK_COUNT][2][6] =
{
    {
        /* Singleplayer. */
        {EXECUTE, EXECUTE, EXECUTE, EXECUTE, EXECUTE, EXECUTE},
        {EXECUTE, EXECUTE, EXECUTE, EXECUTE, EXECUTE, EXECUTE}
    },
    {
        /* Multiplayer host. */
        {EXECUTE, EXECUTE, EXECUTE, EXECUTE, EXECUTE, EXECUTE},
        {EXECUTE, EXECUTE, EXECUTE, EXECUTE, EXECUTE, EXECUTE}
    },
    {
        /* Multiplayer client. */
        {FORWARD, DROP, DROP, EXECUTE, EXECUTE, FORWARD},
        {EXECUTE, EXECUTE, EXECUTE, EXECUTE, EXECUTE, EXECUTE}
    }
};

static void init_cog(sithCog *cog, SithCogScript *script, uint32_t flags)
{
    memset(cog, 0, sizeof(*cog));
    cog->pScript = script;
    cog->flags = flags;
    cog->idx = 19;
    cog->senderId = -88;
    cog->senderRef = -88;
    cog->senderType = -88;
    cog->sourceIdx = -88;
    cog->sourceType = -88;
    for (int param_index = 0; param_index < 4; ++param_index)
    {
        cog->params[param_index] = -77.0f;
    }
    cog->returnValue = -66.0f;
}

static void run_matrix_case(
    const FlagExpectation *flags,
    int mots,
    int network,
    int message_index,
    int extended_api,
    int guard)
{
    const int message = messages[message_index];
    current_case = flags->name;
    current_mode = mots;
    current_network = network;
    current_message = message;
    current_api = extended_api;
    current_guard = guard;

    Main_bMotsCompat = mots;
    sithNet_isMulti = network != NETWORK_SINGLEPLAYER;
    sithNet_isServer = network == NETWORK_HOST;
    sithMulti_multiModeFlags = 0;
    sithCog_g_pMasterCog = NULL;
    sithPlayer_g_pLocalPlayerThing = NULL;

    /* Put the matching handler last so dispatch must search past other IDs. */
    SithCogScript script =
    {
        .numHandlers = 3,
        .aHandlers =
        {
            {SITH_MESSAGE_ACTIVATE, 1, 0},
            {SITH_MESSAGE_REMOVED, 2, 0},
            {message, 3, 0}
        }
    };
    uint32_t guard_flags = guard == GUARD_DISABLED ? SITH_COG_DISABLED
        : guard == GUARD_PAUSED ? SITH_COG_PAUSED : 0;
    if (guard == GUARD_EMPTY_HANDLERS)
    {
        script.numHandlers = 0;
    }
    if (guard == GUARD_MISSING_HANDLER)
    {
        script.aHandlers[2].trigId = SITH_MESSAGE_TRIGGER;
    }

    sithCog cog;
    init_cog(&cog, &script, flags->input_flags | guard_flags);
    SithThing thing = {.pCog = NULL, .flags = 0x80000000u};
    CogArgument argument = {"fixture.cog"};
    loaded_cog = &cog;
    uint32_t expected_flags = (mots ? flags->mots_flags : flags->jk_flags) | guard_flags;

    CHECK(bind_class(&thing, &argument) == 1);
    ++binding_case_count;
    CHECK(thing.pCog == &cog);
    CHECK(thing.flags == (0x80000000u | SITH_TF_CAPTURED));
    CHECK(cog.flags == expected_flags);

    sithCog before_dispatch = cog;
    memset(&observation, 0, sizeof(observation));
    cog_flex_t result = 0;
    if (extended_api)
    {
        result = sithCog_SendMessageEx(
            &cog, message, 3, 101, 6, 202, 303,
            1.25f, -2.5f, 3.75f, -4.0f);
    }
    else
    {
        sithCog_SendMessage(&cog, message, 3, 101, 6, 202, 303);
    }
    ++dispatch_case_count;

    int is_local = (expected_flags & SITH_COG_LOCAL) != 0;
    int expected_route = guard != GUARD_ACTIVE ? DROP
        : expected_routes[network][is_local][message_index];
    CHECK(observation.execution_count == (unsigned)(expected_route == EXECUTE));
    CHECK(observation.forward_count == (unsigned)(expected_route == FORWARD));
    CHECK(cog.flags == expected_flags);

    if (expected_route == EXECUTE)
    {
        CHECK(observation.cog == &cog);
        CHECK(observation.handler_index == 2);
        CHECK(cog.senderId == 303 && cog.senderRef == 101 && cog.senderType == 3
            && cog.sourceIdx == 202 && cog.sourceType == 6);
        CHECK(cog.params[0] == (extended_api ? 1.25f : 0));
        CHECK(cog.params[1] == (extended_api ? -2.5f : 0));
        CHECK(cog.params[2] == (extended_api ? 3.75f : 0));
        CHECK(cog.params[3] == (extended_api ? -4.0f : 0));
    }
    else
    {
        CHECK(memcmp(&cog, &before_dispatch, sizeof(cog)) == 0);
    }

    if (expected_route == FORWARD)
    {
        CHECK(observation.cog == &cog && observation.message == message);
        CHECK(observation.sender_type == 3 && observation.sender_index == 101
            && observation.source_type == 6 && observation.source_index == 202
            && observation.link_id == 303);
        CHECK(observation.target_net_id == 123);
        CHECK(observation.params[0] == (extended_api ? 1.25f : 0));
        CHECK(observation.params[1] == (extended_api ? -2.5f : 0));
        CHECK(observation.params[2] == (extended_api ? 3.75f : 0));
        CHECK(observation.params[3] == (extended_api ? -4.0f : 0));
    }

    if (extended_api)
    {
        CHECK(result == (guard != GUARD_ACTIVE ? -9999.9873046875f
            : expected_route == EXECUTE ? 42.25f : 0.0f));
    }
}

static void test_matrix(void)
{
    for (unsigned flag_index = 0;
         flag_index < sizeof(flag_expectations) / sizeof(flag_expectations[0]);
         ++flag_index)
    {
        for (int mots = 0; mots < 2; ++mots)
        {
            for (int network = 0; network < NETWORK_COUNT; ++network)
            {
                for (int message_index = 0; message_index < 6; ++message_index)
                {
                    for (int extended_api = 0; extended_api < 2; ++extended_api)
                    {
                        for (int guard = 0; guard < GUARD_COUNT; ++guard)
                        {
                            run_matrix_case(
                                &flag_expectations[flag_index], mots, network,
                                message_index, extended_api, guard);
                        }
                    }
                }
            }
        }
    }
}

static void test_null_inputs(void)
{
    current_case = "null inputs";
    for (int mots = 0; mots < 2; ++mots)
    {
        Main_bMotsCompat = mots;
        loaded_cog = NULL;
        SithThing thing =
        {
            .pCog = (sithCog *)(uintptr_t)1,
            .flags = 0x12345678u
        };
        CogArgument argument = {"fixture.cog"};

        CHECK(bind_class(&thing, &argument) == 1);
        CHECK(thing.pCog == NULL);
        CHECK(thing.flags == 0x12345678u);
        ++binding_case_count;
    }

    memset(&observation, 0, sizeof(observation));
    sithCog_SendMessage(NULL, SITH_MESSAGE_NEWPLAYER, 0, 0, 0, 0, 0);
    CHECK(sithCog_SendMessageEx(
        NULL, SITH_MESSAGE_NEWPLAYER, 0, 0, 0, 0, 0, 1, 2, 3, 4)
        == -9999.9873046875f);
    CHECK(!observation.execution_count && !observation.forward_count);
    dispatch_case_count += 2;
}

static void run_coop_dispatch_case(
    const char *case_name,
    int mots,
    int is_server,
    int is_coop,
    uint32_t cog_flags,
    int is_master_cog,
    int message,
    int sender_type,
    int sender_idx,
    SithThing *local_player,
    int extended_api,
    int expected_route)
{
    current_case = case_name;
    current_mode = mots;
    current_network = is_server ? NETWORK_HOST : NETWORK_CLIENT;
    current_message = message;
    current_api = extended_api;
    current_guard = GUARD_ACTIVE;

    Main_bMotsCompat = mots;
    sithNet_isMulti = 1;
    sithNet_isServer = is_server;
    sithMulti_multiModeFlags = is_coop ? MULTIMODEFLAG_COOP : 0;
    sithPlayer_g_pLocalPlayerThing = local_player;

    SithCogScript script =
    {
        .numHandlers = 2,
        .aHandlers =
        {
            {SITH_MESSAGE_ACTIVATE, 1, 0},
            {message, 2, 0}
        }
    };

    sithCog cog;
    init_cog(&cog, &script, cog_flags);
    sithCog_g_pMasterCog = is_master_cog ? &cog : NULL;

    sithCog before_dispatch = cog;
    memset(&observation, 0, sizeof(observation));
    cog_flex_t result = 0.0f;
    if (extended_api)
    {
        result = sithCog_SendMessageEx(
            &cog, message, sender_type, sender_idx, SENDERTYPE_THING, 202, 303,
            1.25f, -2.5f, 3.75f, -4.0f);
    }
    else
    {
        sithCog_SendMessage(
            &cog, message, sender_type, sender_idx, SENDERTYPE_THING, 202, 303);
    }
    ++dispatch_case_count;

    CHECK(observation.execution_count == (unsigned)(expected_route == EXECUTE));
    CHECK(observation.forward_count == (unsigned)(expected_route == FORWARD));
    CHECK(cog.flags == cog_flags);

    if (expected_route == EXECUTE)
    {
        CHECK(observation.cog == &cog);
        CHECK(observation.handler_index == 1);
        CHECK(cog.senderId == 303 && cog.senderRef == sender_idx
            && cog.senderType == sender_type
            && cog.sourceIdx == 202 && cog.sourceType == SENDERTYPE_THING);
        CHECK(cog.params[0] == (extended_api ? 1.25f : 0.0f));
        CHECK(cog.params[1] == (extended_api ? -2.5f : 0.0f));
        CHECK(cog.params[2] == (extended_api ? 3.75f : 0.0f));
        CHECK(cog.params[3] == (extended_api ? -4.0f : 0.0f));
    }
    else
    {
        CHECK(memcmp(&cog, &before_dispatch, sizeof(cog)) == 0);
    }

    if (expected_route == FORWARD)
    {
        CHECK(observation.cog == &cog && observation.message == message);
        CHECK(observation.sender_type == sender_type
            && observation.sender_index == sender_idx
            && observation.source_type == SENDERTYPE_THING
            && observation.source_index == 202
            && observation.link_id == 303);
        CHECK(observation.target_net_id == sithNet_serverNetId);
        CHECK(observation.params[0] == (extended_api ? 1.25f : 0.0f));
        CHECK(observation.params[1] == (extended_api ? -2.5f : 0.0f));
        CHECK(observation.params[2] == (extended_api ? 3.75f : 0.0f));
        CHECK(observation.params[3] == (extended_api ? -4.0f : 0.0f));
    }

    if (extended_api)
    {
        CHECK(result == (expected_route == EXECUTE ? 42.25f : 0.0f));
    }
}

static void test_coop_semantics(void)
{
    SithThing local_player = {.pCog = NULL, .flags = 0, .idx = 42};

    for (int mots = 0; mots < 2; ++mots)
    {
        for (int extended_api = 0; extended_api < 2; ++extended_api)
        {
            /* Client Co-op KILLED on local player's SITH_COG_LOCAL must run. */
            run_coop_dispatch_case(
                "coop-client-killed-local-player", mots, 0, 1,
                SITH_COG_CLASS | SITH_COG_LOCAL, 0,
                SITH_MESSAGE_KILLED, SENDERTYPE_THING, 42,
                &local_player, extended_api, EXECUTE);

            /* Client Co-op KILLED on SITH_COG_LOCAL for AI/other thing drops. */
            run_coop_dispatch_case(
                "coop-client-killed-other-thing", mots, 0, 1,
                SITH_COG_CLASS | SITH_COG_LOCAL, 0,
                SITH_MESSAGE_KILLED, SENDERTYPE_THING, 99,
                &local_player, extended_api, DROP);

            /* Client Co-op KILLED with non-THING senderType drops even if idx matches. */
            run_coop_dispatch_case(
                "coop-client-killed-non-thing-sender", mots, 0, 1,
                SITH_COG_CLASS | SITH_COG_LOCAL, 0,
                SITH_MESSAGE_KILLED, 0, 42,
                &local_player, extended_api, DROP);

            /* Client Co-op KILLED on non-local level COG drops (no duplicate forward). */
            run_coop_dispatch_case(
                "coop-client-killed-nonlocal-level-cog", mots, 0, 1,
                0, 0,
                SITH_MESSAGE_KILLED, SENDERTYPE_THING, 42,
                &local_player, extended_api, DROP);

            /* Client Co-op KILLED with NULL local player drops safely. */
            run_coop_dispatch_case(
                "coop-client-killed-null-local-player", mots, 0, 1,
                SITH_COG_CLASS | SITH_COG_LOCAL, 0,
                SITH_MESSAGE_KILLED, SENDERTYPE_THING, 42,
                NULL, extended_api, DROP);

            /* Server Co-op KILLED runs for both local and non-local COGs. */
            run_coop_dispatch_case(
                "coop-server-killed-local", mots, 1, 1,
                SITH_COG_CLASS | SITH_COG_LOCAL, 0,
                SITH_MESSAGE_KILLED, SENDERTYPE_THING, 99,
                &local_player, extended_api, EXECUTE);
            run_coop_dispatch_case(
                "coop-server-killed-nonlocal", mots, 1, 1,
                0, 0,
                SITH_MESSAGE_KILLED, SENDERTYPE_THING, 99,
                &local_player, extended_api, EXECUTE);

            /* Level scripts bind local templates before the new roster exists. */
            run_coop_dispatch_case(
                "coop-client-loading", mots, 0, 1, 0, 0,
                SITH_MESSAGE_LOADING, 0, 0, &local_player, extended_api, EXECUTE);
            run_coop_dispatch_case(
                "coop-server-loading", mots, 1, 1, 0, 0,
                SITH_MESSAGE_LOADING, 0, 0, &local_player, extended_api, EXECUTE);
            run_coop_dispatch_case(
                "dm-client-loading", mots, 0, 0, 0, 0,
                SITH_MESSAGE_LOADING, 0, 0, &local_player, extended_api, FORWARD);

            /* A door or lift arrives on every machine, but only the host's own
               arrival reaches a level script. A client's copy of a local
               script still hears of its own. */
            run_coop_dispatch_case(
                "coop-client-arrived-echo", mots, 0, 1, 0, 0,
                SITH_MESSAGE_ARRIVED, SENDERTYPE_THING, 99,
                &local_player, extended_api, DROP);
            run_coop_dispatch_case(
                "coop-server-arrived", mots, 1, 1, 0, 0,
                SITH_MESSAGE_ARRIVED, SENDERTYPE_THING, 99,
                &local_player, extended_api, EXECUTE);
            run_coop_dispatch_case(
                "coop-client-arrived-local", mots, 0, 1,
                SITH_COG_CLASS | SITH_COG_LOCAL, 0,
                SITH_MESSAGE_ARRIVED, SENDERTYPE_THING, 99,
                &local_player, extended_api, EXECUTE);
            run_coop_dispatch_case(
                "dm-client-arrived", mots, 0, 0, 0, 0,
                SITH_MESSAGE_ARRIVED, SENDERTYPE_THING, 99,
                &local_player, extended_api, FORWARD);

            /* Nor does a client's copy of a lift report that somebody is in its
               way. An actor that blocks a blow sends the same message, and that
               one still reaches the host. */
            run_coop_dispatch_case(
                "coop-client-lift-blocked-echo", mots, 0, 1, 0, 0,
                SITH_MESSAGE_BLOCKED, SENDERTYPE_THING, 98,
                &local_player, extended_api, DROP);
            run_coop_dispatch_case(
                "coop-client-actor-blocks", mots, 0, 1, 0, 0,
                SITH_MESSAGE_BLOCKED, SENDERTYPE_THING, 97,
                &local_player, extended_api, FORWARD);
            run_coop_dispatch_case(
                "coop-server-lift-blocked", mots, 1, 1, 0, 0,
                SITH_MESSAGE_BLOCKED, SENDERTYPE_THING, 98,
                &local_player, extended_api, EXECUTE);
            run_coop_dispatch_case(
                "coop-client-lift-blocked-local", mots, 0, 1,
                SITH_COG_CLASS | SITH_COG_LOCAL, 0,
                SITH_MESSAGE_BLOCKED, SENDERTYPE_THING, 98,
                &local_player, extended_api, EXECUTE);
            run_coop_dispatch_case(
                "dm-client-lift-blocked", mots, 0, 0, 0, 0,
                SITH_MESSAGE_BLOCKED, SENDERTYPE_THING, 98,
                &local_player, extended_api, FORWARD);

            /* Deathmatch client KILLED keeps original locality routing. */
            run_coop_dispatch_case(
                "dm-client-killed-local-other", mots, 0, 0,
                SITH_COG_CLASS | SITH_COG_LOCAL, 0,
                SITH_MESSAGE_KILLED, SENDERTYPE_THING, 99,
                &local_player, extended_api, EXECUTE);
            run_coop_dispatch_case(
                "dm-client-killed-nonlocal", mots, 0, 0,
                0, 0,
                SITH_MESSAGE_KILLED, SENDERTYPE_THING, 99,
                &local_player, extended_api, FORWARD);

            /* Co-op USER0 on master COG uses normal routing (no legacy param3=1234 broadcast). */
            run_coop_dispatch_case(
                "coop-server-master-user0", mots, 1, 1,
                0, 1,
                SITH_MESSAGE_USER0, SENDERTYPE_THING, 42,
                &local_player, extended_api, EXECUTE);
            run_coop_dispatch_case(
                "coop-client-master-user0", mots, 0, 1,
                0, 1,
                SITH_MESSAGE_USER0, SENDERTYPE_THING, 42,
                &local_player, extended_api, FORWARD);
        }
    }
}

static void test_campaign_spawn(void)
{
    current_case = "MotS co-op player class initialization";
    const int messages[] = { SITH_MESSAGE_STARTUP, SITH_MESSAGE_NEWPLAYER, SITH_MESSAGE_KILLED };
    SithCogScript custom = {0};
    sithCog actors[] = { {.pScript = &kyle}, {.pScript = &mara}, {.pScript = &custom} };
    SithThing player = { .idx = 10 };
    sithPlayer_g_pLocalPlayerThing = &player;
    sithCog_g_pMasterCog = NULL;
    for (int active = 0; active < 3; ++active) {
        player.pCog = &actors[active];
        for (int role = 0; role < 2; ++role)
        for (int msg = 0; msg < 3; ++msg)
        for (int who = 0; who < 3; ++who) {
            current_message = messages[msg];
            sithCog* cog = &actors[who];
            cog->pScript->numHandlers = 1;
            cog->pScript->aHandlers[0].trigId = cog->trigId = current_message;
            cog->flags = SITH_COG_CLASS | SITH_COG_LOCAL;
            const int campaign = active < 2 && who < 2 && msg < 2;
            sithNet_isMulti = Main_bMotsCompat = 1;
            sithNet_isServer = role;
            sithMulti_multiModeFlags = MULTIMODEFLAG_COOP;
            memset(&observation, 0, sizeof(observation));
            sithCog_SendMessageEx(cog, current_message, SENDERTYPE_THING, player.idx,
                                  SENDERTYPE_THING, player.idx, 0, 0, 0, 0, 0);
            CHECK(observation.execution_count == (unsigned)(!campaign || active == who));
            CHECK(!observation.forward_count);
            memset(&observation, 0, sizeof(observation));
            sithCog_SendMessage(cog, current_message, SENDERTYPE_THING, player.idx,
                                SENDERTYPE_THING, player.idx, 0);
            CHECK(observation.execution_count == (unsigned)(!campaign || active == who));
            CHECK(!observation.forward_count);
            sithCogFunction_IsMulti(cog);
            CHECK(multi_value == !campaign);

            cog->flags = SITH_COG_LOCAL;
            sithCogFunction_IsMulti(cog);
            CHECK(multi_value == 1);
            cog->flags |= SITH_COG_CLASS;
            Main_bMotsCompat = 0;
            sithCogFunction_IsMulti(cog);
            CHECK(multi_value == 1);
            Main_bMotsCompat = 1;
            sithMulti_multiModeFlags = 0;
            sithCogFunction_IsMulti(cog);
            CHECK(multi_value == 1);
            sithNet_isMulti = 0;
            sithCogFunction_IsMulti(cog);
            CHECK(multi_value == 0);
        }
    }
    sithPlayer_g_pLocalPlayerThing = NULL;
    current_case = "what a MotS level hands its hero on a timer, a co-op client's game hands its own player";
    sithNet_isMulti = Main_bMotsCompat = 1;
    sithNet_isServer = 0;
    sithMulti_multiModeFlags = MULTIMODEFLAG_COOP;
    SithCogScript other = {0};
    SithCogScript* const scripts[] = {&prison, &kylesFirst, &marasFirst, &other};
    for (int which = 0; which < 4; ++which)
    for (int timer = 7; timer < 10; ++timer) {
        const int own = which == 2 ? timer == 8 : which < 2; /* Mara's first level has a second timer, for a goal */
        scripts[which]->numHandlers = 1;
        scripts[which]->aHandlers[0].trigId = SITH_MESSAGE_TIMER;
        sithCog master = { .pScript = scripts[which] };
        sithCog_g_pMasterCog = &master;
        memset(&observation, 0, sizeof(observation));
        sithCog_SendMessage(&master, SITH_MESSAGE_TIMER, 0, 0, 0, 0, timer);
        CHECK(observation.execution_count == (unsigned)own && !observation.forward_count);
        CHECK(!sithCog_IsCoopLoadoutTimer(&master, SITH_MESSAGE_PULSE, timer));
        sithNet_isServer = 1;
        CHECK(!sithCog_IsCoopLoadoutTimer(&master, SITH_MESSAGE_TIMER, timer));
        sithNet_isServer = 0;
        sithCog_g_pMasterCog = NULL;
        CHECK(!sithCog_IsCoopLoadoutTimer(&master, SITH_MESSAGE_TIMER, timer));
    }
    current_case = "the Force well counts as in single player in a MotS campaign alone";
    sithCog well = { .pScript = &forceWell }, power = { .pScript = &other };
    for (int coop = 0; coop < 2; ++coop)
    for (int mots = 0; mots < 2; ++mots) {
        sithMulti_multiModeFlags = coop ? MULTIMODEFLAG_COOP : 0;
        Main_bMotsCompat = mots;
        sithCogFunction_IsMulti(&well);
        CHECK(multi_value == !(coop && mots));
        sithCogFunction_IsMulti(&power);
        CHECK(multi_value == 1);
    }
    current_case = "in the shafts of the escort ship everyone's own script minds his own weight";
    SithThing self = { .idx = 10 };
    sithPlayer_g_pLocalPlayerThing = &self;
    Main_bMotsCompat = 1;
    for (int coop = 0; coop < 2; ++coop)
    for (int role = 0; role < 2; ++role)
    for (int which = 0; which < 2; ++which)
    for (int thing = 10; thing < 12; ++thing)
    for (int msg = 0; msg < 2; ++msg)
    for (int extended = 0; extended < 2; ++extended) {
        const int message = msg ? SITH_MESSAGE_ENTERED : SITH_MESSAGE_CROSSED;
        SithCogScript* script = which ? &other : &shaft;
        script->numHandlers = 1;
        script->aHandlers[0].trigId = message;
        sithCog line = { .pScript = script };
        sithMulti_multiModeFlags = coop ? MULTIMODEFLAG_COOP : 0;
        sithNet_isServer = role;
        const int own = coop && !which && !msg;
        memset(&observation, 0, sizeof(observation));
        if (extended)
            sithCog_SendMessageEx(&line, message, SENDERTYPE_SURFACE, 3, SENDERTYPE_THING, thing, 0, 0, 0, 0, 0);
        else
            sithCog_SendMessage(&line, message, SENDERTYPE_SURFACE, 3, SENDERTYPE_THING, thing, 0);
        CHECK(observation.execution_count == (unsigned)(own ? thing == self.idx : role));
        CHECK(observation.forward_count == (unsigned)(own ? 0 : !role));
    }
    current_case = "a script that hurts the player hurts the one who set it off";
    SithThing things[4] = {0};
    for (int i = 0; i < 4; ++i) { things[i].idx = i; things[i].type = i < 3 ? SITH_THING_PLAYER : SITH_THING_ACTOR; }
    SithThing* const levelThings = level.aThings; const int levelCount = level.numThings;
    level.aThings = things; level.numThings = 3;
    sithPlayer_g_pLocalPlayerThing = &things[0];
    const int SETS_OFF[] = { SITH_MESSAGE_TOUCHED, SITH_MESSAGE_CROSSED, SITH_MESSAGE_ENTERED, SITH_MESSAGE_PULSE, SITH_MESSAGE_TIMER, SITH_MESSAGE_DAMAGED };
    for (int coop = 0; coop < 2; ++coop)
    for (int role = 0; role < 2; ++role)
    for (int local = 0; local < 2; ++local)
    for (int msg = 0; msg < 6; ++msg)
    for (int who = -1; who < 5; ++who)
    for (int victim = 0; victim < 4; ++victim) {
        sithCog fan = { .pScript = &other, .flags = local ? SITH_COG_LOCAL : 0, .trigId = SETS_OFF[msg], .sourceType = SENDERTYPE_THING, .sourceIdx = who };
        sithMulti_multiModeFlags = coop ? MULTIMODEFLAG_COOP : 0;
        sithNet_isServer = role;
        const int moves = coop && role && !local && msg < 3 && victim == 0 && (who == 1 || who == 2);
        CHECK(sithCog_CoopVictim(&fan, &things[victim]) == &things[moves ? who : victim]);
        fan.sourceType = SENDERTYPE_SURFACE;
        CHECK(sithCog_CoopVictim(&fan, &things[victim]) == &things[victim]);
        CHECK(sithCog_CoopVictim(NULL, &things[victim]) == &things[victim]);
        CHECK(sithCog_CoopVictim(&fan, NULL) == NULL);
    }
    level.aThings = levelThings; level.numThings = levelCount;
    sithPlayer_g_pLocalPlayerThing = NULL;
}

int main(void)
{
    test_matrix();
    test_null_inputs();
    test_coop_semantics();
    test_campaign_spawn();
    printf(
        "PASS assertions=%u binding_cases=%u dispatch_cases=%u\n",
        assertion_count, binding_case_count, dispatch_case_count);
    puts("Production case and both complete production message-dispatch bodies; "
        "stubbed loader, executor and network transport. No game execution.");
    return 0;
}
