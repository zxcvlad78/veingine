cmake_minimum_required(VERSION 3.25)
project(veingine_viewer LANGUAGES CXX)
option(VEINGINE_TESTS "Build engine tests" ON)
foreach(module IN ITEMS assets platform graphics ui ui_gl renderer3d animation)
    if(NOT TARGET veingine::${module})
        add_subdirectory("../../modules/${module}" "${CMAKE_CURRENT_BINARY_DIR}/dependencies/${module}")
    endif()
endforeach()
if(NOT TARGET veingine_pack_tools)
    add_subdirectory("../vngpck" "${CMAKE_CURRENT_BINARY_DIR}/dependencies/vngpck")
endif()
if(NOT TARGET veingine_path_picker)
    add_subdirectory("../path_picker" "${CMAKE_CURRENT_BINARY_DIR}/dependencies/path_picker")
endif()
if(NOT TARGET veingine_mesh_conversion)
    add_subdirectory("../mesh_conversion" "${CMAKE_CURRENT_BINARY_DIR}/dependencies/mesh_conversion")
endif()
add_library(veingine_viewer_model STATIC model.cpp)
target_compile_features(veingine_viewer_model PUBLIC cxx_std_20)
set_target_properties(veingine_viewer_model PROPERTIES CXX_EXTENSIONS OFF)
target_compile_options(veingine_viewer_model PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(veingine_viewer_model PUBLIC veingine::assets)
add_executable(veingine_viewer main.cpp app.cpp smoke.cpp view.cpp preview.cpp mesh_preview.cpp package_panel.cpp package_job.cpp mount.cpp waveform.cpp skinned_panel.cpp atlas_preview.cpp atlas_panel.cpp atlas_smoke.cpp)
target_compile_features(veingine_viewer PRIVATE cxx_std_20)
set_target_properties(veingine_viewer PROPERTIES CXX_EXTENSIONS OFF)
target_compile_options(veingine_viewer PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(veingine_viewer PRIVATE veingine_viewer_model veingine::platform veingine::graphics veingine::ui veingine::ui_gl veingine::renderer3d veingine::animation veingine_pack_tools veingine_path_picker veingine_mesh_conversion)
if(VEINGINE_TESTS)
    enable_testing()
    add_executable(veingine_viewer_model_test model_test.cpp)
    target_compile_options(veingine_viewer_model_test PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(veingine_viewer_model_test PRIVATE veingine_viewer_model)
    add_test(NAME veingine_viewer_model_test COMMAND veingine_viewer_model_test)
endif()
if(VEINGINE_TESTS AND VEINGINE_GPU_TESTS AND TARGET vngpck)
    set(fixture "${CMAKE_CURRENT_SOURCE_DIR}/../../examples/veinbash/assets")
    if(EXISTS "${fixture}/DejaVuSans.ttf" AND EXISTS "${fixture}/ui/menu_backdrop.tex" AND EXISTS "${fixture}/models/hearth.mesh")
        add_test(NAME veingine_viewer_gl_smoke COMMAND "${CMAKE_COMMAND}"
            "-DPACK_TOOL=$<TARGET_FILE:vngpck>" "-DVIEWER=$<TARGET_FILE:veingine_viewer>"
            "-DFIXTURE=${fixture}" "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/smoke.cmake")
        set_tests_properties(veingine_viewer_gl_smoke PROPERTIES TIMEOUT 60)
    endif()
endif()

if(VEINGINE_TESTS)
    add_executable(veingine_viewer_waveform_test waveform_test.cpp waveform.cpp)
    target_compile_features(veingine_viewer_waveform_test PRIVATE cxx_std_20)
    target_compile_options(veingine_viewer_waveform_test PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(veingine_viewer_waveform_test PRIVATE veingine::graphics)
    add_test(NAME veingine_viewer_waveform_test COMMAND veingine_viewer_waveform_test)
    set(fixture "${CMAKE_CURRENT_SOURCE_DIR}/../../examples/veinbash/assets")
    if(EXISTS "${fixture}/audio/wav/stone_crumbled_1.wav")
        add_test(NAME veingine_viewer_waveform_recording_test COMMAND veingine_viewer_waveform_test "${fixture}/audio/wav/stone_crumbled_1.wav")
        if(VEINGINE_GPU_TESTS AND TARGET vngpck AND EXISTS "${fixture}/DejaVuSans.ttf" AND EXISTS "${fixture}/ui/menu_backdrop.tex")
            add_test(NAME veingine_viewer_waveform_gl_smoke COMMAND "${CMAKE_COMMAND}"
                "-DPACK_TOOL=$<TARGET_FILE:vngpck>" "-DVIEWER=$<TARGET_FILE:veingine_viewer>"
                "-DMODEL_TEST=$<TARGET_FILE:veingine_viewer_waveform_test>" "-DFIXTURE=${fixture}"
                "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/waveform_smoke.cmake")
            set_tests_properties(veingine_viewer_waveform_gl_smoke PROPERTIES TIMEOUT 30)
        endif()
    endif()
endif()
if(VEINGINE_TESTS AND VEINGINE_GPU_TESTS AND TARGET vngpck AND EXISTS "${fixture}/DejaVuSans.ttf" AND EXISTS "${fixture}/ui/menu_backdrop.tex")
    add_test(NAME veingine_viewer_virtual_gl_smoke COMMAND "${CMAKE_COMMAND}"
        "-DPACK_TOOL=$<TARGET_FILE:vngpck>" "-DVIEWER=$<TARGET_FILE:veingine_viewer>"
        "-DFIXTURE=${fixture}" "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/virtual_smoke.cmake")
    set_tests_properties(veingine_viewer_virtual_gl_smoke PROPERTIES TIMEOUT 60)
endif()

if(VEINGINE_TESTS AND VEINGINE_GPU_TESTS AND TARGET vngpck AND EXISTS "${fixture}/models/roadwarden_rigged.skmesh" AND EXISTS "${fixture}/models/roadwarden_rigged.rig" AND EXISTS "${fixture}/models/salvager_rigged.rig" AND EXISTS "${fixture}/models/ash_wolf.skmesh" AND EXISTS "${fixture}/models/ash_wolf.rig")
    add_test(NAME veingine_viewer_skinned_gl_smoke COMMAND "${CMAKE_COMMAND}"
        "-DPACK_TOOL=$<TARGET_FILE:vngpck>" "-DVIEWER=$<TARGET_FILE:veingine_viewer>"
        "-DFIXTURE=${fixture}" "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/skinned_smoke.cmake")
    set_tests_properties(veingine_viewer_skinned_gl_smoke PROPERTIES TIMEOUT 30)
endif()

if(VEINGINE_TESTS AND VEINGINE_GPU_TESTS AND TARGET vngpck AND EXISTS "${fixture}/models/hearth.mesh" AND EXISTS "${fixture}/DejaVuSans.ttf")
    add_test(NAME veingine_viewer_conversion_gl_smoke COMMAND "${CMAKE_COMMAND}"
        "-DPACK_TOOL=$<TARGET_FILE:vngpck>" "-DVIEWER=$<TARGET_FILE:veingine_viewer>"
        "-DMODEL_TEST=$<TARGET_FILE:veingine_mesh_conversion_test>" "-DFIXTURE=${fixture}"
        "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/conversion_smoke.cmake")
    set_tests_properties(veingine_viewer_conversion_gl_smoke PROPERTIES TIMEOUT 60)
endif()

if(VEINGINE_TESTS AND VEINGINE_GPU_TESTS AND TARGET vngpck AND EXISTS "${fixture}/DejaVuSans.ttf")
    add_executable(veingine_viewer_atlas_fixture atlas_fixture.cpp)
    target_link_libraries(veingine_viewer_atlas_fixture PRIVATE veingine::assets)
    target_compile_options(veingine_viewer_atlas_fixture PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME veingine_viewer_atlas_gl_smoke COMMAND "${CMAKE_COMMAND}"
        "-DPACK_TOOL=$<TARGET_FILE:vngpck>" "-DVIEWER=$<TARGET_FILE:veingine_viewer>"
        "-DATLAS_FIXTURE=$<TARGET_FILE:veingine_viewer_atlas_fixture>" "-DFONT=${fixture}/DejaVuSans.ttf"
        "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/atlas_smoke.cmake")
    set_tests_properties(veingine_viewer_atlas_gl_smoke PROPERTIES TIMEOUT 60)
endif()
