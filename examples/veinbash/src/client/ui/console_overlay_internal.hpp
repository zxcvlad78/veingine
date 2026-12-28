#pragma once
#include "client/ui/console_model.hpp"
#include "client/diagnostics/debug_panel.hpp"
#include "veingine/ui/tree.hpp"
#include "veingine/ecs/component.hpp"
#include <SDL3/SDL.h>
namespace veingine::examples::veinbash::client {
struct ConsoleOverlay {
    ConsoleSettings settings{};
    ConsoleModel *model{};
    DebugPanel *debug{};
    bool debug_requested{},debug_pointer{};
    ecs::EcsWorld *world{};
    ui::UiTree *tree{};
    ui::UiComponents ids{};
    ui::UiTextHistory *edit_history{}; // local line editing only
    ecs::EcsEntity popup{},field{},list{},rail{},*rows{};
    SDL_Scancode toggle{};
    ui::UiInput input{};
    int width{},height{};
    bool suppress_toggle_text{};
};
namespace console_detail {
template<typename T>T *get(ConsoleOverlay &o,ecs::EcsEntity e,ecs::EcsComponent id){
    return static_cast<T *>(ecs::ecs_get(o.world,e,id));
}
}
}
