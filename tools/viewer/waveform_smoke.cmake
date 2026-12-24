# Real user-provided recording only. The native PCM fixture encodes those existing samples.
string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef nonce)
set(root "${TEST_ROOT}/waveform-${nonce}")
file(MAKE_DIRECTORY "${root}/ui" "${root}/audio")
file(COPY_FILE "${FIXTURE}/DejaVuSans.ttf" "${root}/DejaVuSans.ttf")
file(COPY_FILE "${FIXTURE}/ui/menu_backdrop.tex" "${root}/ui/menu_backdrop.tex")
file(COPY_FILE "${FIXTURE}/audio/wav/stone_crumbled_1.wav" "${root}/audio/stone.wav")
execute_process(COMMAND "${MODEL_TEST}" "${root}/audio/stone.wav" "${root}/audio/stone.pcm" RESULT_VARIABLE status)
if(NOT status STREQUAL "0")
    message(FATAL_ERROR "Real recording native conversion/measurement test failed: ${status}")
endif()
file(WRITE "${root}/manifest.txt" "DejaVuSans.ttf\nui/menu_backdrop.tex\naudio/stone.wav\naudio/stone.pcm\n")
execute_process(COMMAND "${PACK_TOOL}" pack "${root}" "${root}/manifest.txt" "${root}/recordings.vngpck" RESULT_VARIABLE status)
if(NOT status STREQUAL "0")
    message(FATAL_ERROR "Real recording fixture packaging failed: ${status}")
endif()
foreach(ext IN ITEMS wav pcm)
    execute_process(COMMAND "${VIEWER}" --pack "${root}/recordings.vngpck" --font-key DejaVuSans.ttf
        --smoke-key "audio/stone.${ext}" --switch-key ui/menu_backdrop.tex --capture "${TEST_ROOT}/viewer-waveform-${ext}.bmp"
        RESULT_VARIABLE status OUTPUT_VARIABLE output)
    message(STATUS "${output}")
    # Independently measured fixture: 112186 frames, 32000 Hz, mono, peak 12959/32768.
    string(REGEX MATCH "Viewer resident asset payload bytes: ([0-9]+)" resident "${output}")
    set(payload_bytes "${CMAKE_MATCH_1}")
    if(NOT status STREQUAL "0" OR NOT output MATCHES "3\\.506 s.*32000 Hz.*1 ch.*peak 0\\.3955" OR NOT resident OR payload_bytes GREATER 131072)
        message(FATAL_ERROR "Real recording GUI ${ext} metadata/preview failed: ${status}")
    endif()
endforeach()
file(REMOVE_RECURSE "${root}") # only test-created unique directory
