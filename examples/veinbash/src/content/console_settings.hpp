#pragma once
#include <stdint.h>
#include "content/debug_settings.hpp"
namespace veingine::examples::veinbash {
struct ConsoleCommandAsset {char key[64],help[160],source[192],schema_path[192]{};};
struct ConsoleSettings {
    DebugSettings debug;
    const ConsoleCommandAsset *custom{};
    uint32_t custom_count{};
    char input[32],title[64],hint[128],prompt[24];
    float panel_alpha;
    bool enabled,local_eval;
    uint32_t line_bytes,history_entries,scrollback_rows,commands,fields;
    uint32_t lua_memory_kib,lua_source_bytes,lua_instructions,lua_references,schema_source_bytes;
    uint32_t height_percent,padding,gap,row_height,input_height,font_size,field_padding,field_border;
    uint32_t edit_history_records{},edit_history_bytes{}; // optional local line-edit undo, not command history
};
}
