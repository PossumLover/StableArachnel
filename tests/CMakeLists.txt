cmake_minimum_required(VERSION 3.20)
project(sprout_network_tests LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Concurrent Network Test)
enable_testing()
set(core "${CMAKE_CURRENT_SOURCE_DIR}/../src/core")
add_executable(catalog_storage_tests catalog_storage_tests.cpp
    ${core}/catalog/trailer_cache.cpp)
target_include_directories(catalog_storage_tests PRIVATE ${core}/catalog)
target_link_libraries(catalog_storage_tests PRIVATE Qt6::Core Qt6::Network Qt6::Test)
add_test(NAME catalog_storage_tests COMMAND catalog_storage_tests)

set(transport_test_sources
    transport_stubs.cpp
    ${core}/torrent/torrent_session.h
    ${core}/jobs/http_download_session.h
    ${core}/catalog/hydra_catalog_client.cpp
    ${core}/catalog/game_metadata_service.cpp
    ${core}/catalog/game_metadata_service_network.cpp
    ${core}/catalog/catalog_parser.cpp
    ${core}/catalog/catalog_identity.cpp
    ${core}/catalog/catalog_merge.cpp
    ${core}/catalog/catalog_search_utils.cpp
    ${core}/catalog/catalog_model.cpp
    ${core}/catalog/catalog_filter_service.cpp
    ${core}/catalog/content_rating_store.cpp
    ${core}/catalog/catalog_types.cpp
    ${core}/catalog/catalog_genre_normalize.cpp
    ${core}/install/install_kind.cpp
    ${core}/jobs/torbox_download_session.cpp
    ${core}/jobs/job_store.cpp
    ${core}/jobs/job_model.cpp
    ${core}/jobs/job_kind.cpp
    ${core}/jobs/job_display.cpp
    ${core}/jobs/job_orchestrator.cpp
    ${core}/jobs/job_orchestrator_progress.cpp
    ${core}/jobs/job_orchestrator_completion.cpp
    ${core}/jobs/job_status.cpp
    ${core}/settings/settings_store.cpp
    ${core}/settings/settings_store_persistence.cpp
    ${core}/settings/settings_store_debrid.cpp
    ${core}/library/storage_library.cpp
    ${core}/library/library_model.cpp
    ${core}/library/library_view_model.cpp
    ${core}/catalog/torbox_cache_service.cpp
    ${core}/library/library_recovery.cpp
    ${core}/library/library_store.cpp
    ${core}/util/private_file.cpp
    ${core}/install/uc_eos_config.cpp
    ${core}/install/uc_photon_config.cpp
    ${core}/library/achievement_files.cpp
    ${core}/library/achievement_service.cpp
    ${core}/library/library_snapshot.cpp
    ${core}/library/storage_library_model.cpp
    ${core}/plugins/source_plugin_model.cpp)
add_executable(network_tests network_tests.cpp ${transport_test_sources})
target_include_directories(network_tests PRIVATE
    ${core}/catalog ${core}/install ${core}/jobs ${core}/settings
    ${core}/library ${core}/plugins ${core}/runtime ${core}/torrent ${core}/i18n ${core}/util
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/app)
target_compile_definitions(network_tests PRIVATE ARACHNEL_VERSION="test")
target_link_libraries(network_tests PRIVATE Qt6::Core Qt6::Concurrent Qt6::Network Qt6::Test)
if(WIN32)
    target_link_libraries(network_tests PRIVATE crypt32)
endif()
add_test(NAME network_tests COMMAND network_tests)
add_executable(jobs_settings_tests jobs_settings_tests.cpp ${transport_test_sources})
target_include_directories(jobs_settings_tests PRIVATE
    ${core}/catalog ${core}/install ${core}/jobs ${core}/settings
    ${core}/library ${core}/plugins ${core}/runtime ${core}/torrent ${core}/i18n ${core}/util
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/app)
target_compile_definitions(jobs_settings_tests PRIVATE ARACHNEL_VERSION="test")
target_link_libraries(jobs_settings_tests PRIVATE Qt6::Core Qt6::Concurrent Qt6::Network Qt6::Test)
if(WIN32)
    target_link_libraries(jobs_settings_tests PRIVATE crypt32)
