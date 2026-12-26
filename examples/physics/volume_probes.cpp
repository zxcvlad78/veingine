#include "volume_probes.hpp"
#include "../benchmark_util.hpp"
#include "veingine/ecs/component.hpp"
#include <stdio.h>
#include <stdlib.h>
namespace veingine::examples {
namespace p=veingine::physics;
namespace e=veingine::ecs;
namespace s=veingine::scene;
namespace {
void print_samples(const char *label,uint32_t measured,uint32_t roots,uint64_t *samples){
    qsort(samples,measured,sizeof(uint64_t),compare_samples<uint64_t>);
    printf("%s: queries=%u roots_per_query=%u p50_us=%.2f p95_us=%.2f\n",label,measured,roots,
        double(samples[percentile_index(measured,50)])/1000,double(samples[percentile_index(measured,95)])/1000);
}
bool local_queries(p::PhysicsWorld *w,e::EcsWorld *ecs,const s::SceneComponents &scene,const e::EcsEntity *targets,uint32_t local_count,float radius,uint64_t *samples){
    for(uint32_t i=0;i<local_count;++i){
        const auto ent=targets[i];const auto *t=static_cast<const s::Transform *>(e::ecs_get_const(ecs,ent,scene.local));
        if(!t)return false;
        // A small sphere entirely above the floor, genuinely within its
        // selected dynamic sphere. Exclude neither target nor other roots.
        const p::OverlapQuery3D q{{p::Shape3D::sphere,{radius*.25f,0,0},0},{t->translation,{0,0,0,1}},1,1};
        p::PhysicsVolumeHit3D hit{};uint32_t count{};uint64_t start{};
        if(!monotonic_ns(&start)||p::physics_query_overlap(w,q,&hit,1,&count).status!=p::PhysicsStatus::ok||
           !elapsed_ns(start,&samples[i])||count!=1||hit.entity!=ent||hit.sensor)return false;
    }
    if(local_count)print_samples("Local volumes",local_count,1,samples);
    return true;
}
bool broad_queries(p::PhysicsWorld *w,const e::EcsEntity *targets,uint32_t repeats,uint32_t bodies,float radius,float extent,uint64_t *samples){
    if(!repeats)return true;
    auto *hits=static_cast<p::PhysicsVolumeHit3D *>(calloc(bodies,sizeof(p::PhysicsVolumeHit3D)));if(!hits)return false;
    // Real broad query above floor, all dynamic sphere centers inside.
    const p::OverlapQuery3D q{{p::Shape3D::box,{extent,radius*.5f,extent},radius*.05f},{{0,radius,0},{0,0,0,1}},1,1};
    bool ok=true;
    for(uint32_t i=0;i<repeats&&ok;++i){
        uint32_t count{};uint64_t start{};
        ok=monotonic_ns(&start)&&p::physics_query_overlap(w,q,hits,bodies,&count).status==p::PhysicsStatus::ok&&
            elapsed_ns(start,&samples[i])&&count==bodies;
        for(uint32_t k=0;k<count&&ok;++k)ok=hits[k].entity==targets[k]&&!hits[k].sensor;
    }
    if(ok)print_samples("Broad volumes",repeats,bodies,samples);
    free(hits);return ok;
}
}
bool verify_volume_probes(p::PhysicsWorld *w,e::EcsWorld *ecs,const s::SceneComponents &scene,const e::EcsEntity *targets,
                          uint32_t local_count,uint32_t broad_repeats,uint32_t bodies,float radius,float extent,uint64_t *samples){
    return local_queries(w,ecs,scene,targets,local_count,radius,samples)&&broad_queries(w,targets,broad_repeats,bodies,radius,extent,samples);
}
}
