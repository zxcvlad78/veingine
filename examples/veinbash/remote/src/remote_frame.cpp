#include "remote_frame.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash::server::detail {
namespace {
template<class T>bool reserve(T **rows,uint32_t &capacity,uint32_t needed,uint32_t limit){
    if(needed>limit)return false;
    if(needed<=capacity)return true;
    uint32_t n=capacity?capacity:1;
    while(n<needed)n=n>limit/2?limit:n*2;
    if(size_t(n)>SIZE_MAX/sizeof(T))return false;
    auto *next=static_cast<T *>(realloc(*rows,size_t(n)*sizeof(T)));
    if(!next)return false;
    *rows=next;capacity=n;return true;
}
}
bool frame_copy_projection(RemoteFrame &frame,const Projection *source,size_t *copied){
    if(!copied)return false;
    *copied=0;
    auto &dst=frame.view;
    if(!source){
        dst.count=dst.deposit_count=dst.equipment.count=0;
        dst.content_signature=dst.tick=dst.ordinal=dst.processed_order=0;dst.fog={};dst.environment={};
        return true;
    }
    const auto &src=*source;
    // The same accepted ordinal is immutable; only replay/status may have
    // changed. Reusing an already sampled slot avoids per-render row copies.
    if(dst.ordinal&&dst.ordinal==src.ordinal&&dst.content_signature==src.content_signature)return true;
    if(!src.ordinal||!projection_limits_valid(src.limits)||src.fog.bytes>fog_wire_limit||
       !reserve(&dst.current,dst.entity_capacity,src.count,src.limits.entity_rows)||
       !reserve(&dst.deposits,frame.deposit_capacity,src.deposit_count,projection_deposit_limit)||
       !reserve(&dst.equipment.rows,dst.equipment.capacity,src.equipment.count,projection_equipment_rows_limit(src.limits))||
       !reserve(&dst.fog_wire,frame.fog_capacity,uint32_t(src.fog.bytes),uint32_t(fog_wire_limit)))return false;
    const size_t actors=size_t(src.count)*sizeof(ProjectedEntity),deposits=size_t(src.deposit_count)*sizeof(ProjectedDeposit);
    const size_t gear=size_t(src.equipment.count)*sizeof(VisualEquipmentRow);
    if((actors&&!src.current)||(deposits&&!src.deposits)||(gear&&!src.equipment.rows)||(src.fog.bytes&&!src.fog_wire)||
       actors>SIZE_MAX-deposits||actors+deposits>SIZE_MAX-gear||actors+deposits+gear>SIZE_MAX-src.fog.bytes)return false;
    if(actors)memcpy(dst.current,src.current,actors);
    if(deposits)memcpy(dst.deposits,src.deposits,deposits);
    if(gear)memcpy(dst.equipment.rows,src.equipment.rows,gear);
    if(src.fog.bytes)memcpy(dst.fog_wire,src.fog_wire,src.fog.bytes);
    dst.count=src.count;dst.deposit_count=src.deposit_count;dst.equipment.count=src.equipment.count;
    dst.content_signature=src.content_signature;dst.tick=src.tick;dst.ordinal=src.ordinal;
    dst.processed_order=src.processed_order;dst.fog=src.fog;dst.environment=src.environment;dst.limits=src.limits;
    *copied=actors+deposits+gear+src.fog.bytes;
    return true;
}
void frame_destroy(RemoteFrame &frame){projection_destroy(&frame.view);frame={};}
size_t frame_reserved(const RemoteFrame &f){
    const size_t parts[]{size_t(f.view.entity_capacity)*sizeof(ProjectedEntity),
        size_t(f.deposit_capacity)*sizeof(ProjectedDeposit),size_t(f.view.equipment.capacity)*sizeof(VisualEquipmentRow),f.fog_capacity};
    size_t bytes{};
    for(const auto part:parts)bytes=part>SIZE_MAX-bytes?SIZE_MAX:bytes+part;
    return bytes;
}
}
