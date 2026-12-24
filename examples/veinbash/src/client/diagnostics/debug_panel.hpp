#pragma once
#include "content/debug_settings.hpp"
#include "veingine/ui/tree.hpp"
namespace veingine::examples::veinbash::client {
struct Client;
struct DebugPanel;
constexpr uint32_t debug_panel_nodes=DEBUG_METRIC_COUNT+3; // title, close, root, one row/metric
DebugPanel *debug_panel_create(const DebugSettings &,ecs::EcsWorld *,const ui::UiComponents &,
                              const ui::UiFont *,ui::UiColor panel,ui::UiColor text,ui::UiColor accent);
void debug_panel_destroy(DebugPanel *);
bool debug_panel_visible(const DebugPanel *);
bool debug_panel_switch(DebugPanel *,ui::UiTree *,ui::UiRect);
bool debug_panel_interact(DebugPanel *,ui::UiTree *,bool *closed);
bool debug_panel_close_rect(const DebugPanel *,ui::UiRect *);
void debug_panel_record(DebugPanel *,const Client &,uint64_t start_ns,uint64_t finish_ns);
bool debug_panel_refresh(DebugPanel *,const Client &,uint64_t now_ns);
bool debug_panel_has_samples(const DebugPanel *);
}
