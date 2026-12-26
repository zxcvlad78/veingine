#include "fixture2d.hpp"
#include "veingine/physics/asset_sources.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/assets/chain2d.hpp"
#include "veingine/assets/pack.hpp"
#include <unistd.h>

namespace p=veingine::physics;namespace e=veingine::ecs;namespace a=veingine::assets;
namespace sc=veingine::schema;
using namespace veingine::physics::test;
namespace {
using Status=sc::AssetReferenceStatus;
struct Assets {a::AssetServer *server{};a::AssetKindCatalog *kinds{};a::AssetTypeId mesh{},chain{};};
a::ChainImportLimits2D chain_limits{64,2048};
bool same(a::AssetHandle a,a::AssetHandle b){return a.owner==b.owner&&a.slot==b.slot&&a.generation==b.generation;}
void write_file(const char *path,const void *bytes,size_t size){
    FILE *f=fopen(path,"wb");check(f&&fwrite(bytes,1,size,f)==size&&!fclose(f),"write actual collider file");
}
void pump(Assets &as){
    for(uint32_t i=0;i<5000&&a::asset_stats(as.server).pending;++i){a::asset_pump(as.server,4);usleep(1000);}
    check(!a::asset_stats(as.server).pending,"publish real file source");
}
Assets assets_for(a::AssetServer *server,bool reverse_order){
    Assets as{};as.server=server;check(server,"native disk/pack server");
    if(reverse_order){
        check(a::asset_register(server,a::chain2d_source_loader(&chain_limits),&as.chain)==a::ASSET_OK&&
              a::asset_register(server,a::mesh_source_loader(true),&as.mesh)==a::ASSET_OK,"pack loaders");
    }else{
        check(a::asset_register(server,a::mesh_source_loader(true),&as.mesh)==a::ASSET_OK&&
              a::asset_register(server,a::chain2d_source_loader(&chain_limits),&as.chain)==a::ASSET_OK,"disk loaders");
    }
    const a::AssetKindBinding bindings[]{{a::mesh_asset_kind,as.mesh,a::mesh_source_type_tag(),nullptr},
       {a::chain2d_asset_kind,as.chain,a::chain2d_source_tag(),&chain_limits}};
    check(a::asset_kind_catalog_create(server,bindings,2,64,&as.kinds)==a::ASSET_OK,"explicit native kind mapping");
    return as;
}
void destroy(Assets &as){check(!a::asset_stats(as.server).payload_bytes,"all source leases reclaimed");a::asset_kind_catalog_destroy(as.kinds);a::asset_server_destroy(as.server);}
constexpr char flat_obj[]="v -3 0 -3\nv -3 0 3\nv 3 0 3\nv 3 0 -3\nf 1 2 3\nf 1 3 4\n";
constexpr char raised_obj[]="v -3 2 -3\nv -3 2 3\nv 3 2 3\nv 3 2 -3\nf 1 2 3\nf 1 3 4\n";
void chain_file(const char *file,float height){
    const a::ChainPoint2D points[]{{6,0},{2,0},{0,height},{-2,0},{-6,0}};
    const a::ChainData2D chain{points,5,a::ChainKind2D::open,{8,0},{-8,0}};
    uint8_t bytes[128]{};
    check(a::chain2d_asset_encode(bytes,sizeof(bytes),chain,chain_limits),"actual native chain codec");
    write_file(file,bytes,a::chain2d_asset_size(chain.count));
}
template<typename Source> Source transfer(const sc::Schema &schema,const Source &authored){
    uint8_t wire[512]{};size_t bytes{};
    Source copy{};
    check(sc::schema_wire_size(schema,&bytes)&&bytes<=sizeof(wire)&&sc::schema_wire_encode(schema,&authored,wire,bytes)&&
          sc::schema_wire_decode(schema,wire,bytes,&copy)&&sc::schema_value_valid(schema,&copy)&&
          !copy.handle.owner&&!copy.handle.generation&&!strcmp(copy.path,authored.path)&&copy.variant==authored.variant,
          "portable physics source wire leaves local handle unassigned");return copy;
}
#if VEINGINE_PHYSICS_HAS_BULLET
void mesh_runtime(Assets &disk,Assets &pack,const char *path){
    Fixture fd=fixture(),fp=fixture();
    p::MeshColliderSource3D src{};strcpy(src.path,"floor.obj");src.variant=7;
    sc::AssetReferenceLease ld{},lp{};
    check(p::collider_source_request(disk.kinds,src,disk.chain,&ld).status==Status::type_mismatch&&
          p::collider_source_request(disk.kinds,src,pack.mesh,&ld).status==Status::type_mismatch,"CPU mesh tag and server owner required");
    check(p::collider_source_request(disk.kinds,src,disk.mesh,&ld).status==Status::ok&&
          p::collider_source_bind(disk.kinds,&src,disk.mesh,ld).status==Status::waiting&&!src.handle.generation,"loading collider not published");
    pump(disk);
    check(p::collider_source_bind(disk.kinds,&src,disk.mesh,ld).status==Status::ok&&same(src.handle,ld.handle),"bind actual disk mesh ready");
    auto remote=transfer(p::mesh_collider_source_schema(),src);
    check(p::collider_source_request(pack.kinds,remote,pack.mesh,&lp).status==Status::ok,"resolve decoded packed world");
    pump(pack);
    check(p::collider_source_bind(pack.kinds,&remote,pack.mesh,lp).status==Status::ok&&remote.handle.owner!=src.handle.owner,"actual independent packed mesh");
    auto wrong=src;wrong.variant++;
    check(p::collider_source_bind(disk.kinds,&wrong,disk.mesh,ld).status==Status::key_mismatch&&same(wrong.handle,src.handle),"failed bind leaves existing source untouched");
    const p::Collider3D triangle{p::Shape3D::triangle_mesh,{},0};
    const auto floor_d=spawn(fd,body(p::Motion3D::static_body),triangle,{0,0,0});
    const auto floor_p=spawn(fp,body(p::Motion3D::static_body),triangle,{0,0,0});
    check(e::ecs_add(fd.ecs,floor_d,fd.ids.mesh_source,&src)==e::ECS_OK&&
          e::ecs_add(fp.ecs,floor_p,fp.ids.mesh_source,&remote)==e::ECS_OK,"publish real reflected source into ECS");
    auto cd=config(2),cp=config(2);
    cd.mesh_colliders={disk.server,disk.mesh,1,16,4};cp.mesh_colliders={pack.server,pack.mesh,1,16,4};
    auto *wd=p::physics_create(fd.ecs,fd.scene,fd.ids,cd,p::bullet_backend());auto *wp=p::physics_create(fp.ecs,fp.scene,fp.ids,cp,p::bullet_backend());
    check(wd&&wp,"two independent native Bullet worlds");
    steps(wd,1);steps(wp,1);
    auto h=ray(wd,{0,4,0},{0,-1,0});auto packed=ray(wp,{0,4,0},{0,-1,0});
    check(h.entity==floor_d&&packed.entity==floor_p&&fabsf(h.position.y)<.001f&&fabsf(packed.position.y)<.001f,"real disk and packed triangle ray y=0");
    write_file(path,raised_obj,sizeof(raised_obj)-1);
    check(a::asset_reload(disk.server,ld.handle)==a::ASSET_OK&&
          p::collider_source_bind(disk.kinds,&src,disk.mesh,ld).status==Status::ok,"pending uses old ready mesh");steps(wd,1);
    check(fabsf(ray(wd,{0,4,0},{0,-1,0}).position.y)<.001f,"pending geometry unchanged");pump(disk);steps(wd,1);
    check(fabsf(ray(wd,{0,4,0},{0,-1,0}).position.y-2)<.001f&&fabsf(ray(wp,{0,4,0},{0,-1,0}).position.y)<.001f,"actual disk reload changed geometry only in disk world");
    write_file(path,"bad",3);check(a::asset_reload(disk.server,ld.handle)==a::ASSET_OK,"malformed disk reload");pump(disk);steps(wd,1);
    check(p::collider_source_bind(disk.kinds,&src,disk.mesh,ld).status==Status::ok&&fabsf(ray(wd,{0,4,0},{0,-1,0}).position.y-2)<.001f,"failed reload preserved real committed mesh");
    const auto stale=ld;
    check(sc::asset_reference_release(disk.kinds,&ld)==a::ASSET_OK&&
          p::collider_source_bind(disk.kinds,&src,disk.mesh,stale).status==Status::stale&&
          same(src.handle,stale.handle)&&p::physics_step(wd).status==p::PhysicsStatus::invalid_mesh&&
          fabsf(ray(wd,{0,4,0},{0,-1,0}).position.y-2)<.001f,"stale lease and whole-world rollback");
    write_file(path,flat_obj,sizeof(flat_obj)-1);
    check(p::collider_source_request(disk.kinds,src,disk.mesh,&ld).status==Status::ok,"new generation disk request");pump(disk);
    check(!same(ld.handle,stale.handle)&&p::collider_source_bind(disk.kinds,&src,disk.mesh,ld).status==Status::ok&&
          e::ecs_set(fd.ecs,floor_d,fd.ids.mesh_source,&src)==e::ECS_OK,"explicit fresh native binding");steps(wd,1);
    check(fabsf(ray(wd,{0,4,0},{0,-1,0}).position.y)<.001f,"actual solver sees new generation");
    check(p::physics_destroy(wd)==p::PhysicsStatus::ok&&p::physics_destroy(wp)==p::PhysicsStatus::ok,"destroy consumers before leases");
    e::ecs_destroy(fd.ecs);e::ecs_destroy(fp.ecs);
    check(sc::asset_reference_release(disk.kinds,&ld)==a::ASSET_OK&&sc::asset_reference_release(pack.kinds,&lp)==a::ASSET_OK,"reclaim mesh leases");
    puts("Native 3D: portable source -> typed disk/pack CPU mesh -> two Bullet worlds; ray 0 -> 2 -> 0, packed stays 0; failed reload and stale rollback PASS");
}
#endif
#if VEINGINE_PHYSICS_HAS_BOX2D
void chain_runtime(Assets &disk,Assets &pack,const char *path){
    Fixture fd=fixture(),fp=fixture();
    p::ChainColliderSource2D src{};strcpy(src.path,"floor.chain");src.variant=19;
    sc::AssetReferenceLease ld{},lp{};
    check(p::collider_source_request(disk.kinds,src,disk.mesh,&ld).status==Status::type_mismatch,"actual chain tag required");
    check(p::collider_source_request(disk.kinds,src,disk.chain,&ld).status==Status::ok&&
          p::collider_source_bind(disk.kinds,&src,disk.chain,ld).status==Status::waiting&&!src.handle.generation,"loading chain fails closed");pump(disk);
    check(p::collider_source_bind(disk.kinds,&src,disk.chain,ld).status==Status::ok,"bind real disk chain");
    auto remote=transfer(p::chain_collider_source2d_schema(),src);
    check(p::collider_source_request(pack.kinds,remote,pack.chain,&lp).status==Status::ok,"independent packed chain request");
    pump(pack);
    check(p::collider_source_bind(pack.kinds,&remote,pack.chain,lp).status==Status::ok&&remote.handle.owner!=src.handle.owner,"bind real packed chain");
    const p::Collider2D shape{p::Shape2D::chain,{}};
    const auto floor_d=spawn2(fd,body(p::Motion::static_body),shape,{0,0}),floor_p=spawn2(fp,body(p::Motion::static_body),shape,{0,0});
    check(e::ecs_add(fd.ecs,floor_d,fd.ids.chain_source2d,&src)==e::ECS_OK&&
          e::ecs_add(fp.ecs,floor_p,fp.ids.chain_source2d,&remote)==e::ECS_OK,"actual ECS chain sources");
    auto cd=config2(4),cp=config2(4);cd.chains={disk.server,disk.chain,1,16,16};cp.chains={pack.server,pack.chain,1,16,16};
    const auto ball=spawn2(fd,body(p::Motion::dynamic_body),circle(.3f),{-4,3});
    auto *wd=p::physics2d_create(fd.ecs,fd.scene,fd.ids,cd,p::box2d_backend());
    auto *wp=p::physics2d_create(fp.ecs,fp.scene,fp.ids,cp,p::box2d_backend());
    check(wd&&wp,"two independent native Box2D worlds");steps2(wd,180);steps2(wp,1);
    const auto h=ray2(wd,{1,4},{1,-2});const auto packed=ray2(wp,{1,4},{1,-2});
    const float y=pose(fd,ball).translation.y;
    check(h.entity==floor_d&&packed.entity==floor_p&&fabsf(h.position.y-.5f)<.001f&&
          fabsf(packed.position.y-.5f)<.001f&&fabsf(y-.3f)<.04f,"actual chain slope and supported dynamic body");
    chain_file(path,2);
    check(a::asset_reload(disk.server,ld.handle)==a::ASSET_OK,"actual chain file reload");
    pump(disk);steps2(wd,1);
    check(fabsf(ray2(wd,{1,4},{1,-2}).position.y-1)<.001f&&fabsf(ray2(wp,{1,4},{1,-2}).position.y-.5f)<.001f,
        "true changed disk chain and unchanged packed geometry");
    auto changed=src;strcpy(changed.path,"other.chain");
    check(p::collider_source_bind(disk.kinds,&changed,disk.chain,ld).status==Status::key_mismatch&&same(changed.handle,src.handle),"changed path invalidates candidate before ECS");
    const auto stale=ld;
    check(sc::asset_reference_release(disk.kinds,&ld)==a::ASSET_OK&&
          p::collider_source_bind(disk.kinds,&src,disk.chain,stale).status==Status::stale&&
          p::physics2d_step(wd).status==p::PhysicsStatus::invalid_chain&&fabsf(ray2(wd,{1,4},{1,-2}).position.y-1)<.001f,"stale chain rejected without native mutation");
    chain_file(path,1);
    check(p::collider_source_request(disk.kinds,src,disk.chain,&ld).status==Status::ok,"reacquire chain");pump(disk);
    check(p::collider_source_bind(disk.kinds,&src,disk.chain,ld).status==Status::ok&&!same(ld.handle,stale.handle)&&
          e::ecs_set(fd.ecs,floor_d,fd.ids.chain_source2d,&src)==e::ECS_OK,"publish fresh chain generation");steps2(wd,1);
    check(fabsf(ray2(wd,{1,4},{1,-2}).position.y-.5f)<.001f,"native rebuilt fresh chain");
    check(p::physics2d_destroy(wd)==p::PhysicsStatus::ok&&p::physics2d_destroy(wp)==p::PhysicsStatus::ok,"destroy actual worlds");
    e::ecs_destroy(fd.ecs);e::ecs_destroy(fp.ecs);
    check(sc::asset_reference_release(disk.kinds,&ld)==a::ASSET_OK&&sc::asset_reference_release(pack.kinds,&lp)==a::ASSET_OK,"release exact chain leases");
    printf("Native 2D: portable source -> disk/pack -> two Box2D worlds, ray %.3f -> 1 -> .5, packed unchanged, resting body y %.5f, stale rollback PASS\n",double(h.position.y),double(y));
}
#endif
}
int main(){
    char dir[]="/tmp/vng-collider-reference-XXXXXX";check(mkdtemp(dir),"temp native collider root");
    char mesh[256]{},chain[256]{},archive[256]{};
    snprintf(mesh,sizeof(mesh),"%s/floor.obj",dir);snprintf(chain,sizeof(chain),"%s/floor.chain",dir);snprintf(archive,sizeof(archive),"%s/floor.vngpck",dir);
    write_file(mesh,flat_obj,sizeof(flat_obj)-1);chain_file(chain,1);
    const char *keys[]{"floor.obj","floor.chain"};const a::PackLimits limits{8,4096,256,65536,262144};
    check(a::asset_pack_write(dir,archive,keys,2,limits).status==a::ASSET_OK,"real authored collision package");
    auto disk=assets_for(a::asset_server_create({dir,16,4,8,1,256,65536,262144,1024}),false);
    auto packed=assets_for(a::asset_server_create_packed({nullptr,16,4,8,1,256,65536,262144,1024},archive,limits),true);
#if VEINGINE_PHYSICS_HAS_BULLET
    mesh_runtime(disk,packed,mesh);
#endif
#if VEINGINE_PHYSICS_HAS_BOX2D
    chain_runtime(disk,packed,chain);
#endif
    destroy(disk);destroy(packed);unlink(mesh);unlink(chain);unlink(archive);rmdir(dir);
}
