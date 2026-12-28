#include "tree_internal.hpp"
#include <float.h>
#include <math.h>
namespace veingine::ui::tree_detail {
namespace {
double pitch(const VirtualList &l){return double(l.row_height)+l.row_gap;}
uint64_t rows(const VirtualList &l){return (uint64_t(l.item_count)+l.columns-1)/l.columns;}
double extent(const VirtualList &l){return l.item_count?double(rows(l))*pitch(l)-l.row_gap:0;}
bool rebinding(const UiTree *t,const Record &r){
    return r.virtual_row&&(r.virtual_row->item!=r.virtual_item||r.virtual_row->revision!=r.virtual_revision||
           !same(r.virtual_row->owner,t->records[r.parent].entity));
}
uint32_t rebound_ancestor(UiTree *t,uint32_t n){
    for(;n!=none;n=t->records[n].parent)if(rebinding(t,t->records[n]))return n;
    return none;
}
uint32_t rebound_ancestor(UiTree *t,ecs::EcsEntity entity){
    return rebound_ancestor(t,entity.generation?record_index(t,entity):none);
}
}
bool virtual_list_valid(const VirtualList &l){
    if(!l.revision||!l.columns||!isfinite(l.column_gap)||l.column_gap<0||!isfinite(l.row_height)||l.row_height<=0||!isfinite(l.row_gap)||l.row_gap<0)return false;
    const double total=extent(l);
    if(!isfinite(total)||total>FLT_MAX)return false;
    // ScrollPosition is binary32; reject extents whose ULP exceeds a whole
    // item pitch, so every logical item remains addressable by scrolling.
    return !total||double(nextafterf(float(total),INFINITY))-float(total)<=pitch(l);
}
TreeStatus virtual_list_layout(UiTree *t,Record &r){
    const auto &l=*r.virtual_list;
    auto &c=r.computed;const auto box=c.content;
    const double stride=pitch(l),max=fmax(0,extent(l)-box.height);
    const double y=fmin(max,fmax(0,r.scroll->y));
    c.max_scroll={0,float(max)};c.scroll={0,float(y)};
    uint32_t first=0,last=0;double width=0;
    if(l.item_count&&box.height>0&&box.width>0){
        const auto row_count=rows(l);
        uint64_t first_row=uint64_t(fmin(double(row_count),floor(y/stride)));
        if(first_row<row_count&&double(first_row)*stride+l.row_height<=y)++first_row;
        const uint64_t last_row=uint64_t(fmin(double(row_count),ceil((y+box.height)/stride)));
        first=uint32_t(first_row*l.columns>l.item_count?l.item_count:first_row*l.columns);
        last=uint32_t(last_row*l.columns>l.item_count?l.item_count:last_row*l.columns);
        if(last<first)last=first;
        width=(double(box.width)-double(l.columns-1)*l.column_gap)/l.columns;
        if(!isfinite(width)||width<=0)return TREE_INVALID;
    }
    uint32_t item=first;
    for(uint32_t n=r.first;n!=none;n=t->records[n].next){
        auto &child=t->records[n];
        if(child.node->display!=Display::None&&item<last){
            child.virtual_item=item;
            child.virtual_revision=l.revision;
            child.assigned={float(double(box.x)+double(item%l.columns)*(width+l.column_gap)),
                            float(double(box.y)+double(item/l.columns)*stride-y),float(width),l.row_height};
            if(!detail::rect_valid(child.assigned))return TREE_INVALID;
            ++item;
        }else child.virtual_revision=l.revision;
    }
    return item==last?TREE_OK:TREE_LIMIT;
}
bool virtual_list_seek(UiTree *t,Record &row,uint32_t item){
    auto &owner=t->records[row.parent];const auto &l=*owner.virtual_list;
    if(item>=l.item_count)return false;
    const auto &box=owner.computed.content;const double stride=pitch(l),top=double(item/l.columns)*stride,bottom=top+l.row_height;
    double y=owner.computed.scroll.y;
    if(top<y)y=top;
    else if(bottom>y+box.height)y=bottom-box.height;
    owner.scroll->y=float(fmin(owner.computed.max_scroll.y,fmax(0,y)));
    t->pending_virtual_list=owner.entity;t->pending_virtual_item=item;t->pending_virtual_revision=l.revision;
    t->valid=false;return true;
}
void publish_virtual_bindings(UiTree *t){
    const auto capture=rebound_ancestor(t,t->active),focused=rebound_ancestor(t,t->focused);
    if(capture!=none||rebound_ancestor(t,t->scrollbar_drag.target)!=none)cancel_capture(t);
    else if(rebound_ancestor(t,t->drag.view.target.entity)!=none)t->drag.view.target={};
    if(focused!=none){
        const auto &r=t->records[focused];
        // Direct row focus follows the same logical item if it remains in
        // view; arbitrary descendants have no cross-row identity mapping.
        const bool direct=same(r.entity,t->focused);
        tree_detail::set_focus(t,{});
        if(!t->pending_virtual_list.generation&&direct&&rebound_ancestor(t,r.parent)==none&&
           r.virtual_row->revision==r.virtual_revision&&same(r.virtual_row->owner,t->records[r.parent].entity)&&r.virtual_row->item!=none){
            const auto &list=t->records[r.parent];
            for(uint32_t n=list.first;n!=none;n=t->records[n].next)
                if(t->records[n].virtual_item==r.virtual_row->item){tree_detail::set_focus(t,t->records[n].entity);break;}
        }
    }
    if(t->pending_virtual_list.generation){
        const auto list=record_index(t,t->pending_virtual_list);
        if(list!=none&&t->records[list].virtual_list&&rebound_ancestor(t,list)==none&&
           t->records[list].virtual_list->revision==t->pending_virtual_revision){
            tree_detail::set_focus(t,{});
            for(uint32_t n=t->records[list].first;n!=none;n=t->records[n].next)
                if(t->records[n].virtual_item==t->pending_virtual_item){tree_detail::set_focus(t,t->records[n].entity);break;}
        }
        t->pending_virtual_list={};
    }
    for(uint32_t i=0;i<t->count;++i){
        auto &r=t->records[i];
        if(r.virtual_list&&r.computed.laid_out)*r.scroll={0,r.computed.scroll.y};
        if(r.virtual_row){
            const bool changed=rebinding(t,r);
            *r.virtual_row={r.virtual_item,r.virtual_revision,t->records[r.parent].entity,changed};
        }
    }
}
}
