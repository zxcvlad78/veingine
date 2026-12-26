#pragma once
#include "veingine/physics/components.hpp"
#include "veingine/physics/result.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/component.hpp"
namespace veingine::physics::detail {
template<class T>const T *read_column(const ecs::EcsBatch &b,ecs::EcsComponent id){
    size_t stride{};const auto *v=static_cast<const T *>(ecs::ecs_batch_column_const(&b,id,&stride));
    return stride==sizeof(T)?v:nullptr;
}
template<class T>T *write_column(const ecs::EcsBatch &b,ecs::EcsComponent id){
    size_t stride{};auto *v=static_cast<T *>(ecs::ecs_batch_column(&b,id,&stride));
    return stride==sizeof(T)?v:nullptr;
}
template<class Load> struct DenseLoadBatch {const ecs::EcsEntity *entities{};Load *values{};uint32_t count{};};
template<class Load> PhysicsResult load_pool(ecs::EcsWorld *w,ecs::EcsComponent id,DenseLoadBatch<Load> *out){
    ecs::EcsQuery q{};ecs::EcsBatch b{};
    if(ecs::ecs_query_begin(w,{&id,1},{},&q)!=ecs::ECS_OK)return {PhysicsStatus::invalid,{}};
    const auto status=ecs::ecs_query_next(&q,&b);
    if(status==ecs::ECS_END){*out={};return {};}
    if(status!=ecs::ECS_OK)return {PhysicsStatus::invalid,{}};
    auto *values=write_column<Load>(b,id);if(!values)return {PhysicsStatus::invalid,{}};
    ecs::EcsBatch end{};if(ecs::ecs_query_next(&q,&end)!=ecs::ECS_END)return {PhysicsStatus::invalid,{}};
    *out={b.entities,values,b.count};return {};
}
template<class Load> void consume_loads(const DenseLoadBatch<Load> &b){
    for(uint32_t i=0;i<b.count;++i)b.values[i]={};
}
struct TagBatch {const ecs::EcsEntity *entities{};uint32_t count{};};
inline PhysicsResult required_tag_pool(ecs::EcsWorld *world,ecs::EcsComponent tag,ecs::EcsComponent required,bool supported,TagBatch *out){
    ecs::EcsQuery q{};ecs::EcsBatch b{};
    if(ecs::ecs_query_begin(world,{&tag,1},{},&q)!=ecs::ECS_OK)return {PhysicsStatus::invalid,{}};
    const auto status=ecs::ecs_query_next(&q,&b);
    if(status==ecs::ECS_END){*out={};return {};}
    if(status!=ecs::ECS_OK||!b.count)return {PhysicsStatus::invalid,{}};
    if(!supported)return {PhysicsStatus::unsupported,b.entities[0]};
    for(uint32_t i=0;i<b.count;++i)if(!ecs::ecs_has(world,b.entities[i],required))return {PhysicsStatus::invalid_body,b.entities[i]};
    ecs::EcsBatch end{};if(ecs::ecs_query_next(&q,&end)!=ecs::ECS_END)return {PhysicsStatus::invalid,{}};
    *out={b.entities,b.count};return {};
}
inline PhysicsResult sensor_preflight(ecs::EcsWorld *world,ecs::EcsComponent sensor,ecs::EcsComponent body,bool supported,uint32_t *count){
    TagBatch tags{};const auto result=required_tag_pool(world,sensor,body,supported,&tags);*count=tags.count;return result;
}
inline PhysicsResult conflicting_pair(ecs::EcsWorld *w,ecs::EcsComponent a,ecs::EcsComponent b){
    const ecs::EcsComponent ids[]{a<b?a:b,a<b?b:a};
    ecs::EcsQuery q{};ecs::EcsBatch batch{};
    if(ecs::ecs_query_begin(w,{ids,2},{},&q)!=ecs::ECS_OK)return {PhysicsStatus::invalid,{}};
    const auto status=ecs::ecs_query_next(&q,&batch);
    if(status==ecs::ECS_END)return {};
    if(status!=ecs::ECS_OK||!batch.count)return {PhysicsStatus::invalid,{}};
    return {PhysicsStatus::conflicting_body,batch.entities[0]};
}
inline PhysicsResult conflicting_bodies(ecs::EcsWorld *w,const PhysicsComponents &ids){
    const ecs::EcsComponent pairs[][2]{{ids.body,ids.body2d},{ids.compound_child,ids.body2d},
        {ids.compound_child2d,ids.body},{ids.compound_child2d,ids.body2d},{ids.compound_child2d,ids.compound_child}};
    for(const auto &pair:pairs){const auto r=conflicting_pair(w,pair[0],pair[1]);if(r.status!=PhysicsStatus::ok)return r;}
    return {};
}
} // namespace veingine::physics::detail
