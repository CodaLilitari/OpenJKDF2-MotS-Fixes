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
    elseif(kind STREQUAL "extra")
        # Extend the upstream versioned trailer. Preserve its existing
        # records, unknown-block handling and damaged-trailer fallback.
        string(REPLACE "int J3DAPI sithGamesaveExtra_Save(tFileHandle fh)"
            "#include \"ojIndySave.inc\"\n\nint J3DAPI sithGamesaveExtra_Save(tFileHandle fh)"
            code "${code}")
        string(REPLACE "    if ( !bSlots && !bHeal )"
            "    OjResumeBatch resume = {0};\n    ojResume_Capture(&resume);\n    size_t count = resume.count + (resume.hasAwareness ? 1u : 0u) + (bSlots ? 1u : 0u) + (bHeal ? 1u : 0u);\n    if ( !count )"
            code "${code}")
        string(REPLACE "(uint8_t)((bSlots ? 1u : 0u) + (bHeal ? 1u : 0u)), 0u,"
            "(uint8_t)count, (uint8_t)(count >> 8)," code "${code}")
        string(REPLACE "    if ( bSlots )"
            "    if ( !ojResume_Write(fh, &resume) ) return 1;\n    if ( bSlots )"
            code "${code}")
        string(REPLACE "    for ( uint32_t block = 0u;"
            "    OjResumeBatch resume = {0};\n    for ( uint32_t block = 0u;"
            code "${code}")
        string(REPLACE "        if ( memcmp(aBlockHeader, \"WSLT\", 4u) == 0 )"
            "        if ( ojResume_Size(aBlockHeader) || !memcmp(aBlockHeader, \"OJAI\", 4) )\n        {\n            if ( !ojResume_Read(fh, aBlockHeader, length, &resume) ) goto damaged;\n            remaining -= length;\n        }\n        else if ( memcmp(aBlockHeader, \"WSLT\", 4u) == 0 )"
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
        "/* Modified 2026-12-28 by OpenJedaii for game selection, save and restore, and in-game probes. */\n@preamble@@code@" @ONLY)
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
    oj_indy_replace(sith Gameplay/sithTime.c
        17f553b45ff2454b7e7eb3be0645ba05660e8bdb2a089d942dc5cbabaf9cc8c1 time)
    if(JONES3D_QOL_IMPROVEMENTS)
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
