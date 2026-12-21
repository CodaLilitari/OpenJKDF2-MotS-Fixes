cmake_minimum_required(VERSION 3.20)
project(GeoSithGeometry C CXX)
enable_testing()
add_executable(resources_tests resources_test.cpp)
target_compile_features(resources_tests PRIVATE cxx_std_20)
add_test(NAME custom_resources COMMAND resources_tests)
find_package(PNG QUIET)
if(PNG_FOUND)
  add_executable(png_material_tests png_material_test.cpp)
  target_compile_features(png_material_tests PRIVATE cxx_std_20)
  target_link_libraries(png_material_tests PRIVATE PNG::PNG)
  add_test(NAME png_materials COMMAND png_material_tests)
endif()
add_executable(editor_tests geometry_test.c ../src/Main/edGeometry.c ../src/Main/edLevelIO.c)
target_include_directories(editor_tests PRIVATE ../src/Main ../src)
if(MSVC)
  target_link_options(editor_tests PRIVATE /STACK:8388608)
endif()
if(NOT MSVC)
  target_link_libraries(editor_tests PRIVATE m)
endif()
add_test(NAME geometry COMMAND editor_tests)
add_test(NAME tunnel_group_spline COMMAND editor_tests --group-fixture "${CMAKE_CURRENT_SOURCE_DIR}/tunnel_group_fixture.bin")
add_test(NAME lava_tunnel_spline COMMAND editor_tests --spline-isolated "${CMAKE_CURRENT_SOURCE_DIR}/lava_tunnel_spline_fixture.bin")
set_tests_properties(lava_tunnel_spline PROPERTIES SKIP_RETURN_CODE 77)

add_executable(network_unit_tests network_test.cpp)
target_compile_features(network_unit_tests PRIVATE cxx_std_17)
add_test(NAME network_unit COMMAND network_unit_tests)

set_source_files_properties(geometry_test.c ../src/Main/edGeometry.c ../src/Main/edLevelIO.c PROPERTIES LANGUAGE CXX)
target_compile_features(editor_tests PRIVATE cxx_std_20)
add_executable(preset_tests preset_test.cpp ../src/Main/edGeometry.c ../src/Main/edLevelIO.c)
target_include_directories(preset_tests PRIVATE ../src/Main ../src)
target_compile_features(preset_tests PRIVATE cxx_std_20)
if(MSVC)
  target_link_options(preset_tests PRIVATE /STACK:8388608)
endif()
add_test(NAME presets COMMAND preset_tests)
add_executable(water_sim_tests water_sim_test.cpp ../src/Main/edGeometry.c ../src/Main/edLevelIO.c)
target_include_directories(water_sim_tests PRIVATE ../src/Main ../src)
target_compile_features(water_sim_tests PRIVATE cxx_std_20)
if(MSVC)
  target_link_options(water_sim_tests PRIVATE /STACK:8388608)
endif()
add_test(NAME water_sim COMMAND water_sim_tests)

option(GEOSITH_ASAN "Instrument editor memory access" OFF)
if(MSVC AND GEOSITH_ASAN)
  target_compile_options(editor_tests PRIVATE /fsanitize=address /Zi)
  target_link_options(editor_tests PRIVATE /DEBUG /INCREMENTAL:NO)
endif()

add_test(NAME growing_storage COMMAND editor_tests --storage-only)

# Compile the exact production lock and preview bodies with lightweight backend
# stubs. Keep the anchors explicit so source drift fails configuration instead
# of silently testing a separate implementation.
function(extract_display_test_code source_file start_anchor end_anchor output_file)
  file(READ "${source_file}" source_text)
  string(FIND "${source_text}" "${start_anchor}" start_at)
  string(FIND "${source_text}" "${end_anchor}" end_at)
  if(start_at LESS 0 OR end_at LESS 0 OR end_at LESS_EQUAL start_at)
    message(FATAL_ERROR "Display test extraction anchors missing or reordered: ${source_file}")
  endif()
  string(LENGTH "${start_anchor}" anchor_length)
  math(EXPR after_start "${start_at} + ${anchor_length}")
  string(SUBSTRING "${source_text}" ${after_start} -1 remaining_text)
  string(FIND "${remaining_text}" "${start_anchor}" duplicate_start)
  string(LENGTH "${end_anchor}" anchor_length)
  math(EXPR after_end "${end_at} + ${anchor_length}")
  string(SUBSTRING "${source_text}" ${after_end} -1 remaining_text)
  string(FIND "${remaining_text}" "${end_anchor}" duplicate_end)
  if(NOT duplicate_start EQUAL -1 OR NOT duplicate_end EQUAL -1)
    message(FATAL_ERROR "Display test extraction anchors are not unique: ${source_file}")
  endif()
  math(EXPR code_length "${end_at} - ${start_at}")
  string(SUBSTRING "${source_text}" ${start_at} ${code_length} extracted_code)
  file(WRITE "${output_file}" "// Extracted from ${source_file}; do not edit.\n${extracted_code}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source_file}")
