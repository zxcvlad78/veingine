string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef nonce)
set(root "${TEST_ROOT}/atlas-${nonce}")
file(MAKE_DIRECTORY "${root}")
file(COPY "${FONT}" DESTINATION "${root}")
execute_process(COMMAND "${ATLAS_FIXTURE}" "${root}" RESULT_VARIABLE made)
if(NOT made STREQUAL "0")
    message(FATAL_ERROR "Atlas fixture authoring failed: ${made}")
endif()
file(WRITE "${root}/manifest.txt" "DejaVuSans.ttf\nanimation.vatl\natlas.tex\nplain.tex\nbroken.tex\nbroken.vatl\n")
execute_process(COMMAND "${PACK_TOOL}" pack "${root}" "${root}/manifest.txt" "${root}/atlas.vngpck" RESULT_VARIABLE packed)
if(NOT packed STREQUAL "0")
    message(FATAL_ERROR "Atlas fixture packing failed: ${packed}")
endif()
execute_process(COMMAND "${VIEWER}" --pack "${root}/atlas.vngpck" --font-key DejaVuSans.ttf
    --smoke-key animation.vatl --atlas-key atlas.tex --wrong-atlas-key broken.tex --bad-clip-key broken.vatl
    --switch-key plain.tex --capture "${TEST_ROOT}/viewer-atlas.bmp"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
message(STATUS "${output}\n${errors}")
if(NOT status STREQUAL "0" OR NOT output MATCHES "Atlas preview: malformed clip rejected" OR NOT output MATCHES "Atlas preview: exact UV and actual colored pixels" OR
   NOT output MATCHES "Atlas preview: reload and package remount release old leases" OR
   NOT output MATCHES "Browser idle: 0 row rebinds")
    message(FATAL_ERROR "Atlas preview real input/texture and remount smoke failed: ${status}")
endif()
file(REMOVE_RECURSE "${root}") # test-created unique directory only
