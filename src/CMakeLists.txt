cmake_minimum_required(VERSION 3.22)

set(KYS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")
include("${KYS_ROOT}/cmake/KysSources.cmake")
include("${KYS_ROOT}/cmake/KysDeterministicFloatingPoint.cmake")

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(yaml-cpp CONFIG REQUIRED)
find_package(libzip CONFIG REQUIRED)
find_package(ZLIB REQUIRED)
find_package(unordered_dense CONFIG REQUIRED)
find_package(utf8cpp CONFIG REQUIRED)
find_package(Boost CONFIG REQUIRED COMPONENTS algorithm container endian scope)
find_path(HAT_TRIE_INCLUDE_DIR tsl/htrie_map.h REQUIRED)
find_package(Python3 COMPONENTS Interpreter REQUIRED)

set(KYS_BUILD_GRAPHICAL_COMPONENTS OFF)
if(KYS_BUILD_GAME OR BUILD_TESTING)
    set(KYS_BUILD_GRAPHICAL_COMPONENTS ON)
    find_package(SDL3 CONFIG REQUIRED)
    find_package(SDL3_image CONFIG REQUIRED)
    find_package(SDL3_mixer CONFIG REQUIRED)
    find_package(SDL3_ttf CONFIG REQUIRED)
    find_package(PNG REQUIRED)
    find_package(WebP CONFIG REQUIRED)
endif()

if(BUILD_TESTING)
    find_package(Catch2 CONFIG REQUIRED)
    include(Catch)
endif()

set(KYS_COMMON_INCLUDES
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${KYS_ROOT}/include"
    "${KYS_ROOT}/mod"
)

set(KYS_COMMON_DEFINITIONS WITH_NETWORK)
if(WIN32)
    add_compile_definitions(_WIN32_WINNT=0x0601)
    list(APPEND KYS_COMMON_DEFINITIONS WIN32_LEAN_AND_MEAN NOMINMAX)
endif()

kys_collect_battle_sources(KYS_BATTLE_SOURCES "${KYS_ROOT}")

add_library(kys_battle_core STATIC ${KYS_BATTLE_SOURCES})
target_include_directories(kys_battle_core PUBLIC ${KYS_COMMON_INCLUDES})
target_compile_definitions(kys_battle_core PRIVATE KYS_HEADLESS_CORE NOMINMAX)
target_link_libraries(kys_battle_core PUBLIC unordered_dense::unordered_dense)
kys_enable_deterministic_floating_point(kys_battle_core)

kys_collect_chess_core_sources(KYS_CHESS_CORE_SOURCES "${KYS_ROOT}")
add_library(kys_chess_core STATIC ${KYS_CHESS_CORE_SOURCES})
target_include_directories(kys_chess_core PUBLIC ${KYS_COMMON_INCLUDES} "${HAT_TRIE_INCLUDE_DIR}")
target_compile_definitions(kys_chess_core PRIVATE KYS_HEADLESS_CORE NOMINMAX)
target_link_libraries(kys_chess_core PUBLIC
    kys_battle_core
    utf8cpp::utf8cpp
    Boost::algorithm
    Boost::container
    Boost::endian
    Boost::scope
    yaml-cpp::yaml-cpp
    libzip::zip
    ZLIB::ZLIB
)
kys_enable_deterministic_floating_point(kys_chess_core)

if(KYS_BUILD_CHESS_CLI OR BUILD_TESTING)
    find_package(Boost CONFIG REQUIRED COMPONENTS tokenizer)
    kys_collect_protocol_sources(KYS_PROTOCOL_SOURCES "${KYS_ROOT}")
    add_library(kys_protocol STATIC ${KYS_PROTOCOL_SOURCES})
    target_compile_definitions(kys_protocol PRIVATE KYS_HEADLESS_CORE NOMINMAX)
    target_link_libraries(kys_protocol PUBLIC kys_chess_core PRIVATE Boost::tokenizer)
    kys_enable_deterministic_floating_point(kys_protocol)
endif()

set(KYS_BATTLE_MAPS_OUTPUT "${KYS_ROOT}/config/chess_maps.bin")
add_custom_command(
    OUTPUT "${KYS_BATTLE_MAPS_OUTPUT}"
    COMMAND "${Python3_EXECUTABLE}"
        "${KYS_ROOT}/tools/maps/compile_battle_maps.py"
        --config-dir "${KYS_ROOT}/config"
        --output "${KYS_BATTLE_MAPS_OUTPUT}"
    DEPENDS
        "${KYS_ROOT}/config/chess_battlefields.yaml"
        "${KYS_ROOT}/config/chess_battle_maps.yaml"
        "${KYS_ROOT}/tools/content/chess_yaml_data.py"
        "${KYS_ROOT}/tools/maps/battle_maps.py"
        "${KYS_ROOT}/tools/maps/compile_battle_maps.py"
    COMMENT "Compiling compact battle map catalog (chess_maps.bin)"
    VERBATIM
)
set(KYS_ROLES_OUTPUT "${KYS_ROOT}/config/chess_roles.bin")
add_custom_command(
    OUTPUT "${KYS_ROLES_OUTPUT}"
    COMMAND "${Python3_EXECUTABLE}" "${KYS_ROOT}/tools/content/compile_roles.py"
        --config-dir "${KYS_ROOT}/config" --output "${KYS_ROLES_OUTPUT}"
    DEPENDS "${KYS_ROOT}/config/chess_roles.yaml" "${KYS_ROOT}/tools/content/compile_roles.py"
        "${KYS_ROOT}/tools/content/chess_yaml_data.py"
    VERBATIM
)
add_custom_target(kys_battle_maps_catalog DEPENDS "${KYS_BATTLE_MAPS_OUTPUT}" "${KYS_ROLES_OUTPUT}")
add_dependencies(kys_chess_core kys_battle_maps_catalog)

if(NOT EMSCRIPTEN)
    find_package(Boost CONFIG REQUIRED COMPONENTS asio)
    find_package(Threads REQUIRED)
    target_link_libraries(kys_chess_core PUBLIC Boost::asio Threads::Threads)
endif()

set(KYS_EFFECT_SCHEMA_OUTPUTS)
if(NOT CMAKE_CROSSCOMPILING AND NOT ANDROID AND NOT EMSCRIPTEN)
    find_package(glaze CONFIG REQUIRED)
    add_executable(kys_effect_schema_codegen
        "${KYS_ROOT}/tools/kys_effect_schema_codegen/main.cpp"
        "${KYS_ROOT}/tools/kys_effect_schema_codegen/ChessEffectSchemaRenderer.cpp"
        "${KYS_ROOT}/tools/kys_effect_schema_codegen/ChessEffectSchemaWriter.cpp"
    )
    target_include_directories(kys_effect_schema_codegen PRIVATE
        ${KYS_COMMON_INCLUDES}
        "${KYS_ROOT}/tools/kys_effect_schema_codegen"
    )
    target_compile_definitions(kys_effect_schema_codegen PRIVATE KYS_HEADLESS_CORE NOMINMAX)
    target_link_libraries(kys_effect_schema_codegen PRIVATE
        kys_chess_core
        glaze::glaze
        yaml-cpp::yaml-cpp
    )
    kys_enable_deterministic_floating_point(kys_effect_schema_codegen)

    set(KYS_EFFECT_SCHEMA_OUTPUTS
        "${KYS_ROOT}/schemas/chess_effects/chess_combos.schema.json"
        "${KYS_ROOT}/schemas/chess_effects/chess_equipment.schema.json"
        "${KYS_ROOT}/schemas/chess_effects/chess_magic_effects.schema.json"
        "${KYS_ROOT}/schemas/chess_effects/chess_neigong.schema.json"
    )
    set(KYS_EFFECT_SCHEMA_STAMP
        "${CMAKE_CURRENT_BINARY_DIR}/kys_effect_schema_outputs.stamp")
    add_custom_command(
        OUTPUT ${KYS_EFFECT_SCHEMA_OUTPUTS} "${KYS_EFFECT_SCHEMA_STAMP}"
        COMMAND $<TARGET_FILE:kys_effect_schema_codegen>
            --output-dir "${KYS_ROOT}/schemas/chess_effects"
        COMMAND ${CMAKE_COMMAND} -E touch "${KYS_EFFECT_SCHEMA_STAMP}"
        DEPENDS kys_effect_schema_codegen
        COMMENT "Generating chess effect JSON schemas"
        VERBATIM
    )
    set_source_files_properties(${KYS_EFFECT_SCHEMA_OUTPUTS}
        PROPERTIES GENERATED TRUE HEADER_FILE_ONLY TRUE)
    add_custom_target(kys_effect_schema_outputs_internal
        DEPENDS ${KYS_EFFECT_SCHEMA_OUTPUTS} "${KYS_EFFECT_SCHEMA_STAMP}")
    set_property(TARGET kys_effect_schema_outputs_internal PROPERTY FOLDER "Internal")
endif()

if(KYS_BUILD_GRAPHICAL_COMPONENTS)
    find_package(Boost CONFIG REQUIRED COMPONENTS circular_buffer cobalt)
    find_package(glm CONFIG REQUIRED)
    find_path(TINYSOUNDFONT_INCLUDE_DIR tinysoundfont/tsf.h REQUIRED)
    kys_collect_top_level_sources(KYS_GAME_LIB_SOURCES "${KYS_ROOT}")
    list(REMOVE_ITEM KYS_GAME_LIB_SOURCES ${KYS_CHESS_CORE_SOURCES})
    get_filename_component(KYS_ENTRY_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/kys.cpp" REALPATH)
    list(REMOVE_ITEM KYS_GAME_LIB_SOURCES "${KYS_ENTRY_SOURCE}")

    add_library(kys_game_lib STATIC ${KYS_GAME_LIB_SOURCES})
    target_include_directories(kys_game_lib PUBLIC ${KYS_COMMON_INCLUDES} PRIVATE "${TINYSOUNDFONT_INCLUDE_DIR}")
    target_compile_definitions(kys_game_lib PUBLIC ${KYS_COMMON_DEFINITIONS})
    target_link_libraries(kys_game_lib PUBLIC
        glm::glm-header-only
        Boost::circular_buffer
        Boost::cobalt
        kys_battle_core
        kys_chess_core
        SDL3::SDL3
        SDL3_image::SDL3_image
        SDL3_mixer::SDL3_mixer
        SDL3_ttf::SDL3_ttf
        PNG::PNG
        WebP::webp
        yaml-cpp::yaml-cpp
        libzip::zip
    )
endif()

if(BUILD_TESTING OR (KYS_BUILD_GAME AND NOT EMSCRIPTEN AND NOT ANDROID AND NOT IOS))
    file(GLOB KYS_SWARM_SOURCES CONFIGURE_DEPENDS "${KYS_ROOT}/swarm/Swarm*.cpp")
    add_library(kys_swarm_support STATIC EXCLUDE_FROM_ALL ${KYS_SWARM_SOURCES})
    target_include_directories(kys_swarm_support PUBLIC "${KYS_ROOT}/swarm")
    target_link_libraries(kys_swarm_support PUBLIC kys_game_lib)
endif()

if(KYS_BUILD_GAME)
    set(KYS_PLATFORM_SOURCES)
    if(WIN32)
        find_program(KYS_PWSH pwsh REQUIRED)
        add_custom_command(
            OUTPUT "${CMAKE_CURRENT_SOURCE_DIR}/kys.ico"
            COMMAND "${KYS_PWSH}" -NoProfile -ExecutionPolicy Bypass -File "${KYS_ROOT}/tools/GenerateAppIcons.ps1" -Target Windows
            DEPENDS "${KYS_ROOT}/assets/app_icon.png" "${KYS_ROOT}/tools/GenerateAppIcons.ps1"
            COMMENT "Generating Windows app icon"
            VERBATIM
        )
        add_custom_target(kys_app_icon DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/kys.ico")
        list(APPEND KYS_PLATFORM_SOURCES kys.rc kys_utf8.manifest)

        add_executable(kys_launcher WIN32 "${KYS_ROOT}/tools/windows_launcher/main.cpp" ${KYS_PLATFORM_SOURCES})
        target_include_directories(kys_launcher PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
        target_compile_definitions(kys_launcher PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
        target_link_libraries(kys_launcher PRIVATE user32)
        if(MSVC)
            set_property(TARGET kys_launcher PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
            target_compile_options(kys_launcher PRIVATE /utf-8 /W4)
        endif()
        add_dependencies(kys_launcher kys_app_icon)
        if(BUILD_TESTING)
            add_test(NAME windows_game_launcher
                COMMAND "${KYS_PWSH}" -NoProfile -ExecutionPolicy Bypass -File "${KYS_ROOT}/tests/Test-WindowsGameLauncher.ps1"
                    -LauncherPath "$<TARGET_FILE:kys_launcher>" -GameExecutablePath "$<TARGET_FILE:kys>")
        endif()
    endif()

    add_executable(kys kys.cpp ${KYS_PLATFORM_SOURCES})
    target_link_libraries(kys PRIVATE kys_game_lib)
    if(IOS)
        include("${KYS_ROOT}/ios/Bundle.cmake")
    endif()

    if(NOT EMSCRIPTEN AND NOT ANDROID AND NOT IOS)
        add_executable(kys_swarm WIN32 EXCLUDE_FROM_ALL kys.cpp ${KYS_PLATFORM_SOURCES})
        target_compile_definitions(kys_swarm PRIVATE KYS_SWARM_APP)
        target_link_libraries(kys_swarm PRIVATE kys_swarm_support)
        find_package(CLI11 CONFIG REQUIRED)
        add_executable(kys_swarm_sim EXCLUDE_FROM_ALL "${KYS_ROOT}/swarm/SimMain.cpp")
        target_link_libraries(kys_swarm_sim PRIVATE kys_swarm_support CLI11::CLI11)
        add_executable(kys_studio "${KYS_ROOT}/studio/StudioMain.cpp")
        target_link_libraries(kys_studio PRIVATE kys_game_lib)
        if(WIN32)
            add_dependencies(kys_swarm kys_app_icon)
            target_sources(kys_swarm_sim PRIVATE kys_utf8.manifest)
            target_sources(kys_studio PRIVATE kys_utf8.manifest)
        endif()
    endif()

    if(TARGET kys_launcher)
        add_dependencies(kys kys_launcher)
    endif()

    if(TARGET kys_app_icon)
        add_dependencies(kys kys_app_icon)
    endif()
endif()

if(KYS_BUILD_CHESS_CLI)
    find_package(CLI11 CONFIG REQUIRED)
    add_executable(kys_chess_cli "${KYS_ROOT}/cli/ChessCliMain.cpp")
    if(WIN32)
        target_sources(kys_chess_cli PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/kys_utf8.manifest")
    endif()
    target_include_directories(kys_chess_cli PRIVATE ${KYS_COMMON_INCLUDES})
    target_compile_definitions(kys_chess_cli PRIVATE KYS_HEADLESS_CORE NOMINMAX)
    target_link_libraries(kys_chess_cli PRIVATE kys_protocol CLI11::CLI11)
    kys_enable_deterministic_floating_point(kys_chess_cli)
endif()

if(TARGET kys AND NOT IOS)
    # Content-only edits must reach the game even when the linker has no work.
    add_custom_target(kys_game_config DEPENDS kys_battle_maps_catalog)
    if(WIN32)
        add_custom_command(TARGET kys_game_config POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${KYS_ROOT}/build/content/game" "${KYS_ROOT}/work/game-dev"
            COMMAND "${KYS_PWSH}" -NoProfile -ExecutionPolicy Bypass -File "${KYS_ROOT}/tools/Build-BattleMaps.ps1"
                -SyncGameDirs -CatalogsReady
            VERBATIM
        )
    else()
        file(GLOB KYS_CONTENT_YAML CONFIGURE_DEPENDS "${KYS_ROOT}/config/chess_*.yaml")
        list(REMOVE_ITEM KYS_CONTENT_YAML
            "${KYS_ROOT}/config/chess_roles.yaml"
            "${KYS_ROOT}/config/chess_battlefields.yaml"
            "${KYS_ROOT}/config/chess_battle_maps.yaml"
        )
        foreach(config_dir IN ITEMS "${KYS_ROOT}/build/content/game/config" "${KYS_ROOT}/work/game-dev/config")
            add_custom_command(TARGET kys_game_config POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E make_directory "${config_dir}"
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${KYS_CONTENT_YAML} "${config_dir}"
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${KYS_BATTLE_MAPS_OUTPUT}" "${KYS_ROLES_OUTPUT}" "${config_dir}"
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${KYS_ROOT}/docs/更新日志.md" "${config_dir}/changelog.md"
                VERBATIM
            )
        endforeach()
    endif()
    add_dependencies(kys kys_game_config)
    if(TARGET kys_studio)
        add_dependencies(kys_studio kys_game_config)
    endif()
endif()

if(BUILD_TESTING)
    set(KYS_TEST_SOURCES
    "${KYS_ROOT}/tests/TestMain.cpp"
    "${KYS_ROOT}/tests/MusicUnitTests.cpp"
    "${KYS_ROOT}/tests/SubMapDataUnitTests.cpp"
    "${KYS_ROOT}/tests/SwarmEncounterUnitTests.cpp"
    "${KYS_ROOT}/tests/SwarmJourneyUnitTests.cpp"
    "${KYS_ROOT}/tests/SwarmUiUnitTests.cpp"
    "${KYS_ROOT}/tests/SwarmUnitTests.cpp"
    "${KYS_ROOT}/tests/UiLoopUnitTests.cpp"
    "${KYS_ROOT}/tests/UiSessionUnitTests.cpp"
    "${KYS_ROOT}/tests/WidgetUnitTests.cpp"
    "${KYS_ROOT}/tests/UiScrollAreaUnitTests.cpp"
    "${KYS_ROOT}/tests/ChangelogUnitTests.cpp"
    "${KYS_ROOT}/tests/UiControlsUnitTests.cpp"
    "${KYS_ROOT}/tests/UiInputUnitTests.cpp"
    "${KYS_ROOT}/tests/TextInputUnitTests.cpp"
    "${KYS_ROOT}/tests/UiPresentationUnitTests.cpp"
    "${KYS_ROOT}/tests/UiScreenUnitTests.cpp"
    "${KYS_ROOT}/tests/UiActionsUnitTests.cpp"
    "${KYS_ROOT}/tests/UiHoverUnitTests.cpp"
    "${KYS_ROOT}/tests/TextureUploadUnitTests.cpp"
    "${KYS_ROOT}/tests/FighterEditorUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleAttackSystemUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleMathUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleCastSystemUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleEffectAttackCastSystemUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleEffectEventBridgeUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleEffectSystemUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleEffectCommandSystemUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleRuntimeRandomUnitTests.cpp"
    "${KYS_ROOT}/tests/HeadlessBattleRunnerUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessBattleEffectParserUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessEffectDescriptionUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessEffectSchemaRendererUnitTests.cpp"
    "${KYS_ROOT}/tools/kys_effect_schema_codegen/ChessEffectSchemaRenderer.cpp"
    "${KYS_ROOT}/tools/kys_effect_schema_codegen/ChessEffectSchemaWriter.cpp"
    "${KYS_ROOT}/tests/ChessBattleAnalysisUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessReplayHashUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessCatalogQueriesUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessGameContentUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessTalentUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessGameQueriesUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessGameSessionUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessStandaloneBattleUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessTournamentUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessGuiSessionParityUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessBattlePlannerUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessBattleGuiHeadlessParityUnitTests.cpp"
    "${KYS_ROOT}/tests/ScenePreloaderUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessProgressionPlanUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessProgressionRulesUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessPreparedBattleAnalysisUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessPvpUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessScriptedRunUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessObservationTextUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessSessionCheckpointUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessSystemSettingsMenuUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessJsonCodecUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessJsonProtocolUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessPreparationUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessSelectionLayoutUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessMenuFormattingUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessCliControllerUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessReplayVerifierUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessReplayArchiveUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessReplayGoldenUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessRunRandomUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessEquipmentUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessComboResolutionParityUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleCoreActionsIntegrationUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleCoreDamageIntegrationUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleCoreAttacksIntegrationUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleCoreUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleAreaEffectSystemUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleMovementUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleRuntimeRulesUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleRuntimeUnitsUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleStatusSystemUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleSynergiesUnitTests.cpp"
    "${KYS_ROOT}/tests/FindUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleDamageSystemUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleFrameRunnerRuntimeUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleHitResolverUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleInitializationUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleLogPresenterUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleMovementRealStatsTests.cpp"
    "${KYS_ROOT}/tests/BattlePresentationEffectsUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleProjectileEventsUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleProjectileReflectionPolicyUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleReportUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleRescueRepositionSystemUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleRuntimeScenarioUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleSceneFrameApplierUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleScenePauseControlUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleSceneRenderMathUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleAtmosphereUnitTests.cpp"
    "${KYS_ROOT}/tests/BiomeKitUnitTests.cpp"
    "${KYS_ROOT}/tests/ChessProceduralArenaGeneratorUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleFogOfWarUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleAirTearingUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleVfxUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleSceneUnitStoreUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleFootworkUnitTests.cpp"
    "${KYS_ROOT}/tests/PointerInputUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleSceneControlsUnitTests.cpp"
    "${KYS_ROOT}/tests/BattlePieceInspectorUnitTests.cpp"
    "${KYS_ROOT}/tests/PaperCameraControlMathUnitTests.cpp"
    "${KYS_ROOT}/tests/BattleScenePaperCameraTouchUnitTests.cpp"
    )

    add_executable(kys_tests
        ${KYS_TEST_SOURCES}
    )
    target_include_directories(kys_tests PRIVATE
        ${KYS_COMMON_INCLUDES}
        "${KYS_ROOT}/tools/kys_effect_schema_codegen"
    )
    target_compile_definitions(kys_tests PRIVATE ${KYS_COMMON_DEFINITIONS})
    target_link_libraries(kys_tests PRIVATE kys_swarm_support kys_protocol Catch2::Catch2)

    catch_discover_tests(
        kys_tests
        DISCOVERY_MODE PRE_TEST
        TEST_PREFIX "kys_tests::"
        WORKING_DIRECTORY "${KYS_ROOT}"
    )
    add_test(
        NAME chess_effect_schemas_consumer
        COMMAND "${Python3_EXECUTABLE}"
            "${KYS_ROOT}/tests/test_chess_effect_schemas.py" -v
        WORKING_DIRECTORY "${KYS_ROOT}"
    )
    if(TARGET kys_chess_cli)
        add_test(
            NAME chess_talents_consumer
            COMMAND "${Python3_EXECUTABLE}" "${KYS_ROOT}/tests/test_chess_talents.py" -v
            WORKING_DIRECTORY "${KYS_ROOT}"
        )
        set_tests_properties(chess_talents_consumer PROPERTIES
            ENVIRONMENT "KYS_CHESS_CLI=$<TARGET_FILE:kys_chess_cli>")
    endif()
endif()

if(KYS_EFFECT_SCHEMA_OUTPUTS)
    foreach(KYS_EFFECT_SCHEMA_FINAL_TARGET IN ITEMS kys kys_tests kys_chess_cli)
        if(TARGET ${KYS_EFFECT_SCHEMA_FINAL_TARGET})
            add_dependencies(
                ${KYS_EFFECT_SCHEMA_FINAL_TARGET}
                kys_effect_schema_outputs_internal)
        endif()
    endforeach()
endif()

if(KYS_STAGE_DEBUG_DLLS)
    # All cached Debug executables share one directory. Stage the transitive
    # runtime dependencies once, before any executable (including codegen) runs.
    file(GLOB runtime_dlls CONFIGURE_DEPENDS
        "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/debug/bin/*.dll")
    set(staged_dlls)
    foreach(dll IN LISTS runtime_dlls)
        get_filename_component(name "${dll}" NAME)
        list(APPEND staged_dlls "${CMAKE_CURRENT_BINARY_DIR}/${name}")
    endforeach()
    add_custom_command(OUTPUT ${staged_dlls}
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${runtime_dlls} "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS ${runtime_dlls}
        VERBATIM)
    add_custom_target(kys_runtime_dlls DEPENDS ${staged_dlls})
    foreach(executable IN ITEMS kys_effect_schema_codegen kys kys_studio kys_swarm kys_swarm_sim kys_tests kys_chess_cli)
        if(TARGET ${executable})
            add_dependencies(${executable} kys_runtime_dlls)
        endif()
    endforeach()
endif()

if(MSVC)
    foreach(target IN ITEMS kys_battle_core kys_chess_core kys_protocol kys_effect_schema_codegen
                            kys_game_lib kys kys_studio kys_swarm_support kys_swarm kys_swarm_sim kys_chess_cli kys_tests)
        if(TARGET ${target})
            target_compile_options(${target} PRIVATE /Zc:preprocessor /utf-8)
            if(CMAKE_GENERATOR MATCHES "Visual Studio")
                target_compile_options(${target} PRIVATE /MP)
            endif()
            if(target MATCHES "^(kys_chess_core|kys_protocol|kys_tests)$")
                target_compile_options(${target} PRIVATE /bigobj)
            endif()
        endif()
    endforeach()
endif()
