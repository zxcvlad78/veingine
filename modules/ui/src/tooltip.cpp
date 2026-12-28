#include "tree_internal.hpp"
#include <math.h>

namespace veingine::ui {
namespace {
bool eligible(const Record &r,UiPoint point) {
    return r.tooltip&&r.computed.visible&&r.computed.laid_out&&(!r.disabled||r.tooltip->show_disabled)&&
           detail::contains(detail::intersection(r.computed.rect,r.computed.clip),point);
}
}
namespace tree_detail {
void tooltip_reset(UiTree *t) {
    t->tooltip_source={};t->tooltip_since=t->tooltip_last=0;t->tooltip_visible=false;
}
void tooltip_update(UiTree *t,uint32_t candidate,const UiInput &input) {
    if(candidate==none){tooltip_reset(t);return;}
    const auto &r=t->records[candidate];
    if(!same(t->tooltip_source,r.entity)||input.time_ns<t->tooltip_last){
        tooltip_reset(t);t->tooltip_source=r.entity;t->tooltip_since=input.time_ns;
    }
    t->tooltip_last=input.time_ns;t->tooltip_pointer=input.mouse;
    t->tooltip_visible=input.time_ns-t->tooltip_since>=r.tooltip->delay_ns;
}
void tooltip_layout(UiTree *t) {
    if(!t->tooltip_source.generation)return;
    const auto n=record_index(t,t->tooltip_source);
    if(n==none||!eligible(t->records[n],t->tooltip_pointer)){tooltip_reset(t);return;}
    // Recycled virtual row or ancestor invalidates the logical hovered source.
    for(uint32_t p=n;p!=none;p=t->records[p].parent)
        if(t->records[p].virtual_row&&t->records[p].virtual_row->changed){tooltip_reset(t);return;}
    // A changed layout may place another hint/blocker above the old source.
    // Scan front-to-back only if a tooltip is pending (no second input owner).
    for(uint32_t i=t->count;i>0;--i){
        const auto index=t->paint[i-1];const auto &r=t->records[index];
        if(!r.computed.visible||!r.computed.laid_out)continue;
        if(r.popup&&r.popup->open){tooltip_reset(t);return;}
        if((r.interaction||r.tooltip)&&detail::contains(detail::intersection(r.computed.rect,r.computed.clip),t->tooltip_pointer)){
            if(index!=n)tooltip_reset(t);
            return;
        }
    }
    tooltip_reset(t);
}
bool tooltip_draw(const UiTree *t,UiContext *ctx) {
    if(!t->tooltip_visible||!t->tooltip_source.generation)return true;
    const auto n=record_index(t,t->tooltip_source);
    if(n==none)return true;
    const auto &r=t->records[n];const auto &hint=*r.tooltip;
    const auto &style=ctx->config.style;const auto viewport=t->viewport;
    float scale{};
    if(!text_scale(&hint.font,&scale))return false;
    const double inset=double(style.padding)+style.border_width;
    const double panel_limit=hint.max_width>0?fmin(double(viewport.width),hint.max_width):viewport.width;
    const float max_width=float(fmax(0.,panel_limit-2*inset));
    const float max_height=float(fmax(0.,double(viewport.height)-2*inset));
    detail::WrapBudget budget{};
    if(!detail::wrap_budget(*hint.font.font,scale,max_width,max_height,&budget))return false;
    if(!budget.lines)return true; // no complete readable line
    detail::WrappedMetrics measured{};
    if(!detail::wrapped_lines(*hint.font.font,hint.text.bytes,hint.text.length,budget.width,budget.lines,&measured))return false;
    const double w=double(measured.width)*scale+2*inset,h=double(measured.lines)*budget.line_height+2*inset;
    if(!isfinite(w)||!isfinite(h)||w<=0||h<=0)return false;
    const float width=float(fmin(w,panel_limit)),height=float(fmin(h,viewport.height));
    const auto anchor=detail::intersection(r.computed.rect,r.computed.clip);
    const double right=double(viewport.x)+viewport.width,bottom=double(viewport.y)+viewport.height;
    const double below=double(anchor.y)+anchor.height+style.spacing,above=double(anchor.y)-style.spacing-height;
    const double y=below+height<=bottom?below:above>=viewport.y?above:below;
    const UiRect rect{float(fmax(viewport.x,fmin(anchor.x,right-width))),
                      float(fmax(viewport.y,fmin(y,bottom-height))),width,height};
    if(!ui_push_clip(ctx,viewport))return false;
    bool ok=ui_fill(ctx,rect,style.panel)&&ui_border(ctx,rect,style.border_width,style.border);
    const float px=float(fmin(inset,width*.5)),py=float(fmin(inset,height*.5));
    const UiRect content{rect.x+px,rect.y+py,width-2*px,height-2*py};
    if(ok&&content.width>0&&content.height>0){
        if(ui_push_clip(ctx,content)){
            // The common one-line hint already has its exact measured prefix.
            // Avoid a second wrap traversal; multi-line hints reuse the same budget.
            ok=measured.lines==1?ui_text_scaled(ctx,*hint.font.font,{content.x,content.y},hint.text.bytes,
                                               measured.first_bytes,style.text,scale):
                detail::draw_wrapped_lines(ctx,*hint.font.font,content,hint.text.bytes,hint.text.length,style.text,scale,budget);
            ok=ui_pop_clip(ctx)&&ok;
        }else ok=false;
    }
    return ui_pop_clip(ctx)&&ok;
}
}
ecs::EcsEntity ui_tree_tooltip(const UiTree *t) {
    return tree_detail::current(t)&&t->tooltip_visible?t->tooltip_source:ecs::EcsEntity{};
}
}