endif()
add_test(NAME jobs_settings_tests COMMAND jobs_settings_tests)

add_executable(cover_coordinator_tests cover_coordinator_tests.cpp ${transport_test_sources}
    ${core}/catalog/catalog_cover_coordinator.cpp ${core}/catalog/cover_image_cache.cpp)
target_include_directories(cover_coordinator_tests PRIVATE
    ${core}/catalog ${core}/install ${core}/jobs ${core}/settings
    ${core}/library ${core}/plugins ${core}/runtime ${core}/torrent ${core}/i18n ${core}/util
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/app)
target_compile_definitions(cover_coordinator_tests PRIVATE ARACHNEL_VERSION="test")
target_link_libraries(cover_coordinator_tests PRIVATE Qt6::Core Qt6::Concurrent Qt6::Network Qt6::Test)
if(WIN32)
    target_link_libraries(cover_coordinator_tests PRIVATE crypt32)
endif()
add_test(NAME cover_coordinator_tests COMMAND cover_coordinator_tests)

add_executable(catalog_search_tests catalog_search_tests.cpp
    ${core}/catalog/catalog_identity.cpp ${core}/catalog/catalog_merge.cpp
    ${core}/catalog/catalog_model.cpp ${core}/catalog/catalog_filter_service.cpp
    ${core}/catalog/content_rating_store.cpp ${core}/catalog/catalog_types.cpp
    ${core}/catalog/catalog_genre_normalize.cpp ${core}/install/install_kind.cpp)
target_include_directories(catalog_search_tests PRIVATE ${core}/catalog ${core}/install
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/app)
target_link_libraries(catalog_search_tests PRIVATE Qt6::Core Qt6::Concurrent Qt6::Network Qt6::Test)
add_test(NAME catalog_search_tests COMMAND catalog_search_tests)

add_executable(catalog_snapshot_tests catalog_snapshot_tests.cpp
    ${core}/catalog/catalog_snapshot.cpp ${core}/catalog/catalog_disk_cache.cpp ${core}/catalog/catalog_types.cpp
    ${core}/catalog/catalog_genre_normalize.cpp
    ${core}/install/install_kind.cpp)
target_include_directories(catalog_snapshot_tests PRIVATE ${core}/catalog ${core}/install
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/app)
target_link_libraries(catalog_snapshot_tests PRIVATE Qt6::Core Qt6::Concurrent Qt6::Test)
add_test(NAME catalog_snapshot_tests COMMAND catalog_snapshot_tests)

add_executable(parser_tests parser_tests.cpp
    ${core}/platform/steam_shortcuts_vdf.cpp ${core}/runtime/installscript_vdf.cpp
    ${core}/library/achievement_files.cpp)
target_include_directories(parser_tests PRIVATE ${core}/platform ${core}/runtime ${core}/library
    ${core}/plugins)
target_link_libraries(parser_tests PRIVATE Qt6::Core Qt6::Test)
if(WIN32)
    target_link_libraries(parser_tests PRIVATE advapi32)
endif()
add_test(NAME parser_tests COMMAND parser_tests)

add_executable(reliability_tests reliability_tests.cpp
    ${core}/catalog/catalog_disk_cache.cpp ${core}/util/file_utils.cpp
    ${core}/social/presence_service.cpp ${core}/jobs/http_download_session.cpp)
target_include_directories(reliability_tests PRIVATE ${core}/catalog ${core}/util ${core}/social ${core}/jobs ${core}/runtime)
target_link_libraries(reliability_tests PRIVATE Qt6::Core Qt6::Network Qt6::Test Qt6::Concurrent)
add_test(NAME reliability_tests COMMAND reliability_tests)

