cmake_minimum_required(VERSION 3.25)
project(veingine_editor LANGUAGES CXX)
option(VEINGINE_TESTS "Build engine tests" ON)
option(VEINGINE_GPU_TESTS "Register tests requiring a display" OFF)
foreach(module IN ITEMS scene assets platform renderer3d ui ui_gl)
    if(NOT TARGET veingine::${module})
        add_subdirectory("../modules/${module}" "${CMAKE_CURRENT_BINARY_DIR}/dependencies/${module}")
    endif()
endforeach()
find_package(PkgConfig REQUIRED)
pkg_check_modules(EDITOR_FONTCONFIG REQUIRED IMPORTED_TARGET fontconfig)
add_library(veingine_editor_document STATIC document.cpp)
target_link_libraries(veingine_editor_document PUBLIC veingine::scene veingine::ecs)
target_compile_features(veingine_editor_document PUBLIC cxx_std_20)
add_library(veingine_editor_theme STATIC theme.cpp)
target_link_libraries(veingine_editor_theme PUBLIC veingine::ui)
target_compile_features(veingine_editor_theme PUBLIC cxx_std_20)
add_executable(veingine_editor main.cpp app.cpp input.cpp smoke.cpp editor_ui.cpp viewport.cpp)
target_link_libraries(veingine_editor PRIVATE veingine_editor_document veingine_editor_theme
    veingine::assets veingine::renderer3d veingine::platform veingine::ui_gl PkgConfig::EDITOR_FONTCONFIG)
target_compile_features(veingine_editor PRIVATE cxx_std_20)
foreach(target IN ITEMS veingine_editor_document veingine_editor_theme veingine_editor)
    set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
endforeach()
# App data, not a dependency of any engine module.
# Keep packaged data next to the executable for single- and multi-config
# generators. Configure-only file(COPY) silently served obsolete resources
# after editing a theme; copy_if_different also restores a missing build copy.
file(GLOB_RECURSE editor_data CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/themes/*" "${CMAKE_CURRENT_SOURCE_DIR}/assets/*")
set(editor_data_commands)
foreach(path IN LISTS editor_data)
    get_filename_component(directory "${path}" DIRECTORY)
    list(APPEND editor_data_commands
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:veingine_editor>/${directory}"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/${path}" "$<TARGET_FILE_DIR:veingine_editor>/${path}")
endforeach()
add_custom_target(veingine_editor_data ${editor_data_commands} VERBATIM)
add_dependencies(veingine_editor veingine_editor_data)
if(VEINGINE_TESTS AND (PROJECT_IS_TOP_LEVEL OR VEINGINE_ALL_MODULE_TESTS))
    enable_testing()
    add_executable(veingine_editor_document_test document_test.cpp)
    target_link_libraries(veingine_editor_document_test PRIVATE veingine_editor_document)
    add_executable(veingine_editor_theme_test theme_test.cpp)
    target_link_libraries(veingine_editor_theme_test PRIVATE veingine_editor_theme)
    foreach(target IN ITEMS veingine_editor_document_test veingine_editor_theme_test)
        set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF)
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endforeach()
    add_test(NAME veingine_editor_document_test COMMAND veingine_editor_document_test)
    add_test(NAME veingine_editor_theme_test COMMAND veingine_editor_theme_test
        "${CMAKE_CURRENT_SOURCE_DIR}/themes/adwaita-light.theme"
        "${CMAKE_CURRENT_SOURCE_DIR}/themes/adwaita-dark.theme"
        "${CMAKE_CURRENT_SOURCE_DIR}/themes/high-contrast.theme")
    set_tests_properties(veingine_editor_document_test veingine_editor_theme_test PROPERTIES TIMEOUT 20)
    if(VEINGINE_GPU_TESTS)
        add_executable(veingine_editor_viewport_test viewport_test.cpp viewport.cpp)
        target_link_libraries(veingine_editor_viewport_test PRIVATE veingine_editor_document veingine_editor_theme
            veingine::assets veingine::renderer3d veingine::platform)
        target_compile_features(veingine_editor_viewport_test PRIVATE cxx_std_20)
        target_compile_options(veingine_editor_viewport_test PRIVATE -Wall -Wextra -Wpedantic)
        set_target_properties(veingine_editor_viewport_test PROPERTIES CXX_EXTENSIONS OFF)
        add_test(NAME veingine_editor_viewport_test COMMAND veingine_editor_viewport_test
            "${CMAKE_CURRENT_SOURCE_DIR}/assets"
            "${CMAKE_CURRENT_SOURCE_DIR}/themes/adwaita-dark.theme"
            "${CMAKE_CURRENT_SOURCE_DIR}/themes/adwaita-light.theme")
        set_tests_properties(veingine_editor_viewport_test PROPERTIES TIMEOUT 20)
        add_test(NAME veingine_editor_smoke COMMAND veingine_editor --smoke)
        add_test(NAME veingine_editor_smoke_light COMMAND veingine_editor --smoke --theme adwaita-light.theme --size 1024 640)
        add_test(NAME veingine_editor_smoke_contrast COMMAND veingine_editor --smoke --theme high-contrast.theme)
        set_tests_properties(veingine_editor_smoke veingine_editor_smoke_light veingine_editor_smoke_contrast PROPERTIES TIMEOUT 20)
    endif()
endif()
