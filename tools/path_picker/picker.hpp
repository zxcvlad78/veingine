#pragma once
#include "directory.hpp"
#include "../common/ui_widgets.hpp"
namespace veingine::tools::path_picker {
enum class Mode:uint8_t {existing_file,existing_directory,file_path,new_directory};
inline constexpr uint32_t row_capacity=24;
struct Picker {
    widgets::Surface surface{};
    ecs::EcsEntity body{},directory{},go{},up{},list{},list_bar{},rows[row_capacity]{},previous{},next{},name{},choose{},cancel{},status{},summary{};
    char directory_text[path_capacity]{},name_text[name_capacity]{},message[160]{},summary_text[96]{},labels[row_capacity][name_capacity+24]{};
    Listing listing{};DirectoryScan scan{};
    uint32_t selected=UINT32_MAX,limit{};
    uint64_t row_binds{};
    Mode mode{};
    bool active{},dirty{},focus_list{},discard_scan{},queued{},keyboard_selection{};
    char pending_directory[path_capacity]{};
    // The target belongs to the host ECS and must remain live until picker is closed. Selection only updates text.
    ecs::EcsEntity target{};
};
bool picker_create(Picker &,const widgets::Surface &,ecs::EcsEntity parent,int order,uint32_t max_entries);
// Open modal from current layout; initial path is taken from target TextField.
bool picker_open(Picker &,ecs::EcsEntity target,Mode);
// Poll worker even while hidden. Call before layout, then after layout for row window and focus.
bool picker_sync(Picker &);
bool picker_layout(Picker &);
// Caller has routed input once through ui_tree_interact; pass its authoritative result.
bool picker_input(Picker &,const ui::UiInput &,const ui::UiTreeRoute &);
void picker_destroy(Picker &);
}
