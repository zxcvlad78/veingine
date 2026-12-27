include(CMakePackageConfigHelpers)

# A relocatable package requires relative destinations below the install prefix.
foreach(dir IN ITEMS CMAKE_INSTALL_INCLUDEDIR CMAKE_INSTALL_LIBDIR CMAKE_INSTALL_DOCDIR)
    if(IS_ABSOLUTE "${${dir}}" OR "${${dir}}" MATCHES "(^|/)\\.\\.(/|$)")
        message(FATAL_ERROR "Veingine SDK: ${dir} must be relative to the install prefix")
    endif()
endforeach()

# Read the enabled module aliases, not a second hand-maintained feature list.
file(GLOB module_paths LIST_DIRECTORIES true "${CMAKE_CURRENT_SOURCE_DIR}/modules/*")
set(veingine_sdk_targets veingine)
set(veingine_sdk_modules)
foreach(path IN LISTS module_paths)
    get_filename_component(name "${path}" NAME)
    if(TARGET veingine::${name})
        get_target_property(target veingine::${name} ALIASED_TARGET)
        set_target_properties("${target}" PROPERTIES EXPORT_NAME "${name}")
        list(APPEND veingine_sdk_targets "${target}")
        list(APPEND veingine_sdk_modules "${name}")
        install(DIRECTORY "${path}/include/" DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
            COMPONENT VeingineSDK)
    endif()
endforeach()
install(TARGETS ${veingine_sdk_targets} EXPORT VeingineTargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT VeingineSDK
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT VeingineSDK
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}" COMPONENT VeingineSDK)
set(veingine_sdk_cmake_dir "${CMAKE_INSTALL_LIBDIR}/cmake/Veingine")
if(VEINGINE_PHYSICS AND VEINGINE_PHYSICS_JOLT)
    get_directory_property(veingine_sdk_jolt_version DIRECTORY modules/physics DEFINITION Jolt_VERSION)
endif()
configure_package_config_file(cmake/VeingineConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/VeingineConfig.cmake"
    INSTALL_DESTINATION "${veingine_sdk_cmake_dir}")
write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/VeingineConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}" COMPATIBILITY ExactVersion)
install(EXPORT VeingineTargets NAMESPACE veingine::
    DESTINATION "${veingine_sdk_cmake_dir}" COMPONENT VeingineSDK)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/VeingineConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/VeingineConfigVersion.cmake"
    cmake/VeingineLuaJITTarget.cmake
    DESTINATION "${veingine_sdk_cmake_dir}" COMPONENT VeingineSDK)
if(VEINGINE_RENDER OR VEINGINE_AUDIO)
    install(FILES cmake/VeingineSDL3Target.cmake DESTINATION "${veingine_sdk_cmake_dir}" COMPONENT VeingineSDK)
endif()
if(VEINGINE_PHYSICS AND VEINGINE_PHYSICS_BULLET)
    install(FILES cmake/VeingineBulletTarget.cmake DESTINATION "${veingine_sdk_cmake_dir}" COMPONENT VeingineSDK)
endif()
install(FILES LICENSE DESTINATION "${CMAKE_INSTALL_DOCDIR}" COMPONENT VeingineSDK)

if(VEINGINE_TESTS AND NOT CMAKE_CROSSCOMPILING)
    configure_file(cmake/TestSDKConsumer.cmake.in "${CMAKE_CURRENT_BINARY_DIR}/TestSDKConsumer.cmake" @ONLY)
    add_test(NAME veingine_sdk_consumer_test COMMAND "${CMAKE_COMMAND}"
        "-DCONFIG=$<CONFIG>" -P "${CMAKE_CURRENT_BINARY_DIR}/TestSDKConsumer.cmake")
    set_tests_properties(veingine_sdk_consumer_test PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE)
endif()
