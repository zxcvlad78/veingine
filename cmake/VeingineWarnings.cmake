include_guard(GLOBAL)

# Keep compiler-specific diagnostics in one target-local build policy.
# MSVC-style frontends must not receive GNU warning switches, and unknown
# compilers keep their native defaults. CMAKE_COMPILE_WARNING_AS_ERROR is
# independent and remains controlled by the consumer's toolchain/config.
function(veingine_enable_warnings target)
    if(MSVC OR CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
        target_compile_options(${target} PRIVATE /W4)
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$")
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()
