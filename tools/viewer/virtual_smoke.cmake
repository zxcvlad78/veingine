# Large real package dataset: metadata-only tiny fixtures plus actual font/texture.
# No game assets fabricated; count demonstrates package browser virtualization.
string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef nonce)
set(root "${TEST_ROOT}/virtual-list-${nonce}")
file(MAKE_DIRECTORY "${root}/ui" "${root}/meta")
file(COPY_FILE "${FIXTURE}/DejaVuSans.ttf" "${root}/DejaVuSans.ttf")
file(COPY_FILE "${FIXTURE}/ui/menu_backdrop.tex" "${root}/ui/menu_backdrop.tex")
set(keys "DejaVuSans.ttf\nui/menu_backdrop.tex\n")
foreach(i RANGE 1 4096)
    file(WRITE "${root}/meta/row-${i}.txt" "fixture ${i}\n")
    string(APPEND keys "meta/row-${i}.txt\n")
endforeach()
file(WRITE "${root}/manifest.txt" "${keys}")
execute_process(COMMAND "${PACK_TOOL}" pack "${root}" "${root}/manifest.txt" "${root}/large.vngpck" RESULT_VARIABLE status)
if(NOT status STREQUAL "0")
    message(FATAL_ERROR "Real package dataset fixture failed: ${status}")
endif()
execute_process(COMMAND "${VIEWER}" --pack "${root}/large.vngpck" --font-key DejaVuSans.ttf
    --smoke-key ui/menu_backdrop.tex --capture "${TEST_ROOT}/viewer-virtual-list.bmp" --list-capture "${TEST_ROOT}/viewer-virtual-unfiltered.bmp" RESULT_VARIABLE status OUTPUT_VARIABLE output)
message(STATUS "${output}")
if(NOT status STREQUAL "0" OR NOT output MATCHES "Browser VirtualList: 4098 logical entries, 64 pooled rows" OR
    NOT output MATCHES "Browser idle: 0 row rebinds / 3 layouts" OR NOT output MATCHES "Browser scrollbar: SDL thumb drag to end and Home, no row selection PASS")
    message(FATAL_ERROR "Virtual browser package smoke failed: ${status}")
endif()
file(REMOVE_RECURSE "${root}") # only test-created unique directory