add_executable(library_health_tests library_health_tests.cpp
    ${core}/library/library_health.cpp
    ${core}/install/game_detection.cpp
    ${core}/install/refix_install.cpp
    ${core}/install/steam_api_mode.cpp
    ${core}/install/uc_workshop.cpp
    ${core}/install/uc_plugins.cpp
    ${core}/install/uc_overlay_proxy.cpp
    ${core}/install/uc_eos_config.cpp
    ${core}/install/uc_photon_config.cpp
    ${core}/install/online_fix_overlay.cpp
    ${core}/install/unsteam_overlay.cpp
    ${core}/install/install_heuristics.cpp
    ${core}/install/install_analysis.cpp
    ${core}/install/install_kind.cpp
    ${core}/util/file_utils.cpp)
target_include_directories(library_health_tests PRIVATE
    ${core}/library ${core}/install ${core}/util
    ${core}/platform ${core}/plugins ${core}/catalog ${core}/settings)
target_link_libraries(library_health_tests PRIVATE Qt6::Core Qt6::Test)
qt_add_resources(library_health_tests "uc_test_files"
    PREFIX "/uc-online2"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/../resources/uc-online2"
    FILES
        ../resources/uc-online2/x86/steam_api.dll
        ../resources/uc-online2/x64/steam_api64.dll
        ../resources/uc-online2/plugins/EOS_custom.dll
        ../resources/uc-online2/plugins/unity_auth_bypass.dll
        ../resources/uc-online2/plugins/photon_universal.dll
        ../resources/uc-online2/plugins/overlay_proxy.dll
)
add_test(NAME library_health_tests COMMAND library_health_tests)

add_executable(uc_workshop_tests uc_workshop_tests.cpp
    ${core}/install/uc_workshop.cpp)
target_include_directories(uc_workshop_tests PRIVATE ${core}/install)
target_link_libraries(uc_workshop_tests PRIVATE Qt6::Core Qt6::Test)
add_test(NAME uc_workshop_tests COMMAND uc_workshop_tests -o -,txt)

add_executable(online_fix_package_tests online_fix_package_tests.cpp
    ${core}/install/online_fix_package.cpp)
target_include_directories(online_fix_package_tests PRIVATE ${core}/install)
target_link_libraries(online_fix_package_tests PRIVATE Qt6::Core Qt6::Test)
add_test(NAME online_fix_package_tests COMMAND online_fix_package_tests)

add_executable(online_fix_overlay_tests online_fix_overlay_tests.cpp
    ${core}/install/online_fix_overlay.cpp ${core}/install/unsteam_overlay.cpp
    ${core}/install/steam_api_mode.cpp
    ${core}/install/uc_workshop.cpp ${core}/install/game_detection.cpp
    ${core}/install/uc_plugins.cpp ${core}/install/uc_eos_config.cpp
    ${core}/install/uc_photon_config.cpp
    ${core}/install/uc_overlay_proxy.cpp
    ${core}/util/file_utils.cpp)
target_include_directories(online_fix_overlay_tests PRIVATE
    ${core}/install ${core}/util ${core}/platform ${core}/plugins ${core}/catalog
    ${core}/library ${core}/settings)
target_link_libraries(online_fix_overlay_tests PRIVATE Qt6::Core Qt6::Test)
qt_add_resources(online_fix_overlay_tests "uc_test_files_overlay"
    PREFIX "/uc-online2"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/../resources/uc-online2"
    FILES
        ../resources/uc-online2/x86/steam_api.dll
        ../resources/uc-online2/x64/steam_api64.dll
        ../resources/uc-online2/plugins/EOS_custom.dll
        ../resources/uc-online2/plugins/unity_auth_bypass.dll
        ../resources/uc-online2/plugins/photon_universal.dll
        ../resources/uc-online2/plugins/overlay_proxy.dll
)
add_test(NAME online_fix_overlay_tests COMMAND online_fix_overlay_tests)

