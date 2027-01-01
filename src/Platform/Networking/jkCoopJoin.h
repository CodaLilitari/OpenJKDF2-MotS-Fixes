#ifndef OPENJKDF2_COOP_JOIN_H
#define OPENJKDF2_COOP_JOIN_H

#include "Gameplay/jkCoop.h"

// Both games use the same protocol. Loading the other campaign or guessing
// difficulty changes static thing indices before the first sync can arrive.
static inline int jkCoop_CanJoin(const jkCoopSessionConfig* cfg, int isMots)
{
    return cfg && cfg->protocolVersion == JK_COOP_PROTOCOL_VERSION
        && cfg->difficulty <= 2 && !cfg->reserved
        && !!(cfg->metaFlags & JK_COOP_METAFLAG_MOTS) == !!isMots;
}

#endif
