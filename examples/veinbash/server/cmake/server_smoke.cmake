# This isolated fixture physically excludes every mesh, texture, audio and
# presentation configuration. The actual authored simulation files are copied
# unchanged; no fabricated test scenario or render bypass is involved.
set(authority_assets "${work}/headless-smoke-assets")
file(MAKE_DIRECTORY "${authority_assets}")
foreach(name IN ITEMS session_catalog.lua veinbash.lua match.lua economy.lua environment.lua)
    configure_file("${assets}/${name}" "${authority_assets}/${name}" COPYONLY)
endforeach()
set(common --assets "${authority_assets}" --catalog session_catalog.lua)
execute_process(COMMAND "${server}" ${common} --map reach_of_the_fallen --ticks 12
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 15)
if(NOT status EQUAL 0 OR NOT output MATCHES "HEADLESS_READY.*transport=disabled" OR
   NOT output MATCHES "HEADLESS_STOPPED tick=12 ")
    message(FATAL_ERROR "Dedicated authored match: ${status}\n${output}\n${error}")
endif()
execute_process(COMMAND "${server}" ${common} --map no_such_map --ticks 1
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 15)
if(NOT status EQUAL 1 OR output MATCHES "HEADLESS_READY")
    message(FATAL_ERROR "Invalid session unexpectedly ready: ${status} ${output} ${error}")
endif()
execute_process(COMMAND "${server}" ${common} --map reach_of_the_fallen --ticks -1
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 15)
if(NOT status EQUAL 2 OR output MATCHES "HEADLESS_READY")
    message(FATAL_ERROR "Malformed tick limit accepted: ${status} ${output} ${error}")
endif()
foreach(extra IN ITEMS "--loopback-port;0" "--seat;covenant" "--loopback-port;65536;--seat;covenant")
    execute_process(COMMAND "${server}" ${common} --map reach_of_the_fallen --ticks 1 ${extra}
        RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 15)
    if(NOT status EQUAL 2 OR output MATCHES "HEADLESS_READY")
        message(FATAL_ERROR "Malformed loopback options accepted: ${status} ${output} ${error}")
    endif()
endforeach()
execute_process(COMMAND "${server}" ${common} --map reach_of_the_fallen --ticks 1 --loopback-port 0 --seat covenant --seat covenant
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 15)
if(NOT status EQUAL 1 OR output MATCHES "HEADLESS_READY")
    message(FATAL_ERROR "Duplicate authority seat accepted: ${status} ${output} ${error}")
endif()
message(STATUS "Actual server fixed ticks, invalid map, malformed options and duplicate seat passed")

foreach(seed IN ITEMS 0 4294967295)
    execute_process(COMMAND "${server}" ${common} --map reach_of_the_fallen_procedural --map-seed ${seed} --ticks 2
        RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 15)
    if(NOT status EQUAL 0 OR NOT output MATCHES "generation=1 seed=${seed} authority=" OR NOT output MATCHES "HEADLESS_STOPPED tick=2")
        message(FATAL_ERROR "Generated CLI seed rejected: ${status} ${output} ${error}")
    endif()
endforeach()
execute_process(COMMAND "${server}" ${common} --map reach_of_the_fallen --map-seed 0 --ticks 1
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 15)
if(NOT status EQUAL 1 OR output MATCHES "HEADLESS_READY")
    message(FATAL_ERROR "Authored override unexpectedly accepted: ${status} ${output} ${error}")
endif()
foreach(extra IN ITEMS "--map-seed;-1" "--map-seed;4294967296" "--map-seed;0;--map-seed;1")
    execute_process(COMMAND "${server}" ${common} --map reach_of_the_fallen_procedural --ticks 1 ${extra}
        RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 15)
    if(NOT status EQUAL 2 OR output MATCHES "HEADLESS_READY")
        message(FATAL_ERROR "Malformed seed override accepted: ${status} ${output} ${error}")
    endif()
endforeach()
