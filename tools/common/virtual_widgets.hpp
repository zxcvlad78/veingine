#pragma once
#include "ui_widgets.hpp"
#include <math.h>
namespace veingine::tools::widgets {
// Tool adapters use engine-owned VirtualList/ScrollPosition and the published
// row binding. No mirrored scroll offset or pointer capture state.
template<class S> bool virtual_list(S &s,EcsEntity list,uint32_t count,float height){return add(s,list,s.ids.virtual_list,VirtualList{count,height,0,1});}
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
