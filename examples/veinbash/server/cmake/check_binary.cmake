# Validate the actual executable's transitive dynamic dependencies, in addition
# to the configure-time check of static project targets.
file(GET_RUNTIME_DEPENDENCIES EXECUTABLES "${server}"
    RESOLVED_DEPENDENCIES_VAR dependencies UNRESOLVED_DEPENDENCIES_VAR missing)
if(missing)
    message(FATAL_ERROR "Unresolved dedicated server dependencies: ${missing}")
endif()
foreach(path IN LISTS dependencies)
    get_filename_component(name "${path}" NAME)
    string(TOLOWER "${name}" name)
    if(name MATCHES "^lib(sdl[23]|gl[.]|glx|egl[.]|gles|opengl|vulkan|openal|pulse|asound|wayland|x11|glfw)")
        message(FATAL_ERROR "Unexpected presentation dependency: ${name}")
    endif()
endforeach()
message(STATUS "Dedicated executable dependencies: ${dependencies}")
