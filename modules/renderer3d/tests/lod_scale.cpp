#include "veingine/renderer3d/lod.hpp"
#include "veingine/renderer3d/asset.hpp"
#include "veingine/ecs/access.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/world.hpp"
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

namespace r=veingine::renderer3d;
namespace a=veingine::assets;
namespace e=veingine::ecs;
namespace s=veingine::scene;
static void check(bool valid,const char *label) {
    if (!valid) { fprintf(stderr,"LOD scale: %s\n",label); exit(1); }
}
static double now() {
    timespec t{};
    check(clock_gettime(CLOCK_MONOTONIC,&t)==0,"monotonic clock");
    return double(t.tv_sec)+double(t.tv_nsec)*1e-9;
}
// Real AssetServer typed handles with synthetic native mesh metadata only;
// no GPU resource creation or draw. This measures selection, not render FPS.
static a::AssetError decode(const a::AssetInput &in,a::AssetArena *arena,void *,void **out) {
    if (in.size!=sizeof(r::Mesh3D)) return {a::ASSET_DECODE,0};
    *out=a::asset_allocate(arena,in.size,alignof(r::Mesh3D));
    if (!*out) return {a::asset_allocation_status(arena),0};
    memcpy(*out,in.bytes,in.size);
    return {a::ASSET_OK,0};
}
static a::AssetHandle request(a::AssetServer *server,a::AssetTypeId type,const char *name,int triangles) {
    r::Mesh3D metadata{};
    metadata.vao=1; metadata.layout_valid=true; metadata.frames=1;
    metadata.vertex_count=triangles*3; metadata.has_bounds=true;
    metadata.bounds={{-2,0,-2},{2,8,2}};
    a::AssetHandle handle{};
    check(a::asset_request_memory(server,type,name,0,&metadata,sizeof(metadata),&handle)==a::ASSET_OK,
          "request synthetic metadata");
    const double deadline=now()+5;
    do {
        a::asset_pump(server,4);
        a::AssetInfo info{};
        check(a::asset_info(server,handle,&info)==a::ASSET_OK,"asset info");
        if (!info.pending) { check(info.state==a::ASSET_READY,"ready"); return handle; }
        usleep(1000);
    } while (now()<deadline);
    check(false,"asset timeout");
    return {};
}
int main() {
    constexpr uint32_t count=100000;
    auto *server=a::asset_server_create({nullptr,8,2,8,1,128,4096,65536,1024});
    a::AssetTypeId type{};
    check(server&&a::asset_register(server,{decode,nullptr,nullptr,nullptr,r::mesh_asset_type_tag()},&type)==a::ASSET_OK,
          "typed test metadata loader");
    const r::MeshLodLevel levels[]{{request(server,type,"high",6000),200},
                                 {request(server,type,"mid",1800),70},
                                 {request(server,type,"low",300),0}};
    const r::MeshLodSet set{levels,3,{{-2,0,-2},{2,8,2}}};
    check(r::lod_validate(server,type,set),"validated 3-level set");
    auto undersized=set; undersized.bounds.max[1]=7;
    check(!r::lod_validate(server,type,undersized),"reject insufficient common rigid bounds");
    size_t offsets[1]{};
    uint64_t triangles[3]{};
    r::PreparedLodSets prepared{};
    check(!r::lod_prepare(server,type,&set,1,offsets,triangles,2,&prepared) && !prepared.revision,
          "insufficient scratch never publishes a cache");
    auto wrong_type=type; ++wrong_type.index;
    check(!r::lod_prepare(server,wrong_type,&set,1,offsets,triangles,3,&prepared) && !prepared.revision,
          "reject wrong asset type");
    check(r::lod_prepare(server,type,&set,1,offsets,triangles,3,&prepared) &&
          offsets[0]==0 && triangles[0]==6000 && triangles[1]==1800 && triangles[2]==300,
          "prepare bounded triangle metadata");
    auto *world=e::ecs_create({count+1,16,16});
    s::SceneComponents scene{};
    r::RenderComponents ids{};
    e::EcsComponent lod{};
    check(world && s::scene_register(world,&scene)==e::ECS_OK &&
          r::render_register(world,scene,&ids)==e::ECS_OK && r::lod_register(world,ids,&lod)==e::ECS_OK,
          "ECS registration");
    e::EcsEntity camera{};
    check(e::ecs_spawn(world,{&ids.camera,1},&camera)==e::ECS_OK,"camera");
    const r::Camera3D c{1,16.f/9,.1f,1000};
    check(e::ecs_set(world,camera,ids.camera,&c)==e::ECS_OK,"camera data");
    auto *cg=static_cast<s::GlobalTransform *>(e::ecs_get(world,camera,scene.global));
    check(cg&&s::transform_matrix(s::Transform{},&cg->matrix),"camera matrix");
    auto *entities=static_cast<e::EcsEntity *>(malloc(size_t(count)*sizeof(e::EcsEntity)));
    check(entities&&e::ecs_spawn_many(world,{&lod,1},count,entities)==e::ECS_OK,"100k actual required mesh+LOD entities");
    free(entities);
    cg=static_cast<s::GlobalTransform *>(e::ecs_get(world,camera,scene.global));
    check(cg!=nullptr,"reborrow camera after structural spawn");
    // Populate already-computed world matrices through contiguous ECS batches;
    // hierarchy generation is intentionally outside this selection measurement.
    e::EcsQuery query{};
    check(e::ecs_query_begin(world,{&lod,1},{},&query)==e::ECS_OK,"query matrix batches");
    e::EcsBatch rows{};
    uint32_t n=0;
    while (e::ecs_query_next(&query,&rows)==e::ECS_OK) {
        size_t stride{};
        auto *transforms=static_cast<s::GlobalTransform *>(e::ecs_batch_column(&rows,scene.global,&stride));
        check(transforms&&stride==sizeof(s::GlobalTransform),"global transform column");
        for (uint32_t i=0;i<rows.count;++i,++n) {
            s::Transform t{};
            t.translation={float(n%500)-250,float(n%13)-6,-float(n/500)*2-12};
            const float scale=.8f+.1f*float(n%7);
            t.scale={scale,scale,scale};
            check(s::transform_matrix(t,&transforms[i].matrix),"instance transform");
        }
    }
    check(n==count,"all real ECS rows");
    r::LodStats stats{};
#ifdef VEINGINE_ECS_CHECK_ACCESS
    const e::EcsAccess access[]{{ids.scene.global,e::EcsAccessMode::Read},{ids.camera,e::EcsAccessMode::Read},
        {ids.mesh,e::EcsAccessMode::Write},{lod,e::EcsAccessMode::Read}};
    e::EcsAccessScope scope{};
    check(e::ecs_lock_structure(world)&&e::ecs_access_begin(&scope,world,access,4),"minimal LOD declaration");
#endif
    check(r::lod_update(world,ids,lod,&set,1,server,type,camera,1080,&stats)&&
          stats.entities==count&&stats.reduced>0&&stats.reduced<count&&stats.changed==count&&
          stats.selected_triangles<stats.base_triangles,"actual first selection");
#ifdef VEINGINE_ECS_CHECK_ACCESS
    check(e::ecs_access_end(&scope),"LOD reads actual global/LOD, writes mesh");
    e::ecs_unlock_structure(world);
#endif
    constexpr unsigned samples=9;
    double ms[samples]{};
    for (unsigned i=0;i<samples;++i) {
        s::Transform t{}; t.translation.x=float(i)*.1f;
        check(s::transform_matrix(t,&cg->matrix),"moving camera");
        const double start=now();
        check(r::lod_update(world,ids,lod,&set,1,server,type,camera,1080,&stats)&&stats.entities==count,
              "scale selection");
        ms[i]=(now()-start)*1000;
    }
    for (unsigned i=1;i<samples;++i)
        for (unsigned j=i;j&&ms[j]<ms[j-1];--j) {
            const double tmp=ms[j]; ms[j]=ms[j-1]; ms[j-1]=tmp;
        }
    printf("LOD 100k ECS (CPU-only synthetic typed metadata): p50 %.3f ms, max %.3f ms, %u lower meshes, "
           "%llu -> %llu total theoretical triangles (not culled/submitted), ECS storage %.2f MiB\n",
           ms[samples/2],ms[samples-1],stats.reduced,(unsigned long long)stats.base_triangles,
           (unsigned long long)stats.selected_triangles,double(e::ecs_stats(world).allocated_bytes)/(1024*1024));
    double prepared_ms[samples]{};
    for (unsigned i=0;i<samples;++i) {
        s::Transform t{}; t.translation.x=float(i)*.1f;
        check(s::transform_matrix(t,&cg->matrix),"moving camera prepared");
        const double start=now();
        check(r::lod_update_prepared(world,ids,lod,prepared,server,camera,1080,&stats) &&
              stats.entities==count,"prepared scale selection");
        prepared_ms[i]=(now()-start)*1000;
        const auto cached=stats;
        check(r::lod_update(world,ids,lod,&set,1,server,type,camera,1080,&stats) &&
              stats.changed==0 && stats.reduced==cached.reduced &&
              stats.base_triangles==cached.base_triangles && stats.selected_triangles==cached.selected_triangles,
              "prepared matches legacy selection and stats for the same view");
    }
    for(unsigned i=1;i<samples;++i)
        for(unsigned j=i;j&&prepared_ms[j]<prepared_ms[j-1];--j){
            const auto tmp=prepared_ms[j];prepared_ms[j]=prepared_ms[j-1];prepared_ms[j-1]=tmp;
        }
    printf("LOD prepared path (stats enabled): p50 %.3f ms, max %.3f ms\n",
           prepared_ms[samples/2],prepared_ms[samples-1]);
    double production_ms[samples]{};
    for(unsigned i=0;i<samples;++i){
        s::Transform t{}; t.translation.x=float(i)*.1f;
        check(s::transform_matrix(t,&cg->matrix),"moving camera without diagnostic stats");
        const double start=now();
        check(r::lod_update(world,ids,lod,&set,1,server,type,camera,1080),"production LOD selection");
        production_ms[i]=(now()-start)*1000;
    }
    for(unsigned i=1;i<samples;++i)
        for(unsigned j=i;j&&production_ms[j]<production_ms[j-1];--j){
            const double tmp=production_ms[j];production_ms[j]=production_ms[j-1];production_ms[j-1]=tmp;
        }
    printf("LOD production path (stats disabled): p50 %.3f ms, max %.3f ms\n",
           production_ms[samples/2],production_ms[samples-1]);
    for(unsigned rotated=0;rotated<2;++rotated) {
        check(e::ecs_query_begin(world,{&lod,1},{},&query)==e::ECS_OK,"reference query");
        n=0;
        if(rotated)
            while(e::ecs_query_next(&query,&rows)==e::ECS_OK){
                size_t stride{};
                auto *transforms=static_cast<s::GlobalTransform *>(e::ecs_batch_column(&rows,scene.global,&stride));
                check(transforms&&stride==sizeof(s::GlobalTransform),"rotated matrix column");
                for(uint32_t i=0;i<rows.count;++i,++n){
                    s::Transform t{};
                    t.translation={float(n%500)-250,float(n%13)-6,-float(n/500)*2-12};
                    const float angle=float(n%97)*.031f;
                    t.rotation={0,sinf(angle),0,cosf(angle)};
                    t.scale={.5f+.1f*float(n%7),.8f+.1f*float(n%9),1+.1f*float(n%5)};
                    check(s::transform_matrix(t,&transforms[i].matrix),"rotated nonuniform transform");
                }
            }
        constexpr float compare_height=1024;
        const float camera_x=float(samples-1)*.1f;
        r::Matrix4 vp{};
        check(r::camera3d_matrix(&vp,{{camera_x,0,0},{camera_x,0,-1},{0,1,0},
                                      c.vertical_fov,c.aspect,c.near_plane,c.far_plane}),"reference camera VP");
        check(r::lod_update(world,ids,lod,&set,1,server,type,camera,compare_height,&stats),
              "reference selection");
        check(e::ecs_query_begin(world,{&lod,1},{},&query)==e::ECS_OK,"compare batch query");
        n=0;
        while(e::ecs_query_next(&query,&rows)==e::ECS_OK) {
            size_t ms{},gs{};
            const auto *selected=static_cast<const r::MeshRenderer *>(e::ecs_batch_column(&rows,ids.mesh,&ms));
            const auto *transforms=static_cast<const s::GlobalTransform *>(e::ecs_batch_column(&rows,scene.global,&gs));
            check(selected&&transforms&&ms==sizeof(r::MeshRenderer)&&gs==sizeof(s::GlobalTransform),
                  "reference columns");
            for(uint32_t i=0;i<rows.count;++i,++n){
                double pixels{};
                check(r::lod_projected_pixels(vp,transforms[i].matrix,set.bounds,compare_height*c.aspect,
                                               compare_height,c.near_plane,&pixels),"exact reference size");
                unsigned chosen=0; while(chosen+1<set.count&&pixels<levels[chosen].min_pixels) ++chosen;
                const auto expected=levels[chosen].mesh,actual=selected[i].mesh;
                check(actual.owner==expected.owner&&actual.slot==expected.slot&&actual.generation==expected.generation,
                      "selected level matches exact projection");
            }
        }
        check(n==count,"all reference rows checked");
    }
    puts("LOD 200k reference comparisons (including yaw and nonuniform scaling): exact selection match.");
    // Same 100k rotated/nonuniform rows, actual orthographic selection.
    // Moving along camera forward does not change size; compare each
    // selected mesh to independently projected eight-corner bounds.
    auto parallel=c;parallel.vertical_fov=0;parallel.orthographic_height=80;
    check(e::ecs_set(world,camera,ids.camera,&parallel)==e::ECS_OK,"orthographic scale camera");
    double ortho_ms[samples]{};
    const auto camera_pose=[&](unsigned i){s::Transform t{};t.translation.z=float(i);return t;};
    for(unsigned i=0;i<samples;++i){
        check(s::transform_matrix(camera_pose(i),&cg->matrix),"ortho camera movement");
        const double start=now();
        check(r::lod_update_prepared(world,ids,lod,prepared,server,camera,1080,&stats)&&
              stats.entities==count&&(!i||stats.changed==0),"orthographic update preserves detail under depth-only motion");
        ortho_ms[i]=(now()-start)*1000;
    }
    const auto held_stats=stats;
    r::Matrix4 ortho_vp{};
    const float z=float(samples-1);
    check(r::camera3d_matrix(&ortho_vp,{{0,0,z},{0,0,z-1},{0,1,0},0,c.aspect,c.near_plane,c.far_plane,parallel.orthographic_height}),
          "orthographic reference projection");
    check(e::ecs_query_begin(world,{&lod,1},{},&query)==e::ECS_OK,"orthographic reference query");
    n=0;
    while(e::ecs_query_next(&query,&rows)==e::ECS_OK){
        size_t ms_stride{},gs_stride{};
        const auto *selected=static_cast<const r::MeshRenderer *>(e::ecs_batch_column_const(&rows,ids.mesh,&ms_stride));
        const auto *transforms=static_cast<const s::GlobalTransform *>(e::ecs_batch_column_const(&rows,scene.global,&gs_stride));
        check(selected&&transforms&&ms_stride==sizeof(r::MeshRenderer)&&gs_stride==sizeof(s::GlobalTransform),"reference columns");
        for(unsigned i=0;i<rows.count;++i,++n){
            double xmin=INFINITY,ymin=INFINITY,xmax=-INFINITY,ymax=-INFINITY;
            for(unsigned corner=0;corner<8;++corner){
                const s::Vec3 local{corner&1?set.bounds.max[0]:set.bounds.min[0],corner&2?set.bounds.max[1]:set.bounds.min[1],
                    corner&4?set.bounds.max[2]:set.bounds.min[2]};
                const auto point=s::transform_point(transforms[i].matrix,local);
                r::ScreenPoint3D screen{};
                check(r::project3d(&screen,ortho_vp,{point.x,point.y,point.z},1080*c.aspect,1080),"orthographic reference corner");
                xmin=fmin(xmin,screen.x);xmax=fmax(xmax,screen.x);ymin=fmin(ymin,screen.y);ymax=fmax(ymax,screen.y);
            }
            const double pixels=fmax(xmax-xmin,ymax-ymin);
            unsigned chosen=0;while(chosen+1<set.count&&pixels<levels[chosen].min_pixels)++chosen;
            const auto expected=levels[chosen].mesh,actual=selected[i].mesh;
            check(actual.owner==expected.owner&&actual.slot==expected.slot&&actual.generation==expected.generation,
                  "orthographic scale selection matches independent corners");
        }
    }
    check(n==count,"all orthographic rows compared");
    for(unsigned i=1;i<samples;++i)for(unsigned j=i;j&&ortho_ms[j]<ortho_ms[j-1];--j){
        const auto tmp=ortho_ms[j];ortho_ms[j]=ortho_ms[j-1];ortho_ms[j-1]=tmp;
    }
    printf("LOD orthographic 100k ECS: p50 %.3f ms, max %.3f ms, %u lower meshes, %llu theoretical triangles, exact 100k corner oracle, depth-only changes=%u\n",
        ortho_ms[samples/2],ortho_ms[samples-1],held_stats.reduced,(unsigned long long)held_stats.selected_triangles,held_stats.changed);
    check(e::ecs_set(world,camera,ids.camera,&c)==e::ECS_OK,"restore perspective camera");
    // Real ECS and typed AssetServer metadata, identical near-threshold
    // projected size on all rows, with no GPU resource/draw work in this fixture.
    s::Transform uniform{};uniform.translation={0,0,-20};
    s::Matrix4 uniform_matrix{};
    check(s::transform_matrix(uniform,&uniform_matrix)&&s::transform_matrix(s::Transform{},&cg->matrix),
          "jitter fixture transforms");
    check(e::ecs_query_begin(world,{&lod,1},{},&query)==e::ECS_OK,"jitter matrix query");
    while(e::ecs_query_next(&query,&rows)==e::ECS_OK){
        size_t stride{};auto *transforms=static_cast<s::GlobalTransform *>(e::ecs_batch_column(&rows,scene.global,&stride));
        check(transforms&&stride==sizeof(s::GlobalTransform),"jitter transform column");
        for(uint32_t i=0;i<rows.count;++i)transforms[i].matrix=uniform_matrix;
    }
    r::Matrix4 jitter_vp{};
    double unit_pixels{};
    check(r::camera3d_matrix(&jitter_vp,{{0,0,0},{0,0,-1},{0,1,0},c.vertical_fov,c.aspect,c.near_plane,c.far_plane})&&
          r::lod_projected_pixels(jitter_vp,uniform_matrix,set.bounds,c.aspect,1,c.near_plane,&unit_pixels)&&unit_pixels>0,
          "unit viewport projected size");
    const float lower=float(levels[0].min_pixels*.98/unit_pixels),upper=float(levels[0].min_pixels*1.02/unit_pixels);
    const auto jitter_bytes=e::ecs_stats(world).allocated_bytes;
    constexpr unsigned jitter_samples=12;
    auto stable=set;stable.hysteresis=.1f;
    const r::MeshLodSet *policies[]{&set,&stable};
    for(unsigned policy=0;policy<2;++policy){
        const auto *selected=policies[policy];
        check(r::lod_prepare(server,type,selected,1,offsets,triangles,3,&prepared)&&
              r::lod_update_prepared(world,ids,lod,prepared,server,camera,upper,&stats)&&
              stats.selected_triangles==uint64_t(count)*triangles[0],"warm start above boundary");
        uint64_t changes=0;double jitter_ms[jitter_samples]{};
        for(unsigned i=0;i<jitter_samples;++i){
            const auto start=now();
            check(r::lod_update_prepared(world,ids,lod,prepared,server,camera,i%2?upper:lower,&stats),
                  "actual jitter selection");
            jitter_ms[i]=(now()-start)*1000;
            changes+=stats.changed;
            check(stats.entities==count&&stats.selected_triangles==uint64_t(count)*triangles[policy||i%2?0:1],
                  "jitter selected geometry statistics");
        }
        check(changes==(policy?0:uint64_t(jitter_samples)*count)&&e::ecs_stats(world).allocated_bytes==jitter_bytes,
              "jitter changes and exact ECS memory");
        for(unsigned i=1;i<jitter_samples;++i)
            for(unsigned j=i;j&&jitter_ms[j]<jitter_ms[j-1];--j){const auto tmp=jitter_ms[j];jitter_ms[j]=jitter_ms[j-1];jitter_ms[j-1]=tmp;}
        printf("LOD jitter policy=%u rows=%u frames=%u changes=%llu p50=%.3f ms max=%.3f ms ECS=%zu bytes (CPU metadata only)\n",
            policy,count,jitter_samples,(unsigned long long)changes,
            (jitter_ms[jitter_samples/2-1]+jitter_ms[jitter_samples/2])*.5,jitter_ms[jitter_samples-1],jitter_bytes);
    }
    // Return the shared scratch to the original immutable set for reload tests.
    check(r::lod_prepare(server,type,&set,1,offsets,triangles,3,&prepared),"restore stateless preparation");
    const auto mid=levels[1].mesh;
    auto wait=[&] {
        const double deadline=now()+5;
        do {
            a::asset_pump(server,4);
            a::AssetInfo state{};
            check(a::asset_info(server,mid,&state)==a::ASSET_OK,"reload status");
            if (!state.pending) return state.error.status;
            usleep(1000);
        } while (now()<deadline);
        return a::ASSET_BUSY;
    };
    const char malformed{};
    check(a::asset_reload_memory(server,mid,&malformed,sizeof(malformed))==a::ASSET_OK &&
          wait()==a::ASSET_DECODE && a::asset_ready_revision(server)==prepared.revision &&
          r::lod_update_prepared(world,ids,lod,prepared,server,camera,1080),
          "failed reload preserves preparation");
    auto replacement=*static_cast<const r::Mesh3D *>(a::asset_get(server,mid,type));
    replacement.vertex_count=1799*3;
    check(a::asset_reload_memory(server,mid,&replacement,sizeof(replacement))==a::ASSET_OK &&
          a::asset_ready_revision(server)==prepared.revision && wait()==a::ASSET_OK,
          "pending reload preserves old revision until successful publication");
    const r::LodStats sentinel{1,2,3,4,5};
    stats=sentinel;
    check(!r::lod_update_prepared(world,ids,lod,prepared,server,camera,1080,&stats) &&
          stats.entities==sentinel.entities && stats.selected_triangles==sentinel.selected_triangles,
          "successful reload rejects stale preparation without writing stats");
    check(r::lod_prepare(server,type,&set,1,offsets,triangles,3,&prepared) && triangles[1]==1799 &&
          r::lod_update_prepared(world,ids,lod,prepared,server,camera,1080),
          "reprepare recomputes mesh metadata after successful reload");
    check(a::asset_retain(server,mid)==a::ASSET_OK && a::asset_release(server,mid)==a::ASSET_OK &&
          a::asset_ready_revision(server)==prepared.revision && a::asset_release(server,mid)==a::ASSET_OK &&
          !r::lod_update_prepared(world,ids,lod,prepared,server,camera,1080) &&
          !r::lod_prepare(server,type,&set,1,offsets,triangles,3,&prepared),
          "final release invalidates preparation and stale level handle prevents reprepare");
    e::ecs_destroy(world);
    a::asset_server_destroy(server);
}
