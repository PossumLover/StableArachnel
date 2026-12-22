cmake_minimum_required(VERSION 3.20)
project(arachnel LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(DEFINED ENV{ARACHNEL_VERSION} AND NOT "$ENV{ARACHNEL_VERSION}" STREQUAL "")
    # Release builds (CI) pass the version in the environment.
    set(ARACHNEL_VERSION "$ENV{ARACHNEL_VERSION}" CACHE STRING "Application version" FORCE)
else()
    # Local builds: derive it from git, so the in-app updater compares against the
    # release this tree is actually built on. A hand-set -DARACHNEL_VERSION sits in
    # the cache forever and goes stale - a build containing v0.1.48 kept calling
    # itself 0.1.47 and kept offering 0.1.48 as an update.
    #
    # Commits since the tag become a fourth number (v0.1.48 + 11 -> 0.1.48.11), not
    # a -11-gHASH suffix: the stable update channel ranks any suffixed version BELOW
    # the plain tag (it reads suffixes as pre-builds), which would nag forever.
    # 0.1.48.11 sorts above 0.1.48 and below 0.1.49.
    execute_process(
        COMMAND git describe --tags --long --match "v[0-9]*"
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        OUTPUT_VARIABLE _arachnel_describe
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
        RESULT_VARIABLE _arachnel_describe_rc)
    if(_arachnel_describe_rc EQUAL 0 AND _arachnel_describe MATCHES "^v([0-9.]+)-([0-9]+)-g")
        if(CMAKE_MATCH_2 EQUAL 0)
            set(_arachnel_git_version "${CMAKE_MATCH_1}")
        else()
            set(_arachnel_git_version "${CMAKE_MATCH_1}.${CMAKE_MATCH_2}")
        endif()
        set(ARACHNEL_VERSION "${_arachnel_git_version}" CACHE STRING "Application version" FORCE)
        # Re-run configure after a commit so the number does not go stale.
        foreach(_ref IN ITEMS HEAD packed-refs)
            if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.git/${_ref}")
                set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
                             "${CMAKE_CURRENT_SOURCE_DIR}/.git/${_ref}")
            endif()
        endforeach()
        execute_process(
            COMMAND git symbolic-ref -q HEAD
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            OUTPUT_VARIABLE _arachnel_head_ref
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET)
        if(_arachnel_head_ref AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.git/${_arachnel_head_ref}")
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
                         "${CMAKE_CURRENT_SOURCE_DIR}/.git/${_arachnel_head_ref}")
        endif()
    elseif(NOT DEFINED ARACHNEL_VERSION)
        set(ARACHNEL_VERSION "dev" CACHE STRING "Application version")
    endif()
endif()
message(STATUS "Arachnel version: ${ARACHNEL_VERSION}")

option(ARACHNEL_FAST_BUILD "Faster dev builds: skip QML cachegen" ON)
if(WIN32)
    option(ARACHNEL_LIBTORRENT_SHARED "Build libtorrent as DLL (much faster incremental links)" ON)
else()
    option(ARACHNEL_LIBTORRENT_SHARED "Build libtorrent as shared library" OFF)
endif()

set(CMAKE_INTERPROCEDURAL_OPTIMIZATION OFF)

find_package(Qt6 REQUIRED COMPONENTS
    Core
    Gui
    Network
    Qml
    Quick
    QuickControls2
    ShaderTools
    Concurrent
    Multimedia
)
if(NOT WIN32)
    find_package(Qt6 REQUIRED COMPONENTS Widgets)
endif()
if(UNIX AND NOT APPLE AND NOT ANDROID)
    find_package(Qt6 REQUIRED COMPONENTS DBus)
endif()

qt_standard_project_setup(REQUIRES 6.8)

include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/ArachnelLibtorrent.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/ArachnelTranslations.cmake)

