#pragma once
#include "../benchmark_util.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/renderer3d/system.hpp"
#include <stdio.h>
#include <stdlib.h>

// Benchmark-only snapshots of actual ECS transforms and resident bounds.
// Not render scratch, not retained across draws or published into the ECS.
inline bool profile_visibility(veingine::ecs::EcsWorld *world,const veingine::scene::SceneComponents &scene,
    const veingine::renderer3d::RenderComponents &ids,const veingine::assets::AssetServer *server,
    veingine::assets::AssetTypeId mesh_type,const veingine::renderer3d::Matrix4 &vp,
    const veingine::ecs::EcsEntity *entities,uint32_t count,uint32_t expected,uint32_t frames,
    uint64_t *matrix_samples,uint64_t *cull_samples){
    namespace e=veingine::ecs;namespace s=veingine::scene;namespace r=veingine::renderer3d;
    namespace a=veingine::assets;namespace ex=veingine::examples;
    struct Probe {s::Matrix4 transform;const r::Bounds3D *bounds;};
    auto *probes=static_cast<Probe *>(malloc(size_t(count)*sizeof(Probe)));
    if(!probes)return false;
    bool ok=false;
    do{
        r::Frustum frustum{};if(!r::frustum_create(&frustum,vp.values))break;
        uint32_t i=0;
        for(;i<count;++i){
            const auto *state=static_cast<const s::GlobalTransform *>(e::ecs_get_const(world,entities[i],scene.global));
            const auto *render=static_cast<const r::MeshRenderer *>(e::ecs_get_const(world,entities[i],ids.mesh));
            if(!state||!render)break;
            const auto *mesh=static_cast<const r::Mesh3D *>(a::asset_get(server,render->mesh,mesh_type));
            if(!mesh||!mesh->has_bounds||render->has_bounds||render->material.generation)break;
            probes[i]={state->matrix,&mesh->bounds};
        }
        if(i!=count)break;
        constexpr uint32_t warmup=5;
        uint32_t frame=0;
        for(;frame<frames+warmup;++frame){
            uint64_t start{},matrix_ns{},cull_ns{};
            uint32_t valid=0,visible=0;
            if(!ex::monotonic_ns(&start))break;
            for(uint32_t n=0;n<count;++n)valid+=s::matrix_invertible(probes[n].transform);
            if(!ex::elapsed_ns(start,&matrix_ns)||!ex::monotonic_ns(&start))break;
            for(uint32_t n=0;n<count;++n)visible+=r::frustum_visible(frustum,*probes[n].bounds,probes[n].transform.values);
            if(!ex::elapsed_ns(start,&cull_ns)||valid!=count||visible!=expected)break;
            if(frame>=warmup){matrix_samples[frame-warmup]=matrix_ns;cull_samples[frame-warmup]=cull_ns;}
        }
        if(frame!=frames+warmup)break;
        qsort(matrix_samples,frames,sizeof(uint64_t),ex::compare_samples<uint64_t>);
        qsort(cull_samples,frames,sizeof(uint64_t),ex::compare_samples<uint64_t>);
        printf("CPU geometry profile actual=%u visible=%u probe_bytes=%zu matrix_p50_ms=%.3f matrix_p95_ms=%.3f cull_p50_ms=%.3f cull_p95_ms=%.3f\n",
            count,expected,size_t(count)*sizeof(Probe),
            double(matrix_samples[ex::percentile_index(frames,50)])/1e6,
            double(matrix_samples[ex::percentile_index(frames,95)])/1e6,
            double(cull_samples[ex::percentile_index(frames,50)])/1e6,
            double(cull_samples[ex::percentile_index(frames,95)])/1e6);
        ok=true;
    }while(false);
    free(probes);return ok;
}
