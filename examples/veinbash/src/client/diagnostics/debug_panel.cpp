#include "client/diagnostics/debug_panel.hpp"
#include "client/app/state.hpp"
#include "client/ui/overlay_tree.hpp"
#include <stdio.h>
#include <stdlib.h>
namespace veingine::examples::veinbash::client {
namespace {
constexpr size_t metric_value_capacity=192;
// Both buffers contain a terminator. Include ": " and the final NUL.
constexpr size_t metric_line_capacity=sizeof(DebugSettings{}.labels[0])+metric_value_capacity+1;
struct FrameSample {
    uint64_t start{},interval{},cpu_draw{};
    r3::RenderStats color{},shadow{};
    ui::UiStats ui{};
    bool valid{};
};
}
struct DebugPanel {
    DebugSettings settings{};
    ecs::EcsWorld *world{};
    ui::UiComponents ids{};
    ecs::EcsEntity root{},close{},rows[DEBUG_METRIC_COUNT]{};
    char text[DEBUG_METRIC_COUNT][metric_line_capacity]{};
    FrameSample sample{};
    ui::UiColor normal{},highlight{};
    uint64_t refreshed{};
};
namespace {
const ui::Popup *popup(const DebugPanel &p){
    return static_cast<const ui::Popup *>(ecs::ecs_get_const(p.world,p.root,p.ids.popup));
}
bool put_text(DebugPanel &p,DebugMetric metric){
    auto *text=static_cast<ui::Text *>(ecs::ecs_get(p.world,p.rows[metric],p.ids.text));
    if(!text)return false;
    *text={p.text[metric],strlen(p.text[metric])};return true;
}
}
DebugPanel *debug_panel_create(const DebugSettings &s,ecs::EcsWorld *w,const ui::UiComponents &ids,
                              const ui::UiFont *font,ui::UiColor panel,ui::UiColor text,ui::UiColor accent){
    if(!s.enabled||!w||!font)return nullptr;
    auto *p=static_cast<DebugPanel *>(calloc(1,sizeof(DebugPanel)));if(!p)return nullptr;
    p->settings=s;p->world=w;p->ids=ids;p->normal=accent;p->highlight=text;
    ui::Node root{};
    root.position_type=ui::PositionType::Absolute;
    root.width=ui::percent(float(s.width_percent));root.max_width=ui::px(float(s.max_width));
    root.height=ui::px(float(s.row_height*(DEBUG_METRIC_COUNT+2)+s.gap*(DEBUG_METRIC_COUNT+1)+2*s.padding));
    root.top=root.right=ui::px(float(s.margin));root.flex_direction=ui::FlexDirection::Column;
    root.padding=ui::all(ui::px(float(s.padding)));root.row_gap=ui::px(float(s.gap));
    root.overflow_x=root.overflow_y=ui::Overflow::Clip;
    ui::Node row{};row.height=ui::px(float(s.row_height));row.flex_shrink=0;row.overflow_x=ui::Overflow::Clip;
    ecs::EcsEntity title{};
    bool ok=overlay_node(w,ids,root,{},1,&p->root)&&overlay_add(w,p->root,ids.popup,ui::Popup{false,false,false,true})&&
       overlay_add(w,p->root,ids.background,ui::BackgroundColor{panel})&&overlay_node(w,ids,row,p->root,0,&title)&&
       overlay_label(w,ids,title,font,float(s.font_size),p->settings.title,accent);
    for(uint32_t i=0;ok&&i<DEBUG_METRIC_COUNT;++i)
        ok=overlay_node(w,ids,row,p->root,int32_t(i+1),&p->rows[i])&&
           overlay_label(w,ids,p->rows[i],font,float(s.font_size),p->text[i],text);
    row.border=ui::all(ui::px(float(s.border_width)));
    ok=ok&&overlay_node(w,ids,row,p->root,int32_t(DEBUG_METRIC_COUNT+1),&p->close)&&
        overlay_add(w,p->close,ids.border,ui::BorderColor{accent})&&
        overlay_add(w,p->close,ids.background,ui::BackgroundColor{panel})&&
        overlay_add(w,p->close,ids.interaction,ui::Interaction{})&&
        overlay_label(w,ids,p->close,font,float(s.font_size),p->settings.close,accent);
    if(ok){auto *layout=static_cast<ui::TextLayout *>(ecs::ecs_get(w,p->close,ids.text_layout));
        if(!layout)ok=false;else layout->align=ui::TextAlign::Center;
    }
    if(!ok){free(p);return nullptr;}
    return p;
}
void debug_panel_destroy(DebugPanel *p){free(p);} // overlay owns ECS tree/world
bool debug_panel_visible(const DebugPanel *p){return p&&popup(*p)&&popup(*p)->open;}
bool debug_panel_switch(DebugPanel *p,ui::UiTree *tree,ui::UiRect viewport){
    if(!p||!tree)return false;
    if(debug_panel_visible(p))return ui::ui_tree_popup_close(tree,p->root)==ui::TREE_OK;
    p->refreshed=0;
    return ui::ui_tree_popup_open(tree,p->root)==ui::TREE_OK&&ui::ui_tree_layout(tree,p->world,p->ids,viewport)==ui::TREE_OK;
}
bool debug_panel_interact(DebugPanel *p,ui::UiTree *tree,bool *closed){
    if(!closed)return false;
    *closed=false;if(!debug_panel_visible(p))return true;
    const auto *state=static_cast<const ui::Interaction *>(ecs::ecs_get_const(p->world,p->close,p->ids.interaction));
    auto *color=static_cast<ui::TextColor *>(ecs::ecs_get(p->world,p->close,p->ids.text_color));
    if(!state||!color)return false;
    color->color=state->hovered?p->highlight:p->normal;
    if(state->clicked){
        *closed=ui::ui_tree_popup_close(tree,p->root)==ui::TREE_OK;
        return *closed;
    }
    return true;
}
bool debug_panel_close_rect(const DebugPanel *p,ui::UiRect *out){
    if(!p||!out)return false;
    const auto *node=static_cast<const ui::ComputedNode *>(ecs::ecs_get_const(p->world,p->close,p->ids.computed));
    if(!node||!node->visible)return false;
    *out=node->rect;return true;
}
void debug_panel_record(DebugPanel *p,const Client &c,uint64_t start,uint64_t finish){
    if(!p||finish<start)return;
    auto &s=p->sample;
    const uint64_t previous=s.start;
    s.start=start;s.interval=previous&&start>previous?start-previous:0;s.cpu_draw=finish-start;
    // Pure counter reads of the successful previous draw; no GL query or GPU wait.
    s.color=r3::render_stats(c.render);s.shadow=r3::shadow_stats(c.shadow);s.ui=ui::ui_stats(c.hud);s.valid=true;
}
bool debug_panel_refresh(DebugPanel *p,const Client &c,uint64_t now){
    if(!debug_panel_visible(p))return true;
    if(p->refreshed&&now>=p->refreshed&&now-p->refreshed<uint64_t(p->settings.refresh_ms)*1000000ULL)return true;
    p->refreshed=now;const auto &s=p->sample;const auto &cfg=p->settings;
    auto write=[&](DebugMetric m,const char *value){
        // Format outside the panel: label and unavailable strings may also reside in it.
        char line[sizeof(p->text[m])]{};
        snprintf(line,sizeof(line),"%s: %s",cfg.labels[m],value);
        memcpy(p->text[m],line,sizeof(line));
    };
    char value[metric_value_capacity]{};
    if(s.valid&&s.interval){snprintf(value,sizeof(value),"%.1f FPS | %.2f ms",1e9/double(s.interval),s.interval/1e6);write(DEBUG_FRAME,value);}
    else write(DEBUG_FRAME,cfg.unavailable);
    if(s.valid){
        snprintf(value,sizeof(value),"%.2f ms (submission, not GPU)",s.cpu_draw/1e6);write(DEBUG_CPU,value);
        snprintf(value,sizeof(value),"%u draws | %llu triangles",s.color.draw_calls,(unsigned long long)s.color.triangles);write(DEBUG_COLOR,value);
        snprintf(value,sizeof(value),"%u draws | %llu triangles",s.shadow.draw_calls,(unsigned long long)s.shadow.triangles);write(DEBUG_SHADOW,value);
        snprintf(value,sizeof(value),"%u batches | %u vertices",s.ui.commands,s.ui.vertices);write(DEBUG_UI,value);
    }else {const DebugMetric metrics[]{DEBUG_CPU,DEBUG_COLOR,DEBUG_SHADOW,DEBUG_UI};for(auto m:metrics)write(m,cfg.unavailable);}
    snprintf(value,sizeof(value),"tick %llu | %.1f Hz",(unsigned long long)c.match->tick,1e9/double(c.match->step_ns));write(DEBUG_SIM,value);
    const auto authority=ecs::ecs_stats(c.match->world.ecs),presentation=ecs::ecs_stats(c.present.ecs);
    snprintf(value,sizeof(value),"%u / %u entities | %.1f / %.1f KiB",authority.entities,presentation.entities,
        authority.allocated_bytes/1024.,presentation.allocated_bytes/1024.);write(DEBUG_ECS,value);
    const auto asset_counts=assets::asset_stats(c.assets.server);
    snprintf(value,sizeof(value),"%u ready | %u pending | %.1f MiB (peak %.1f) | %.0f KiB meta",asset_counts.ready,asset_counts.pending,
        asset_counts.payload_bytes/1048576.,asset_counts.payload_peak/1048576.,asset_counts.metadata_bytes/1024.);write(DEBUG_ASSETS,value);
    snprintf(value,sizeof(value),"%u workers + caller",jobs::job_worker_count(&c.match->jobs));write(DEBUG_JOBS,value);
    write(DEBUG_NETWORK,cfg.local_match);write(DEBUG_GPU,cfg.unavailable);
    for(uint32_t i=0;i<DEBUG_METRIC_COUNT;++i)if(!put_text(*p,DebugMetric(i)))return false;
    return true;
}
bool debug_panel_has_samples(const DebugPanel *p){
    return p&&p->sample.valid&&p->sample.interval&&p->sample.color.draw_calls&&p->sample.ui.commands&&p->refreshed;
}
}
