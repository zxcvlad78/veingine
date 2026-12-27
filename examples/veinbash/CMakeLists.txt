cmake_minimum_required(VERSION 3.25)
project(veinbash LANGUAGES CXX)
option(VEINGINE_TESTS "Build tests" ON)
foreach(module IN ITEMS scene script spatial ecsdb algorithm net console)
    if(NOT TARGET veingine::${module})
        add_subdirectory("../../modules/${module}" "${CMAKE_CURRENT_BINARY_DIR}/dependencies/${module}")
    endif()
endforeach()
# Authoritative gameplay and its immutable source schemas. No view or GL.
add_library(veinbash_sim STATIC
    src/content/match_config.cpp
    src/content/damage.cpp
    src/content/armor.cpp
    src/content/stain_content.cpp
    src/content/session_catalog.cpp
    src/content/session_schema.cpp
    src/content/content.cpp
    src/content/seeded_map.cpp
    src/content/seeded_hydrology.cpp
    src/content/seeded_biome.cpp
    src/content/prefab.cpp
    src/content/mobility.cpp
    src/content/economy_content.cpp
    src/content/environment_content.cpp
    src/simulation/environment.cpp
    src/simulation/environment_sample_schema.cpp
    src/simulation/match/match.cpp
    src/simulation/match/match_checkpoint.cpp
    src/simulation/match/match_world_checkpoint.cpp
    src/simulation/match/match_save.cpp
    src/simulation/match/portable_order.cpp
    src/simulation/match/portable_placement.cpp
    src/simulation/match/portable_production.cpp
    src/simulation/anatomy.cpp
    src/simulation/damage.cpp
    src/simulation/armor.cpp
    src/simulation/surface/stains.cpp
    src/simulation/surface/stain_runtime.cpp
    src/simulation/surface/stain_checkpoint.cpp
    src/simulation/combat.cpp
    src/simulation/combat_checkpoint.cpp
    src/simulation/orders.cpp
    src/simulation/world/world.cpp
    src/simulation/world/world_identity.cpp
    src/simulation/world/world_save_links.cpp
    src/simulation/world/map.cpp
    src/simulation/world/fog.cpp
    src/simulation/world/placement_snap.cpp
    src/simulation/actors/action_sample.cpp
    src/simulation/actors/navigation.cpp
    src/simulation/actors/actors.cpp
    src/simulation/actors/mobility.cpp
    src/simulation/actors/movement.cpp
    src/simulation/actors/movement_routes.cpp
    src/simulation/actors/movement_checkpoint.cpp
    src/simulation/actors/movement_orders.cpp
    src/simulation/economy/inventory.cpp
    src/simulation/economy/inventory_grid.cpp
    src/simulation/economy/inventory_checkpoint.cpp
    src/simulation/economy/logistics.cpp
    src/simulation/economy/logistics_checkpoint.cpp
    src/simulation/economy/logistics_access.cpp
    src/simulation/economy/logistics_routes.cpp
    src/simulation/economy/logistics_tasks.cpp
    src/simulation/economy/logistics_recipes.cpp
    src/simulation/economy/construction.cpp
    src/simulation/economy/construction_checkpoint.cpp
    src/simulation/economy/recruitment.cpp
    src/simulation/economy/recruitment_checkpoint.cpp)
