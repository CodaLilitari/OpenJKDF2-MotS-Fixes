/* Real input registry and player profile codec with no game files or hardware. */
#include "types.h"
#include "Gameplay/sithInventoryKeybinds.h"
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define SITH_ASSERTREL assert
#define _atoi atoi
#define _atof atof
#define _memset memset
#define _strcmp strcmp
#define _sscanf sscanf
#define _strtok strtok
#define _strchr strchr
#define _strncpy strncpy

int32_t Main_bMotsCompat;
static int g_debugmodeFlags;
static int sithControl_inputFuncToControlType[INPUT_FUNC_MAX];
static stdControlKeyInfo sithControl_aInputFuncToKeyinfo[INPUT_FUNC_MAX];
static StdConffileEntry stdConffile_g_entry;
static char stdConffile_g_aLine[256];
static unsigned int sithWeapon_controlOptions;
static SithInventoryType sithInventory_g_aTypes[SITHBIN_NUMBINS];
static SithControlBinding sithInventory_powerKeybinds[SITHINVENTORY_NUM_POWERKEYBINDS];
static FILE *profile;

static int stdConffile_Printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int result = vfprintf(profile, fmt, ap);
    va_end(ap);
    return result > 0;
}
static int stdConffile_WriteLine(const char *line) { return fputs(line, profile) >= 0; }
static int stdConffile_ReadLine(void)
{
    return fgets(stdConffile_g_aLine, sizeof(stdConffile_g_aLine), profile) != NULL;
}
static void stdControl_Reset(void) {}
static stdControlKeyInfoEntry *sithControl_BindAxis(int id, int axis, uint32_t flags)
{
    (void)id;
    (void)axis;
    (void)flags;
    return NULL;
}

#include "roleplay_bindings.inc"

// Verify both menu filters and disk round trips, including the high function IDs.
static int seenActions;
static int performanceRow(int32_t id, const char *name, uint32_t type, int32_t index,
                          uint32_t key, int32_t flags, stdControlKeyInfoEntry *entry, Darray *unused)
{
    (void)unused;
    (void)key;
    if (id == INPUT_FUNC_RP_TAUNT || id == INPUT_FUNC_RP_FLOURISH) {
        assert(!strcmp(name, id == INPUT_FUNC_RP_TAUNT ? "RP_TAUNT" : "RP_FLOURISH"));
        assert(type == 5 && flags == INPUT_MAPPING_FLAG_DXKEY && index < 0 && !entry);
        seenActions |= id == INPUT_FUNC_RP_TAUNT ? 1 : 2;
    }
    return 1;
}

static void checkPerformanceBindings(void)
{
    assert(INPUT_FUNC_RP_TAUNT == 76 && INPUT_FUNC_RP_FLOURISH == 77 && INPUT_FUNC_MAX > 77);
    for (Main_bMotsCompat = 0; Main_bMotsCompat <= 1; ++Main_bMotsCompat) {
        for (int keyboard = 0; keyboard <= 1; ++keyboard) {
            memset(sithControl_aInputFuncToKeyinfo, 0, sizeof(sithControl_aInputFuncToKeyinfo));
            sithControl_RegisterKeyboardBindings();
            sithControl_RegisterMouseBindings();
            assert(!sithControl_aInputFuncToKeyinfo[INPUT_FUNC_RP_TAUNT].numEntries);
            assert(!sithControl_aInputFuncToKeyinfo[INPUT_FUNC_RP_FLOURISH].numEntries);
            seenActions = 0;
            sithControl_EnumBindings(performanceRow, keyboard, 0, !keyboard, NULL);
            assert(seenActions == 3);
        }
        memset(sithControl_aInputFuncToKeyinfo, 0, sizeof(sithControl_aInputFuncToKeyinfo));
        assert(sithControl_BindControl(INPUT_FUNC_RP_TAUNT, DIK_U, 0));
        assert(sithControl_BindControl(INPUT_FUNC_RP_FLOURISH, KEY_MOUSE_B4, 0));
        profile = tmpfile();
        assert(profile && sithControl_WriteConf());
        rewind(profile);
        memset(sithControl_aInputFuncToKeyinfo, 0, sizeof(sithControl_aInputFuncToKeyinfo));
        assert(sithControl_ReadConf());
        fclose(profile);
        assert(sithControl_aInputFuncToKeyinfo[76].numEntries == 1);
        assert(sithControl_aInputFuncToKeyinfo[76].aEntries[0].dxKeyNum == DIK_U);
        assert(sithControl_aInputFuncToKeyinfo[77].numEntries == 1);
        assert(sithControl_aInputFuncToKeyinfo[77].aEntries[0].dxKeyNum == KEY_MOUSE_B4);
    }
    Main_bMotsCompat = 0;
    puts("Taunt/Flourish keyboard and mouse menus, unbound defaults, and profile reload passed.");
}

