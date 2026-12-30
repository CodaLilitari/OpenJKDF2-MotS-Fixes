/* SPDX-License-Identifier: AGPL-3.0-only */
#include "ojIndyVector.h"
#include <sith/Cog/sithCog.h>
#include <sith/Cog/sithCogParse.h>

_Static_assert(sizeof(rdVector3) == 3 * sizeof(uint32_t), "Indy vector operand size");
_Static_assert(SITHCOG_GLOBALSYMBOLSTARTID <= 65536u, "local symbol index size");

static inline int ojVector_FindLocal(const void *table, const char *name)
{
    const SithCogSymbol *sym = sithCogParse_GetSymbol(table, name);
    if (!sym || sym->id >= SITHCOG_GLOBALSYMBOLSTARTID ||
        (sym->value.type != SITHCOG_VALUE_INT && sym->value.type != SITHCOG_VALUE_FLOAT))
        return -1;
    return (int)sym->id;
}

static inline bool ojVector_ReadLocal(const void *table, unsigned id, float *value)
{
    if (id >= SITHCOG_GLOBALSYMBOLSTARTID) return false;
    const SithCogSymbol *sym = sithCogParse_GetSymbolByID(table, id);
    if (!sym) return false;
    if (sym->value.type == SITHCOG_VALUE_FLOAT) *value = sym->value.val.floatValue;
    else if (sym->value.type == SITHCOG_VALUE_INT) *value = (float)sym->value.val.intValue;
    else return false;
    return true;
}
