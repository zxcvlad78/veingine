#pragma once
#include "veingine/ui/tree.hpp"
#include "package_job.hpp"
namespace veingine::tools::viewer {
struct View;
struct SkinnedPanel {
    ecs::EcsEntity body{},rig{},attach{},previous{},next{},play{},message{},clip_label{},active_label{};
    char key[package_path_capacity]{},message_text[128]{},clip_text[100]{},active_text[160]{},play_text[12]{"Play"};
    bool shown{};
};
bool skinned_panel_create(View &,ecs::EcsEntity parent,int order);
bool skinned_panel_sync(View &);
bool skinned_panel_input(View &);
}