endfunction()

extract_display_test_code("${CMAKE_CURRENT_SOURCE_DIR}/../src/Win95/stdDisplay.c"
  "int stdDisplay_VBufferLock(tVBuffer *buf)"
  "int stdDisplay_VBufferCopy(tVBuffer *vbuf,"
  "${CMAKE_CURRENT_BINARY_DIR}/display_lock_production.inc")
extract_display_test_code("${CMAKE_CURRENT_SOURCE_DIR}/../src/Main/jkEditor.c"
  "static void drawMaterialPreview(tVBuffer *buffer,int material,int x,int y,int width,int height) {"
  "static void materialTile(jkGuiElement *element,"
  "${CMAKE_CURRENT_BINARY_DIR}/display_preview_production.inc")
add_executable(display_lock_tests display_lock_test.cpp)
target_include_directories(display_lock_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_features(display_lock_tests PRIVATE cxx_std_17)
foreach(display_case null_buffer missing_surface backend_failure valid_pixels null_pixels
    preview_source_failure preview_destination_failure preview_source_null_pixels
    preview_destination_null_pixels preview_valid_pixels)
  add_test(NAME display_${display_case} COMMAND display_lock_tests ${display_case})
endforeach()

add_executable(relay_channel_tests relay_channel_test.cpp)
target_compile_features(relay_channel_tests PRIVATE cxx_std_17)
add_test(NAME relay_channel COMMAND relay_channel_tests)

add_executable(jkrelay_server ../tools/jkrelay/jkrelay_server.c)
if(WIN32)
  target_link_libraries(jkrelay_server PRIVATE ws2_32)
endif()

add_executable(sound_identity_tests sound_identity_test.cpp)
add_test(NAME sound_identity COMMAND sound_identity_tests)

# Added: standalone checkouts may lack both the game submodules and a system zlib.
# Prefer the installed package, then the checkout, then the same pinned lib/zlib revision.
find_package(ZLIB QUIET)
if(NOT TARGET ZLIB::ZLIB)
  set(ZLIB_BUILD_SHARED OFF)
  set(ZLIB_BUILD_STATIC ON)
  set(ZLIB_BUILD_TESTING OFF)
  set(ZLIB_INSTALL OFF)
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../lib/zlib/CMakeLists.txt")
    add_subdirectory(../lib/zlib zlib EXCLUDE_FROM_ALL)
  else()
    include(FetchContent)
    if(POLICY CMP0135)
      cmake_policy(SET CMP0135 NEW)
    endif()
    FetchContent_Declare(zlib
      URL https://codeload.github.com/madler/zlib/zip/5a82f71ed1dfc0bec044d9702463dbdf84ea3b71
      URL_HASH SHA256=92e1a7ce7551671565d8e9b0b73061523eef6f98a7cc39b91b512d65ed22f2db)
    FetchContent_MakeAvailable(zlib)
  endif()
  add_library(ZLIB::ZLIB ALIAS zlibstatic)
endif()
add_executable(network_zip_tests network_zip_test.cpp)
target_compile_features(network_zip_tests PRIVATE cxx_std_17)
target_compile_definitions(network_zip_tests PRIVATE GEOSITH_TEST_ZLIB)
target_link_libraries(network_zip_tests PRIVATE ZLIB::ZLIB)
add_test(NAME network_zip COMMAND network_zip_tests)

extract_display_test_code("${CMAKE_CURRENT_SOURCE_DIR}/../src/Main/jkEditor.c"
  "static int loadMissingManifestTemplates(const char *manifest){"
  "/* Keep level-local template definitions, then add catalog tools"
  "${CMAKE_CURRENT_BINARY_DIR}/manifest_templates_production.inc")
add_executable(manifest_template_tests manifest_template_test.cpp)
target_include_directories(manifest_template_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_features(manifest_template_tests PRIVATE cxx_std_17)
add_test(NAME manifest_templates COMMAND manifest_template_tests)

add_executable(resize_resource_tests resize_resource_test.cpp)
target_compile_features(resize_resource_tests PRIVATE cxx_std_20)
add_test(NAME resize_resources COMMAND resize_resource_tests)
