cmake_minimum_required(VERSION 3.25)
project(veinbash_remote_diagnostic LANGUAGES CXX)
include("${CMAKE_CURRENT_LIST_DIR}/../../../cmake/VeingineWarnings.cmake")
# Standalone graphical observer, deliberately not the local simulation client.
set(VEINBASH_CLIENT OFF)
set(VEINGINE_TESTS OFF)
set(VEINGINE_ALL_MODULE_TESTS OFF)
set(VEINBASH_SERVER_TESTS OFF)
add_subdirectory(".." "${CMAKE_CURRENT_BINARY_DIR}/game" EXCLUDE_FROM_ALL)
add_subdirectory("../server" "${CMAKE_CURRENT_BINARY_DIR}/server" EXCLUDE_FROM_ALL)
foreach(module IN ITEMS platform renderer3d ui ui_gl)
    if(NOT TARGET veingine::${module})
        add_subdirectory("../../../modules/${module}" "${CMAKE_CURRENT_BINARY_DIR}/dependencies/${module}")
    endif()
endforeach()
add_executable(veinbash_remote src/main.cpp src/session.cpp src/portrait_probe.cpp src/work_probe.cpp src/remote_assets.cpp src/view.cpp src/placement_input.cpp src/haul_input.cpp src/order_input.cpp src/production_input.cpp src/motion_track.cpp src/action_track.cpp src/hud.cpp src/command_input.cpp
    ../src/client/render/actor_visuals.cpp ../src/client/render/actor_attachment.cpp ../src/client/render/actor_sections.cpp ../src/client/render/selection_rings.cpp ../src/client/render/portrait.cpp ../src/client/render/weather_fx.cpp ../src/client/render/environment_view.cpp ../src/client/render/shadow_view.cpp
    ../src/client/assets/assets.cpp ../src/client/assets/console_assets.cpp ../src/client/ui/console_model.cpp ../src/client/assets/lod.cpp ../src/client/ui/minimap_data.cpp ../src/client/ui/hud.cpp ../src/client/ui/hud_canvas.cpp)
target_link_libraries(veinbash_remote PRIVATE veinbash_remote_service veinbash_view veingine::platform veingine::renderer3d veingine::console veingine::ui veingine::ui_gl)
target_compile_features(veinbash_remote PRIVATE cxx_std_20)
veingine_enable_warnings(veinbash_remote)
set_target_properties(veinbash_remote PROPERTIES CXX_EXTENSIONS OFF)
option(VEINBASH_REMOTE_TESTS "Run actual graphical two-client loopback diagnostic" OFF)
if(VEINBASH_REMOTE_TESTS)
    enable_testing()
    # The server project is EXCLUDE_FROM_ALL; tests launch its executable,
    # not just the linked transport library. Never reuse a stale fixture.
    add_dependencies(veinbash_remote veinbash_dedicated)
    add_test(NAME veinbash_remote_graphical_loopback COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/loopback.sh"
        "$<TARGET_FILE:veinbash_dedicated>" "$<TARGET_FILE:veinbash_remote>"
        "${CMAKE_CURRENT_SOURCE_DIR}/../assets" "${CMAKE_CURRENT_BINARY_DIR}/test-capture")
    add_test(NAME veinbash_remote_service_graphical_stall COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/loopback.sh"
        "$<TARGET_FILE:veinbash_dedicated>" "$<TARGET_FILE:veinbash_remote>"
        "${CMAKE_CURRENT_SOURCE_DIR}/../assets" "${CMAKE_CURRENT_BINARY_DIR}/test-capture-service-stall" reach_of_the_fallen_shoregroves 0 --service-stall-smoke)
    set_tests_properties(veinbash_remote_service_graphical_stall PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)
    add_test(NAME veinbash_remote_graphical_natural_loopback COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/loopback.sh"
        "$<TARGET_FILE:veinbash_dedicated>" "$<TARGET_FILE:veinbash_remote>"
        "${CMAKE_CURRENT_SOURCE_DIR}/../assets" "${CMAKE_CURRENT_BINARY_DIR}/test-capture-natural" reach_of_the_fallen_riverlands 0)
    add_test(NAME veinbash_remote_graphical_cluster_loopback COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/loopback.sh"
        "$<TARGET_FILE:veinbash_dedicated>" "$<TARGET_FILE:veinbash_remote>"
        "${CMAKE_CURRENT_SOURCE_DIR}/../assets" "${CMAKE_CURRENT_BINARY_DIR}/test-capture-cluster" reach_of_the_fallen_shoregroves 0)
    add_test(NAME veinbash_remote_environment_loopback COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/environment_loopback.sh"
        "$<TARGET_FILE:veinbash_dedicated>" "$<TARGET_FILE:veinbash_remote>"
        "${CMAKE_CURRENT_SOURCE_DIR}/../assets" "${CMAKE_CURRENT_BINARY_DIR}/test-capture-environment")
    add_test(NAME veinbash_remote_work_loopback COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/work_loopback.sh"
        "$<TARGET_FILE:veinbash_dedicated>" "$<TARGET_FILE:veinbash_remote>"
        "${CMAKE_CURRENT_SOURCE_DIR}/../assets" "${CMAKE_CURRENT_BINARY_DIR}/test-capture-work")
    add_test(NAME veinbash_remote_mobility_loopback COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/mobility_loopback.sh"
        "${CMAKE_COMMAND}" "${CMAKE_CURRENT_SOURCE_DIR}/../cmake/build_author_mod.cmake"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mobility_graphical"
        "${CMAKE_CURRENT_SOURCE_DIR}/../assets" "$<TARGET_FILE:veinbash_dedicated>" "$<TARGET_FILE:veinbash_remote>"
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/work_loopback.sh" "${CMAKE_CURRENT_BINARY_DIR}/test-capture-mobility")
    set_tests_properties(veinbash_remote_mobility_loopback PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE)
    # Actual authored work cycle includes travel/extraction, not accelerated simulation.
    set_tests_properties(veinbash_remote_work_loopback PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE)
    if(VEINGINE_NET_TLS)
        find_program(VEINGINE_OPENSSL_TEST_TOOL openssl REQUIRED)
        add_test(NAME veinbash_remote_graphical_tls_loopback COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/../../../modules/session/tests/tls_fixture.sh"
            "${VEINGINE_OPENSSL_TEST_TOOL}" /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/loopback.sh"
            "$<TARGET_FILE:veinbash_dedicated>" "$<TARGET_FILE:veinbash_remote>"
            "${CMAKE_CURRENT_SOURCE_DIR}/../assets" "${CMAKE_CURRENT_BINARY_DIR}/test-capture-tls" --tls-fixture)
        set_tests_properties(veinbash_remote_graphical_tls_loopback PROPERTIES TIMEOUT 60)
    endif()
    set_tests_properties(veinbash_remote_environment_loopback veinbash_remote_graphical_loopback veinbash_remote_graphical_natural_loopback veinbash_remote_graphical_cluster_loopback PROPERTIES TIMEOUT 60)
endif()
