#pragma once
#include "veingine/ui/tree.hpp"
#include "veingine/assets/pack.hpp"
#include "package_job.hpp"
namespace veingine::tools::viewer {
struct View;
struct AtlasPanel {
    ecs::EcsEntity body{},texture{},attach{},pick{},previous{},next{},play{},reverse{},loop{},seek{},speed{},speed_label{},metadata{},message{},active{};
    char key[package_path_capacity]{},meta_text[128]{},message_text[128]{},active_text[package_path_capacity+16]{},play_text[12]{"Play"},rate_text[16]{"Forward"},loop_text[16]{"Loop"},speed_text[32]{};
    bool shown{},picking{};
};
bool atlas_panel_create(View &,ecs::EcsEntity parent,int order);
bool atlas_panel_sync(View &);
bool atlas_panel_input(View &,const ui::UiInput &);
// Route an explicit pick to the atlas without changing the browser selection.
bool atlas_panel_choose(View &,const assets::PackEntry &);
} // namespace veingine::tools::viewer
