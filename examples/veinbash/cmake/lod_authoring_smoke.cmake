# Test-only authored opt-in; production visuals.lua remains unchanged.
# The same actual game flow renders loaded native meshes through the LOD pass.
if(NOT DEFINED client OR NOT DEFINED root OR NOT DEFINED work)
    message(FATAL_ERROR "client/root/work required")
endif()
set(fixture "${root}/__lod_authoring_smoke.lua")
if(EXISTS "${fixture}")
    message(FATAL_ERROR "Temporary LOD fixture already exists: ${fixture}")
endif()
file(READ "${root}/visuals.lua" original)
string(REPLACE "material=\"surface\",lods={" "material=\"surface\",lod_hysteresis=.2,lods={" opt_in "${original}")
if(opt_in STREQUAL original)
    message(FATAL_ERROR "No authored surface LOD bindings found")
endif()
file(MAKE_DIRECTORY "${work}/saves")
file(WRITE "${fixture}" "${opt_in}")
execute_process(COMMAND "${CMAKE_COMMAND}" -E env SDL_AUDIODRIVER=dummy "${client}"
    --assets "${root}" --visuals "__lod_authoring_smoke.lua" --smoke
    --save-dir "${work}/saves" --settings-path "${work}/settings"
    --capture "${work}/world.ppm"
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 170)
file(REMOVE "${fixture}")
file(WRITE "${work}/log.txt" "${output}\n${error}")
if(NOT result STREQUAL "0" OR NOT output MATCHES "Veinbash LOD authoring: [0-9]+ resolved shared sets, [1-9][0-9]* optional hysteresis policies, native AssetServer PASS")
    message(FATAL_ERROR "Authored native LOD smoke failed (${result}):\n${output}\n${error}")
endif()
message(STATUS "${output}")
