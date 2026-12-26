#include "fixture2d.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/assets/binary.hpp"
#include <unistd.h>
namespace p=veingine::physics;namespace e=veingine::ecs;namespace s=veingine::scene;namespace a=veingine::assets;
using namespace veingine::physics::test;
namespace {
struct Assets {a::AssetServer *server{};a::AssetTypeId type{};};
a::ChainImportLimits2D limits{1024,600000};
Assets make_assets(){
    Assets as{a::asset_server_create({nullptr,16,2,8,1,256,65536,262144,1024}),{}};
    check(as.server&&a::asset_register(as.server,a::chain2d_source_loader(&limits),&as.type)==a::ASSET_OK,"typed chain loader");return as;
}
void pump(Assets as){
    for(uint32_t i=0;i<5000&&a::asset_stats(as.server).pending;++i){a::asset_pump(as.server,8);usleep(1000);}
    check(!a::asset_stats(as.server).pending,"asset jobs complete");
}
a::AssetHandle request(Assets as,const char *path,const a::ChainData2D &data,uint64_t variant=0){
    uint8_t bytes[8192]{};const auto n=a::chain2d_asset_size(data.count);
    check(a::chain2d_asset_encode(bytes,sizeof(bytes),data,limits),"valid chain author encoded");
    a::AssetHandle h{};check(a::asset_request_memory(as.server,as.type,path,variant,bytes,n,&h)==a::ASSET_OK,"actual typed chain request");
    pump(as);check(a::asset_get(as.server,h,as.type),"actual ready geometry");return h;
}
p::ChainColliderSource2D source(const char *path,a::AssetHandle handle,uint64_t variant=0){
    p::ChainColliderSource2D src{};check(strlen(path)<sizeof(src.path),"path");strcpy(src.path,path);src.handle=handle;src.variant=variant;return src;
}
p::Collider2D shape(){return {p::Shape2D::chain,{}};}
e::EcsEntity spawn_chain(Fixture &f,const p::ChainColliderSource2D &src,p::Vec2 pos={},p::Motion motion=p::Motion::static_body){
    const auto ent=spawn2(f,body(motion),shape(),pos);
    check(e::ecs_add(f.ecs,ent,f.ids.chain_source2d,&src)==e::ECS_OK,"sparse chain source");return ent;
}
p::PhysicsConfig2D chain_config(Assets as,uint32_t bodies=8,uint32_t chains=4,uint32_t vertices=128,uint32_t segments=128){
    auto cfg=config2(bodies);cfg.chains={as.server,as.type,chains,vertices,segments};cfg.max_overlap_pairs=8;cfg.max_contact_pairs=8;return cfg;
}
struct Spy {uint32_t added{},removed{};} spy;
bool add(void *ctx,uint32_t slot,const p::RigidBody2D &b,const p::BodyState2D &s,const a::ChainData2D &d){
    ++spy.added;return p::box2d_backend().add_chain(ctx,slot,b,s,d);
}
bool remove(void *ctx,uint32_t slot){++spy.removed;return p::box2d_backend().remove(ctx,slot);}
p::Backend2D backend(){spy={};auto result=p::box2d_backend();result.add_chain=add;result.remove=remove;return result;}
const a::ChainPoint2D hill[]{{6,0},{2,0},{0,1},{-2,0},{-6,0}};
const a::ChainData2D terrain{hill,5,a::ChainKind2D::open,{8,0},{-8,0}};
struct PairProbe {e::EcsEntity chain{},other{};uint32_t count{};};
bool overlap(void *opaque,const p::PhysicsOverlap2D &pair){
    auto &v=*static_cast<PairProbe *>(opaque);
    if((pair.a==v.chain&&pair.b==v.other)||(pair.b==v.chain&&pair.a==v.other))++v.count;
    return true;
}
void native_geometry_and_revision(){
    auto f=fixture();const auto as=make_assets();auto h=request(as,"terrain.chain",terrain,7);
    auto src=source("terrain.chain",h,7);
    const auto ground=spawn_chain(f,src),second=spawn_chain(f,src,{20,0});
    const auto ball=spawn2(f,body(p::Motion::dynamic_body),circle(.3f),{-4,3});
    auto cfg=chain_config(as);cfg.max_query_hits=cfg.max_bodies;auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"native chain world");
    steps2(w,180);
    const auto resting=pose(f,ball);check(resting.translation.y>.28f&&resting.translation.y<.34f&&fabsf(velocity2(f,ball).linear.y)<.01f,"native circle rests on later child, not first segment");
    const auto hit=ray2(w,{1,4},{1,-2});check(hit.entity==ground&&fabsf(hit.position.y-.5f)<.001f&&hit.normal.y>.8f,"actual slope edge, not bounding box");
    const auto back=ray2(w,{1,-2},{1,4});
    check(back.entity==ground&&back.normal.y<-.8f&&fabsf(back.position.y-.5f)<.001f,"Box2D 2.4 chain ray is two-sided, unlike solid contact");
    check(ray2(w,{21,4},{21,-2}).entity==second&&!ray2(w,{7,3},{7,-2}).hit&&!ray2(w,{1,4},{1,-2},2,1).hit,"shared asset translated, ghost noncolliding, filter");
    p::Sweep2D cast{circle(.2f),{1,4},{1,-2},0,1,1};p::PhysicsHit2D sweep_hit{},back_sweep{},later{},ghost{};
    check(p::physics2d_sweep(w,cast,&sweep_hit).status==p::PhysicsStatus::ok&&sweep_hit.entity==ground&&
          sweep_hit.normal.y>.8f&&fabsf(sweep_hit.position.y-.5f)<.15f,"actual chain slope shape cast");
    cast.from={1,-2};cast.to={1,4};
    check(p::physics2d_sweep(w,cast,&back_sweep).status==p::PhysicsStatus::ok&&back_sweep.entity==ground&&back_sweep.normal.y<-.8f,"actual native two-sided chain sweep");
    cast.from={-5,3};cast.to={-5,-2};
    check(p::physics2d_sweep(w,cast,&later).status==p::PhysicsStatus::ok&&later.entity==ground&&fabsf(later.position.y)<.03f,"actual late chain child proxy");
    cast.from={7,3};cast.to={7,-2};
    check(p::physics2d_sweep(w,cast,&ghost).status==p::PhysicsStatus::ok&&!ghost.hit,"ghost has no shape cast target");
    printf("Native chain swept slope fraction %.5f, backside %.5f; late child hit/ghost miss\n",double(sweep_hit.fraction),double(back_sweep.fraction));
    p::OverlapQuery2D volume{circle(.25f),{{0,1.05f},0},1,1};p::PhysicsVolumeHit2D volume_hits[8]{};uint32_t volume_count{};
    check(p::physics2d_query_overlap(w,volume,volume_hits,8,&volume_count).status==p::PhysicsStatus::ok&&volume_count==1&&volume_hits[0].entity==ground,
        "true chain corner touches multiple edges but emits one root");
    volume.pose.position={-5,0};check(p::physics2d_query_overlap(w,volume,volume_hits,8,&volume_count).status==p::PhysicsStatus::ok&&volume_count==1&&volume_hits[0].entity==ground,"late chain child actual volume overlap");
    volume.pose.position={7,0};check(p::physics2d_query_overlap(w,volume,volume_hits,8,&volume_count).status==p::PhysicsStatus::ok&&!volume_count,"ghost is not overlap target");
    check(spy.added==2&&p::physics2d_stats(w).chain_segments==8,"one fixture per chain, actual segment budget, no rebuild");
    // Real sparse swap-reorder, rejected after chain gather, must restore
    // the committed index. Neither valid native chain is rebuilt on retry.
    check(e::ecs_remove(f.ecs,ground,f.ids.chain_source2d)==e::ECS_OK&&e::ecs_add(f.ecs,ground,f.ids.chain_source2d,&src)==e::ECS_OK,"reorder sparse pool");
    auto invalid_pose=pose(f,ball);const auto valid_pose=invalid_pose;invalid_pose.scale.x=2;
    check(e::ecs_set(f.ecs,ball,f.scene.local,&invalid_pose)==e::ECS_OK&&p::physics2d_step(w).status==p::PhysicsStatus::invalid_transform&&spy.added==2,"later invalid body after staged chain map");
    check(e::ecs_set(f.ecs,ball,f.scene.local,&valid_pose)==e::ECS_OK,"restore body");steps2(w,1);
    check(spy.added==2,"retry unchanged asset rows, no native recreation");
    // Sensor spans two adjacent segments; callback is one generation pair.
    const auto zone=spawn2(f,body(p::Motion::dynamic_body),circle(.5f),{0,1.05f});
    check(e::ecs_add(f.ecs,zone,f.ids.sensor2d,nullptr)==e::ECS_OK,"separate native sensor");
    steps2(w,1);PairProbe pair{ground,zone};check(p::physics2d_visit_overlaps(w,overlap,&pair).status==p::PhysicsStatus::ok&&pair.count==1,"native multiple child overlap collapsed by body pair");
    volume.pose.position={0,1.05f};volume.sensors=p::SensorRayMode::include;
    check(p::physics2d_query_overlap(w,volume,volume_hits,8,&volume_count).status==p::PhysicsStatus::ok&&volume_count==2,"volume query shares native multi-proxy stamp with sensor pairs");
    pair.count=0;check(p::physics2d_visit_overlaps(w,overlap,&pair).status==p::PhysicsStatus::ok&&pair.count==1,"sensor pair snapshot unaffected by volume stamp reuse");
    check(e::ecs_despawn(f.ecs,zone)==e::ECS_OK,"remove sensor");steps2(w,1);
    // Failed world preflight must not replace the old, sleeping-support shape.
    const a::ChainPoint2D elevated[]{{6,0},{2,0},{0,2},{-2,0},{-6,0}};
    const a::ChainData2D wider{elevated,5,a::ChainKind2D::open,{8,0},{-8,0}};
    uint8_t bytes[128]{};const auto n=a::chain2d_asset_size(wider.count);
    check(a::chain2d_asset_encode(bytes,sizeof(bytes),wider,limits)&&a::asset_reload_memory(as.server,h,bytes,n)==a::ASSET_OK,"actual asset reload queued");
    steps2(w,1);check(spy.added==2,"pending reload retains old revision");pump(as);
    auto mismatch=src;mismatch.variant=8;check(e::ecs_set(f.ecs,second,f.ids.chain_source2d,&mismatch)==e::ECS_OK,"wrong exact key");
    const auto failed=p::physics2d_step(w);check(failed.status==p::PhysicsStatus::invalid_chain&&failed.entity==second&&spy.added==2&&
        fabsf(ray2(w,{1,4},{1,-2}).position.y-.5f)<.001f,"other bad source rejects whole preflight");
    check(e::ecs_set(f.ecs,second,f.ids.chain_source2d,&src)==e::ECS_OK,"restore key");steps2(w,1);
    check(spy.added==4&&fabsf(ray2(w,{1,4},{1,-2}).position.y-1)<.001f,"both native fixtures update on published revision");
    check(a::asset_reload_memory(as.server,h,"bad",3)==a::ASSET_OK,"invalid reload queued");pump(as);steps2(w,1);check(spy.added==4,"failed reload preserves published geometry");
    check(a::asset_release(as.server,h)==a::ASSET_OK&&p::physics2d_step(w).status==p::PhysicsStatus::invalid_chain&&ray2(w,{1,4},{1,-2}).entity==ground,"stale lease rejected copied native geometry lives");
    auto replacement=request(as,"terrain.chain",terrain,7);check(replacement.slot==h.slot&&replacement.generation!=h.generation,"new asset generation");
    src.handle=replacement;check(e::ecs_set(f.ecs,ground,f.ids.chain_source2d,&src)==e::ECS_OK&&e::ecs_set(f.ecs,second,f.ids.chain_source2d,&src)==e::ECS_OK,"explicit rebind");steps2(w,1);
    check(spy.added==6&&e::ecs_despawn(f.ecs,ground)==e::ECS_OK,"remove support body");steps2(w,4);
    check(velocity2(f,ball).linear.y<-.3f,"removing late chain edge wakes dynamic neighbour");
    printf("Native chain slope=%.3f, resting y=%.5f, back ray=%s, unique overlap=%u, reload adds=%u\n",double(hit.position.y),double(resting.translation.y),back.hit?"hit":"miss",pair.count,spy.added);
    p::physics2d_destroy(w);a::asset_release(as.server,replacement);a::asset_server_destroy(as.server);e::ecs_destroy(f.ecs);
}
void one_sided_and_kinematic(){
    auto f=fixture();const auto as=make_assets();
    const a::ChainPoint2D flat[]{{6,0},{2,0},{0,0},{-2,0},{-6,0}};
    const a::ChainData2D chain{flat,5,a::ChainKind2D::open,{8,0},{-8,0}};
    const auto h=request(as,"flat.chain",chain);auto src=source("flat.chain",h);
    const auto floor=spawn_chain(f,src);
    const auto below=spawn2(f,body(p::Motion::dynamic_body),circle(.2f),{1,-1},7,0,{{0,6},0});
    auto sliding=body(p::Motion::dynamic_body);sliding.friction=0;
    const auto slider=spawn2(f,sliding,circle(.2f),{5,1},7,0,{{-3,0},0});
    auto cfg=chain_config(as);auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d_backend());
    check(w,"one-sided contacts");
    steps2(w,24);const auto through=pose(f,below);
    check(through.translation.y>.15f,"actual back-side dynamic body passed upward through chain");
    check(e::ecs_despawn(f.ecs,below)==e::ECS_OK,"remove one-sided probe");
    steps2(w,96);const auto slid=pose(f,slider);
    check(slid.translation.x<-0.5f&&slid.translation.y>.18f&&slid.translation.y<.24f&&velocity2(f,slider).linear.x<-2.9f,"native circle traverses connected edges without seam snag");
    check(e::ecs_despawn(f.ecs,slider)==e::ECS_OK,"remove seam probe");
    const auto kinematic=body(p::Motion::kinematic_body);const p::Velocity2D motion{{0,1},0};
    check(e::ecs_set(f.ecs,floor,f.ids.body2d,&kinematic)==e::ECS_OK&&e::ecs_set(f.ecs,floor,f.ids.velocity2d,&motion)==e::ECS_OK,"kinematic terrain");
    steps2(w,60);const auto hit=ray2(w,{1,4},{1,-2});check(hit.entity==floor&&fabsf(hit.position.y-1)<.01f,"native translated kinematic chain after 60 ticks");
    printf("One-sided body y=%.5f; smooth seam x=%.5f y=%.5f; actual kinematic ray y=%.5f\n",double(through.translation.y),double(slid.translation.x),double(slid.translation.y),double(hit.position.y));
    p::physics2d_destroy(w);a::asset_release(as.server,h);a::asset_server_destroy(as.server);e::ecs_destroy(f.ecs);
}
void attached_native_joint(){
    auto f=fixture();const auto as=make_assets();
    auto src=source("joint.chain",request(as,"joint.chain",terrain));
    const auto root=spawn_chain(f,src);
    const auto bob=spawn2(f,body(p::Motion::dynamic_body),circle(.2f),{0,3},7,0,{{1,0},0});
    e::EcsEntity link{};p::Constraint2D joint{};joint.kind=p::ConstraintKind2D::distance;joint.length=3;
    const p::ConstraintBodies relation{root,bob};
    check(e::ecs_spawn(f.ecs,{&f.ids.constraint2d,1},&link)==e::ECS_OK&&e::ecs_set(f.ecs,link,f.ids.constraint2d,&joint)==e::ECS_OK&&
        e::ecs_set(f.ecs,link,f.ids.constraint_bodies,&relation)==e::ECS_OK,"actual constraint attached to chain root");
    auto cfg=chain_config(as);cfg.gravity={};cfg.max_constraints=1;cfg.max_constraint_anchor=10;cfg.max_constraint_length=10;cfg.max_constraint_angle=10;
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"native chain joint world");steps2(w,30);
    const auto first=pose(f,bob);check(fabsf(hypotf(first.translation.x,first.translation.y)-3)<.03f&&first.translation.x>.4f&&p::physics2d_stats(w).constraints==1,"actual distance joint constrains moving bob");
    const a::ChainPoint2D lowered[]{{6,0},{2,0},{0,.5f},{-2,0},{-6,0}};
    const a::ChainData2D edited{lowered,5,a::ChainKind2D::open,{8,0},{-8,0}};uint8_t bytes[128]{};
    check(a::chain2d_asset_encode(bytes,sizeof(bytes),edited,limits)&&a::asset_reload_memory(as.server,src.handle,bytes,a::chain2d_asset_size(edited.count))==a::ASSET_OK,"change attached chain geometry");pump(as);
    steps2(w,30);const auto second=pose(f,bob);
    check(p::physics2d_stats(w).constraints==1&&spy.added==2&&spy.removed==1&&fabsf(hypotf(second.translation.x,second.translation.y)-3)<.03f&&second.translation.x>first.translation.x,
        "real joint retired before old fixture body, recreated and still constraining");
    printf("Chain joint survives published asset edit: distance %.5f m\n",double(hypotf(second.translation.x,second.translation.y)));
    p::physics2d_destroy(w);a::asset_release(as.server,src.handle);a::asset_server_destroy(as.server);e::ecs_destroy(f.ecs);
}
void loop_and_rejections(){
    auto f=fixture();const auto as=make_assets();
    const a::ChainPoint2D points[]{{-2,-2},{2,-2},{2,2},{-2,2}};
    const a::ChainData2D loop{points,4,a::ChainKind2D::loop};
    const auto h=request(as,"loop.chain",loop);const auto src=source("loop.chain",h);
    const auto ent=spawn_chain(f,src);auto cfg=chain_config(as,4,1,8,3);
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d_backend());check(w&&p::physics2d_step(w).status==p::PhysicsStatus::chain_capacity&&!p::physics2d_stats(w).bodies,"aggregate segment budget atomic");
    p::physics2d_destroy(w);cfg.chains.max_segments=4;cfg.max_query_hits=cfg.max_bodies;w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d_backend());check(w,"exact chain cap");
    const auto moving=body(p::Motion::dynamic_body);check(e::ecs_set(f.ecs,ent,f.ids.body2d,&moving)==e::ECS_OK&&p::physics2d_step(w).status==p::PhysicsStatus::invalid_body,"zero-area dynamic chain rejected");
    const auto fixed=body(p::Motion::static_body);check(e::ecs_set(f.ecs,ent,f.ids.body2d,&fixed)==e::ECS_OK,"restore static");
    check(e::ecs_add(f.ecs,ent,f.ids.sensor2d,nullptr)==e::ECS_OK&&p::physics2d_step(w).status==p::PhysicsStatus::invalid_chain&&e::ecs_remove(f.ecs,ent,f.ids.sensor2d)==e::ECS_OK,"solid-only chain source");
    steps2(w,1);check(p::physics2d_stats(w).chain_segments==4&&ray2(w,{-3,0},{0,0}).entity==ent&&ray2(w,{3,0},{0,0}).entity==ent,"real closed loop including closing edge");
    p::OverlapQuery2D volume{circle(.3f),{{0,0},0},1,1};p::PhysicsVolumeHit2D volume_hits[4]{};uint32_t volume_count{};
    check(p::physics2d_query_overlap(w,volume,volume_hits,4,&volume_count).status==p::PhysicsStatus::ok&&!volume_count,"closed chain interior is not a solid polygon");
    volume.pose.position={-2,0};check(p::physics2d_query_overlap(w,volume,volume_hits,4,&volume_count).status==p::PhysicsStatus::ok&&volume_count==1&&volume_hits[0].entity==ent,"actual closed chain closing edge volume hit");
    const auto over=spawn_chain(f,src,{10,0});
    check(p::physics2d_step(w).status==p::PhysicsStatus::chain_capacity&&p::physics2d_stats(w).chains==1&&ray2(w,{-3,0},{0,0}).entity==ent,"active root capacity rejects before native mutation");
    check(e::ecs_despawn(f.ecs,over)==e::ECS_OK,"remove over-cap root");steps2(w,1);
    check(e::ecs_remove(f.ecs,ent,f.ids.chain_source2d)==e::ECS_OK&&p::physics2d_step(w).status==p::PhysicsStatus::invalid_chain&&ray2(w,{-3,0},{0,0}).hit,"missing source rejected, native unchanged");
    check(e::ecs_add(f.ecs,ent,f.ids.chain_source2d,&src)==e::ECS_OK,"restore source");steps2(w,1);
    const auto actor=spawn2(f,body(p::Motion::static_body),circle(.4f),{4,0});
    check(e::ecs_add(f.ecs,actor,f.ids.chain_source2d,&src)==e::ECS_OK&&p::physics2d_step(w).status==p::PhysicsStatus::invalid_chain,"chain source on primitive rejected");
    p::physics2d_destroy(w);a::asset_release(as.server,h);a::asset_server_destroy(as.server);e::ecs_destroy(f.ecs);
}
}
int main(){native_geometry_and_revision();one_sided_and_kinematic();attached_native_joint();loop_and_rejections();puts("Physics2D native terrain chain PASS");}