include(FetchContent)
# Pin QmlMaterial: floating `main` pulled Qcm.Material.Layouts (Jul 2026) without
# packaging the layouts plugin DLL into Setup/AppImage → QML fail on startup.
# 7bb1dcd is the last known-good revision used by v0.1.30b-era builds.
FetchContent_Declare(
    qml_material
    GIT_REPOSITORY https://github.com/hypengw/QmlMaterial.git
    GIT_TAG 7bb1dcd008a941909df958e92be5212764a857f6
    GIT_SHALLOW FALSE
    EXCLUDE_FROM_ALL
    PATCH_COMMAND ${CMAKE_COMMAND} -DSRC=<SOURCE_DIR> -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/patch-qml-material-win.cmake
)
# PATCH_COMMAND only runs on first fetch; re-apply when the tree is already populated.
FetchContent_GetProperties(qml_material)
if(qml_material_POPULATED)
    execute_process(
        COMMAND ${CMAKE_COMMAND} -DSRC=${qml_material_SOURCE_DIR}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/patch-qml-material-win.cmake
        COMMAND_ERROR_IS_FATAL ANY
    )
endif()
FetchContent_MakeAvailable(qml_material)

if(WIN32 AND EXISTS "${qml_material_SOURCE_DIR}/CMakeLists.txt")
    file(READ "${qml_material_SOURCE_DIR}/CMakeLists.txt" _qm_cmake)
    if(_qm_cmake MATCHES "SHADER_OPT BATCHABLE OPTIMIZED")
        string(REPLACE
            "set(SHADER_OPT BATCHABLE OPTIMIZED)"
            "set(SHADER_OPT BATCHABLE)"
            _qm_cmake "${_qm_cmake}")
        file(WRITE "${qml_material_SOURCE_DIR}/CMakeLists.txt" "${_qm_cmake}")
        message(STATUS "QmlMaterial: disabled shader OPTIMIZED (spirv-opt / Vulkan SDK not required)")
    endif()
endif()

# QmlMaterial icon fonts are Git LFS objects — pull before qml_material compiles qrc.
set(_QM_FONT "${qml_material_SOURCE_DIR}/assets/MaterialSymbolsRounded.wght_400.opsz_24.fill_0.woff2")
if(EXISTS "${_QM_FONT}")
    file(READ "${_QM_FONT}" _QM_FONT_HEAD LIMIT 40)
    if(_QM_FONT_HEAD MATCHES "^version https://git-lfs")
        find_program(GIT_LFS_EXECUTABLE git-lfs)
        if(GIT_LFS_EXECUTABLE)
            execute_process(
                COMMAND ${GIT_LFS_EXECUTABLE} pull
                WORKING_DIRECTORY "${qml_material_SOURCE_DIR}"
                RESULT_VARIABLE _QM_LFS_RESULT
            )
            if(NOT _QM_LFS_RESULT EQUAL 0)
                message(WARNING "git lfs pull failed for QmlMaterial fonts; icons may be missing")
            endif()
        else()
            message(WARNING "git-lfs not found; Material icon fonts may be missing")
        endif()
    endif()
endif()
unset(_QM_FONT)
unset(_QM_FONT_HEAD)
unset(_QM_LFS_RESULT)

set(CMAKE_AUTOMOC ON)

include(${CMAKE_CURRENT_SOURCE_DIR}/src/CMakeLists.txt)

add_library(arachnel_app_support STATIC ${ARACHNEL_APP_SUPPORT_SOURCES})
target_link_libraries(arachnel_app_support PRIVATE Qt6::Core Qt6::Gui Qt6::Network)
if(WIN32)
    target_link_libraries(arachnel_app_support PRIVATE dbghelp shell32 user32)
endif()

# Keep the plugin API symbol in the executable even though it has no direct callers.
add_library(arachnel_plugin_api OBJECT src/core/plugins/plugin_api.cpp)
set_target_properties(arachnel_plugin_api PROPERTIES AUTOMOC OFF AUTOUIC OFF)
target_include_directories(arachnel_plugin_api PRIVATE ${ARACHNEL_CORE_INCLUDE_DIRS})
# This file defines the symbol, so it must see the export declaration, not dllimport.
target_compile_definitions(arachnel_plugin_api PRIVATE ARACHNEL_PLUGIN_BUILD)
target_link_libraries(arachnel_plugin_api PRIVATE Qt6::Core)

