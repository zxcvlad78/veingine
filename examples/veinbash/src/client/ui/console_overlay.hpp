#pragma once
#include <SDL3/SDL_events.h>
#include "veingine/ui/context.hpp"
namespace veingine::examples::veinbash::client {
struct Client;
struct ConsoleOverlay;
bool console_overlay_create(Client &);
bool console_overlay_validate_key(Client &);
void console_overlay_destroy(Client &);
bool console_overlay_open(const Client &);
bool console_overlay_blocks_pointer(const Client &);
void console_overlay_frame_record(Client &,uint64_t start_ns,uint64_t finish_ns);
bool console_overlay_event(Client &,const SDL_Event &); // true consumes event
bool console_overlay_prepare_draw(Client &,ui::UiInput *);
bool console_overlay_draw(Client &); // emits into already-open HUD frame
bool console_overlay_save_smoke(Client &);
bool console_overlay_smoke(Client &,const char *capture_path,bool debug_capture=false);
}
