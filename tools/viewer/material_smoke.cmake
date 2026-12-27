string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef nonce)
set(root "${TEST_ROOT}/material-${nonce}")
file(MAKE_DIRECTORY "${root}")
file(COPY "${FONT}" DESTINATION "${root}")
execute_process(COMMAND "${MATERIAL_FIXTURE}" "${root}" RESULT_VARIABLE made)
if(NOT made STREQUAL "0")
    message(FATAL_ERROR "VMAT fixture authoring failed: ${made}")
endif()
file(WRITE "${root}/manifest.txt" "DejaVuSans.ttf\ncolor.tex\nplain.tex\nsurface.tex\nnormal.tex\ncolor.texa\nsurface.texa\nnormal.texa\nsample.vmat\nunknown.vmat\nmissing.vmat\nterrain.vmat\n")
execute_process(COMMAND "${PACK_TOOL}" pack "${root}" "${root}/manifest.txt" "${root}/material.vngpck" RESULT_VARIABLE packed)
if(NOT packed STREQUAL "0")
    message(FATAL_ERROR "VMAT fixture packaging failed: ${packed}")
endif()
execute_process(COMMAND "${VIEWER}" --pack "${root}/material.vngpck" --font-key DejaVuSans.ttf
    --material-kind-srgb project_color --smoke-key sample.vmat --switch-key plain.tex
    --material-invalid-key unknown.vmat --material-missing-key missing.vmat
    --capture "${TEST_ROOT}/viewer-material.bmp" RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
message(STATUS "${output}\n${errors}")
if(NOT status STREQUAL "0" OR NOT output MATCHES "VMAT Viewer: typed failure, cancelled pending leases, exact recovered preview" OR
   NOT output MATCHES "Viewer orbit: framebuffer changed" OR NOT output MATCHES "PBR sphere")
    message(FATAL_ERROR "VMAT native Viewer smoke failed: ${status}")
endif()
execute_process(COMMAND "${VIEWER}" --pack "${root}/material.vngpck" --font-key DejaVuSans.ttf
    --smoke-key terrain.vmat --switch-key plain.tex --capture "${TEST_ROOT}/viewer-terrain-material.bmp"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
message(STATUS "${output}\n${errors}")
if(NOT status STREQUAL "0" OR NOT output MATCHES "Terrain patch" OR NOT output MATCHES "Viewer orbit: framebuffer changed")
    message(FATAL_ERROR "VMAT native terrain Viewer smoke failed: ${status}")
endif()
file(REMOVE_RECURSE "${root}")