add_library(arachnel_core STATIC ${ARACHNEL_CORE_SOURCES})
target_include_directories(arachnel_core PUBLIC ${ARACHNEL_CORE_INCLUDE_DIRS})
target_compile_definitions(arachnel_core PRIVATE "ARACHNEL_VERSION=\"${ARACHNEL_VERSION}\"")
target_link_libraries(arachnel_core
    PUBLIC
        Qt6::Core
        Qt6::Gui
        Qt6::Network
    PRIVATE
        Qt6::Concurrent
        Qt6::Qml
        Qt6::Quick
        arachnel_app_support
        arachnel_plugin_api
)
arachnel_setup_libtorrent(arachnel_core)

qt_add_executable(arachnel_app
    ${ARACHNEL_APP_SOURCES}
)

# Shipped file name. The CMake target keeps its old name so every script and
# qt_add_* call below still refers to it, and applicationName stays "Arachnel"
# (see settings_identity.cpp) so the data directory and Proton prefixes do not move.
set_target_properties(arachnel_app PROPERTIES OUTPUT_NAME SproutLauncher)

if(WIN32)
    set_target_properties(arachnel_app PROPERTIES WIN32_EXECUTABLE TRUE)

    set(_arachnel_icon_ico "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/arachnel.ico")
    set(_arachnel_manifest "${CMAKE_CURRENT_SOURCE_DIR}/resources/windows/SproutLauncher.manifest")
    set(_arachnel_icon_rc "${CMAKE_CURRENT_BINARY_DIR}/arachnel_app_icon.rc")
    set(_arachnel_rc_text "")
    set(_arachnel_rc_depends "")
    if(EXISTS "${_arachnel_icon_ico}")
        string(APPEND _arachnel_rc_text "IDI_ICON1 ICON \"${_arachnel_icon_ico}\"\n")
        list(APPEND _arachnel_rc_depends "${_arachnel_icon_ico}")
    endif()
    # 1 = CREATEPROCESS_MANIFEST_RESOURCE_ID, 24 = RT_MANIFEST. The manifest opts into the
    # segment heap, which hands freed memory back to Windows (see the manifest).
    string(APPEND _arachnel_rc_text "1 24 \"${_arachnel_manifest}\"\n")
    list(APPEND _arachnel_rc_depends "${_arachnel_manifest}")
    file(WRITE "${_arachnel_icon_rc}" "${_arachnel_rc_text}")
    set_source_files_properties("${_arachnel_icon_rc}" PROPERTIES OBJECT_DEPENDS "${_arachnel_rc_depends}")
    target_sources(arachnel_app PRIVATE "${_arachnel_icon_rc}")
endif()

qt_add_resources(arachnel_app "arachnel_app_icons"
    PREFIX "/icons"
    FILES
        resources/icons/png/16.png
        resources/icons/png/24.png
        resources/icons/png/32.png
        resources/icons/png/48.png
        resources/icons/png/64.png
        resources/icons/png/128.png
        resources/icons/png/256.png
        resources/icons/png/512.png
)

# MinGW i686 runtime for Steamless.CLI.exe under Wine Mono (Linux only at runtime).
# Nunito (SIL OFL 1.1, resources/fonts/OFL.txt): the UI typeface. Static weights
# baked from Google Fonts' variable font, subset to Latin + Cyrillic.
qt_add_resources(arachnel_app "arachnel_fonts"
    PREFIX "/fonts"
    BASE "resources/fonts"
    FILES
        resources/fonts/Nunito-Regular.ttf
        resources/fonts/Nunito-Medium.ttf
        resources/fonts/Nunito-SemiBold.ttf
        resources/fonts/Nunito-Bold.ttf
)

qt_add_resources(arachnel_app "arachnel_art"
    PREFIX "/art"
    BASE "resources/art"
    FILES
        resources/art/emblem.png
        resources/art/emblem-small.png
        resources/art/hills-light.png
        resources/art/hills-dark.png
        resources/art/hero-spray-light.png
        resources/art/hero-spray-dark.png
        resources/art/vignette-light.png
        resources/art/vignette-dark.png
)

qt_add_resources(arachnel_app "arachnel_steamless"
    PREFIX "/steamless"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/resources/steamless"
    FILES
        resources/steamless/libgcc_s_dw2-1.dll
        resources/steamless/libwinpthread-1.dll
)

