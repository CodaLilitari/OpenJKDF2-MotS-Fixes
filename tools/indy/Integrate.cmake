# SPDX-License-Identifier: AGPL-3.0-only
# CMAKE_PROJECT_OpenJones3D_INCLUDE for the pinned Jones3DEX source tree.
# Attach the OpenJedaii game hooks in the build directory only. Upstream
# sources, build options, runtime guards, UI data and licenses stay intact.
if(CMAKE_VERSION VERSION_LESS 3.20)
    message(FATAL_ERROR "The OpenJedaii Indy integration requires CMake 3.20 or newer")
endif()
include_guard(GLOBAL)

# A source archive has no Git metadata. The translation unit checks
# below are required for both archives and checkouts.
if(EXISTS "${CMAKE_SOURCE_DIR}/.git")
    find_program(OJ_INDY_GIT git REQUIRED)
    execute_process(COMMAND "${OJ_INDY_GIT}" --no-optional-locks rev-parse --verify HEAD
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 15
        OUTPUT_VARIABLE revision OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE status)
    if(NOT status STREQUAL "0" OR NOT revision STREQUAL "989d5546cf05f5151c3e00855424035fc039ca18")
        message(FATAL_ERROR "Use the pinned Jones3DEX revision from docs/INDY.md")
    endif()
endif()

