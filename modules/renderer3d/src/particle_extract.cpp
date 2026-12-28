#include "veingine/renderer3d/particle.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include <string.h>
namespace veingine::renderer3d {
namespace {
template<class T>const T *column(const ecs::EcsBatch &batch,ecs::EcsComponent id){
    size_t stride{};const auto *p=ecs::ecs_batch_column_const(&batch,id,&stride);
    return stride==sizeof(T)?static_cast<const T*>(p):nullptr;
}
}
bool particle_extract_sprites(ecs::EcsWorld *world,const particles::Components &ids,ParticleSprite *out,
                              uint32_t capacity,uint32_t *count){
    if(!count)return false;
    *count=0;
    if((capacity&&!out)||!particles::components_valid(world,ids))return false;
    ecs::EcsComponent types[]{ids.motion,ids.lifetime,ids.visual};
    algorithm::heap_sort(types,3,[](auto x,auto y){return x<y;});
    ecs::EcsQuery q{};ecs::EcsBatch batch{};
    auto status=ecs::ecs_query_begin(world,{types,3},{},&q);if(status!=ecs::ECS_OK)return false;
    uint32_t n=0;
    while((status=ecs::ecs_query_next(&q,&batch))==ecs::ECS_OK){
        const auto *motion=column<particles::Motion>(batch,ids.motion);
        const auto *life=column<particles::Lifetime>(batch,ids.lifetime);
        const auto *visual=column<particles::Visual>(batch,ids.visual);
        if(!motion||!life||!visual)return false;
        for(uint32_t i=0;i<batch.count;++i){
            if(!life[i].remaining_ns)continue;
            if(life[i].remaining_ns>life[i].total_ns||!particles::visual_valid(visual[i])||n==capacity)return false;
            const auto &v=visual[i];
            const auto &position=motion[i].position;
            ParticleSprite sprite{{position.x,position.y,position.z},v.width,v.height,v.rotation,{},{}};
            memcpy(sprite.uv,v.uv,sizeof(sprite.uv));memcpy(sprite.color,v.color,sizeof(sprite.color));
            sprite.color[3]=particles::opacity(v,life[i]);
            if(!particle_sprite_valid(sprite))return false;
            out[n++]=sprite;
        }
    }
    if(status!=ecs::ECS_END)return false;
    *count=n;return true;
}
}