target_include_directories(veinbash_sim PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(veinbash_sim PUBLIC veingine::scene veingine::script veingine::spatial veingine::jobs veingine::ecsdb PRIVATE veingine::algorithm)
target_link_libraries(veinbash_sim PRIVATE veingine::net)
target_compile_features(veinbash_sim PUBLIC cxx_std_20)
target_compile_options(veinbash_sim PRIVATE -Wall -Wextra -Wpedantic)
set_target_properties(veinbash_sim PROPERTIES CXX_EXTENSIONS OFF)
# CPU-only presentation data and algorithms. Geometry reads the actual world;
# simulation never links this target. Client holds SDL/GL and presentation state.
add_library(veinbash_view STATIC
    src/content/client_config.cpp
    src/content/client_visuals.cpp
    src/presentation/world.cpp
    src/presentation/selection.cpp
    src/presentation/surface/ground_ring.cpp
    src/presentation/surface/terrain.cpp
    src/presentation/surface/stain_view.cpp
    src/presentation/surface/stain_geometry.cpp
    src/presentation/surface/terrain_paint.cpp
    src/presentation/surface/water.cpp)
target_include_directories(veinbash_view PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(veinbash_view PUBLIC veinbash_sim PRIVATE veingine::script veingine::net)
target_compile_features(veinbash_view PUBLIC cxx_std_20)
target_compile_options(veinbash_view PRIVATE -Wall -Wextra -Wpedantic)
set_target_properties(veinbash_view PROPERTIES CXX_EXTENSIONS OFF)
get_target_property(sim_sources veinbash_sim SOURCES)
get_target_property(view_sources veinbash_view SOURCES)
set(source_root "${CMAKE_CURRENT_SOURCE_DIR}")
include(cmake/check_layers.cmake)

if(VEINGINE_TESTS AND (PROJECT_IS_TOP_LEVEL OR VEINGINE_ALL_MODULE_TESTS))
    enable_testing()
    add_test(NAME veinbash_architecture_test COMMAND "${CMAKE_COMMAND}"
        "-Dsource_root=${CMAKE_CURRENT_SOURCE_DIR}" "-Dsim_sources=${sim_sources}"
        "-Dview_sources=${view_sources}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_layers.cmake")
    add_executable(veinbash_stain_view_test tests/stain_view_test.cpp)
    target_link_libraries(veinbash_stain_view_test PRIVATE veinbash_view)
    target_compile_options(veinbash_stain_view_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_stain_view_test COMMAND veinbash_stain_view_test)
    add_executable(veinbash_stains_test tests/stains_test.cpp)
    target_link_libraries(veinbash_stains_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_stains_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_stains_test COMMAND veinbash_stains_test)
    add_executable(veinbash_damage_test tests/damage_test.cpp)
    target_link_libraries(veinbash_damage_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_damage_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_damage_test COMMAND veinbash_damage_test "${CMAKE_CURRENT_SOURCE_DIR}/assets")
    add_executable(veinbash_session_schema_test tests/session_schema_test.cpp)
    target_link_libraries(veinbash_session_schema_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_session_schema_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_session_schema_test COMMAND veinbash_session_schema_test)
    set_tests_properties(veinbash_session_schema_test PROPERTIES TIMEOUT 20)
    add_executable(veinbash_session_catalog_test tests/session_catalog_test.cpp src/client/ui/session_selection.cpp)
    target_link_libraries(veinbash_session_catalog_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_session_catalog_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_session_catalog_test COMMAND veinbash_session_catalog_test "${CMAKE_CURRENT_SOURCE_DIR}/assets")
    add_executable(veinbash_content_test tests/content_test.cpp)
    target_link_libraries(veinbash_content_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_content_test PRIVATE -Wall -Wextra -Wpedantic)
    add_executable(veinbash_seeded_map_test tests/seeded_map_test.cpp)
    target_link_libraries(veinbash_seeded_map_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_seeded_map_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_seeded_map_test COMMAND veinbash_seeded_map_test "${CMAKE_CURRENT_SOURCE_DIR}/assets")
    add_test(NAME veinbash_biome_test COMMAND veinbash_seeded_map_test "${CMAKE_CURRENT_SOURCE_DIR}/assets" "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/biome_v5.lua")
    set_tests_properties(veinbash_biome_test PROPERTIES TIMEOUT 180)
    add_executable(veinbash_world_test tests/world_test.cpp)
    target_link_libraries(veinbash_world_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_world_test PRIVATE -Wall -Wextra -Wpedantic)
    add_executable(veinbash_navigation_test tests/navigation_test.cpp)
    target_link_libraries(veinbash_navigation_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_navigation_test PRIVATE -Wall -Wextra -Wpedantic)
    add_executable(veinbash_movement_test tests/movement_test.cpp)
    target_link_libraries(veinbash_movement_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_movement_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_navigation_test COMMAND veinbash_navigation_test)
    add_test(NAME veinbash_movement_test COMMAND veinbash_movement_test)
    add_test(NAME veinbash_movement_scale COMMAND veinbash_movement_test --scale 100000)
    add_test(NAME veinbash_formation_scale COMMAND veinbash_movement_test --formation-scale 100000)
    set_tests_properties(veinbash_movement_scale veinbash_formation_scale PROPERTIES TIMEOUT 60)
    add_executable(veinbash_selection_test tests/selection_test.cpp)
    target_link_libraries(veinbash_selection_test PRIVATE veinbash_view)
    target_compile_options(veinbash_selection_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_selection_test COMMAND veinbash_selection_test)
    add_executable(veinbash_inventory_vicinity_view_test tests/inventory_vicinity_view_test.cpp src/client/ui/inventory_vicinity_view.cpp)
    target_link_libraries(veinbash_inventory_vicinity_view_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_inventory_vicinity_view_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_inventory_vicinity_view_test COMMAND veinbash_inventory_vicinity_view_test)
    set_tests_properties(veinbash_inventory_vicinity_view_test PROPERTIES TIMEOUT 20)
    add_executable(veinbash_client_config_test tests/client_config_test.cpp)
    target_link_libraries(veinbash_client_config_test PRIVATE veinbash_view)
    target_compile_options(veinbash_client_config_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_client_config_test COMMAND veinbash_client_config_test
        "${CMAKE_CURRENT_SOURCE_DIR}/assets" client.lua)
    set_tests_properties(veinbash_client_config_test PROPERTIES TIMEOUT 20)
    add_executable(veinbash_console_model_test tests/console_model_test.cpp src/client/ui/console_model.cpp)
    target_include_directories(veinbash_console_model_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(veinbash_console_model_test PRIVATE veingine::console)
    target_compile_features(veinbash_console_model_test PRIVATE cxx_std_20)
    target_compile_options(veinbash_console_model_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_console_model_test COMMAND veinbash_console_model_test)
    add_executable(veinbash_client_options_test tests/client_options_test.cpp src/client/app/options.cpp)
    target_link_libraries(veinbash_client_options_test PRIVATE veingine::net)
    target_include_directories(veinbash_client_options_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_features(veinbash_client_options_test PRIVATE cxx_std_20)
    set_target_properties(veinbash_client_options_test PROPERTIES CXX_EXTENSIONS OFF)
    target_compile_options(veinbash_client_options_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_client_options_test COMMAND veinbash_client_options_test)
    add_executable(veinbash_settings_test tests/settings_test.cpp src/client/app/settings.cpp)
    target_link_libraries(veinbash_settings_test PRIVATE veinbash_view)
    target_compile_features(veinbash_settings_test PRIVATE cxx_std_20)
    target_compile_options(veinbash_settings_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_settings_test COMMAND veinbash_settings_test)
    foreach(test IN ITEMS inventory inventory_checkpoint economy_content logistics terrain_raycast terrain_paint water_surface crossing construction recruitment combat orders fog placement_snap)
        add_executable(veinbash_${test}_test tests/${test}_test.cpp)
        if(test MATCHES "^(terrain_raycast|terrain_paint|water_surface|crossing)$")
            target_link_libraries(veinbash_${test}_test PRIVATE veinbash_view)
        else()
            target_link_libraries(veinbash_${test}_test PRIVATE veinbash_sim)
        endif()
        target_compile_options(veinbash_${test}_test PRIVATE -Wall -Wextra -Wpedantic)
        if(test STREQUAL "economy_content" OR test STREQUAL "crossing" OR test STREQUAL "water_surface")
            add_test(NAME veinbash_${test}_test COMMAND veinbash_${test}_test "${CMAKE_CURRENT_SOURCE_DIR}/assets")
        else()
            add_test(NAME veinbash_${test}_test COMMAND veinbash_${test}_test)
        endif()
        set_tests_properties(veinbash_${test}_test PROPERTIES TIMEOUT 20)
    endforeach()
    add_executable(veinbash_mobility_scale_test tests/mobility_scale_test.cpp)
    target_link_libraries(veinbash_mobility_scale_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_mobility_scale_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_mobility_scale COMMAND veinbash_mobility_scale_test 100000)
    set_tests_properties(veinbash_mobility_scale PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)
    add_executable(veinbash_impact_fx_binding_test tests/impact_fx_binding_test.cpp)
    target_link_libraries(veinbash_impact_fx_binding_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_impact_fx_binding_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_impact_fx_binding_test COMMAND veinbash_impact_fx_binding_test)
    set_tests_properties(veinbash_impact_fx_binding_test PROPERTIES TIMEOUT 20)
    add_executable(veinbash_environment_test tests/environment_test.cpp)
    target_link_libraries(veinbash_environment_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_environment_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_environment_test COMMAND veinbash_environment_test "${CMAKE_CURRENT_SOURCE_DIR}/assets")
    set_tests_properties(veinbash_environment_test PROPERTIES TIMEOUT 20)
    add_executable(veinbash_match_config_test tests/match_config_test.cpp)
    target_link_libraries(veinbash_match_config_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_match_config_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_match_config_test COMMAND veinbash_match_config_test "${CMAKE_CURRENT_SOURCE_DIR}/assets")
    add_executable(veinbash_physical_drop_test tests/physical_drop_test.cpp)
    target_link_libraries(veinbash_physical_drop_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_physical_drop_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_physical_drop_test COMMAND veinbash_physical_drop_test "${CMAKE_CURRENT_SOURCE_DIR}/assets")
    set_tests_properties(veinbash_physical_drop_test PROPERTIES TIMEOUT 20)
    add_executable(veinbash_physical_ground_stack_test tests/physical_ground_stack_test.cpp)
    target_link_libraries(veinbash_physical_ground_stack_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_physical_ground_stack_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_physical_ground_stack_test COMMAND veinbash_physical_ground_stack_test "${CMAKE_CURRENT_SOURCE_DIR}/assets")
    set_tests_properties(veinbash_physical_ground_stack_test PROPERTIES TIMEOUT 20)
    add_executable(veinbash_physical_tool_support_test tests/physical_tool_support_test.cpp)
    target_link_libraries(veinbash_physical_tool_support_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_physical_tool_support_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_physical_tool_support_test COMMAND veinbash_physical_tool_support_test "${CMAKE_CURRENT_SOURCE_DIR}/assets")
    set_tests_properties(veinbash_physical_tool_support_test PROPERTIES TIMEOUT 20)
    add_executable(veinbash_physical_ground_contact_test tests/physical_ground_contact_test.cpp)
    target_link_libraries(veinbash_physical_ground_contact_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_physical_ground_contact_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_physical_ground_contact_test COMMAND veinbash_physical_ground_contact_test "${CMAKE_CURRENT_SOURCE_DIR}/assets")
    set_tests_properties(veinbash_physical_ground_contact_test PROPERTIES TIMEOUT 20)
    add_executable(veinbash_physical_ground_fsm_test tests/physical_ground_fsm_test.cpp)
    target_link_libraries(veinbash_physical_ground_fsm_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_physical_ground_fsm_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_physical_ground_fsm_test COMMAND veinbash_physical_ground_fsm_test "${CMAKE_CURRENT_SOURCE_DIR}/assets")
    set_tests_properties(veinbash_physical_ground_fsm_test PROPERTIES TIMEOUT 20)
    add_executable(veinbash_physical_save_v3_test tests/physical_save_v3_test.cpp)
    target_link_libraries(veinbash_physical_save_v3_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_physical_save_v3_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_physical_save_v3_test COMMAND veinbash_physical_save_v3_test "${CMAKE_CURRENT_SOURCE_DIR}/assets")
    set_tests_properties(veinbash_physical_save_v3_test PROPERTIES TIMEOUT 20)
    set(VEINBASH_PHYSICAL_UI_FIXTURE_ROOT "" CACHE PATH "Actual isolated physical inventory fixture (same staged data as ground renderer)")
    if(VEINBASH_PHYSICAL_UI_FIXTURE_ROOT)
        add_executable(veinbash_physical_inventory_model_test tests/physical_inventory_model_test.cpp src/client/ui/inventory_model.cpp)
        target_link_libraries(veinbash_physical_inventory_model_test PRIVATE veinbash_sim)
        target_compile_features(veinbash_physical_inventory_model_test PRIVATE cxx_std_20)
        target_compile_options(veinbash_physical_inventory_model_test PRIVATE -Wall -Wextra -Wpedantic)
        add_test(NAME veinbash_physical_inventory_model_test COMMAND veinbash_physical_inventory_model_test "${VEINBASH_PHYSICAL_UI_FIXTURE_ROOT}")
        set_tests_properties(veinbash_physical_inventory_model_test PROPERTIES TIMEOUT 20)
    endif()
    add_executable(veinbash_physical_anatomy_release_test tests/physical_anatomy_release_test.cpp)
    target_link_libraries(veinbash_physical_anatomy_release_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_physical_anatomy_release_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_physical_anatomy_release_test COMMAND veinbash_physical_anatomy_release_test "${CMAKE_CURRENT_SOURCE_DIR}/assets")
    set_tests_properties(veinbash_physical_anatomy_release_test PROPERTIES TIMEOUT 20)
    add_executable(veinbash_physical_armor_test tests/physical_armor_test.cpp)
    target_link_libraries(veinbash_physical_armor_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_physical_armor_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_physical_armor_test COMMAND veinbash_physical_armor_test "${CMAKE_CURRENT_SOURCE_DIR}/assets")
    set_tests_properties(veinbash_physical_armor_test PROPERTIES TIMEOUT 20)
    add_executable(veinbash_physical_corpse_loot_test tests/physical_corpse_loot_test.cpp src/client/ui/inventory_model.cpp)
    target_link_libraries(veinbash_physical_corpse_loot_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_physical_corpse_loot_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_physical_corpse_loot_test COMMAND veinbash_physical_corpse_loot_test "${CMAKE_CURRENT_SOURCE_DIR}/assets")
    set_tests_properties(veinbash_physical_corpse_loot_test PROPERTIES TIMEOUT 20)
    add_executable(veinbash_physical_grip_test tests/physical_grip_test.cpp)
    target_link_libraries(veinbash_physical_grip_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_physical_grip_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_physical_grip_test COMMAND veinbash_physical_grip_test "${CMAKE_CURRENT_SOURCE_DIR}/assets")
    set_tests_properties(veinbash_physical_grip_test PROPERTIES TIMEOUT 20)
    add_executable(veinbash_physical_unique_recipe_test tests/physical_unique_recipe_test.cpp)
    target_link_libraries(veinbash_physical_unique_recipe_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_physical_unique_recipe_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_physical_unique_recipe_test COMMAND veinbash_physical_unique_recipe_test "${CMAKE_CURRENT_SOURCE_DIR}/assets")
    set_tests_properties(veinbash_physical_unique_recipe_test PROPERTIES TIMEOUT 20)
    add_executable(veinbash_inventory_grid_test tests/inventory_grid_test.cpp)
    target_link_libraries(veinbash_inventory_grid_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_inventory_grid_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_inventory_grid_test COMMAND veinbash_inventory_grid_test "${CMAKE_CURRENT_SOURCE_DIR}/assets")
    add_executable(veinbash_physical_authoring_test tests/physical_authoring_test.cpp)
    target_link_libraries(veinbash_physical_authoring_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_physical_authoring_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_physical_authoring_test COMMAND veinbash_physical_authoring_test "${CMAKE_CURRENT_SOURCE_DIR}/assets")
    set_tests_properties(veinbash_physical_authoring_test PROPERTIES TIMEOUT 20)
    add_executable(veinbash_match_runtime_test tests/match_runtime_test.cpp)
    target_link_libraries(veinbash_match_runtime_test PRIVATE veinbash_view)
    target_compile_options(veinbash_match_runtime_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_match_runtime_test COMMAND veinbash_match_runtime_test "${CMAKE_CURRENT_SOURCE_DIR}/assets")
    set_tests_properties(veinbash_match_runtime_test PROPERTIES TIMEOUT 20)
    add_executable(veinbash_scenario_gameplay_test tests/scenario_gameplay_test.cpp)
    target_link_libraries(veinbash_scenario_gameplay_test PRIVATE veinbash_sim veinbash_view)
    target_compile_options(veinbash_scenario_gameplay_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_scenario_gameplay_test COMMAND veinbash_scenario_gameplay_test "${CMAKE_CURRENT_SOURCE_DIR}/assets")
    set_tests_properties(veinbash_scenario_gameplay_test PROPERTIES TIMEOUT 20)
    set(scenario_root "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
    add_test(NAME veinbash_content_test COMMAND veinbash_content_test "${scenario_root}" match.lua)
    add_test(NAME veinbash_world_test COMMAND veinbash_world_test "${scenario_root}" match.lua)
    add_executable(veinbash_world_save_links_test tests/world_save_links_test.cpp)
    target_link_libraries(veinbash_world_save_links_test PRIVATE veinbash_sim)
    target_compile_options(veinbash_world_save_links_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_world_save_links_test COMMAND veinbash_world_save_links_test)
    set_tests_properties(veinbash_content_test veinbash_world_test veinbash_navigation_test veinbash_movement_test PROPERTIES TIMEOUT 20)
endif()

# The same simulation library is used by headless tests and the visible client.
# A headless aggregate must never pull in rendering through an example.
option(VEINBASH_CLIENT "Build the visible Veinbash client" ON)
option(VEINGINE_GPU_TESTS "Register tests requiring a real display" OFF)
# The aggregate owns its dedicated target even with rendering/client disabled.
# The separate server/remote projects bootstrap only game simulation, then
# configure the transport themselves; do not recursively add their project.
if(NOT TARGET veinbash_server_transport AND
   (TARGET veingine::veingine OR (VEINBASH_CLIENT AND (PROJECT_IS_TOP_LEVEL OR TARGET veingine::renderer3d))))
    if(VEINGINE_TESTS AND VEINGINE_ALL_MODULE_TESTS)
        add_subdirectory(server "${CMAKE_CURRENT_BINARY_DIR}/server")
    else()
        add_subdirectory(server "${CMAKE_CURRENT_BINARY_DIR}/server" EXCLUDE_FROM_ALL)
    endif()
endif()
if(VEINBASH_CLIENT AND (PROJECT_IS_TOP_LEVEL OR TARGET veingine::renderer3d))
    foreach(module IN ITEMS platform renderer3d ui ui_gl loop audio)
        if(NOT TARGET veingine::${module})
            add_subdirectory("../../modules/${module}" "${CMAKE_CURRENT_BINARY_DIR}/dependencies/${module}")
        endif()
    endforeach()
    add_executable(veinbash_client
        src/client/app/main.cpp src/client/app/settings.cpp src/client/app/save_slots.cpp src/client/app/options.cpp src/client/app/lifecycle.cpp src/client/app/runtime.cpp src/client/app/world_runtime.cpp
        src/client/render/view.cpp src/client/input/select_input.cpp src/client/input/commands.cpp src/client/input/input.cpp
        src/client/render/render.cpp src/client/render/shadow_view.cpp src/client/render/selection_rings.cpp src/client/ui/minimap.cpp src/client/ui/minimap_data.cpp src/client/ui/world_overlay.cpp src/client/ui/hud_view.cpp src/client/ui/hud_equipped.cpp src/client/ui/main_menu.cpp src/client/ui/menu_tree.cpp src/client/ui/settings_page.cpp src/client/ui/session_page.cpp src/client/ui/save_page.cpp src/client/ui/session_selection.cpp src/client/ui/connect_page.cpp src/client/ui/console_model.cpp src/client/ui/console_overlay.cpp src/client/ui/inventory_model.cpp src/client/ui/inventory_grid_view.cpp src/client/ui/inventory_quantity_popup.cpp src/client/ui/inventory_physical_drag.cpp src/client/ui/inventory_vicinity_view.cpp src/client/ui/inventory_popup.cpp src/client/diagnostics/debug_panel.cpp
        src/client/assets/assets.cpp src/client/assets/console_assets.cpp src/client/assets/lod.cpp src/client/diagnostics/profile.cpp src/client/render/actor_visuals.cpp src/client/render/ground_view.cpp src/client/render/actor_attachment.cpp src/client/render/actor_sections.cpp src/client/ui/hud.cpp src/client/ui/hud_canvas.cpp src/client/render/portrait.cpp src/client/audio/audio.cpp src/client/audio/definition.cpp src/client/render/weather_fx.cpp src/client/render/environment_view.cpp src/client/render/impact_fx.cpp src/client/render/stain_overlay.cpp
        remote/src/session.cpp remote/src/portrait_probe.cpp remote/src/work_probe.cpp remote/src/remote_assets.cpp remote/src/view.cpp remote/src/placement_input.cpp remote/src/haul_input.cpp remote/src/order_input.cpp remote/src/production_input.cpp remote/src/motion_track.cpp remote/src/action_track.cpp remote/src/hud.cpp remote/src/command_input.cpp
        src/client/diagnostics/smoke_common.cpp src/client/diagnostics/smoke_input.cpp src/client/diagnostics/smoke_environment.cpp src/client/diagnostics/smoke_harvest.cpp
        src/client/diagnostics/smoke_combat.cpp src/client/diagnostics/smoke_economy.cpp src/client/diagnostics/smoke_runner.cpp src/client/diagnostics/smoke_river.cpp src/client/diagnostics/smoke_equipment.cpp src/client/diagnostics/smoke_stains.cpp)
    target_compile_features(veinbash_client PRIVATE cxx_std_20)
    set_target_properties(veinbash_client PROPERTIES CXX_EXTENSIONS OFF)
    target_compile_options(veinbash_client PRIVATE -Wall -Wextra -Wpedantic)
    target_include_directories(veinbash_client PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/remote/src" "${CMAKE_CURRENT_SOURCE_DIR}/tests/support" "${CMAKE_CURRENT_SOURCE_DIR}/..")
    target_link_libraries(veinbash_client PRIVATE veinbash_remote_service veinbash_sim veinbash_view veingine::platform veingine::renderer3d
        veingine::ui veingine::ui_gl veingine::loop veingine::audio veingine::console veingine::algorithm)
    if(VEINGINE_TESTS AND (PROJECT_IS_TOP_LEVEL OR VEINGINE_ALL_MODULE_TESTS))
        add_executable(veinbash_shadow_view_test tests/shadow_view_test.cpp src/client/render/shadow_view.cpp)
        target_link_libraries(veinbash_shadow_view_test PRIVATE veinbash_view veingine::renderer3d)
        target_compile_features(veinbash_shadow_view_test PRIVATE cxx_std_20)
        target_compile_options(veinbash_shadow_view_test PRIVATE -Wall -Wextra -Wpedantic)
        add_test(NAME veinbash_shadow_view_test COMMAND veinbash_shadow_view_test)
    endif()
    if(VEINGINE_TESTS AND VEINGINE_GPU_TESTS AND (PROJECT_IS_TOP_LEVEL OR VEINGINE_ALL_MODULE_TESTS))
        add_executable(veinbash_selection_ring_cache_test tests/selection_ring_cache_test.cpp src/client/render/selection_rings.cpp)
        target_link_libraries(veinbash_selection_ring_cache_test PRIVATE veinbash_view veingine::renderer3d veingine::platform)
        target_compile_features(veinbash_selection_ring_cache_test PRIVATE cxx_std_20)
        target_compile_options(veinbash_selection_ring_cache_test PRIVATE -Wall -Wextra -Wpedantic)
        add_test(NAME veinbash_selection_ring_cache_test COMMAND veinbash_selection_ring_cache_test)
        set_tests_properties(veinbash_selection_ring_cache_test PROPERTIES TIMEOUT 20)
        add_dependencies(veinbash_client veinbash_dedicated)
        if(TARGET veinbash_schema_session_test)
            add_test(NAME veinbash_schema_runtime_smoke COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/schema_runtime_smoke.sh"
                "$<TARGET_FILE:veinbash_dedicated>" "$<TARGET_FILE:veinbash_client>" "$<TARGET_FILE:veinbash_schema_session_test>"
                "${CMAKE_CURRENT_SOURCE_DIR}/assets" "${CMAKE_CURRENT_SOURCE_DIR}/tests/schema_session" "${CMAKE_CURRENT_BINARY_DIR}/schema-capture")
            set_tests_properties(veinbash_schema_runtime_smoke PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE)
        endif()
        add_test(NAME veinbash_connect_menu_smoke COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/connect_menu_smoke.sh"
            "$<TARGET_FILE:veinbash_dedicated>" "$<TARGET_FILE:veinbash_client>"
            "${CMAKE_CURRENT_SOURCE_DIR}/assets" "${CMAKE_CURRENT_BINARY_DIR}/connect-capture")
        add_test(NAME veinbash_connect_menu_explicit_address COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/connect_menu_smoke.sh"
            "$<TARGET_FILE:veinbash_dedicated>" "$<TARGET_FILE:veinbash_client>" "${CMAKE_CURRENT_SOURCE_DIR}/assets"
            "${CMAKE_CURRENT_BINARY_DIR}/connect-address-capture" address)
        set_tests_properties(veinbash_connect_menu_explicit_address PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)
        add_test(NAME veinbash_connect_menu_refusal COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/connect_menu_smoke.sh"
            "$<TARGET_FILE:veinbash_dedicated>" "$<TARGET_FILE:veinbash_client>"
            "${CMAKE_CURRENT_SOURCE_DIR}/assets" "${CMAKE_CURRENT_BINARY_DIR}/connect-refusal-capture" refusal)
        if(VEINGINE_NET_TLS)
            find_program(VEINGINE_OPENSSL_TEST_TOOL openssl REQUIRED)
            foreach(mode IN ITEMS tls tls-refusal auth auth-refusal auth-address)
                add_test(NAME veinbash_connect_menu_${mode} COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/../../modules/session/tests/tls_fixture.sh"
                    "${VEINGINE_OPENSSL_TEST_TOOL}" /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/connect_menu_smoke.sh"
                    "$<TARGET_FILE:veinbash_dedicated>" "$<TARGET_FILE:veinbash_client>"
                    "${CMAKE_CURRENT_SOURCE_DIR}/assets" "${CMAKE_CURRENT_BINARY_DIR}/connect-${mode}-capture" "${mode}")
                set_tests_properties(veinbash_connect_menu_${mode} PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)
            endforeach()
        endif()
        add_test(NAME veinbash_save_menu_smoke COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/save_menu_smoke.sh"
            "$<TARGET_FILE:veinbash_client>" "${CMAKE_CURRENT_SOURCE_DIR}/assets")
        # These tests start a separate actual server and graphical SDL client.
        # Avoid concurrent software GL/loopback fixture startup; no product
        # transport deadline, authority assertion or render cap is changed.
        set_tests_properties(veinbash_connect_menu_smoke veinbash_connect_menu_refusal PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)
        set_tests_properties(veinbash_save_menu_smoke PROPERTIES TIMEOUT 60)
    endif()
    file(GLOB_RECURSE client_assets CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}/assets"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/*.lua" "${CMAKE_CURRENT_SOURCE_DIR}/assets/*.mesh"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/*.skmesh" "${CMAKE_CURRENT_SOURCE_DIR}/assets/*.rig"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/*.tex" "${CMAKE_CURRENT_SOURCE_DIR}/assets/*.texarray" "${CMAKE_CURRENT_SOURCE_DIR}/assets/*.ttf" "${CMAKE_CURRENT_SOURCE_DIR}/assets/*.wav"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/*.txt" "${CMAKE_CURRENT_SOURCE_DIR}/assets/*.schema")
    foreach(asset IN LISTS client_assets)
        configure_file("assets/${asset}" "${CMAKE_CURRENT_BINARY_DIR}/assets/${asset}" COPYONLY)
    endforeach()
    set(runtime_asset_manifest "${CMAKE_CURRENT_BINARY_DIR}/veinbash-runtime-assets.txt")
    string(REPLACE ";" "\n" runtime_asset_lines "${client_assets}")
    file(GENERATE OUTPUT "${runtime_asset_manifest}" CONTENT "${runtime_asset_lines}\n")
    set(runtime_asset_check_command "${CMAKE_COMMAND}"
        "-Dsource_assets=${CMAKE_CURRENT_SOURCE_DIR}/assets"
        "-Dcopied_assets=${CMAKE_CURRENT_BINARY_DIR}/assets"
        "-Dmanifest=${runtime_asset_manifest}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_runtime_assets.cmake")
    add_custom_target(veinbash_check_runtime_assets COMMAND ${runtime_asset_check_command}
        DEPENDS veinbash_client VERBATIM)
    if(VEINGINE_TESTS AND (PROJECT_IS_TOP_LEVEL OR VEINGINE_ALL_MODULE_TESTS))
        add_test(NAME veinbash_runtime_assets_test COMMAND ${runtime_asset_check_command})
        set_tests_properties(veinbash_runtime_assets_test PROPERTIES TIMEOUT 20)
        add_executable(veinbash_startup_assets_test tests/startup_assets_test.cpp)
        target_include_directories(veinbash_startup_assets_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_link_libraries(veinbash_startup_assets_test PRIVATE veingine::assets veingine::platform)
        target_compile_features(veinbash_startup_assets_test PRIVATE cxx_std_20)
        target_compile_options(veinbash_startup_assets_test PRIVATE -Wall -Wextra -Wpedantic)
        add_test(NAME veinbash_startup_assets_test COMMAND veinbash_startup_assets_test)
        set_tests_properties(veinbash_startup_assets_test PROPERTIES TIMEOUT 20)
        add_executable(veinbash_actor_visual_test tests/actor_visual_test.cpp
            src/client/render/actor_visuals.cpp src/client/render/actor_attachment.cpp src/client/render/actor_sections.cpp src/client/assets/lod.cpp)
        target_link_libraries(veinbash_actor_visual_test PRIVATE veinbash_view veingine::renderer3d)
        target_compile_features(veinbash_actor_visual_test PRIVATE cxx_std_20)
        target_compile_options(veinbash_actor_visual_test PRIVATE -Wall -Wextra -Wpedantic)
        add_test(NAME veinbash_actor_visual_test COMMAND veinbash_actor_visual_test)
        set_tests_properties(veinbash_actor_visual_test PROPERTIES TIMEOUT 20)
        add_executable(veinbash_minimap_data_test tests/minimap_data_test.cpp src/client/ui/minimap_data.cpp)
        target_link_libraries(veinbash_minimap_data_test PRIVATE veinbash_view)
        target_compile_features(veinbash_minimap_data_test PRIVATE cxx_std_20)
        target_compile_options(veinbash_minimap_data_test PRIVATE -Wall -Wextra -Wpedantic)
        add_test(NAME veinbash_minimap_data_test COMMAND veinbash_minimap_data_test)
        add_executable(veinbash_ground_ring_test tests/ground_ring_test.cpp)
        target_link_libraries(veinbash_ground_ring_test PRIVATE veinbash_view)
        target_compile_features(veinbash_ground_ring_test PRIVATE cxx_std_20)
        target_compile_options(veinbash_ground_ring_test PRIVATE -Wall -Wextra -Wpedantic)
        add_test(NAME veinbash_ground_ring_test COMMAND veinbash_ground_ring_test)
        add_executable(veinbash_hud_layout_test tests/hud_layout_test.cpp src/client/ui/hud.cpp)
        target_link_libraries(veinbash_hud_layout_test PRIVATE veinbash_view veingine::ui)
        target_compile_features(veinbash_hud_layout_test PRIVATE cxx_std_20)
        target_compile_options(veinbash_hud_layout_test PRIVATE -Wall -Wextra -Wpedantic)
        add_test(NAME veinbash_hud_layout_test COMMAND veinbash_hud_layout_test)
        add_executable(veinbash_client_audio_test tests/client_audio_test.cpp src/client/audio/audio.cpp src/client/audio/definition.cpp)
        target_link_libraries(veinbash_client_audio_test PRIVATE veinbash_sim veingine::audio)
        target_compile_features(veinbash_client_audio_test PRIVATE cxx_std_20)
        target_compile_options(veinbash_client_audio_test PRIVATE -Wall -Wextra -Wpedantic)
        add_test(NAME veinbash_client_audio_test COMMAND veinbash_client_audio_test "${CMAKE_CURRENT_SOURCE_DIR}/assets")
        set_tests_properties(veinbash_client_audio_test PROPERTIES TIMEOUT 20)
    endif()
    if(VEINGINE_TESTS AND VEINGINE_GPU_TESTS AND (PROJECT_IS_TOP_LEVEL OR VEINGINE_ALL_MODULE_TESTS))
        # Actual isolated art fixture; ordinary production assets/tests do
        # not depend on unpublished candidate models.
        set(VEINBASH_GROUND_VIEW_FIXTURE_ROOT "" CACHE PATH "Actual isolated ground renderer fixture")
        if(VEINBASH_GROUND_VIEW_FIXTURE_ROOT)
            add_executable(veinbash_ground_view_test tests/ground_view_test.cpp src/client/render/ground_view.cpp src/client/assets/lod.cpp)
            target_link_libraries(veinbash_ground_view_test PRIVATE veinbash_view veingine::renderer3d veingine::platform)
            target_compile_features(veinbash_ground_view_test PRIVATE cxx_std_20)
            target_compile_options(veinbash_ground_view_test PRIVATE -Wall -Wextra -Wpedantic)
            add_test(NAME veinbash_ground_view_test COMMAND veinbash_ground_view_test "${VEINBASH_GROUND_VIEW_FIXTURE_ROOT}")
            set_tests_properties(veinbash_ground_view_test PROPERTIES TIMEOUT 30 RUN_SERIAL TRUE)
        endif()
        add_test(NAME veinbash_inventory_popup_smoke COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/inventory_popup_smoke.sh"
            "${CMAKE_COMMAND}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/build_author_mod.cmake"
            "${CMAKE_CURRENT_BINARY_DIR}/assets" "${runtime_asset_manifest}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/inventory_popup"
            "$<TARGET_FILE:veinbash_client>" "${CMAKE_CURRENT_BINARY_DIR}/inventory-popup.bmp")
        set_tests_properties(veinbash_inventory_popup_smoke PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)
        if(TARGET vngpck AND TARGET veinbash_scarred_roads_test)
            add_test(NAME veinbash_scarred_roads_smoke COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/scarred_roads_smoke.sh"
                "${CMAKE_COMMAND}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/build_author_mod.cmake"
                "${CMAKE_CURRENT_BINARY_DIR}/assets" "${runtime_asset_manifest}" "${CMAKE_CURRENT_SOURCE_DIR}/mods/scarred_roads"
                "$<TARGET_FILE:veinbash_scarred_roads_test>" "$<TARGET_FILE:veinbash_dedicated>" "$<TARGET_FILE:vngpck>" "$<TARGET_FILE:veinbash_client>"
                "${CMAKE_CURRENT_BINARY_DIR}/scarred-capture")
            set_tests_properties(veinbash_scarred_roads_smoke PROPERTIES TIMEOUT 150 RUN_SERIAL TRUE)
        endif()
        if(TARGET veinbash_stain_combat_test)
            add_test(NAME veinbash_stain_visual_smoke COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/stain_visual_smoke.sh"
                "${CMAKE_COMMAND}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/build_author_mod.cmake"
                "${CMAKE_CURRENT_BINARY_DIR}/assets" "${runtime_asset_manifest}"
                "${CMAKE_CURRENT_SOURCE_DIR}/server/tests/fixtures/jointed_anatomy"
                "${CMAKE_CURRENT_SOURCE_DIR}/server/tests/fixtures/typed_anatomy" "${CMAKE_CURRENT_SOURCE_DIR}/server/tests/fixtures/stain_anatomy"
                "$<TARGET_FILE:veinbash_stain_combat_test>" "$<TARGET_FILE:veinbash_client>" "${CMAKE_CURRENT_BINARY_DIR}/stain-capture")
            set_tests_properties(veinbash_stain_visual_smoke PROPERTIES TIMEOUT 150 RUN_SERIAL TRUE)
        endif()
        if(TARGET vngpck AND TARGET veinbash_anatomy_hierarchy_test)
            add_test(NAME veinbash_jointed_visual_smoke COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/jointed_visual_smoke.sh"
                "${CMAKE_COMMAND}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/build_author_mod.cmake"
                "${CMAKE_CURRENT_BINARY_DIR}/assets" "${runtime_asset_manifest}"
                "${CMAKE_CURRENT_SOURCE_DIR}/server/tests/fixtures/jointed_anatomy" "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/jointed_visual"
                "$<TARGET_FILE:veinbash_anatomy_hierarchy_test>" "$<TARGET_FILE:vngpck>" "$<TARGET_FILE:veinbash_client>"
                "${CMAKE_CURRENT_BINARY_DIR}/jointed-capture")
            set_tests_properties(veinbash_jointed_visual_smoke PROPERTIES TIMEOUT 150 RUN_SERIAL TRUE)
        endif()
        if(TARGET vngpck AND TARGET veinbash_ashbound_mod_test)
            add_test(NAME veinbash_ashbound_mod_smoke COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/ashbound_mod_smoke.sh"
                "${CMAKE_COMMAND}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/build_author_mod.cmake"
                "${CMAKE_CURRENT_BINARY_DIR}/assets" "${runtime_asset_manifest}" "${CMAKE_CURRENT_SOURCE_DIR}/mods/ashbound"
                "$<TARGET_FILE:veinbash_ashbound_mod_test>" "$<TARGET_FILE:vngpck>" "$<TARGET_FILE:veinbash_client>"
                "${CMAKE_CURRENT_BINARY_DIR}/ashbound-capture")
            set_tests_properties(veinbash_ashbound_mod_smoke PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE)
        endif()
        if(TARGET vngpck)
            add_test(NAME veinbash_packed_runtime_smoke COMMAND "${CMAKE_COMMAND}"
                "-Dclient=$<TARGET_FILE:veinbash_client>" "-Dtool=$<TARGET_FILE:vngpck>"
                "-Dwork=${CMAKE_CURRENT_BINARY_DIR}" "-Dmanifest=${runtime_asset_manifest}"
                "-Droot=${CMAKE_CURRENT_BINARY_DIR}/assets"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/packed_runtime_smoke.cmake")
            # Actual software/native rendering is expensive and shares the
            # same GPU/CPU budget as the visible-client integration smoke.
            set_tests_properties(veinbash_packed_runtime_smoke PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE)
        endif()
        add_test(NAME veinbash_console_smoke COMMAND veinbash_client --console-smoke)
        add_test(NAME veinbash_console_schema_rejection COMMAND "${CMAKE_COMMAND}"
            "-Dclient=$<TARGET_FILE:veinbash_client>" "-Droot=${CMAKE_CURRENT_BINARY_DIR}/assets"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/console_schema_rejection.cmake")
        set_tests_properties(veinbash_console_schema_rejection PROPERTIES TIMEOUT 30)
        add_test(NAME veinbash_debug_smoke COMMAND veinbash_client --debug-smoke)
        set_tests_properties(veinbash_console_smoke veinbash_debug_smoke PROPERTIES TIMEOUT 30)
        add_executable(veinbash_weather_fx_test tests/weather_fx_test.cpp src/client/render/weather_fx.cpp)
        target_link_libraries(veinbash_weather_fx_test PRIVATE veingine::platform veingine::renderer3d)
        target_include_directories(veinbash_weather_fx_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_compile_features(veinbash_weather_fx_test PRIVATE cxx_std_20)
        target_compile_options(veinbash_weather_fx_test PRIVATE -Wall -Wextra -Wpedantic)
        add_test(NAME veinbash_weather_fx_test COMMAND veinbash_weather_fx_test)
        # Focused environment smoke uses the smaller authored V4 generated
        # fixture. One-thread software GL measured ~100s for 126 real paced
        # draw starts; test-only deadline, no production frame-cap change.
        add_test(NAME veinbash_environment_smoke COMMAND veinbash_client --smoke --environment-smoke --map-seed 0 --map-generation 4)
        set_tests_properties(veinbash_environment_smoke PROPERTIES TIMEOUT 150 RUN_SERIAL TRUE)
        add_test(NAME veinbash_client_smoke COMMAND veinbash_client --smoke)
        add_test(NAME veinbash_lod_authoring_smoke COMMAND "${CMAKE_COMMAND}"
            "-Dclient=$<TARGET_FILE:veinbash_client>" "-Droot=${CMAKE_CURRENT_BINARY_DIR}/assets"
            "-Dwork=${CMAKE_CURRENT_BINARY_DIR}/lod-authoring-smoke"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/lod_authoring_smoke.cmake")
        set_tests_properties(veinbash_lod_authoring_smoke PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE)
        add_test(NAME veinbash_menu_start_smoke COMMAND veinbash_client --menu-smoke-start)
        add_test(NAME veinbash_menu_exit_smoke COMMAND veinbash_client --menu-smoke-exit)
        add_test(NAME veinbash_menu_seed_smoke COMMAND veinbash_client --menu-smoke-seed)
        set_tests_properties(veinbash_menu_seed_smoke PROPERTIES TIMEOUT 60)
        add_test(NAME veinbash_menu_river_smoke COMMAND veinbash_client --menu-smoke-start --map-seed 0 --map-generation 2
            --menu-bridge-capture "${CMAKE_CURRENT_BINARY_DIR}/wet-smoke.ppm")
        add_test(NAME veinbash_menu_natural_smoke COMMAND veinbash_client --menu-smoke-start --map-seed 0 --map-generation 3
            --menu-bridge-capture "${CMAKE_CURRENT_BINARY_DIR}/natural-smoke.ppm")
        add_test(NAME veinbash_menu_cluster_smoke COMMAND veinbash_client --menu-smoke-start --map-seed 0 --map-generation 4
            --menu-bridge-capture "${CMAKE_CURRENT_BINARY_DIR}/cluster-smoke.ppm")
        set_tests_properties(veinbash_menu_river_smoke veinbash_menu_natural_smoke veinbash_menu_cluster_smoke PROPERTIES TIMEOUT 60)
        add_test(NAME veinbash_menu_settings_smoke COMMAND "${CMAKE_COMMAND}"
            "-Dclient=$<TARGET_FILE:veinbash_client>" "-Dwork=${CMAKE_CURRENT_BINARY_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/menu_settings_smoke.cmake")
        set_tests_properties(veinbash_menu_start_smoke veinbash_menu_exit_smoke veinbash_menu_settings_smoke PROPERTIES TIMEOUT 60)
        # Software OpenGL CI may need >30 seconds for the actual paced game scenario.
        # This is a test deadline, not a change to the client frame cap.
        # Same actual gameplay/render scenario as the packed test.
        # Shared software OpenGL rendering can take twice that wall time; retain
        # a bounded test deadline without changing product cap or assertions.
        set_tests_properties(veinbash_client_smoke PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE)
    endif()
endif()
