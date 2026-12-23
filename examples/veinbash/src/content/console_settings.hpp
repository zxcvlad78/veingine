#pragma once
#include <stdint.h>
namespace veingine::examples::veinbash {
struct ConsoleCommandAsset {char key[64],help[160],source[192];};
struct ConsoleSettings {
    const ConsoleCommandAsset *custom{};
    uint32_t custom_count{};
    char input[32],title[64],hint[128],prompt[24];
    float panel_alpha;
    bool enabled,local_eval;
    uint32_t line_bytes,history_entries,scrollback_rows,commands,fields;
    uint32_t lua_memory_kib,lua_source_bytes,lua_instructions,lua_references;
    uint32_t height_percent,padding,gap,row_height,input_height,font_size,field_padding,field_border;
};
}