if(WIN32)
    target_sources(reliability_tests PRIVATE
        ${core}/launch/process_launcher.cpp ${core}/launch/process_tracker.cpp)
    target_include_directories(reliability_tests PRIVATE ${core}/launch ${core}/library
        ${core}/plugins ${core}/install ${core}/settings ${CMAKE_CURRENT_SOURCE_DIR}/../src/app)
    target_link_libraries(reliability_tests PRIVATE shell32)
endif()

# A plugin that answers with string literals, loaded through the real plugin host and
# unloaded again; everything the host kept from it must still be readable.
find_package(Qt6 6.8 REQUIRED COMPONENTS Concurrent Gui)
add_library(boundary_test_plugin MODULE plugin_boundary_test_plugin.cpp)
target_include_directories(boundary_test_plugin PRIVATE
    ${core}/plugins ${core}/catalog ${core}/install ${core}/library)
target_link_libraries(boundary_test_plugin PRIVATE Qt6::Core)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND NOT WIN32)
    # GNU unique symbols keep a library mapped after dlclose; this one has to go.
    target_compile_options(boundary_test_plugin PRIVATE -fno-gnu-unique)
endif()
add_executable(plugin_boundary_tests
    plugin_boundary_tests.cpp
    ${core}/plugins/plugin_source_sync.cpp
    ${core}/catalog/catalog_snapshot.cpp
    ${core}/util/process_memory.cpp
    ${core}/plugins/plugin_boundary.cpp
    ${core}/plugins/plugin_host.cpp
    ${core}/plugins/plugin_host_async.cpp
    ${core}/plugins/plugin_host_packages.cpp
    ${core}/plugins/plugin_catalog_json.cpp
    ${core}/plugins/plugin_version.cpp
    ${core}/plugins/source_plugin_model.cpp
    ${core}/catalog/catalog_disk_cache.cpp
    ${core}/catalog/catalog_parser.cpp
    ${core}/catalog/catalog_types.cpp
    ${core}/catalog/catalog_genre_normalize.cpp
    ${core}/install/install_kind.cpp
    ${core}/install/install_analysis.cpp
    ${core}/library/library_model.cpp
    ${core}/library/library_recovery.cpp
    ${core}/library/library_store.cpp
    ${core}/util/private_file.cpp
    ${core}/install/uc_eos_config.cpp
    ${core}/install/uc_photon_config.cpp
    ${core}/util/file_utils.cpp)
target_include_directories(plugin_boundary_tests PRIVATE
    ${core}/catalog ${core}/install ${core}/jobs ${core}/settings ${core}/library
    ${core}/plugins ${core}/runtime ${core}/torrent ${core}/util ${core}/i18n
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/app)
target_compile_definitions(plugin_boundary_tests PRIVATE ARACHNEL_VERSION="test"
    BOUNDARY_TEST_PLUGIN="$<TARGET_FILE:boundary_test_plugin>")
target_link_libraries(plugin_boundary_tests PRIVATE
    Qt6::Core Qt6::Concurrent Qt6::Gui Qt6::Network Qt6::Test)
add_dependencies(plugin_boundary_tests boundary_test_plugin)
add_test(NAME plugin_boundary_tests COMMAND plugin_boundary_tests)

if(WIN32)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Gui Qml)
    add_executable(window_resize_tests window_resize_tests.cpp
        ../src/app/window_frame.cpp)
    target_compile_definitions(window_resize_tests PRIVATE
        SPROUT_WINDOW_CHROME_QML="${CMAKE_CURRENT_SOURCE_DIR}/../qml/components/WindowChrome.qml")
    target_link_libraries(window_resize_tests PRIVATE Qt6::Gui Qt6::Qml Qt6::Test user32)
    add_test(NAME window_resize_tests COMMAND window_resize_tests -o -,txt)
    set_tests_properties(window_resize_tests PROPERTIES TIMEOUT 30)
