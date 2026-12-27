# Link the actual LuaJIT 5.1 API, never a generic Lua library. The installed
# SDK and standalone script module share the same relocatable target name.
function(veingine_find_luajit)
    if(TARGET LuaJIT::VeingineDependency)
        return()
    endif()
    set(includes "")
    # An explicit install root or pair of cached paths takes precedence over
    # a distro pkg-config installation. Otherwise use its complete metadata.
    if(NOT LuaJIT_ROOT AND NOT LuaJIT_INCLUDE_DIR AND NOT LuaJIT_LIBRARY)
        find_package(PkgConfig QUIET)
        if(PkgConfig_FOUND)
            pkg_check_modules(VEIN_LUAJIT QUIET IMPORTED_TARGET GLOBAL luajit)
        endif()
    endif()
    if(TARGET PkgConfig::VEIN_LUAJIT AND
       NOT LuaJIT_ROOT AND NOT LuaJIT_INCLUDE_DIR AND NOT LuaJIT_LIBRARY)
        set(dependencies PkgConfig::VEIN_LUAJIT)
    else()
        find_path(LuaJIT_INCLUDE_DIR NAMES luajit.h
            HINTS ${LuaJIT_ROOT}
            PATH_SUFFIXES include/luajit-2.1 include/luajit-2.0 include luajit-2.1 luajit-2.0)
        find_library(LuaJIT_LIBRARY NAMES luajit-5.1 luajit lua51
            HINTS ${LuaJIT_ROOT} PATH_SUFFIXES lib lib64)
        if(NOT LuaJIT_INCLUDE_DIR OR NOT LuaJIT_LIBRARY)
            return()
        endif()
        set(includes "${LuaJIT_INCLUDE_DIR}")
        set(dependencies "${LuaJIT_LIBRARY}")
        if(UNIX)
            # Required by native static LuaJIT on POSIX; harmless with the
            # shared library. CMAKE_DL_LIBS is platform/toolchain-provided.
            list(APPEND dependencies m ${CMAKE_DL_LIBS})
        endif()
    endif()

    # Build/link, never execute a target binary during discovery. Recheck
    # on every configure so a changed SDK or incompatible explicit library
    # cannot reuse a stale successful probe.
    if(CMAKE_CXX_COMPILER_LOADED)
        set(probe_extension cpp)
    elseif(CMAKE_C_COMPILER_LOADED)
        set(probe_extension c)
    else()
        return()
    endif()
    set(CMAKE_TRY_COMPILE_TARGET_TYPE EXECUTABLE)
    try_compile(compatible SOURCE_FROM_CONTENT "veingine_luajit_probe.${probe_extension}" [=[
#ifdef __cplusplus
extern "C" {
#endif
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
#include <luajit.h>
#ifdef __cplusplus
}
#endif
#if LUA_VERSION_NUM != 501 || !defined(LUAJIT_VERSION_NUM)
#error Veingine requires LuaJIT with the Lua 5.1 API
#endif
static int probe(lua_State *state) {
    (void)lua_gettop(state);
    return 0;
}
int main(void) {
    lua_State *state=luaL_newstate();
    if(!state)return 1;
    luaL_openlibs(state);
    const char code[]="return 1";
    int status=luaL_loadbufferx(state,code,sizeof(code)-1,"probe","t");
    if(!status)status=lua_cpcall(state,probe,0);
    int jit=luaJIT_setmode(state,0,LUAJIT_MODE_ENGINE|LUAJIT_MODE_ON);
    lua_close(state);
    return status!=0||!jit;
}
]=] NO_CACHE
        CMAKE_FLAGS "-DINCLUDE_DIRECTORIES:STRING=${includes}"
        LINK_LIBRARIES ${dependencies}
        OUTPUT_VARIABLE probe_output)
    if(NOT compatible)
        # Keep the actual linker/compiler diagnostic available at configure
        # time without publishing a target that cannot satisfy the API.
        message(STATUS "Veingine LuaJIT API probe failed:\n${probe_output}")
        return()
    endif()
    add_library(LuaJIT::VeingineDependency INTERFACE IMPORTED GLOBAL)
    if(includes)
        target_include_directories(LuaJIT::VeingineDependency SYSTEM INTERFACE "${includes}")
    endif()
    target_link_libraries(LuaJIT::VeingineDependency INTERFACE ${dependencies})
endfunction()
