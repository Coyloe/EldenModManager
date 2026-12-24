cmake_minimum_required(VERSION 3.20)
project(EldenModLoader C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static CRT: the DLL has no runtime dependency besides Windows itself.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_options(/utf-8) # Turkish UI strings are UTF-8 literals

file(GLOB MINHOOK_SRC third_party/minhook/src/*.c third_party/minhook/src/hde/*.c)
add_library(minhook STATIC ${MINHOOK_SRC})
target_include_directories(minhook PUBLIC third_party/minhook/include)

add_library(loader_util STATIC src/util.cpp src/crash.cpp)
target_include_directories(loader_util PUBLIC src)

# Output is dinput8.dll: drop it next to eldenring.exe.
add_library(dinput8 SHARED src/dllmain.cpp src/dll_mods.cpp src/file_overrides.cpp src/crash_handler.cpp src/item_give.cpp src/skip_logos.cpp src/version.rc)
target_link_libraries(dinput8 PRIVATE loader_util minhook)

add_executable(selftest tests/selftest.cpp)
target_link_libraries(selftest PRIVATE loader_util)
# --- Manager ---
# zstd (third_party\zstd, BSD): regulation.bin is compressed with it.
file(GLOB ZSTD_SRC third_party/zstd/common/*.c third_party/zstd/compress/*.c third_party/zstd/decompress/*.c)
add_library(zstd STATIC ${ZSTD_SRC})
target_include_directories(zstd PUBLIC third_party/zstd)
target_compile_definitions(zstd PRIVATE ZSTD_DISABLE_ASM) # the only assembly file is in GNU syntax
# The Nexus edition never goes online: no update checks and no downloads, pages open in the browser.
option(EMM_OFFLINE "Build the Nexus edition" OFF)
if(EMM_OFFLINE)
    set(UPDATE_VIEWS src/manager/ui/offline_views.cpp src/manager/ui/updates_view.cpp)
else()
    set(UPDATE_VIEWS src/manager/ui/updates_view.cpp src/manager/ui/self_update_view.cpp src/manager/ui/coop_update_view.cpp src/manager/ui/nexus_view.cpp src/manager/ui/page_view.cpp)
endif()
add_library(manager_core STATIC src/manager/core/game.cpp src/manager/core/mods.cpp src/manager/core/config.cpp src/manager/core/library.cpp src/manager/core/profiles.cpp
    src/manager/core/conflicts.cpp src/manager/core/install.cpp src/manager/core/package.cpp src/manager/core/randomizer.cpp src/manager/core/archive.cpp src/manager/core/mod_config.cpp
    src/manager/core/external.cpp src/manager/core/eac.cpp src/manager/core/save_format.cpp src/manager/core/save_manager.cpp
    src/manager/core/save_editor.cpp src/manager/core/preview.cpp
    src/manager/core/updates.cpp src/manager/core/mod_backup.cpp src/manager/core/coop.cpp src/manager/core/coop_update.cpp src/manager/core/coop_share.cpp src/manager/core/restore_point.cpp src/manager/core/souls_archive.cpp src/manager/core/flver.cpp
    src/manager/core/regulation.cpp src/manager/core/regulation_merge.cpp src/manager/core/originals.cpp src/manager/core/merged_mod.cpp
    src/manager/core/binder_edit.cpp src/manager/core/dcx_write.cpp src/manager/core/game_archive.cpp src/manager/core/text_merge.cpp src/manager/core/pack_merge.cpp src/manager/core/tae_merge.cpp src/manager/core/update_risk.cpp
    src/manager/core/previous.cpp src/manager/core/nexus.cpp src/manager/core/nxm_handler.cpp src/manager/core/report.cpp src/manager/core/load_help.cpp
    src/manager/core/json.cpp src/manager/core/disk.cpp src/manager/core/downloads.cpp src/manager/core/lang_zh.cpp src/manager/core/mod_facts.cpp)
target_include_directories(manager_core PUBLIC src)
target_link_libraries(manager_core PUBLIC loader_util zstd version bcrypt crypt32 windowscodecs ole32 shell32 advapi32)
if(EMM_OFFLINE)
    target_compile_definitions(manager_core PUBLIC EMM_OFFLINE)
else()
    target_link_libraries(manager_core PUBLIC winhttp)
endif()

# Installer logic (src/setup): files, shortcuts, Settings > Apps entry.
add_library(setup_core STATIC src/setup/setup_core.cpp)
target_include_directories(setup_core PUBLIC src)
target_link_libraries(setup_core PUBLIC manager_core ole32 shell32 uuid advapi32)

add_executable(manager_tests tests/manager_tests.cpp tests/setup_tests.cpp tests/external_tests.cpp tests/conflict_tests.cpp tests/install_tests.cpp tests/model_tests.cpp tests/preview_tests.cpp tests/crash_tests.cpp tests/eac_tests.cpp tests/save_tests.cpp
    tests/save_manager_tests.cpp tests/save_editor_tests.cpp tests/library_tests.cpp tests/profile_tests.cpp tests/update_tests.cpp tests/integrity_tests.cpp tests/mod_config_tests.cpp tests/mod_backup_tests.cpp tests/coop_tests.cpp tests/extras_tests.cpp
    tests/regulation_tests.cpp tests/originals_tests.cpp tests/text_merge_tests.cpp tests/pack_merge_tests.cpp tests/option_tests.cpp tests/package_tests.cpp tests/randomizer_tests.cpp tests/previous_tests.cpp tests/nexus_tests.cpp tests/help_tests.cpp tests/lang_tests.cpp tests/facts_tests.cpp)
target_link_libraries(manager_tests PRIVATE manager_core setup_core)
target_compile_definitions(manager_tests PRIVATE EMM_SOURCE_DIR="${CMAKE_SOURCE_DIR}") # tests/lang_tests.cpp reads the texts
add_dependencies(manager_tests dinput8) # tests read the freshly built loader's version

# Copied over start_protected_game.exe while EAC is off (spec/SPEC-delta-v3.md). Ships next to the manager.
add_executable(eac_off_stub WIN32 src/eac_stub/main.cpp src/eac_stub/stub.rc)
target_include_directories(eac_off_stub PRIVATE src)
add_dependencies(manager_tests eac_off_stub)

# Crash detector test pair (tests/crash_tests.cpp): a fake game that imports dinput8 and a DLL mod that crashes.
add_library(fx_crash SHARED tests/fixtures/fx_crash.cpp)
# The fake game carries a file version so the SESSION line's game version field is tested for real (tests/crash_tests.cpp).
file(WRITE ${CMAKE_BINARY_DIR}/crash_host.rc "#include <winver.h>
1 VERSIONINFO
FILEVERSION 3,2,1,0
PRODUCTVERSION 3,2,1,0
BEGIN
END
")
add_executable(crash_host tests/fixtures/crash_host.cpp ${CMAKE_BINARY_DIR}/crash_host.rc)
target_link_libraries(crash_host PRIVATE dinput8.lib) # the system import library; at run time our dinput8.dll is found first
add_dependencies(manager_tests fx_crash crash_host)

# Fixture DLLs that only carry a VERSIONINFO ProductName, for the "other mods" detection tests.
file(WRITE ${CMAKE_BINARY_DIR}/fx_dllmain.cpp "#include <windows.h>
BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID) { return TRUE; }
")
foreach(product OptiScaler ReShade fakenvapi)
    # The real fakenvapi.dll names block 040904B0 but lists codepage 1252 (04E4) in Translation: keep that mismatch.
    set(codepage 1200)
    if(product STREQUAL "fakenvapi")
        set(codepage 1252)
    endif()
    file(WRITE ${CMAKE_BINARY_DIR}/fx_${product}.rc "#include <winver.h>
1 VERSIONINFO
FILEVERSION 1,2,3,4
PRODUCTVERSION 1,2,3,4
BEGIN
 BLOCK \"StringFileInfo\"
 BEGIN
  BLOCK \"040904B0\"
  BEGIN
   VALUE \"ProductName\", \"${product}\"
  END
 END
 BLOCK \"VarFileInfo\"
 BEGIN
  VALUE \"Translation\", 0x409, ${codepage}
 END
END
")
    add_library(fx_${product} SHARED ${CMAKE_BINARY_DIR}/fx_dllmain.cpp ${CMAKE_BINARY_DIR}/fx_${product}.rc)
    add_dependencies(manager_tests fx_${product})
endforeach()

# A DLL mod that needs another DLL (tests/help_tests.cpp).
file(WRITE ${CMAKE_BINARY_DIR}/fx_gone.cpp "extern \"C\" __declspec(dllexport) int fx_gone() { return 1; }
")
file(WRITE ${CMAKE_BINARY_DIR}/fx_needs.cpp "extern \"C\" __declspec(dllimport) int fx_gone();
extern \"C\" __declspec(dllexport) int fx_needs() { return fx_gone(); }
")
add_library(fx_gone SHARED ${CMAKE_BINARY_DIR}/fx_gone.cpp)
add_library(fx_needs SHARED ${CMAKE_BINARY_DIR}/fx_needs.cpp)
target_link_libraries(fx_needs PRIVATE fx_gone)
add_dependencies(manager_tests fx_needs)

set(IMGUI_DIR third_party/imgui)
add_library(imgui STATIC ${IMGUI_DIR}/imgui.cpp ${IMGUI_DIR}/imgui_draw.cpp ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp ${IMGUI_DIR}/backends/imgui_impl_win32.cpp ${IMGUI_DIR}/backends/imgui_impl_dx11.cpp)
target_include_directories(imgui PUBLIC ${IMGUI_DIR} ${IMGUI_DIR}/backends)

# Fingerprints of dinput8.dll and eac_off_stub.exe as built here, compiled into the manager (tools/make_integrity.cmake).
set(INTEGRITY_H ${CMAKE_BINARY_DIR}/integrity.h)
add_custom_command(OUTPUT ${INTEGRITY_H}
    COMMAND ${CMAKE_COMMAND} -DLOADER=$<TARGET_FILE:dinput8> -DSTUB=$<TARGET_FILE:eac_off_stub> -DOUT=${INTEGRITY_H} -P ${CMAKE_SOURCE_DIR}/tools/make_integrity.cmake
    DEPENDS dinput8 eac_off_stub ${CMAKE_SOURCE_DIR}/tools/make_integrity.cmake)

add_executable(EldenModManager WIN32 ${INTEGRITY_H} src/manager/ui/main.cpp src/manager/ui/host.cpp src/manager/ui/app.cpp src/manager/ui/shell.cpp src/manager/ui/theme.cpp src/manager/ui/theme_frames.cpp src/manager/ui/text_widgets.cpp src/manager/ui/fonts.cpp src/manager/ui/mod_view.cpp src/manager/ui/mod_list.cpp src/manager/ui/mod_dialogs.cpp src/manager/ui/mod_scan.cpp src/manager/ui/config_view.cpp
    src/manager/ui/actions.cpp src/manager/ui/external_view.cpp src/manager/ui/eac_view.cpp src/manager/ui/saves_view.cpp src/manager/ui/save_editor_view.cpp src/manager/ui/save_import_view.cpp src/manager/ui/preview_view.cpp src/manager/ui/model_view.cpp src/manager/ui/model_gpu.cpp src/manager/ui/items_view.cpp src/manager/ui/easter_egg.cpp src/manager/ui/crash_hunt.cpp src/manager/ui/guide.cpp src/manager/ui/mod_backup_view.cpp src/manager/ui/coop_view.cpp src/manager/ui/coop_share_view.cpp src/manager/ui/extras_view.cpp src/manager/ui/merge_view.cpp src/manager/ui/option_view.cpp src/manager/ui/randomizer_view.cpp src/manager/ui/package_view.cpp src/manager/ui/previous_view.cpp src/manager/ui/facts_view.cpp ${UPDATE_VIEWS} src/manager/ui/unroll.cpp src/manager/ui/settings_view.cpp src/manager/ui/rs_bridge.cpp src/manager/ui/settings_profiles.cpp src/manager/ui/manager.rc)
# Screens written in Rust (ui_rs\): a static library with no crates of its own, drawn through src/manager/ui/rs_bridge.cpp.
find_program(CARGO cargo HINTS "$ENV{USERPROFILE}/.cargo/bin" REQUIRED)
file(GLOB_RECURSE UI_RS_SRC ${CMAKE_SOURCE_DIR}/ui_rs/src/*.rs)
set(UI_RS_LIB ${CMAKE_BINARY_DIR}/ui_rs/release/ui_rs.lib)
add_custom_command(OUTPUT ${UI_RS_LIB}
    COMMAND ${CARGO} build --release --target-dir ${CMAKE_BINARY_DIR}/ui_rs
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/ui_rs # its .cargo\config.toml (static CRT) is read from here
    DEPENDS ${UI_RS_SRC} ${CMAKE_SOURCE_DIR}/ui_rs/Cargo.toml ${CMAKE_SOURCE_DIR}/ui_rs/.cargo/config.toml)
add_custom_target(ui_rs_lib DEPENDS ${UI_RS_LIB})

target_link_libraries(EldenModManager PRIVATE manager_core imgui d3d11 d3dcompiler dwmapi ${UI_RS_LIB} ntdll userenv ws2_32 dbghelp synchronization)
add_dependencies(EldenModManager ui_rs_lib)
target_include_directories(EldenModManager PRIVATE ${CMAKE_BINARY_DIR})
target_compile_definitions(EldenModManager PRIVATE UNICODE _UNICODE)
add_dependencies(EldenModManager dinput8 eac_off_stub) # the manager installs dinput8.dll and eac_off_stub.exe built next to it

# Installer: EldenModManager-Setup.exe carries the three manager files as RCDATA (src/setup/setup_main.cpp) and installs
# them per user. The files are copied to a fixed folder first so the resource script can name them.
set(PAYLOAD ${CMAKE_BINARY_DIR}/payload)
set(PAYLOAD_FILES ${PAYLOAD}/EldenModManager.exe ${PAYLOAD}/dinput8.dll ${PAYLOAD}/eac_off_stub.exe)
add_custom_command(OUTPUT ${PAYLOAD_FILES}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${PAYLOAD}
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:EldenModManager> $<TARGET_FILE:dinput8> $<TARGET_FILE:eac_off_stub> ${PAYLOAD}
    DEPENDS EldenModManager dinput8 eac_off_stub)
file(WRITE ${CMAKE_BINARY_DIR}/setup_payload.rc "101 RCDATA \"${PAYLOAD}/EldenModManager.exe\"
102 RCDATA \"${PAYLOAD}/dinput8.dll\"
103 RCDATA \"${PAYLOAD}/eac_off_stub.exe\"
104 RCDATA \"${CMAKE_SOURCE_DIR}/THIRD-PARTY-NOTICES.txt\"
")
set_source_files_properties(${CMAKE_BINARY_DIR}/setup_payload.rc PROPERTIES OBJECT_DEPENDS "${PAYLOAD_FILES};${CMAKE_SOURCE_DIR}/THIRD-PARTY-NOTICES.txt")
add_executable(EldenModSetup WIN32 src/setup/setup_main.cpp src/manager/ui/host.cpp src/manager/ui/theme.cpp src/manager/ui/theme_frames.cpp src/manager/ui/text_widgets.cpp src/manager/ui/fonts.cpp src/setup/setup.rc
    ${CMAKE_BINARY_DIR}/setup_payload.rc ${PAYLOAD_FILES})
target_include_directories(EldenModSetup PRIVATE src)
target_link_libraries(EldenModSetup PRIVATE setup_core imgui d3d11 d3dcompiler dwmapi)
target_compile_definitions(EldenModSetup PRIVATE UNICODE _UNICODE)
set_target_properties(EldenModSetup PROPERTIES OUTPUT_NAME "EldenModManager-Setup")

# Both programs may run from a Downloads folder: imported DLLs come from System32 only, so a planted
# version.dll or dwmapi.dll next to the exe is never loaded. Control Flow Guard on top.
foreach(app EldenModManager EldenModSetup)
    target_link_options(${app} PRIVATE /DEPENDENTLOADFLAG:0x800 /guard:cf)
    target_compile_options(${app} PRIVATE /guard:cf)
endforeach()