endif()

add_executable(compatibility_plan_tests compatibility_plan_tests.cpp
    ${core}/install/compatibility_plan.cpp)
target_include_directories(compatibility_plan_tests PRIVATE ${core}/install ${core}/catalog)
target_link_libraries(compatibility_plan_tests PRIVATE Qt6::Core Qt6::Test)
add_test(NAME compatibility_plan_tests COMMAND compatibility_plan_tests)

add_executable(launch_plan_tests launch_plan_tests.cpp ${core}/launch/launch_plan.cpp)
target_include_directories(launch_plan_tests PRIVATE
    ${core}/launch ${core}/library ${core}/plugins ${core}/catalog ${core}/install
    ${core}/settings ${core}/platform ${CMAKE_CURRENT_SOURCE_DIR}/../src/app)
target_link_libraries(launch_plan_tests PRIVATE Qt6::Core Qt6::Test)
add_test(NAME launch_plan_tests COMMAND launch_plan_tests)

add_executable(process_exit_tests process_exit_tests.cpp ../src/app/process_exit.cpp)
target_include_directories(process_exit_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/app)
target_link_libraries(process_exit_tests PRIVATE Qt6::Core Qt6::Test)
add_test(NAME process_exit_tests COMMAND process_exit_tests -o -,txt)
set_tests_properties(process_exit_tests PROPERTIES TIMEOUT 60)

# The mod engines use QtCore and QtNetwork only. No installed games or clients required.
file(GLOB mod_engines CONFIGURE_DEPENDS "${core}/mods/*.cpp")
list(FILTER mod_engines EXCLUDE REGEX "mod_manager[.]cpp$")
add_library(mod_test_engines STATIC ${mod_engines} mod_uc_workshop_stubs.cpp)
target_include_directories(mod_test_engines PUBLIC ${core}/mods)
target_link_libraries(mod_test_engines PUBLIC Qt6::Core Qt6::Network)
file(GLOB mod_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/mod_*_tests.cpp")
foreach(source IN LISTS mod_tests)
    get_filename_component(test_name "${source}" NAME_WE)
    add_executable(${test_name} "${source}")
    target_link_libraries(${test_name} PRIVATE mod_test_engines Qt6::Test)
    add_test(NAME ${test_name} COMMAND ${test_name} -o -,txt)
endforeach()

find_package(Qt6 6.8 REQUIRED COMPONENTS Gui)
add_executable(external_games_tests external_games_tests.cpp ${core}/library/external_games.cpp)
target_include_directories(external_games_tests PRIVATE ${core}/library)
target_link_libraries(external_games_tests PRIVATE Qt6::Gui Qt6::Test)
add_test(NAME external_games_tests COMMAND external_games_tests -o -,txt)

add_executable(library_recovery_tests library_recovery_tests.cpp
    ${core}/library/library_recovery.cpp ${core}/library/library_store.cpp
    ${core}/util/private_file.cpp
    ${core}/install/uc_eos_config.cpp
    ${core}/install/uc_photon_config.cpp
    ${core}/catalog/catalog_types.cpp ${core}/catalog/catalog_genre_normalize.cpp
    ${core}/install/install_kind.cpp)
target_include_directories(library_recovery_tests PRIVATE
    ${core}/library ${core}/catalog ${core}/install ${core}/settings ${core}/util)
target_link_libraries(library_recovery_tests PRIVATE Qt6::Core Qt6::Test)
add_test(NAME library_recovery_tests COMMAND library_recovery_tests -o -,txt)
if(WIN32)
    target_link_libraries(plugin_boundary_tests PRIVATE crypt32)
    target_link_libraries(library_recovery_tests PRIVATE crypt32)
endif()
