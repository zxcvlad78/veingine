file(GLOB_RECURSE sources
    "${SOURCE_ROOT}/modules/*.cpp" "${SOURCE_ROOT}/modules/*.hpp"
    "${SOURCE_ROOT}/tests/*.cpp" "${SOURCE_ROOT}/tests/*.hpp"
    "${SOURCE_ROOT}/examples/*.cpp" "${SOURCE_ROOT}/examples/*.hpp"
    "${SOURCE_ROOT}/editor/*.cpp" "${SOURCE_ROOT}/editor/*.hpp")
if(NOT sources)
    message(FATAL_ERROR "No engine sources found")
endif()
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
