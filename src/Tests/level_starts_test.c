// The normal host and guest paths both consult these. Keep this fixture
// identical between the desktop and browser builds.
#include "Dss/sithMulti.h"
#include "Dss/sithDSSThing.h"
#include "World/sithThing.h"
#include "Gameplay/sithPlayer.h"
#include "Engine/sithCollision.h"
#include "Primitives/rdVector.h"
#include "jk.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static SithWorld level;
static SithThing starts[JKPLAYER_NUM_INFOS];
SithWorld* sithWorld_g_pCurrentWorld = &level;
SithPlayer jkPlayer_playerInfos[JKPLAYER_NUM_INFOS];
uint32_t jkPlayer_maxPlayers = 4;

int sithNet_MultiModeFlags;
const rdVector3 rdroid_zeroVector3 = {0};
static SithSector room;
static unsigned sent, positions;
static int campaign;
static flex_t roll;

int sithMulti_IsCoop(void) { return campaign; }
flex_t _frand(void) { return roll; }
int rdVector_IsZero3(const rdVector3* v) { return !(v->x || v->y || v->z); }
SithCollision* sithCollision_PopStack(void) { return NULL; }
void sithCollision_DecreaseStackLevel(void) {}
flex_t sithCollision_SearchForCollisions(SithSector* sector, SithThing* thing, const rdVector3* pos,
                                         const rdVector3* norm, flex_t dist, flex_t radius, int flags)
{
    assert(sector == &room);
    return 0;
}
void sithDSSThing_Attachment(SithThing* p, int to, int output, int flags)
{
    assert(to == 15 && output == 1 && flags == 1);
    assert(p->attachedThing == &starts[0]);
    assert(!(sent & (1u << (p - starts))));
    sent |= 1u << (p - starts);
}

void sithDSSThing_Pos(SithThing* p, int to, int flags)
{
    unsigned bit = 1u << (p - starts);
    assert(to == 15 && flags == 1 && (sent & bit) && !(positions & bit));
    positions |= bit;
}

#include "starts.inc"

int main(void)
{
    level.aThings = starts;
    level.numThings = 7; // highest index
    level.numStartsBeforeSharing = JKPLAYER_NUM_INFOS;
    for (unsigned i = 0; i < JKPLAYER_NUM_INFOS; ++i)
    {
        jkPlayer_playerInfos[i].pInSector = &room;
        starts[i].actorParams.pPlayer = &jkPlayer_playerInfos[i];
        starts[i].type = SITH_THING_PLAYER;
        starts[i].attach_flags = SITH_ATTACH_THINGFACE;
        starts[i].attachedThing = &starts[0];
    }

    // All original starts count, even in a small room. Never wrap a
    // valid choice after a gap back onto a forbidden or missing start.
    jkPlayer_playerInfos[2].pInSector = NULL;
    jkPlayer_playerInfos[0].respawnMask = ~(1u << 31);
    assert(sithMulti_GetSpawnIdx(starts) == 31);
    jkPlayer_playerInfos[0].respawnMask = ~((1u << 2) | (1u << 8) | (1u << 31));
    roll = 0;
    assert(sithMulti_GetSpawnIdx(starts) == 8);
    roll = 0.99f;
    assert(sithMulti_GetSpawnIdx(starts) == 31);
    level.numStartsBeforeSharing = 12;
    jkPlayer_playerInfos[0].respawnMask = ~((1u << 31) | (1u << 8));
    assert(sithMulti_GetSpawnIdx(starts) == 8); // 31 shares a masked original
    campaign = 1;
    assert(sithMulti_GetSpawnIdx(starts) == 0);

    // The idle walkplayers on Nar Shaddaa ride the platform too. Live
    // players, including a temporarily disabled one, own their positions.
    starts[0].type = SITH_THING_COG;
    starts[0].attach_flags = 0;
    starts[1].flags = starts[2].flags = starts[3].flags = SITH_TF_DISABLED;
    jkPlayer_playerInfos[1].flags = 1;
    jkPlayer_playerInfos[2].flags = 2;
    starts[3].actorParams.pPlayer = NULL;
    starts[3].moveType = SITH_MT_PHYSICS;
    starts[4].type = SITH_THING_EXPLOSION;
    starts[5].flags = SITH_TF_DISABLED;
    starts[5].attachedThing = NULL;
    starts[6].flags = 0;
    starts[7].type = SITH_THING_ITEM;
    starts[7].moveType = SITH_MT_PHYSICS;
    sithMulti_CoopSyncAttachments(15);
    assert(sent == ((1u << 2) | (1u << 3) | (1u << 7)));
    assert(positions == ((1u << 3) | (1u << 7)));
    puts("PASS walkplayer attachments, active players, holes, shared starts and high respawn bits");
    return 0;
}
