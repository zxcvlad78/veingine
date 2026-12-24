# Actual authored VSKM/VRIG v2 pairs. Roadwarden and Salvager share joint count,
# but their native ordered inverse bind layout identity differs.
string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef nonce)
set(root "${TEST_ROOT}/skinned-${nonce}")
file(MAKE_DIRECTORY "${root}")
file(WRITE "${root}/manifest.txt" "DejaVuSans.ttf\nui/menu_backdrop.tex\nmodels/roadwarden_rigged.skmesh\nmodels/roadwarden_rigged.rig\nmodels/salvager_rigged.rig\nmodels/ash_wolf.skmesh\nmodels/ash_wolf.rig\n")
execute_process(COMMAND "${PACK_TOOL}" pack "${FIXTURE}" "${root}/manifest.txt" "${root}/skins.vngpck" RESULT_VARIABLE status)
if(NOT status STREQUAL "0")
    message(FATAL_ERROR "Real skin pair packaging failed: ${status}")
endif()
execute_process(COMMAND "${VIEWER}" --pack "${root}/skins.vngpck" --font-key DejaVuSans.ttf
    --smoke-key models/roadwarden_rigged.skmesh --rig-key models/roadwarden_rigged.rig --wrong-rig-key models/salvager_rigged.rig
    --switch-key ui/menu_backdrop.tex --capture "${TEST_ROOT}/viewer-skinned-roadwarden.bmp" RESULT_VARIABLE status OUTPUT_VARIABLE output)
message(STATUS "${output}")
if(NOT status STREQUAL "0" OR NOT output MATCHES "incompatible canonical bind layout refused" OR
    NOT output MATCHES "previous exact rig preserved" OR NOT output MATCHES "20 joints, 7 clips, selected clip 2, 32 frames at 32 Hz; actual framebuffer changed")
    message(FATAL_ERROR "Roadwarden actual rig match/mismatch/animation smoke failed: ${status}")
endif()
execute_process(COMMAND "${VIEWER}" --pack "${root}/skins.vngpck" --font-key DejaVuSans.ttf
    --smoke-key models/ash_wolf.skmesh --rig-key models/ash_wolf.rig --capture "${TEST_ROOT}/viewer-skinned-wolf.bmp" RESULT_VARIABLE status OUTPUT_VARIABLE output)
message(STATUS "${output}")
if(NOT status STREQUAL "0" OR NOT output MATCHES "27 joints, 3 clips, selected clip 2, 32 frames at 32 Hz; actual framebuffer changed")
    message(FATAL_ERROR "Ash Wolf actual nonhuman animation smoke failed: ${status}")
endif()
file(REMOVE_RECURSE "${root}") # only test-created unique directory
