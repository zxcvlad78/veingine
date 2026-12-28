#pragma once
#include "ui_widgets.hpp"
#include <math.h>
#include <float.h>
namespace veingine::tools::widgets {
// Tool adapters use engine-owned VirtualList/ScrollPosition and the published
// row binding. No mirrored scroll offset or pointer capture state.
template<class S> bool virtual_list(S &s,EcsEntity list,uint32_t count,float height){return add(s,list,s.ids.virtual_list,VirtualList{count,height,0,1});}
// Viewer and file picker share the same authored tool chrome. The wrapper
// caps its height to the row pool; the sibling rail never scrolls itself.
// The core Scrollbar uses only the list's existing ScrollPosition.
template<class S> bool virtual_scroller(S &s,EcsEntity parent,int order,uint32_t count,uint32_t pool,float height,EcsEntity *list,EcsEntity *rail){
    if(pool<2||!isfinite(height)||height<=0)return false;
    const double limit=double(pool-1)*height;if(limit>FLT_MAX)return false;
    EcsEntity row{};Node wrapper{};wrapper.flex_grow=1;wrapper.min_height=px(0);wrapper.max_height=px(float(limit));wrapper.column_gap=px(6);
    Node content{};content.flex_grow=1;content.min_height=px(0);content.min_width=px(0);content.flex_direction=FlexDirection::Column;
    content.overflow_x=Overflow::Clip;content.overflow_y=Overflow::Scroll;
    Node bar{};bar.width=px(14);bar.flex_shrink=0;
    const ScrollbarStyle skin{s.colors.canvas,s.colors.accent,s.colors.hover,s.colors.selected,s.colors.panel,s.colors.normal,s.colors.border,s.colors.accent,1};
    return spawn(s,parent,order,wrapper,&row)&&spawn(s,row,0,content,list)&&virtual_list(s,*list,count,height)&&
        spawn(s,row,1,bar,rail)&&add(s,*rail,s.ids.scrollbar,Scrollbar{*list,UI_VERTICAL,18,height})&&add(s,*rail,s.ids.scrollbar_style,skin);
}
template<class S> bool virtual_row(S &s,EcsEntity row){return add(s,row,s.ids.virtual_row,VirtualRow{})&&add(s,row,s.ids.focus,FocusTarget{});}
template<class S> bool virtual_dataset(S &s,EcsEntity list,uint32_t count){
    const auto *old=get<VirtualList>(s,list,s.ids.virtual_list);if(!old||old->revision==UINT64_MAX)return false;
    auto next=*old;next.item_count=count;++next.revision;
    return set(s,list,s.ids.virtual_list,next)&&set(s,list,s.ids.scroll,ScrollPosition{});
}
template<class S> const VirtualRow *virtual_binding(const S &s,EcsEntity list,EcsEntity row){
    const auto *model=get<VirtualList>(s,list,s.ids.virtual_list);const auto *b=get<VirtualRow>(s,row,s.ids.virtual_row);
    return model&&b&&b->owner==list&&b->revision==model->revision&&b->item<model->item_count?b:nullptr;
}
template<class S> bool virtual_page(S &s,EcsEntity list,int direction){
    const auto *computed=get<ComputedNode>(s,list,s.ids.computed);const auto *old=get<ScrollPosition>(s,list,s.ids.scroll);
    if(!computed||!old)return false;
    // Page uses an integral stride so returning to the start is exact.
    const auto *model=get<VirtualList>(s,list,s.ids.virtual_list);if(!model)return false;
    const float stride=model->row_height+model->row_gap;
    const float rows=fmaxf(1,floorf(computed->content.height/stride));
    ScrollPosition next=*old;next.y=fminf(computed->max_scroll.y,fmaxf(0,old->y+direction*rows*stride));
    return set(s,list,s.ids.scroll,next);
}
struct VirtualRange {uint32_t count{},first=UINT32_MAX,last{};};
template<class S,size_t N> VirtualRange virtual_range(const S &s,EcsEntity list,const EcsEntity (&rows)[N]){
    VirtualRange result{};for(auto row:rows)if(const auto *b=virtual_binding(s,list,row)){
        ++result.count;if(b->item<result.first)result.first=b->item;if(b->item>result.last)result.last=b->item;
    }
    return result;
}
template<class S,size_t N> EcsEntity virtual_item_row(const S &s,EcsEntity list,const EcsEntity (&rows)[N],uint32_t item){
    for(auto row:rows)if(const auto *b=virtual_binding(s,list,row);b&&b->item==item)return row;
    return {};
}
}