#ifdef QOL_IMPROVEMENTS
static void checkStrafeBindings(void)
{
    stdControlKeyInfo *slide = &sithControl_aInputFuncToKeyinfo[INPUT_FUNC_SLIDE];
    for (int source = 0; source <= 1; ++source) {
        Main_bMotsCompat = source;
        memset(sithControl_aInputFuncToKeyinfo, 0, sizeof(sithControl_aInputFuncToKeyinfo));
        // A custom key must survive a game switch and the return trip.
        assert(sithControl_BindControl(INPUT_FUNC_SLIDE, DIK_U, INPUT_MAPPING_FLAG_AXIS_REVERSED));
        for (int pass = 0; pass < 3; ++pass) {
            profile = tmpfile();
            assert(profile && sithControl_WriteConf());
            rewind(profile);
            Main_bMotsCompat = pass == 1 ? !source : source;
            assert(sithControl_ReadConf());
            fclose(profile);
            assert(slide->numEntries == 1 && slide->aEntries[0].dxKeyNum == DIK_U);
            int expected = INPUT_MAPPING_FLAG_DXKEY;
            if (Main_bMotsCompat == source)
                expected |= INPUT_MAPPING_FLAG_AXIS_REVERSED;
            assert(slide->aEntries[0].flags == expected);
        }
        // Untagged partial bindings give us no evidence of a game switch.
        profile = tmpfile();
        assert(profile);
        fprintf(profile, "flags=0\nbind %d %d 0x%x\nend.\n", INPUT_FUNC_SLIDE, DIK_A,
                INPUT_MAPPING_FLAG_DXKEY);
        rewind(profile);
        assert(sithControl_ReadConf());
        fclose(profile);
        assert(slide->numEntries == 1 && slide->aEntries[0].dxKeyNum == DIK_A);
        assert(slide->aEntries[0].flags == INPUT_MAPPING_FLAG_DXKEY);
    }
    Main_bMotsCompat = 0;
    puts("Cross-game strafe bindings and untagged partial bindings passed.");
}
#endif

// The mod supplies the actions. Switching to a smaller table must also
// retire held keys and leave USELASTSELECTED and the RP actions alone.
static void checkInventoryBindings(void)
{
    const int counts[] = {20, 26, 32, 35, 17, 0};
    for (int mots = 0; mots <= 1; ++mots) {
        Main_bMotsCompat = mots;
        for (size_t n = 0; n < sizeof(counts) / sizeof(counts[0]); ++n) {
            memset(sithInventory_g_aTypes, 0, sizeof(sithInventory_g_aTypes));
            memset(sithControl_inputFuncToControlType, 0, sizeof(sithControl_inputFuncToControlType));
            for (int i = 0; i < counts[n]; ++i)
                sithInventory_g_aTypes[3*i + 1].flags = 0x101;
            for (int i = 0; i < 32; ++i)
                sithInventory_powerKeybinds[i].idk = 1;

            int count = counts[n] > 32 ? 32 : counts[n];
            assert(sithInventory_KeybindInit() == count);
            for (int i = 0; i < 32; ++i) {
                SithControlBinding *slot = &sithInventory_powerKeybinds[i];
                assert(slot->enabled == (i < count) && !slot->idk);
                assert(!!sithControl_inputFuncToControlType[INPUT_FUNC_ACTIVATE0 + i] == (i < count));
                if (i < count)
                    assert(slot->binding == 3*i + 1);
            }
            assert(!sithInventory_powerKeybinds[32].enabled);
            for (int i = INPUT_FUNC_ACTIVATE31 + 1; i < INPUT_FUNC_MAX; ++i)
                assert(!sithControl_inputFuncToControlType[i]);
        }
    }
    assert(sithInventory_GetPowerKeybindCountForSerializedVersion(0x7D0) == 20);
    assert(sithInventory_GetPowerKeybindCountForSerializedVersion(0x7D6) == 32);
    puts("JK and MotS inventory hotkeys and serialized widths passed.");
}

int main(void)
{
    sithControl_RegisterControlFunctions();
    assert(!sithControl_inputFuncToControlType[75]); // Browser duel slot stays reserved
    checkPerformanceBindings();
    checkInventoryBindings();
    sithControl_RegisterControlFunctions();
#ifdef QOL_IMPROVEMENTS
    checkStrafeBindings();
#endif
    return 0;
}
