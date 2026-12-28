#include "veingine/ecs/component.hpp"
#include "veingine/memory/aligned.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/assets/file_metadata.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include "veingine/assets/shader_source.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/assets/watch.hpp"
#include "veingine/loop/clock.hpp"
#include "veingine/jobs/async.hpp"
#include "veingine/script/vm.hpp"
#include "veingine/particles/system.hpp"
#include "veingine/particles/schema.hpp"
#include "veingine/scene/hierarchy.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"SDK consumer: %s\n",label);exit(1);}
}
int main(){
    namespace m=veingine::memory;
    auto *aligned=m::allocate_aligned(33,64);
    check(aligned&&uintptr_t(aligned)%64==0,"installed aligned allocation");
    memset(aligned,0,33);
    m::free_aligned(aligned);
    namespace e=veingine::ecs;
    namespace a=veingine::assets;
    namespace l=veingine::loop;
    namespace s=veingine::script;
#if !defined(_WIN32)
    FILE *fixture=tmpfile();
    check(fixture&&fwrite("abc",1,3,fixture)==3&&fflush(fixture)==0,"installed native file fixture");
    a::FileMetadata metadata{}, current{};
    check(a::file_observe(fileno(fixture),metadata)==0&&metadata.regular&&metadata.data.size==3&&
          a::file_observe(fileno(fixture),current)==0&&a::file_same_snapshot(metadata,current),
          "installed portable file observation");
    check(fclose(fixture)==0,"close SDK file fixture");
#endif
    auto *world=e::ecs_create({8,8,8});
    e::EcsComponent value{};
    e::EcsEntity entity{};
    const int answer=42;
    check(world&&e::ecs_register(world,{sizeof(int),alignof(int),e::ECS_ARCHETYPE},&value)==e::ECS_OK&&
          e::ecs_spawn(world,{&value,1},&entity)==e::ECS_OK&&e::ecs_set(world,entity,value,&answer)==e::ECS_OK,
          "actual ECS composition");
    const auto *actual=static_cast<const int *>(e::ecs_get_const(world,entity,value));
    check(actual&&*actual==answer,"actual ECS value");
    e::ecs_destroy(world);

    namespace particle=veingine::particles;
    namespace scene=veingine::scene;
    world=e::ecs_create({8,scene::scene_component_count+particle::component_count,8});
    scene::SceneComponents scene_ids{};particle::Components particle_ids{};
    check(world&&scene::scene_register(world,&scene_ids)==e::ECS_OK&&
          particle::register_components(world,scene_ids,&particle_ids)==e::ECS_OK&&
          veingine::schema::schema_valid(particle::emitter_schema()),"installed authored particle components");
    auto *hierarchy=scene::hierarchy_create(2);
    auto *system=particle::create(world,scene_ids,particle_ids,{1,4,10000000});
    const scene::Transform transform{};
    const particle::Emitter emitter{10000000,20000000,1,{0,1,0},{0,1,0},{0,0,0},
        {.2f,.2f,0,0,0,{0,0,1,1},{1,1,1,1},0,.5f},true};
    const e::EcsComponent particle_types[]{scene_ids.local,particle_ids.emitter};
    const void *particle_values[]{&transform,&emitter};
    e::EcsEntity emitter_entity{};
    check(hierarchy&&system&&e::ecs_spawn_many_values(world,{particle_types,2},particle_values,1,&emitter_entity)==e::ECS_OK&&
          scene::hierarchy_update(hierarchy,world,scene_ids)==scene::HIERARCHY_OK&&
          particle::tick(system)==e::ECS_OK&&particle::stats(system).live==1,"installed actual ECS particle spawn");
    particle::destroy(system);scene::hierarchy_destroy(hierarchy);e::ecs_destroy(world);

    auto *assets=a::asset_server_create({nullptr,8,4,4,1,128,4096,4096,256});
    a::AssetTypeId type{}, shader_type{};
    a::AssetHandle handle{}, shader{};
    const char shader_text[]="#version 330 core\nvoid main(){}";
    const uint8_t bytes[]={1,2,3,4};
    check(assets&&a::asset_register(assets,a::raw_bytes_asset_loader(),&type)==a::ASSET_OK&&
          a::asset_request_memory(assets,type,"sdk/sample",0,bytes,sizeof(bytes),&handle)==a::ASSET_OK&&
          a::asset_register(assets,a::shader_source_loader(),&shader_type)==a::ASSET_OK&&
          a::asset_type_matches(assets,shader_type,a::shader_source_type_tag())&&
          a::asset_request_memory(assets,shader_type,"sdk/shader",0,shader_text,sizeof(shader_text)-1,&shader)==a::ASSET_OK,
          "actual asynchronous request");
    uint64_t start{},now{};
    check(l::loop_monotonic_now(nullptr,&start),"monotonic clock");
    for(;;){
        a::asset_pump(assets,4);
        a::AssetInfo info{}, shader_info{};
        check(a::asset_info(assets,handle,&info)==a::ASSET_OK&&info.state!=a::ASSET_FAILED&&
              a::asset_info(assets,shader,&shader_info)==a::ASSET_OK&&shader_info.state!=a::ASSET_FAILED,"asset state");
        if(info.state==a::ASSET_READY&&shader_info.state==a::ASSET_READY)break;
        check(l::loop_monotonic_now(nullptr,&now)&&now-start<5000000000ULL,"asset timeout");
        check(l::loop_sleep_until(nullptr,now+1000000),"asset wait");
    }
    const auto *payload=static_cast<const a::RawBytes *>(a::asset_get(assets,handle,type));
    check(payload&&payload->size==sizeof(bytes)&&memcmp(payload->bytes,bytes,sizeof(bytes))==0,"actual decoded bytes");
    const auto *shader_source=static_cast<const a::ShaderSource *>(a::asset_get(assets,shader,shader_type));
    check(shader_source&&shader_source->size==sizeof(shader_text)-1&&
          !memcmp(shader_source->bytes,shader_text,shader_source->size),"installed typed shader source");
    check(a::asset_watch(assets,handle)==a::ASSET_INVALID&&a::asset_watch_poll(assets,8)==0&&
          !a::asset_watch_stats(assets).watched,"installed optional disk watch API");
    const void *pinned=nullptr;
    check(a::asset_pin_ready(assets,handle,type,&pinned)==a::ASSET_OK&&pinned==payload&&
          a::asset_server_destroy(assets)==a::ASSET_BUSY&&
          a::asset_server_quiesce(assets)==a::ASSET_OK&&a::asset_server_destroy(assets)==a::ASSET_BUSY&&
          a::asset_unpin(assets,handle)==a::ASSET_OK,"installed terminal lease lifecycle");
    check(a::asset_release(assets,shader)==a::ASSET_OK&&a::asset_release(assets,handle)==a::ASSET_OK&&
          a::asset_server_destroy(assets)==a::ASSET_OK,"asset lifetime");

    namespace j=veingine::jobs;
    j::JobPool pool{};j::JobAsyncScope scope{};j::JobTaskHandle ticket{};size_t counted=0;
    const auto range=[](void *context,size_t begin,size_t end,uint32_t worker){
        check(worker==0,"installed caller worker index");*static_cast<size_t*>(context)+=end-begin;};
    check(j::job_pool_open(&pool,{0,4,1,1,0,2}).status==j::job_ok&&j::job_async_begin(&pool,&scope).status==j::job_ok&&
          j::job_async_submit(scope,7,1,range,&counted,&ticket).status==j::job_ok&&j::job_async_finish(scope,&ticket).status==j::job_ok&&
          counted==7&&j::job_async_end(&scope).status==j::job_ok&&j::job_pool_close(&pool).status==j::job_ok,"installed shared async jobs");

    char error[256]{};
    auto *vm=s::script_create({1024*1024,4096,10000},error,sizeof(error));
    const char program[]="assert(6 * 7 == 42)";
    check(vm&&s::script_load(vm,"sdk",program,sizeof(program)-1,error,sizeof(error))==s::SCRIPT_OK,error);
    s::script_destroy(vm);
    puts("Installed SDK: real ECS + particles + AssetServer + LuaJIT PASS");
}
