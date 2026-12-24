cmake_minimum_required(VERSION 3.25)
project(veinbash_dedicated LANGUAGES CXX)
option(VEINBASH_SERVER_TESTS "Build dedicated server tests" ON)

# Standalone project, without configuring graphical dependencies. When a
# parent game build already owns simulation, borrow that exact target.
if(NOT TARGET veinbash_sim)
    set(VEINBASH_SERVER_BOOTSTRAP ON)
    set(VEINBASH_CLIENT OFF)
    set(VEINGINE_TESTS OFF)
    set(VEINGINE_ALL_MODULE_TESTS OFF)
    add_subdirectory(".." "${CMAKE_CURRENT_BINARY_DIR}/game" EXCLUDE_FROM_ALL)
endif()
if(NOT TARGET veingine::loop)
    add_subdirectory("../../../modules/loop" "${CMAKE_CURRENT_BINARY_DIR}/loop")
endif()
if(NOT TARGET veingine::rpc)
    add_subdirectory("../../../modules/rpc" "${CMAKE_CURRENT_BINARY_DIR}/rpc")
endif()
if(NOT UNIX OR APPLE)
    message(FATAL_ERROR "Dedicated server currently requires the Linux monotonic clock and confined AssetServer backend")
endif()

add_library(veinbash_server_transport STATIC src/protocol.cpp src/transport.cpp src/projection.cpp src/projection_collection.cpp src/projection_fog.cpp src/visual_equipment.cpp src/stock.cpp src/projection_chunk.cpp src/projection_client.cpp src/remote_client.cpp src/security_config.cpp src/admission.cpp)
target_include_directories(veinbash_server_transport PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(veinbash_server_transport PUBLIC veinbash_sim veingine::rpc PRIVATE veingine::algorithm veingine::assets)
if(VEINGINE_NET_TLS)
    find_package(OpenSSL 3.0 REQUIRED COMPONENTS Crypto)
    target_compile_definitions(veinbash_server_transport PRIVATE VEINGINE_NET_TLS=1)
    target_link_libraries(veinbash_server_transport PRIVATE OpenSSL::Crypto)
else()
    target_compile_definitions(veinbash_server_transport PRIVATE VEINGINE_NET_TLS=0)
endif()
target_compile_features(veinbash_server_transport PUBLIC cxx_std_20)
target_compile_options(veinbash_server_transport PRIVATE -Wall -Wextra -Wpedantic)
set_target_properties(veinbash_server_transport PROPERTIES CXX_EXTENSIONS OFF)

find_package(Threads REQUIRED)
add_library(veinbash_remote_service STATIC EXCLUDE_FROM_ALL ../remote/src/remote_service.cpp ../remote/src/remote_frame.cpp)
target_include_directories(veinbash_remote_service PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../remote/src")
target_link_libraries(veinbash_remote_service PUBLIC veinbash_server_transport veingine::loop PRIVATE Threads::Threads)
target_compile_features(veinbash_remote_service PUBLIC cxx_std_20)
target_compile_options(veinbash_remote_service PRIVATE -Wall -Wextra -Wpedantic)
set_target_properties(veinbash_remote_service PROPERTIES CXX_EXTENSIONS OFF)

add_executable(veinbash_dedicated src/main.cpp src/assets.cpp src/options.cpp)
target_link_libraries(veinbash_dedicated PRIVATE veinbash_sim veingine::assets veingine::loop veinbash_server_transport)
target_compile_features(veinbash_dedicated PRIVATE cxx_std_20)
target_compile_options(veinbash_dedicated PRIVATE -Wall -Wextra -Wpedantic)
set_target_properties(veinbash_dedicated PROPERTIES CXX_EXTENSIONS OFF)

include(cmake/check_dependencies.cmake)
if(VEINBASH_SERVER_TESTS AND (PROJECT_IS_TOP_LEVEL OR VEINGINE_ALL_MODULE_TESTS))
    enable_testing()
    add_test(NAME veinbash_dedicated_run COMMAND "${CMAKE_COMMAND}"
        "-Dserver=$<TARGET_FILE:veinbash_dedicated>"
        "-Dassets=${CMAKE_CURRENT_SOURCE_DIR}/../assets"
        "-Dwork=${CMAKE_CURRENT_BINARY_DIR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/server_smoke.cmake")
    add_test(NAME veinbash_dedicated_dependencies COMMAND "${CMAKE_COMMAND}"
        "-Dserver=$<TARGET_FILE:veinbash_dedicated>"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_binary.cmake")
    add_test(NAME veinbash_dedicated_shutdown COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/server_shutdown.sh"
        "$<TARGET_FILE:veinbash_dedicated>" "${CMAKE_CURRENT_SOURCE_DIR}/../assets")
    add_executable(veinbash_remote_service_test tests/remote_service_test.cpp src/assets.cpp)
    target_link_libraries(veinbash_remote_service_test PRIVATE veinbash_remote_service veingine::assets Threads::Threads)
    target_compile_features(veinbash_remote_service_test PRIVATE cxx_std_20)
    target_compile_options(veinbash_remote_service_test PRIVATE -Wall -Wextra -Wpedantic)
    set_target_properties(veinbash_remote_service_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME veinbash_remote_service COMMAND veinbash_remote_service_test "${CMAKE_CURRENT_SOURCE_DIR}/../assets")
    set_tests_properties(veinbash_remote_service PROPERTIES TIMEOUT 25 RUN_SERIAL TRUE)
    if(VEINGINE_NET_TLS)
        find_program(VEINGINE_OPENSSL_SERVICE_TEST_TOOL openssl REQUIRED)
        add_test(NAME veinbash_remote_service_tls COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/../../../modules/session/tests/tls_fixture.sh"
            "${VEINGINE_OPENSSL_SERVICE_TEST_TOOL}" "$<TARGET_FILE:veinbash_remote_service_test>" "${CMAKE_CURRENT_SOURCE_DIR}/../assets")
        set_tests_properties(veinbash_remote_service_tls PROPERTIES TIMEOUT 25 RUN_SERIAL TRUE)
    endif()
    add_executable(veinbash_endpoint_test tests/endpoint_test.cpp src/options.cpp src/assets.cpp)
    target_link_libraries(veinbash_endpoint_test PRIVATE veinbash_server_transport veingine::assets veingine::loop)
    target_compile_features(veinbash_endpoint_test PRIVATE cxx_std_20)
    target_compile_options(veinbash_endpoint_test PRIVATE -Wall -Wextra -Wpedantic)
    set_target_properties(veinbash_endpoint_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME veinbash_explicit_endpoint COMMAND veinbash_endpoint_test "${CMAKE_CURRENT_SOURCE_DIR}/../assets")
    set_tests_properties(veinbash_explicit_endpoint PROPERTIES TIMEOUT 20)
    # The remote stock-choice helper is CPU-only; test it against actual
    # authority here without adding any UI/renderer to the dedicated binary.
    add_executable(veinbash_snapshot_chunk_test tests/snapshot_chunk_test.cpp src/assets.cpp)
    target_link_libraries(veinbash_snapshot_chunk_test PRIVATE veinbash_server_transport veingine::assets veingine::loop)
    target_compile_features(veinbash_snapshot_chunk_test PRIVATE cxx_std_20)
    target_compile_options(veinbash_snapshot_chunk_test PRIVATE -Wall -Wextra -Wpedantic)
    set_target_properties(veinbash_snapshot_chunk_test PROPERTIES CXX_EXTENSIONS OFF)
    add_executable(veinbash_projection_index_test tests/projection_index_test.cpp src/assets.cpp)
    target_link_libraries(veinbash_projection_index_test PRIVATE veinbash_server_transport veingine::assets veingine::loop)
    target_compile_features(veinbash_projection_index_test PRIVATE cxx_std_20)
    target_compile_options(veinbash_projection_index_test PRIVATE -Wall -Wextra -Wpedantic)
    set_target_properties(veinbash_projection_index_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME veinbash_projection_index COMMAND veinbash_projection_index_test "${CMAKE_CURRENT_SOURCE_DIR}/../assets")
    find_program(VEINGINE_PROJECTION_TEST_PYTHON python3)
    if(VEINGINE_PROJECTION_TEST_PYTHON)
        add_test(NAME veinbash_projection_index_probe COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/projection_index_probe.sh"
            "$<TARGET_FILE:veinbash_projection_index_test>" "${CMAKE_CURRENT_SOURCE_DIR}/../assets"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/multiseat" "${VEINGINE_PROJECTION_TEST_PYTHON}")
        set_tests_properties(veinbash_projection_index_probe PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)
        add_test(NAME veinbash_snapshot_chunks COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/snapshot_chunks.sh"
            "$<TARGET_FILE:veinbash_snapshot_chunk_test>" "${CMAKE_CURRENT_SOURCE_DIR}/../assets"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/multiseat" "${VEINGINE_PROJECTION_TEST_PYTHON}")
        set_tests_properties(veinbash_snapshot_chunks PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)

    endif()
    add_executable(veinbash_loopback_test tests/loopback_test.cpp src/assets.cpp ../remote/src/haul_input.cpp ../remote/src/order_input.cpp ../remote/src/production_input.cpp ../remote/src/motion_track.cpp ../remote/src/action_track.cpp)
    target_include_directories(veinbash_loopback_test PRIVATE "../remote/src")
    target_link_libraries(veinbash_loopback_test PRIVATE veinbash_remote_service veingine::assets veingine::loop)
    target_compile_features(veinbash_loopback_test PRIVATE cxx_std_20)
    target_compile_options(veinbash_loopback_test PRIVATE -Wall -Wextra -Wpedantic)
    set_target_properties(veinbash_loopback_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME veinbash_dedicated_loopback COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/server_loopback.sh"
        "$<TARGET_FILE:veinbash_dedicated>" "$<TARGET_FILE:veinbash_loopback_test>" "${CMAKE_CURRENT_SOURCE_DIR}/../assets" "${CMAKE_CURRENT_SOURCE_DIR}/tests/production")
    add_executable(veinbash_scarred_roads_test tests/scarred_roads_test.cpp src/assets.cpp)
    target_link_libraries(veinbash_scarred_roads_test PRIVATE veinbash_server_transport veingine::assets veingine::loop)
    target_compile_features(veinbash_scarred_roads_test PRIVATE cxx_std_20)
    target_compile_options(veinbash_scarred_roads_test PRIVATE -Wall -Wextra -Wpedantic)
    add_executable(veinbash_anatomy_hierarchy_test tests/anatomy_hierarchy_test.cpp src/assets.cpp)
    target_link_libraries(veinbash_anatomy_hierarchy_test PRIVATE veinbash_server_transport veingine::assets veingine::loop)
    target_compile_features(veinbash_anatomy_hierarchy_test PRIVATE cxx_std_20)
    target_compile_options(veinbash_anatomy_hierarchy_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_anatomy_hierarchy COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/anatomy_hierarchy.sh"
        "${CMAKE_COMMAND}" "${CMAKE_CURRENT_SOURCE_DIR}/../cmake/build_author_mod.cmake"
        "${CMAKE_CURRENT_SOURCE_DIR}/../assets" "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/jointed_anatomy"
        "$<TARGET_FILE:veinbash_anatomy_hierarchy_test>" "$<TARGET_FILE:veinbash_dedicated>")
    set_tests_properties(veinbash_anatomy_hierarchy PROPERTIES TIMEOUT 30)
    add_executable(veinbash_mobility_test tests/mobility_test.cpp src/assets.cpp)
    target_link_libraries(veinbash_mobility_test PRIVATE veinbash_server_transport veingine::assets veingine::loop)
    target_compile_features(veinbash_mobility_test PRIVATE cxx_std_20)
    target_compile_options(veinbash_mobility_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_mobility COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/mobility.sh"
        "${CMAKE_COMMAND}" "${CMAKE_CURRENT_SOURCE_DIR}/../cmake/build_author_mod.cmake"
        "${CMAKE_CURRENT_SOURCE_DIR}/../assets" "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mobility_fixture"
        "$<TARGET_FILE:veinbash_mobility_test>" "$<TARGET_FILE:veinbash_dedicated>")
    set_tests_properties(veinbash_mobility PROPERTIES TIMEOUT 30)
    add_executable(veinbash_typed_combat_test tests/typed_combat_test.cpp src/assets.cpp)
    target_link_libraries(veinbash_typed_combat_test PRIVATE veinbash_server_transport veingine::assets veingine::loop)
    target_compile_features(veinbash_typed_combat_test PRIVATE cxx_std_20)
    target_compile_options(veinbash_typed_combat_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_typed_combat COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/typed_combat.sh"
        "${CMAKE_COMMAND}" "${CMAKE_CURRENT_SOURCE_DIR}/../cmake/build_author_mod.cmake"
        "${CMAKE_CURRENT_SOURCE_DIR}/../assets" "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/jointed_anatomy"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/typed_anatomy"
        "$<TARGET_FILE:veinbash_typed_combat_test>" "$<TARGET_FILE:veinbash_dedicated>")
    set_tests_properties(veinbash_typed_combat PROPERTIES TIMEOUT 30)
    add_executable(veinbash_armor_combat_test tests/armor_combat_test.cpp src/assets.cpp)
    target_link_libraries(veinbash_armor_combat_test PRIVATE veinbash_server_transport veingine::assets veingine::loop)
    target_compile_features(veinbash_armor_combat_test PRIVATE cxx_std_20)
    target_compile_options(veinbash_armor_combat_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_armor_combat COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/armor_combat.sh"
        "${CMAKE_COMMAND}" "${CMAKE_CURRENT_SOURCE_DIR}/../cmake/build_author_mod.cmake"
        "${CMAKE_CURRENT_SOURCE_DIR}/../assets" "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/jointed_anatomy"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/typed_anatomy" "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/armor_anatomy"
        "$<TARGET_FILE:veinbash_armor_combat_test>" "$<TARGET_FILE:veinbash_dedicated>")
    set_tests_properties(veinbash_armor_combat PROPERTIES TIMEOUT 30)
    add_executable(veinbash_stain_combat_test tests/stain_combat_test.cpp src/assets.cpp)
    target_link_libraries(veinbash_stain_combat_test PRIVATE veinbash_server_transport veingine::assets veingine::loop)
    target_compile_features(veinbash_stain_combat_test PRIVATE cxx_std_20)
    target_compile_options(veinbash_stain_combat_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veinbash_stain_combat COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/stain_combat.sh"
        "${CMAKE_COMMAND}" "${CMAKE_CURRENT_SOURCE_DIR}/../cmake/build_author_mod.cmake"
        "${CMAKE_CURRENT_SOURCE_DIR}/../assets" "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/jointed_anatomy"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/typed_anatomy" "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/stain_anatomy"
        "$<TARGET_FILE:veinbash_stain_combat_test>")
    set_tests_properties(veinbash_stain_combat PROPERTIES TIMEOUT 30)
    add_executable(veinbash_ashbound_mod_test tests/ashbound_mod_test.cpp src/assets.cpp)
    target_link_libraries(veinbash_ashbound_mod_test PRIVATE veinbash_server_transport veingine::assets veingine::loop)
    target_compile_features(veinbash_ashbound_mod_test PRIVATE cxx_std_20)
    target_compile_options(veinbash_ashbound_mod_test PRIVATE -Wall -Wextra -Wpedantic)
    add_executable(veinbash_schema_session_test tests/schema_session_test.cpp src/assets.cpp)
    target_link_libraries(veinbash_schema_session_test PRIVATE veinbash_server_transport veingine::assets veingine::loop)
    target_compile_features(veinbash_schema_session_test PRIVATE cxx_std_20)
    target_compile_options(veinbash_schema_session_test PRIVATE -Wall -Wextra -Wpedantic)
    add_executable(veinbash_seed_session_test tests/seed_session_test.cpp src/assets.cpp)
    target_link_libraries(veinbash_seed_session_test PRIVATE veinbash_server_transport veingine::assets veingine::loop)
    target_compile_features(veinbash_seed_session_test PRIVATE cxx_std_20)
    target_compile_options(veinbash_seed_session_test PRIVATE -Wall -Wextra -Wpedantic)
    set_target_properties(veinbash_seed_session_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME veinbash_seed_session COMMAND veinbash_seed_session_test "${CMAKE_CURRENT_SOURCE_DIR}/../assets")
    add_executable(veinbash_persistence_client tests/persistence_client.cpp src/assets.cpp)
    target_link_libraries(veinbash_persistence_client PRIVATE veinbash_server_transport veingine::assets veingine::loop)
    target_compile_features(veinbash_persistence_client PRIVATE cxx_std_20)
    target_compile_options(veinbash_persistence_client PRIVATE -Wall -Wextra -Wpedantic)
    set_target_properties(veinbash_persistence_client PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME veinbash_dedicated_persistence COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/server_persistence.sh"
        "$<TARGET_FILE:veinbash_dedicated>" "$<TARGET_FILE:veinbash_persistence_client>" "${CMAKE_CURRENT_SOURCE_DIR}/../assets"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/persistence")
    add_executable(veinbash_multiseat_client tests/multiseat_client.cpp src/assets.cpp)
    target_link_libraries(veinbash_multiseat_client PRIVATE veinbash_server_transport veingine::assets veingine::loop)
    target_compile_features(veinbash_multiseat_client PRIVATE cxx_std_20)
    target_compile_options(veinbash_multiseat_client PRIVATE -Wall -Wextra -Wpedantic)
    set_target_properties(veinbash_multiseat_client PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME veinbash_dedicated_multiseat COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/server_multiseat.sh"
        "$<TARGET_FILE:veinbash_dedicated>" "$<TARGET_FILE:veinbash_multiseat_client>" "${CMAKE_CURRENT_SOURCE_DIR}/../assets"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/multiseat")
    set_tests_properties(veinbash_dedicated_multiseat PROPERTIES TIMEOUT 60)
    add_executable(veinbash_transport_recovery_test tests/transport_recovery_test.cpp src/assets.cpp)
    target_link_libraries(veinbash_transport_recovery_test PRIVATE veinbash_server_transport veingine::assets veingine::loop)
    target_compile_features(veinbash_transport_recovery_test PRIVATE cxx_std_20)
    target_compile_options(veinbash_transport_recovery_test PRIVATE -Wall -Wextra -Wpedantic)
    set_target_properties(veinbash_transport_recovery_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME veinbash_transport_recovery COMMAND veinbash_transport_recovery_test "${CMAKE_CURRENT_SOURCE_DIR}/../assets")
    set_tests_properties(veinbash_transport_recovery PROPERTIES TIMEOUT 20)
    if(VEINGINE_NET_TLS)
        find_program(VEINGINE_OPENSSL_TEST_TOOL openssl REQUIRED)
        add_executable(veinbash_tls_game_client tests/tls_game_client.cpp src/assets.cpp)
        target_link_libraries(veinbash_tls_game_client PRIVATE veinbash_server_transport veingine::assets veingine::loop)
        target_compile_features(veinbash_tls_game_client PRIVATE cxx_std_20)
        target_compile_options(veinbash_tls_game_client PRIVATE -Wall -Wextra -Wpedantic)
        set_target_properties(veinbash_tls_game_client PROPERTIES CXX_EXTENSIONS OFF)
        add_test(NAME veinbash_dedicated_tls COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/../../../modules/session/tests/tls_fixture.sh"
            "${VEINGINE_OPENSSL_TEST_TOOL}" /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/server_tls.sh"
            "$<TARGET_FILE:veinbash_dedicated>" "$<TARGET_FILE:veinbash_tls_game_client>" "${CMAKE_CURRENT_SOURCE_DIR}/../assets")
        find_program(VEINGINE_PYTHON_TEST_TOOL python3 REQUIRED)
        add_executable(veinbash_admission_game_client tests/admission_game_client.cpp src/assets.cpp)
        target_link_libraries(veinbash_admission_game_client PRIVATE veinbash_server_transport veingine::assets veingine::loop)
        target_compile_features(veinbash_admission_game_client PRIVATE cxx_std_20)
        target_compile_options(veinbash_admission_game_client PRIVATE -Wall -Wextra -Wpedantic)
        set_target_properties(veinbash_admission_game_client PROPERTIES CXX_EXTENSIONS OFF)
        add_test(NAME veinbash_dedicated_admission COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/../../../modules/session/tests/tls_fixture.sh"
            "${VEINGINE_OPENSSL_TEST_TOOL}" /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/server_admission.sh"
            "$<TARGET_FILE:veinbash_dedicated>" "$<TARGET_FILE:veinbash_admission_game_client>"
            "${CMAKE_CURRENT_SOURCE_DIR}/../assets" "${CMAKE_CURRENT_SOURCE_DIR}/tests/multiseat" "${VEINGINE_PYTHON_TEST_TOOL}")
        set_tests_properties(veinbash_dedicated_admission PROPERTIES TIMEOUT 60)
        add_test(NAME veinbash_snapshot_chunks_live COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/../../../modules/session/tests/tls_fixture.sh"
            "${VEINGINE_OPENSSL_TEST_TOOL}" /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/snapshot_chunks_live.sh"
            "$<TARGET_FILE:veinbash_dedicated>" "$<TARGET_FILE:veinbash_snapshot_chunk_test>"
            "${CMAKE_CURRENT_SOURCE_DIR}/../assets" "${CMAKE_CURRENT_SOURCE_DIR}/tests/multiseat" "${VEINGINE_PYTHON_TEST_TOOL}")
        set_tests_properties(veinbash_snapshot_chunks_live PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)

        if(CMAKE_SYSTEM_NAME STREQUAL "Linux") # TCP_INFO and /proc RSS measurements
            add_executable(veinbash_admission_scaling_client tests/admission_scaling_client.cpp src/assets.cpp)
            target_link_libraries(veinbash_admission_scaling_client PRIVATE veinbash_server_transport veingine::assets veingine::loop)
            target_compile_features(veinbash_admission_scaling_client PRIVATE cxx_std_20)
            target_compile_options(veinbash_admission_scaling_client PRIVATE -Wall -Wextra -Wpedantic)
            set_target_properties(veinbash_admission_scaling_client PROPERTIES CXX_EXTENSIONS OFF)
            foreach(seats IN ITEMS 8 16 32)
                add_test(NAME veinbash_admission_scaling_${seats} COMMAND /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/../../../modules/session/tests/tls_fixture.sh"
                    "${VEINGINE_OPENSSL_TEST_TOOL}" /bin/sh "${CMAKE_CURRENT_SOURCE_DIR}/cmake/server_admission_scaling.sh"
                    "$<TARGET_FILE:veinbash_dedicated>" "$<TARGET_FILE:veinbash_admission_scaling_client>"
                    "${CMAKE_CURRENT_SOURCE_DIR}/../assets" "${CMAKE_CURRENT_SOURCE_DIR}/tests/multiseat" "${VEINGINE_PYTHON_TEST_TOOL}" "${seats}")
                set_tests_properties(veinbash_admission_scaling_${seats} PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)
            endforeach()
        endif()


        set_tests_properties(veinbash_dedicated_tls PROPERTIES TIMEOUT 30)
    endif()
    set_tests_properties(veinbash_dedicated_persistence PROPERTIES TIMEOUT 60)
    set_tests_properties(veinbash_seed_session veinbash_dedicated_run veinbash_dedicated_dependencies veinbash_dedicated_shutdown veinbash_dedicated_loopback PROPERTIES TIMEOUT 30)
endif()