function(oj_indy_replace target file sha kind)
    if(target STREQUAL "sith")
        set(source_dir "${CMAKE_SOURCE_DIR}/Libs/sith")
        set(preamble "")
    else()
        set(source_dir "${CMAKE_SOURCE_DIR}/Jones3D")
        set(preamble "#include \"ojIndyRuntime.h\"\n")
    endif()
    set(source "${source_dir}/${file}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
    file(READ "${source}" code)
    string(SHA256 actual "${code}")
    if(NOT actual STREQUAL sha)
        message(FATAL_ERROR "Unexpected ${file} (${actual}). Use the exact Jones3DEX revision in docs/INDY.md.")
    endif()

    if(kind STREQUAL "game")
        string(REPLACE "switch ( JonesMain_state.startMode )"
            "if ( ojIndy_StartLevel() ) { JonesMain_state.startMode = JONES_STARTMODE_STARTGAME; bPlayIntro = false; }\n    else if ( ojIndy_LoadSave() ) JonesMain_state.startMode = JONES_STARTMODE_LOADGAME;\n    switch ( JonesMain_state.startMode )"
            code "${code}")
        string(REPLACE "sscanf_s(lpCmdLine, \"%\" J3D_SCN_SIZE, &JonesMain_curLevelNum);"
            "if ( ojIndy_StartLevel() ) JonesMain_curLevelNum = ojIndy_StartLevel();\n            else sscanf_s(lpCmdLine, \"%\" J3D_SCN_SIZE, &JonesMain_curLevelNum);"
            code "${code}")
        # Startup reads the NDS level twice. Reject a mismatch before
        # opening the saved world with an unrelated editor override.
        string(REPLACE "        JonesMain_Restore(JonesMain_aNdsFilename);"
            "        if ( JonesMain_Restore(JonesMain_aNdsFilename) || !ojIndy_CheckSaveLevel(JonesMain_state.aCurLevelFilename) ) return 1;"
            code "${code}")
        string(REPLACE "sithGamesave_NotifyRestored(JonesMain_aNdsFilename);"
            "sithGamesave_NotifyRestored(ojIndy_SaveName(JonesMain_aNdsFilename));" code "${code}")
        string(REPLACE "streq(pNdsFilename, aQSaveFilename)"
            "streq(ojIndy_SaveName(pNdsFilename), aQSaveFilename)" code "${code}")
        # F8 restores after the update and draws the saved state on that
        # same frame. A direct load arrives before the update. Draw it first,
        # too, or sithTime_Advance invents a 1 ms tick at zero elapsed time.
        # The separate fixed-tick branch already starts with zero ticks.
        string(REPLACE "        else\n        {\n            sithUpdate();\n        }"
            "        else if ( JonesMain_frameCount != 0 || !ojIndy_LoadSave() )\n        {\n            sithUpdate();\n        }"
            code "${code}")
        string(REPLACE "!bDeferGamesave && JonesMain_ProcessGamesaveState()"
            "!bDeferGamesave && !ojIndy_DeferStartSave() && JonesMain_ProcessGamesaveState()"
            code "${code}")
        string(REPLACE "JonesHudIcons_Update();" "int ojSceneDrawn = 0;\n        JonesHudIcons_Update();" code "${code}")
        string(REPLACE "            sithDrawScene();" "            sithDrawScene();\n            ojSceneDrawn = 1;" code "${code}")
        string(REPLACE "JonesMain_PrintFramerate();\n        stdDisplay_Update();"
            "JonesMain_PrintFramerate();\n        int ojPresentResult = stdDisplay_Update();\n        if ( !ojIndy_AfterPresent(JonesMain_frameCount, ojSceneDrawn, ojPresentResult) ) return -1;"
            code "${code}")
    elseif(kind STREQUAL "cog-links")
        # The static world has its own loop. Observe only the requested range
        # in the mission world. Leave the original linker call in place.
        set(preamble "#include \"ojIndyRuntime.h\"\n")
        set(loop "    for ( size_t cogNum = 0; cogNum < pWorld->numCogs; ++cogNum )")
        string(REPLACE "${loop}"
            "    size_t ojFirst, ojEnd;\n    ojIndy_CogRange(pWorld->numCogs, &ojFirst, &ojEnd);\n${loop}" code "${code}")
        string(REPLACE "        size_t cogRefNum = 0;"
            "        const int ojWatch = cogNum >= ojFirst && cogNum < ojEnd;\n        size_t cogRefNum = 0;" code "${code}")
        string(REPLACE "                sithCog_LinkCog(pWorld, pCog, pRef, pSymbol);"
[=[                const size_t prior = ojWatch ? numThingLinks + numSurfLinks + numSectorLinks : 0;
                sithCog_LinkCog(pWorld, pCog, pRef, pSymbol);
                if ( ojWatch )
                    ojIndy_CogRef(cogNum, cogRefNum - 1, pRef, pSymbol, numThingLinks + numSurfLinks + numSectorLinks - prior);]=]
            code "${code}")
        set(before_load "\n        sithCog_SendMessage(pCog, SITHCOG_MSG_LOADING,")
        string(REPLACE "${before_load}"
            "\n        if ( ojWatch ) ojIndy_CogDone(cogNum, pCog, cogRefNum);${before_load}" code "${code}")
        # Slot numbers and even addresses can be reused after a level change.
        set(close "void sithCog_Close(void)\n{")
        string(REPLACE "${close}" "${close}\n    ojIndy_CogStop();" code "${code}")
        set(free_cogs "void J3DAPI sithCog_FreeWorldCogs(SithWorld* pWorld)\n{")
        string(REPLACE "${free_cogs}" "${free_cogs}\n    if ( pWorld == sithWorld_g_pCurrentWorld ) ojIndy_CogStop();"
            code "${code}")
        foreach(hook IN ITEMS CogRange CogRef CogDone CogStop)
            string(FIND "${code}" "ojIndy_${hook}(" pos)
            if(pos LESS 0)
                message(FATAL_ERROR "Missing Indy COG hook ${hook}")
            endif()
        endforeach()
    elseif(kind STREQUAL "vec-parse")
        set(preamble "#include \"ojIndyVector.inc\"\n")
        string(REPLACE [=[    rdVector3 vec;
    sscanf_s(pString, "'%f %f %f'", &vec.x, &vec.y, &vec.z);
    yylval.vecValue = vec;]=]
            [=[    uint32_t words[3];
    if (!ojVector_Compile(pString, pCurrentSymbols, ojVector_FindLocal, words)) {
        SITHLOG_ERROR("COG %s: invalid vector literal, using zero.\n", pCurrentScript->aName);
        memset(words, 0, sizeof(words));
    }
    memcpy(&yylval.vecValue, words, sizeof(words));]=] code "${code}")
        string(REPLACE [=[pNewNode->vecValue = *pVect;]=]
            [=[memcpy(&pNewNode->vecValue, pVect, sizeof(*pVect));]=] code "${code}")
        string(REPLACE [=[rdVector_Copy3((rdVector3*)&pCurrentCode[codepos], &pNode->vecValue);]=]
            [=[memcpy(&pCurrentCode[codepos], &pNode->vecValue, sizeof(pNode->vecValue));]=] code "${code}")
    elseif(kind STREQUAL "execute")
        set(preamble "#include \"ojIndyRuntime.h\"\n")
        # After the engine accepts the handler and selects its code address.
        set(handler "    pCog->execMsgType = pScript->aHandlers[handlerNum].type;")
        string(REPLACE "${handler}" "${handler}\n    ojIndy_CogHandler(pCog);" code "${code}")
        if(NOT code MATCHES "ojIndy_CogHandler")
            message(FATAL_ERROR "Missing Indy COG handler hook")
        endif()
        if(JONES3D_QOL_IMPROVEMENTS)
            string(APPEND preamble "#include \"ojIndyVector.inc\"\n")
            string(REPLACE [=[    rdVector_Copy3(&value.val.vecValue, (const rdVector3*)&pCog->pScript->pCode[pCog->execPos]);]=]
            [=[    uint32_t words[3];
    float xyz[3];
    memcpy(words, &pCog->pScript->pCode[pCog->execPos], sizeof(words));
    if (!ojVector_Evaluate(words, pCog->pSymbolTable, ojVector_ReadLocal, xyz)) {
        SITHLOG_ERROR("COG %s: invalid vector operand, using zero.\n", pCog->aName);
        memset(xyz, 0, sizeof(xyz));
    }
    memcpy(&value.val.vecValue, xyz, sizeof(xyz));]=] code "${code}")
        endif()
    elseif(kind STREQUAL "resources")
        # Keep normal resource precedence for every other game file. A failed
        # explicit open must never fall through to another loose copy or GOB.
        string(REPLACE "tFileHandle fh = JonesFile_pHS->pFileOpen(pFilename, mode);"
            "const char* ojFile = ojIndy_LevelFile(pFilename, mode);\n    tFileHandle fh = JonesFile_pHS->pFileOpen(ojFile ? ojFile : pFilename, mode);\n    if ( ojFile && !fh ) return 0;"
            code "${code}")
        string(REPLACE "return JonesFile_pHS->pFileRead(pHandle->hFile, pDst, size);"
            "return ojIndy_LevelRead(pHandle->aName, JonesFile_pHS->pFileRead(pHandle->hFile, pDst, size));"
            code "${code}")
    elseif(kind STREQUAL "save")
        # Check F8 before queueing a deferred load, then check the actual
        # opened file too, before applying indices to a different world.
        string(REPLACE "#define SITHSAVEGAME_ENDFILE"
            "#include \"ojIndySource.inc\"\n\n#define SITHSAVEGAME_ENDFILE" code "${code}")
        string(REPLACE [=[    stdConffile_Close();

    // If restoring from active game]=] [=[    if (sithWorld_g_pCurrentWorld) {
        NdsHeader peek;
        if (!stdConffile_Read(&peek, sizeof(peek)) ||
            !ojSource_Check(stdConffile_GetFileHandle(), &peek, false)) {
            stdConffile_Close();
            return 1;
        }
    }
    stdConffile_Close();

    // If restoring from active game]=] code "${code}")
        string(REPLACE "    sithGamesave_bThumbnail = header.bThumbnail;"
            [=[    if (!ojSource_Check(fh, &header, true)) {
        stdConffile_Close();
        return 1;
    }
    sithGamesave_bThumbnail = header.bThumbnail;]=] code "${code}")
        string(REPLACE "        if ( (sithMain_g_sith_mode.debugModeFlags & SITHDEBUG_INEDITOR) == 0 )\n        {\n            if ( sithCog_g_pMasterCog )"
            "        if ( !bError && (sithMain_g_sith_mode.debugModeFlags & SITHDEBUG_INEDITOR) == 0 )\n        {\n            if ( sithCog_g_pMasterCog )"
            code "${code}")
        # DSS stores relative delays. sithEvent_CreateEvent adds the current
        # clock, which would otherwise still belong to the freshly opened map.
        # Keep the final SetGameTime too, to exclude load time from frame one.
        string(REPLACE "    // Parse & restore gamesave file sections"
            "    sithTime_SetGameTime(header.msecGameTime);\n    // Parse & restore gamesave file sections"
            code "${code}")
        string(REPLACE "    sithTime_SetGameTime(header.msecGameTime);\n    SITHLOG_STATUS"
            "    sithTime_SetGameTime(header.msecGameTime);\n    if (sithEvent_g_pFirstQueuedEvent)\n        SITHLOG_STATUS(\"RESTORE: next task in %d ms\\n\", (int32_t)(sithEvent_g_pFirstQueuedEvent->msecEventTime - sithTime_g_msecGameTime));\n    SITHLOG_STATUS"
            code "${code}")
        # Cart creation also spawns lights. Rebuild the free-thing list and
        # select the restored player before applying the optional trailer.
        string(REPLACE "    sithGamesaveExtra_Restore(fh);\n\n    // Load post process\n" "" code "${code}")
        string(REPLACE "    sithPlayer_SetLocalPlayer(header.localPlayerNum);"
            "    sithPlayer_SetLocalPlayer(header.localPlayerNum);\n    sithGamesaveExtra_Restore(fh);"
            code "${code}")
        # The initial level is destroyed before DSS rebuilds things in
        # ascending world order. Its LIFO free list would reverse AI updates.
        string(REPLACE "    // Parse & restore gamesave file sections" [=[#ifdef J3D_QOL_IMPROVEMENTS
    if (sithAI_g_lastUsedAIIndex < 0) {
        extern void sithAI_ResetAllAIs(void);
        size_t i = 0;
        for (; i < STD_ARRAYLEN(sithAI_g_aControlBlocks); ++i) {
            const SithAIControlBlock *ai = &sithAI_g_aControlBlocks[i];
            if (ai->pOwner || ai->pClass || ai->aFrames) break;
        }
        if (i == STD_ARRAYLEN(sithAI_g_aControlBlocks)) sithAI_ResetAllAIs();
    }
#endif
    // Parse & restore gamesave file sections]=] code "${code}")
        # Sound-class playback while decoding DSS is not player activity.
        # Older saves have no awareness snapshot. Start with an empty queue.
        string(REPLACE "    sithGamesaveExtra_Restore(fh);" [=[#ifdef J3D_QOL_IMPROVEMENTS
    extern void ojIndy_ResetAwareness(void);
    ojIndy_ResetAwareness();
#endif
    sithGamesaveExtra_Restore(fh);]=] code "${code}")
    elseif(kind STREQUAL "weapon")
        # The machete COG plays its own swing and passes -1 to FireProjectile.
        # SithPuppetSubMode can be unsigned, so <= 0 alone misses that sentinel.
        string(REPLACE "if ( submode <= 0 )"
            "if ( submode <= 0 || submode == (SithPuppetSubMode)-1 )" code "${code}")
    elseif(kind STREQUAL "time")
        # Remove the unsequenced duplicate write in the fixed-step clock.
        string(REPLACE "sithTime_g_frameTime = sithTime_g_frameTime = STDMATH_CLAMP("
            "sithTime_g_frameTime = STDMATH_CLAMP(" code "${code}")
    elseif(kind STREQUAL "environment")
        # This callback fills an output structure. On channel updates the
        # caller supplies no initial flags. Set the underwater bit from the
        # current sector, with every unused bit clear in the sound record.
        string(REPLACE "SoundEnvFlags envflags = pThingInfo->envflags;"
            "SoundEnvFlags envflags = 0;" code "${code}")
    elseif(kind STREQUAL "key-rates")
        string(REPLACE "void J3DAPI sithPuppet_KeyCacheAdd(rdKeyframe* pKeyframe)\n{"
            "#include \"ojIndyRates.inc\"\n\nvoid J3DAPI sithPuppet_KeyCacheAdd(rdKeyframe* pKeyframe)\n{"
            code "${code}")
        string(REPLACE "    stdHashtbl_Add(sithPuppet_pKeyHashtable, pKeyframe->aName, pKeyframe);"
            "    ojIndy_KeyLoaded(pKeyframe);\n    stdHashtbl_Add(sithPuppet_pKeyHashtable, pKeyframe->aName, pKeyframe);"
            code "${code}")
    elseif(kind STREQUAL "slot-order")
        set(stack "static size_t sithThing_aFreeThingIdxs[SITHTHING_MAXTHINGS];")
        string(REPLACE "${stack}" "${stack}\n#include \"ojIndySlots.inc\"" code "${code}")
        # Reset on world initialization and on a post-load rebuild, even
        # for saves with no J3EX extensions. Clear holds on actual reuse.
        string(REPLACE "    sithThing_numFreeThings = 0;"
            "    sithThing_numFreeThings = 0;\n    memset(&ojSlotTimers, 0, sizeof(ojSlotTimers));"
            code "${code}")
        set(pop "    size_t freeThingIndex = sithThing_aFreeThingIdxs[--sithThing_numFreeThings];")
        string(REPLACE "${pop}" "${pop}\n    ojSlots_Forget(&ojSlotTimers, freeThingIndex);" code "${code}")
        # Expire in the same order as the live thing loop, including
        # particles that previously extended past the last surviving ID.
        set(skip "        if ( pThing->type == SITH_THING_FREE )\n        {\n")
        string(REPLACE "${skip}            continue;"
            "${skip}            ojIndy_TickSlot((size_t)i, msecDeltaTime);\n            continue;"
            code "${code}")
        set(tail "        sithPuppet_UpdatePuppet(pThing, secDeltaTime);\n    }")
        string(REPLACE "${tail}\n}"
            "${tail}\n    for ( size_t id = (size_t)(lastThingIdx + 1); id < ojSlotTimers.end; ++id )\n        ojIndy_TickSlot(id, msecDeltaTime);\n}"
            code "${code}")
    elseif(kind STREQUAL "sounds")
        string(APPEND code "\n#include \"ojIndyAwareness.inc\"\n")
    elseif(kind STREQUAL "clock")
        # Keep aTasks private to the event module. Only expose the AI poll.
        string(APPEND code [=[
#ifdef J3D_QOL_IMPROVEMENTS
#include <sith/AI/sithAIAwareness.h>
SithEventTask *ojIndy_SoundTask(void)
{
    SithEventTask *task = &aTasks[SITHAIAWARENESS_TASKID];
    return task->startMode == SITHEVENT_TASKINTERVAL && task->msecFrequency == 500u ? task : NULL;
}
#endif
]=])
    elseif(kind STREQUAL "camera")
        # F5 snapshots the world before drawing. The restored frame has zero
        # simulation time. Let the external camera finish only its missing step.
        string(REPLACE "void sithCamera_ResetGlobals(void)\n{" [=[static float ojIndy_cameraStep;

void ojIndy_PrimeCamera(float step)
{
    ojIndy_cameraStep = step;
}

void sithCamera_ResetGlobals(void)
{
    ojIndy_cameraStep = 0.0f;]=] code "${code}")
        string(REPLACE "void sithCamera_Close(void)\n{"
            "void sithCamera_Close(void)\n{\n    ojIndy_cameraStep = 0.0f;" code "${code}")
        string(REPLACE "    secFrameTime = sithTime_g_frameTimeFlex;"
            "    secFrameTime = sithTime_g_frameTimeFlex;\n    const float cameraStep = ojIndy_cameraStep;\n    ojIndy_cameraStep = 0.0f;" code "${code}")
        string(REPLACE "    switch ( pCamera->focusInterpState )"
            "    if (secFrameTime == 0.0f && pCamera == sithCamera_g_pCurCamera) secFrameTime = cameraStep;\n    switch ( pCamera->focusInterpState )" code "${code}")
        # The desktop starts its canvas after loading the file. Preserve
        # this frame's focus history and perform one update at the draw site,
        # just as F8 does on an already open canvas. Ordinary resizes keep
        # the original focus reset.
        string(REPLACE "        pCamera->focusInterpState = -1;"
            "        if (!ojIndy_cameraStep || pCamera != sithCamera_g_pCurCamera) pCamera->focusInterpState = -1;"
            code "${code}")
        string(REPLACE "    sithCamera_ResetAllCameras();\n    sithCamera_Update(sithCamera_g_pCurCamera);"
            "    sithCamera_ResetAllCameras();\n    if (!ojIndy_cameraStep) sithCamera_Update(sithCamera_g_pCurCamera);"
            code "${code}")
    elseif(kind STREQUAL "extra")
        # Extend the upstream versioned trailer. Preserve its existing
        # records, unknown-block handling and damaged-trailer fallback.
        string(REPLACE "int J3DAPI sithGamesaveExtra_Save(tFileHandle fh)"
            "#include \"ojIndySave.inc\"\n\nint J3DAPI sithGamesaveExtra_Save(tFileHandle fh)"
            code "${code}")
        string(REPLACE "    if ( !bSlots && !bHeal )\n    {\n        return 0;\n    }"
            "    OjResumeBatch resume = {0};\n    ojResume_Capture(&resume);\n    size_t count = 1u + resume.count + (resume.hasView ? 1u : 0u) + (resume.hasAwareness ? 1u : 0u) + (resume.hasRates ? 1u : 0u) + (resume.hasSlots ? 1u : 0u) + (bSlots ? 1u : 0u) + (bHeal ? 1u : 0u);"
            code "${code}")
        string(REPLACE "(uint8_t)((bSlots ? 1u : 0u) + (bHeal ? 1u : 0u)), 0u,"
            "(uint8_t)count, (uint8_t)(count >> 8)," code "${code}")
        string(REPLACE "    if ( bSlots )"
            "    if ( !ojResume_Write(fh, &resume) ) return 1;\n    if ( bSlots )"
            code "${code}")
        # Keep OJLV last. Read it before opening the world, and leave it
        # skippable by the regular J3EX reader and older modules.
        string(REPLACE "    return 0;\n#else\n    J3D_UNUSED(fh);\n    return 0;"
            [=[    uint8_t tail[OJ_SOURCE_BYTES];
    const char *digest = ojIndy_LevelDigest(sithWorld_g_pCurrentWorld->aName);
    return !ojSource_Encode(tail, digest) ||
           !sithGamesaveExtra_WriteBytes(fh, tail, sizeof(tail));
#else
    J3D_UNUSED(fh);
    return 0;]=] code "${code}")
        string(REPLACE "    for ( uint32_t block = 0u;"
            "    OjResumeBatch resume = {0};\n    for ( uint32_t block = 0u;"
            code "${code}")
        string(REPLACE "        if ( memcmp(aBlockHeader, \"WSLT\", 4u) == 0 )"
            "        if ( ojResume_Size(aBlockHeader) || !memcmp(aBlockHeader, \"OJAI\", 4) || !memcmp(aBlockHeader, \"OJCM\", 4) || !memcmp(aBlockHeader, \"OJKF\", 4) || !memcmp(aBlockHeader, \"OJSL\", 4) )\n        {\n            if ( !ojResume_Read(fh, aBlockHeader, length, &resume) ) goto damaged;\n            remaining -= length;\n        }\n        else if ( memcmp(aBlockHeader, \"WSLT\", 4u) == 0 )"
            code "${code}")
        string(REPLACE "    return;\n\ndamaged:" "    ojResume_Apply(&resume);\n    return;\n\ndamaged:"
            code "${code}")
    else()
        set(headless 0)
        if(kind STREQUAL "headless")
            set(headless 1)
            string(REPLACE "return exitCode;" "return ojIndy_Finish(exitCode);" code "${code}")
        endif()
        string(REPLACE "int main(int argc, char** argv)\n{"
            "int main(int argc, char** argv)\n{\n    if ( !ojIndy_RuntimeOptions(&argc, argv, ${headless}) ) return 2;"
            code "${code}")
    endif()
    set(copy "${CMAKE_BINARY_DIR}/openjedaii/${file}")
    # The subdirectory must see the files at configure time (CMP0118).
    # Configure a single variable so upstream C/C++ is never interpreted by CMake.
    file(CONFIGURE OUTPUT "${copy}" CONTENT
        "/* Modified 2026-12-28 by OpenJedaii for game selection, gameplay, save and restore, and in-game probes. */\n@preamble@@code@" @ONLY)
    get_filename_component(folder "${source}" DIRECTORY)
    get_target_property(inputs ${target} SOURCES)
    list(FIND inputs "${source}" position)
    if(position LESS 0)
        message(FATAL_ERROR "Missing ${file} in ${target}")
    endif()
    list(REMOVE_AT inputs ${position})
    list(INSERT inputs ${position} "${copy}")
    set_property(TARGET ${target} PROPERTY SOURCES "${inputs}")
    if(target STREQUAL "sith")
        set_property(SOURCE "${copy}" TARGET_DIRECTORY ${target} APPEND PROPERTY
            INCLUDE_DIRECTORIES "${CMAKE_CURRENT_FUNCTION_LIST_DIR}" "${folder}")
    else()
        target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}" "${folder}")
    endif()
endfunction()

function(oj_indy_integrate)
    if(NOT TARGET sith OR NOT TARGET Jones3D OR NOT TARGET Jones3D-headless OR NOT TARGET Jones3DGame
       OR NOT JONES3D_PLATFORM_BABYLON OR NOT JONES3D_RUNTIME_GUARDS OR JONES3D_BUILD_TESTS)
        message(FATAL_ERROR "Use the guarded Babylon game configuration from docs/INDY.md")
    endif()
    oj_indy_replace(sith Devices/sithSoundMixer.c
        79368561c7e645eb18a66b4d684780df708e0c820df6dad40448657b3ab7fb71 environment)
    oj_indy_replace(sith Cog/sithCog.c
        98fc69c144298074b03fb649796434088fa8919e08b6bb93360c5e58a9d8dde4 cog-links)
    oj_indy_replace(sith Cog/sithCogExec.c
        f370dd1f64725682205ad9788c42406ceead0893372ca97e96235f2b8ccfc808 execute)
    oj_indy_replace(sith World/sithWeapon.c
        9a88f842a848282618d6d6d130388c6f34851cf727862cd93ddd277e826ac80c weapon)
    oj_indy_replace(sith Gameplay/sithTime.c
        17f553b45ff2454b7e7eb3be0645ba05660e8bdb2a089d942dc5cbabaf9cc8c1 time)
    if(JONES3D_QOL_IMPROVEMENTS)
        # Bytecode addresses also occur in saves. Retain the four-word
        # PUSHVECTOR instruction, including for per-instance components.
        oj_indy_replace(sith Cog/sithCogParse.c
            8f08211d32fd33a0eeb6f6e6280c3c1a605b2a249884b0c85e7416f4ffa35556 vec-parse)
        oj_indy_replace(sith Engine/sithCamera.c
            5a925e2252fd7ce77cce1acb69f19844ac3a88a83ebf6ebb25a4d675851b181a camera)
        oj_indy_replace(sith Engine/sithPuppet.c
            736fda118361caa5905062b30d3af757133ceaad56a5bdd61ffb2f257c2f0a28 key-rates)
        oj_indy_replace(sith World/sithThing.c
            e51b78ef82fc554cf239b683477c1d951494703b74a4b3e11590b405c0322cc4 slot-order)
        oj_indy_replace(sith AI/sithAIAwareness.c
            0ba0fbb9e48716d4f331b444341b3f752586f5d55ce513d00e5776eb063510da sounds)
        oj_indy_replace(sith Gameplay/sithEvent.c
            30c42dee588f4995a4b2fe92367a776c41a15171764dee6ee9ebb6ace506792b clock)
        # Use the original game's sequence on both platforms. Do not change
        # the CRT, rendering backend, other executables or dependency targets.
        target_sources(sith PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ojIndyRandom.c")
        if(MSVC)
            set(force_include "/FI")
        else()
            set(force_include "-include")
        endif()
        foreach(target sith Jones3DGame)
            target_compile_definitions(${target} PRIVATE "$<$<COMPILE_LANGUAGE:C>:OJ_INDY_GAME_RANDOM>")
            target_compile_options(${target} PRIVATE
                "$<$<COMPILE_LANGUAGE:C>:${force_include}${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ojIndyRandom.h>")
        endforeach()
    endif()
    oj_indy_replace(sith Dss/sithGamesave.c
        d7c559e4a1bf0e05509430b29c57ce1214b952793382fd20ba2c8ad24800b217 save)
    oj_indy_replace(sith Dss/sithGamesaveExtra.c
        513545ce8465bcac29e16fa2a6325b222b26728e15dc59dad63cfbcadc025f7d extra)
    oj_indy_replace(Jones3DGame Main/JonesMain.c
        0a6aba5824c880ec0e178d9886d750202e71fd9f3b5cd70d4907f98b7fb2e4bd game)
    oj_indy_replace(Jones3DGame Main/JonesFile.c
        0d83acaec68e85460ea2825b6d7f3e14e357e3fc76c2a2722c12554fdcfb610a resources)
    oj_indy_replace(Jones3D-headless Platform/Babylon/main.cpp
        8f47dbc30175b949c27a0ee52fe947d165eee0d4575122192fd929d66929604a headless)
    oj_indy_replace(Jones3D Platform/Babylon/mainWindowed.cpp
        3a3a8c61242e85043fbc346a695420fd846b1ffd4b3006ccc4517857c01c5fc3 windowed)
    set(indy "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../src/Indy")
    target_include_directories(Jones3DGame PRIVATE "${indy}")
    target_sources(Jones3DGame PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ojIndyRuntime.c" "${indy}/indyLevel.c")
    if(MINGW)
        # The POSIX-thread MinGW compiler imports this DLL even with static
        # libstdc++. Install its own runtime, never a copy from the host PATH.
        execute_process(COMMAND "${CMAKE_C_COMPILER}" -print-file-name=libwinpthread-1.dll
            OUTPUT_VARIABLE pthread_dll OUTPUT_STRIP_TRAILING_WHITESPACE
            TIMEOUT 15 RESULT_VARIABLE status)
        if(NOT status STREQUAL "0" OR NOT IS_ABSOLUTE "${pthread_dll}" OR NOT EXISTS "${pthread_dll}")
            message(FATAL_ERROR "Use the x64 POSIX-thread MinGW toolchain with libwinpthread-1.dll")
        endif()
        install(FILES "${pthread_dll}" DESTINATION "." COMPONENT game)
        install(FILES "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/LICENSE-winpthreads.txt"
            DESTINATION "licenses" COMPONENT game)
    endif()
    install(FILES "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/NOTICE.txt"
        DESTINATION "." RENAME OpenJedaii-NOTICE.txt COMPONENT game)
    set_target_properties(Jones3D PROPERTIES OUTPUT_NAME OpenJedaii-Indy)
    set_target_properties(Jones3D-headless PROPERTIES OUTPUT_NAME OpenJedaii-Indy-headless)
endfunction()

cmake_language(DEFER CALL oj_indy_integrate)
