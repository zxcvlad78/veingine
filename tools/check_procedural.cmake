file(GLOB_RECURSE sources
    "${SOURCE_ROOT}/src/*.cpp" "${SOURCE_ROOT}/src/*.hpp"
    "${SOURCE_ROOT}/tests/*.cpp" "${SOURCE_ROOT}/tests/*.hpp"
    "${SOURCE_ROOT}/engine/*.cpp" "${SOURCE_ROOT}/engine/*.hpp")
foreach(path IN LISTS sources)
    file(READ "${path}" code)
    if(code MATCHES "(^|[^A-Za-z0-9_])std::" OR
       code MATCHES "#[ \t]*include[ \t]*<(vector|string|map|unordered_map|set|unordered_set|memory|filesystem|algorithm|iostream|fstream|sstream|span|tuple|queue|deque|list|stack|array|functional|utility|optional|variant|any)>" OR
       code MATCHES "(^|\n)[ \t]*class[ \t]+[A-Za-z_]" OR
       code MATCHES "(^|\n)[ \t]*(private|protected|public):" OR
       code MATCHES "(^|\n)[ \t]*virtual[ \t]")
        message(FATAL_ERROR "Procedural source rule violated: ${path}")
    endif()
endforeach()
message(STATUS "Own C++ source: no explicit STL, class definitions, access sections or virtual methods")
