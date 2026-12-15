/* BrainStore integration: frozen edge-model prior for route search plus
 * opt-in BOT_DECISION telemetry for the offline decision ledger.
 * Included after jkBotBehavior.inc; uses only bot state (no nav state -
 * callers in Navigation/Combat pass objective and air context across). */
#define JK_BOT_BRAIN_PLANNER_PRIOR 1

static struct {
    jkBotBrainEdgeModel edge;
    int trace;
    unsigned seq;
    int lastGoal;
} botBrain;

static long long Bot_BrainMilli(flex_t value)
{
    return llround((double)value * 1000.0);
}

static void Bot_BrainConfigure(void)
{
    memset(&botBrain, 0, sizeof(botBrain));
    botBrain.lastGoal = -1;
    const char *trace = getenv("JK_BOT_TRACE_DECISIONS");
    botBrain.trace = trace && !strcmp(trace, "1");
    const char *path = getenv("JK_BOT_EDGE_MODEL");
    const char *expected = getenv("JK_BOT_EDGE_MODEL_SHA256");
    if (!path) path = getenv("ADJOIN_EDGE_MODEL");
    if (!expected) expected = getenv("ADJOIN_EDGE_MODEL_SHA256");
    if (!path || !expected) return;
    FILE *file = fopen(path, "rb");
    if (!file) return;
    char text[8192];
    size_t count = fread(text, 1, sizeof(text) - 1, file);
    int complete = !ferror(file) && feof(file) && !memchr(text, 0, count);
    fclose(file);
    if (!complete) return;
    text[count] = '\0';
    if (jkBotBrain_ParseEdgeModel(text, count, expected, &botBrain.edge) &&
        botBrain.trace) {
        fprintf(stderr, "BOT_BRAIN_MODEL name=%s sha256=%s status=loaded\n",
                bot.name, botBrain.edge.digest);
        fflush(stderr);
    }
}

static void Bot_BrainOnJoined(void)
{
    botBrain.seq = 0;
    botBrain.lastGoal = -1;
}

/* Predicted-failure surcharge in graph cost units, capped so a prior can
 * reorder legal routes but never create or forbid one. Zero when no
 * verified artifact is configured (shipped behavior). */
static flex_t Bot_BrainEdgePrior(int from, int to, int mode, flex_t baseCost)
{
    if (!botBrain.edge.loaded || from < 0 || to < 0 ||
        from >= bot.nNodes || to >= bot.nNodes) return 0;
    const BotNode *a = &bot.nodes[from], *b = &bot.nodes[to];
    flex_t dz = b->pos.z - a->pos.z;
    float features[JKBOT_BRAIN_EDGE_FEATURES] = {
        Bot_Distance(a->pos, b->pos), dz, fabsf(dz), (flex_t)mode,
        (a->sector && (a->sector->flags & SITH_SECTOR_UNDERWATER)) ? 1.0f : 0.0f,
        (b->sector && (b->sector->flags & SITH_SECTOR_UNDERWATER)) ? 1.0f : 0.0f,
        b->item >= 0 ? 1.0f : 0.0f, baseCost,
        (flex_t)a->nEdges, (flex_t)b->nEdges};
    return (1.0f - jkBotBrain_EdgeSuccess(&botBrain.edge, features)) * 4.0f;
}

static void Bot_BrainGoal(SithThing *self, int goal, flex_t graphDistance, int objective)
{
    if (!botBrain.trace || goal < 0 || goal >= bot.nNodes || goal == botBrain.lastGoal) return;
    botBrain.lastGoal = goal;
    fprintf(stderr, "BOT_DECISION name=%s t=%.3f seq=%u kind=goal choice=%d item=%d "
        "graph_dist_milli=%lld health_milli=%lld shields_milli=%lld mana_milli=%lld "
        "weapon=%d target=%d objective=%d\n",
        bot.name, (double)bot.now, ++botBrain.seq, goal, bot.nodes[goal].item,
        Bot_BrainMilli(graphDistance), Bot_BrainMilli(self->actorParams.health),
        Bot_BrainMilli(sithInventory_GetInventory(self, SITHBIN_SHIELDS)),
        Bot_BrainMilli(sithInventory_GetInventory(self, SITHBIN_FORCEMANA)),
        sithInventory_GetCurrentWeapon(self), bot.targetSlot, objective);
    fflush(stderr);
}

static void Bot_BrainWeapon(SithThing *self, int current, int chosen, flex_t score,
                             flex_t distance, int los, int air, const char *why)
{
    if (!botBrain.trace) return;
    fprintf(stderr, "BOT_DECISION name=%s t=%.3f seq=%u kind=weapon choice=%d from=%d "
        "score_milli=%lld dist_milli=%lld los=%d air=%d health_milli=%lld "
        "shields_milli=%lld mana_milli=%lld target=%d why=%s\n",
        bot.name, (double)bot.now, ++botBrain.seq, chosen, current,
        Bot_BrainMilli(score), Bot_BrainMilli(distance), !!los, !!air,
        Bot_BrainMilli(self->actorParams.health),
        Bot_BrainMilli(sithInventory_GetInventory(self, SITHBIN_SHIELDS)),
        Bot_BrainMilli(sithInventory_GetInventory(self, SITHBIN_FORCEMANA)),
        bot.targetSlot, why && *why ? why : "score");
    fflush(stderr);
}

static void Bot_BrainForce(SithThing *self, int bin, flex_t holdSeconds, int targetSlot)
{
    if (!botBrain.trace) return;
    fprintf(stderr, "BOT_DECISION name=%s t=%.3f seq=%u kind=force choice=%d "
        "level_milli=%lld mana_milli=%lld hold_milli=%lld health_milli=%lld "
        "shields_milli=%lld target=%d weapon=%d\n",
        bot.name, (double)bot.now, ++botBrain.seq, bin,
        Bot_BrainMilli(sithInventory_GetInventory(self, bin)),
        Bot_BrainMilli(sithInventory_GetInventory(self, SITHBIN_FORCEMANA)),
        Bot_BrainMilli(holdSeconds), Bot_BrainMilli(self->actorParams.health),
        Bot_BrainMilli(sithInventory_GetInventory(self, SITHBIN_SHIELDS)),
        targetSlot, sithInventory_GetCurrentWeapon(self));
    fflush(stderr);
}