function(sprout_add_offline_mode target)
    qt_add_resources(${target} "offline_mode_${target}"
        PREFIX "/offline-mode"
        BASE "${CMAKE_CURRENT_SOURCE_DIR}/resources/offline-mode"
        FILES
            resources/offline-mode/x86/steam_api.dll
            resources/offline-mode/x64/steam_api64.dll
            resources/offline-mode/LICENSE
            resources/offline-mode/README.md
    )
endfunction()
sprout_add_offline_mode(arachnel_app)

function(sprout_add_uc_online2 target)
    qt_add_resources(${target} "uc_online2_${target}"
        PREFIX "/uc-online2"
        BASE "${CMAKE_CURRENT_SOURCE_DIR}/resources/uc-online2"
        FILES
            resources/uc-online2/x86/steam_api.dll
            resources/uc-online2/x64/steam_api64.dll
            resources/uc-online2/plugins/EOS_custom.dll
            resources/uc-online2/plugins/unity_auth_bypass.dll
            resources/uc-online2/plugins/photon_universal.dll
            resources/uc-online2/plugins/overlay_proxy.dll
            resources/uc-online2/LICENSE.md
            resources/uc-online2/README.md
    )
endfunction()
sprout_add_uc_online2(arachnel_app)

file(GLOB_RECURSE ARACHNEL_QML_FILES CONFIGURE_DEPENDS
     RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
     "${CMAKE_CURRENT_SOURCE_DIR}/qml/*.qml")

set_source_files_properties(
    qml/theme/Appearance.qml
    qml/theme/AppMotion.qml
    qml/theme/AccentColors.qml
    qml/i18n/Messages.qml
    PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

set(_arachnel_qml_module_args
    URI arachnel
    QML_FILES
        ${ARACHNEL_QML_FILES}
    DEPENDENCIES
        Qcm.Material
        QtQuick.Effects
)
if(ARACHNEL_FAST_BUILD)
    list(APPEND _arachnel_qml_module_args NO_CACHEGEN)
endif()

qt_add_qml_module(arachnel_app ${_arachnel_qml_module_args})

arachnel_setup_translations(arachnel_app)

add_dependencies(arachnel_app qml_materialplugin)

target_compile_definitions(arachnel_app PRIVATE
    "QT_QML_MATERIAL_IMPORT_PATH=\"qml_modules\""
    "ARACHNEL_VERSION=\"${ARACHNEL_VERSION}\""
)

target_link_libraries(arachnel_app
    PRIVATE
        arachnel_core
        arachnel_plugin_api
        Qt6::Core
        Qt6::Gui
        Qt6::Network
        Qt6::Concurrent
        Qt6::Qml
        Qt6::Quick
        qml_material::qml_material
)

qt_import_qml_plugins(arachnel_app)

arachnel_copy_libtorrent_runtime(arachnel_app)

find_package(Qt6 QUIET COMPONENTS Test)
if(TARGET Qt6::Test)
    enable_testing()
    add_executable(online_fix_package_tests tests/online_fix_package_tests.cpp
        src/core/install/online_fix_package.cpp)
    target_include_directories(online_fix_package_tests PRIVATE ${ARACHNEL_CORE_INCLUDE_DIRS})
    target_link_libraries(online_fix_package_tests PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME online_fix_package_tests COMMAND online_fix_package_tests)

    add_executable(online_fix_overlay_tests tests/online_fix_overlay_tests.cpp
        src/core/install/online_fix_overlay.cpp src/core/install/unsteam_overlay.cpp
        src/core/install/steam_api_mode.cpp src/core/install/game_detection.cpp
        src/core/install/uc_eos_plugin.cpp src/core/install/uc_eos_config.cpp
        src/core/install/uc_photon_config.cpp
        src/core/install/uc_overlay_proxy.cpp src/core/util/file_utils.cpp)
    sprout_add_uc_online2(online_fix_overlay_tests)
    target_include_directories(online_fix_overlay_tests PRIVATE ${ARACHNEL_CORE_INCLUDE_DIRS})
    target_link_libraries(online_fix_overlay_tests PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME online_fix_overlay_tests COMMAND online_fix_overlay_tests)

    add_executable(core_flow_tests tests/core_flow_tests.h tests/core_flow_tests.cpp
        tests/core_flow_tests_launch.cpp tests/core_flow_tests_install.cpp
        tests/core_flow_tests_jobs.cpp tests/core_flow_tests_catalog.cpp
        tests/core_flow_tests_runtime.cpp)
    sprout_add_uc_online2(core_flow_tests)
    sprout_add_offline_mode(core_flow_tests)
    target_link_libraries(core_flow_tests PRIVATE arachnel_core Qt6::Test)
    add_library(core_flow_test_plugin MODULE tests/plugin_boundary_test_plugin.cpp)
    target_include_directories(core_flow_test_plugin PRIVATE ${ARACHNEL_CORE_INCLUDE_DIRS})
    target_link_libraries(core_flow_test_plugin PRIVATE Qt6::Core)
    add_library(core_flow_steamidra_test_plugin MODULE tests/plugin_boundary_test_plugin.cpp)
    target_include_directories(core_flow_steamidra_test_plugin PRIVATE ${ARACHNEL_CORE_INCLUDE_DIRS})
    target_link_libraries(core_flow_steamidra_test_plugin PRIVATE Qt6::Core)
    target_compile_definitions(core_flow_steamidra_test_plugin PRIVATE
        TEST_PLUGIN_STEAMIDRA)
    target_compile_definitions(core_flow_tests PRIVATE
        CORE_FLOW_TEST_PLUGIN="$<TARGET_FILE:core_flow_test_plugin>"
        CORE_FLOW_STEAMIDRA_TEST_PLUGIN="$<TARGET_FILE:core_flow_steamidra_test_plugin>")
    add_dependencies(core_flow_tests core_flow_test_plugin core_flow_steamidra_test_plugin)
    arachnel_copy_libtorrent_runtime(core_flow_tests)
    add_test(NAME core_flow_tests COMMAND core_flow_tests)

    add_executable(cli_install_tests tests/cli_install_tests.cpp)
    target_link_libraries(cli_install_tests PRIVATE arachnel_core arachnel_app_support
        Qt6::Concurrent Qt6::Network Qt6::Test)
    arachnel_copy_libtorrent_runtime(cli_install_tests)
    add_test(NAME cli_install_tests COMMAND cli_install_tests)
    add_executable(cli_launch_tests tests/cli_launch_tests.cpp)
    target_link_libraries(cli_launch_tests PRIVATE arachnel_core Qt6::Test)
    arachnel_copy_libtorrent_runtime(cli_launch_tests)
    add_test(NAME cli_launch_tests COMMAND cli_launch_tests)
    add_executable(app_update_hint_tests tests/app_update_hint_tests.cpp)
    target_link_libraries(app_update_hint_tests PRIVATE arachnel_core Qt6::Test)
    arachnel_copy_libtorrent_runtime(app_update_hint_tests)
    add_test(NAME app_update_hint_tests COMMAND app_update_hint_tests)

    add_executable(torrent_shutdown_tests EXCLUDE_FROM_ALL
        tests/torrent_shutdown_tests.cpp
        src/core/torrent/torrent_metadata_fetcher.cpp
        src/core/torrent/torrent_session.cpp
        src/core/torrent/torrent_session_poll.cpp
        src/core/torrent/torrent_settings.cpp)
    target_include_directories(torrent_shutdown_tests PRIVATE src/core/torrent)
    target_link_libraries(torrent_shutdown_tests PRIVATE Qt6::Core Qt6::Network Qt6::Concurrent Qt6::Test)
    if(TARGET torrent-rasterbar)
        target_link_libraries(torrent_shutdown_tests PRIVATE torrent-rasterbar)
    else()
        target_link_libraries(torrent_shutdown_tests PRIVATE PkgConfig::LIBTORRENT)
    endif()
endif()

if(WIN32)
    target_link_libraries(arachnel_core PRIVATE ole32 shell32 crypt32 user32)
else()
    # main.cpp uses QApplication on Linux; the core uses Widgets too.
    target_link_libraries(arachnel_core PRIVATE Qt6::Widgets)
    target_link_libraries(arachnel_app PRIVATE Qt6::Widgets)
    target_link_options(arachnel_app PRIVATE -rdynamic)
    find_package(X11)
    if(X11_FOUND)
        target_compile_definitions(arachnel_core PRIVATE ARACHNEL_HAVE_X11=1)
        target_link_libraries(arachnel_core PRIVATE X11::X11)
    endif()
endif()
