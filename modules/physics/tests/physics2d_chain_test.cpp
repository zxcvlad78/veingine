#include "fixture2d.hpp"
#include "native_contact_pairs.hpp"
#include "veingine/physics/box2d3.hpp"
#if defined(VEINGINE_PHYSICS_HAS_BOX2D3)
#include "../src/box2d3_internal.hpp"
#endif
#include "veingine/assets/server.hpp"
#include "veingine/assets/binary.hpp"
#include <unistd.h>
namespace p=veingine::physics;namespace e=veingine::ecs;namespace s=veingine::scene;namespace a=veingine::assets;
using namespace veingine::physics::test;
namespace {
p::Backend2D native_backend(){
#if defined(VEINGINE_PHYSICS_HAS_BOX2D3)
    return p::box2d3_backend();
#else
    return p::box2d_backend();
#endif
}
bool substep_solver(){return bool(native_backend().capabilities&p::physics2d_substep_solver);}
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
    auto cfg=substep_solver()?config2_v3(bodies):config2(bodies);cfg.chains={as.server,as.type,chains,vertices,segments};cfg.max_overlap_pairs=8;cfg.max_contact_pairs=8;return cfg;
}
struct Spy {uint32_t added{},removed{};} spy;
bool add(void *ctx,uint32_t slot,const p::RigidBody2D &b,const p::BodyState2D &s,const a::ChainData2D &d){
    ++spy.added;return native_backend().add_chain(ctx,slot,b,s,d);
}
bool remove(void *ctx,uint32_t slot){++spy.removed;return native_backend().remove(ctx,slot);}
p::Backend2D backend(){spy={};auto result=native_backend();result.add_chain=add;result.remove=remove;return result;}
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
    check(substep_solver()?!back.hit:(back.entity==ground&&back.normal.y<-.8f&&fabsf(back.position.y-.5f)<.001f),"native v3 chain ray one-sided; v2 two-sided, both true SDK semantics");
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
    auto cfg=chain_config(as);auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,native_backend());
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
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,native_backend());check(w&&p::physics2d_step(w).status==p::PhysicsStatus::chain_capacity&&!p::physics2d_stats(w).bodies,"aggregate segment budget atomic");
    p::physics2d_destroy(w);cfg.chains.max_segments=4;cfg.max_query_hits=cfg.max_bodies;w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,native_backend());check(w,"exact chain cap");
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
#if defined(VEINGINE_PHYSICS_HAS_BOX2D3)
namespace nd=veingine::physics::box2d3_detail;
bool same(b2Vec2 v,a::ChainPoint2D b){return v.x==b.x&&v.y==b.y;}
void exact_segments(nd::Context &c,uint32_t slot,const a::ChainData2D &data){
    const bool loop=data.kind==a::ChainKind2D::loop;
    const uint32_t segments=data.count-(loop?0u:1u);
    b2ShapeId shapes[8]{};
    check(segments<=8&&b2Body_GetShapes(c.bodies[slot],shapes,8)==int(segments),"actual SDK segment count");
    bool seen[8]{};
    for(uint32_t s=0;s<segments;++s){
        check(b2Shape_GetType(shapes[s])==b2_chainSegmentShape&&b2Shape_AreSensorEventsEnabled(shapes[s]),"real chain segment, enabled sensor visitor");
        const auto v=b2Shape_GetChainSegment(shapes[s]);
        uint32_t index=segments;
        for(uint32_t j=0;j<segments;++j)if(same(v.segment.point1,data.vertices[j])&&same(v.segment.point2,data.vertices[(j+1)%data.count]))index=j;
        check(index<segments&&!seen[index],"each actual authored directed edge exactly once");
        seen[index]=true;
        const auto previous=index?data.vertices[index-1]:(loop?data.vertices[data.count-1]:data.previous);
        const auto next=index+2<data.count?data.vertices[index+2]:(loop?data.vertices[(index+2)%data.count]:data.next);
        check(same(v.ghost1,previous)&&same(v.ghost2,next),"exact authored neighbouring ghost points");
    }
}
struct RawSeen {uint32_t count{},slot{};};
bool volume_seen(void *opaque,uint32_t slot){auto &s=*static_cast<RawSeen *>(opaque);++s.count;s.slot=slot;return true;}
bool overlap_seen(void *opaque,const p::BackendOverlap2D &pair){
    auto &s=*static_cast<RawSeen *>(opaque);check((pair.a==0&&pair.b==1)||(pair.a==1&&pair.b==0),"native chain/sensor root identity");++s.count;return true;
}
void native_chain_geometry(){
    const auto as=make_assets();
    const auto h=request(as,"native/terrain.chain",terrain);
    const auto *data=static_cast<const a::ChainData2D *>(a::asset_get(as.server,h,as.type));
    const a::ChainPoint2D loop_vertices[]{{-2,-2},{2,-2},{2,2},{-2,2}};
    const a::ChainData2D loop_author{loop_vertices,4,a::ChainKind2D::loop};
    const auto lh=request(as,"native/loop.chain",loop_author);
    const auto *loop=static_cast<const a::ChainData2D *>(a::asset_get(as.server,lh,as.type));
    const a::ChainPoint2D triangle_vertices[]{{-2,-2},{2,-2},{0,2}};
    const a::ChainData2D triangle_author{triangle_vertices,3,a::ChainKind2D::loop};
    const auto th=request(as,"native/triangle.chain",triangle_author);
    const auto *triangle=static_cast<const a::ChainData2D *>(a::asset_get(as.server,th,as.type));
    const a::ChainPoint2D line_vertices[]{{2,0},{-2,0}};
    const a::ChainData2D line_author{line_vertices,2,a::ChainKind2D::open,{4,0},{-4,0}};
    const auto lineh=request(as,"native/line.chain",line_author);
    const auto *line=static_cast<const a::ChainData2D *>(a::asset_get(as.server,lineh,as.type));
    auto cfg=chain_config(as,3,1,16,16);cfg.gravity={};
    const auto backend=native_backend();auto *w=backend.create(cfg);check(w,"native chain exact root fixture");
    auto &c=*static_cast<nd::Context *>(w);
    check(!c.chain_points&&!c.shape_scratch&&!c.seen_slots,"no dormant chain scratch");
    const auto fixed=body(p::Motion::static_body);
    check(!backend.add_chain(w,0,fixed,{{{},0},{}},*triangle)&&!c.chain_roots&&
        B2_IS_NULL(c.bodies[0]),"native SDK requires four loop points; no silently padded triangle");
    check(backend.add_chain(w,0,fixed,{{{},0},{}},*data)&&c.chain_roots==1&&c.chain_segments==4&&c.multi_shape_bodies==1,"actual open native chain with four segments");
    exact_segments(c,0,*data);
    check(!backend.add_chain(w,2,fixed,{{{},0},{}},*line),"native root budget");
    RawSeen roots{};const p::OverlapQuery2D volume{rectangle({6,.25f}),{{},0},1,1,p::SensorRayMode::exclude};
    check(backend.query_overlap(w,volume,UINT32_MAX,volume_seen,&roots)&&roots.count==1&&roots.slot==0,"many actual chain segments one volume root");
    check(backend.add(w,1,fixed,circle(.5f),{{{0,1.05f},0},{}},true)&&backend.step(w,1.f/60.f),"actual chain visitor sensor");
    b2ShapeId sensor{};check(b2Body_GetShapes(c.bodies[1],&sensor,1)==1&&b2Shape_GetSensorCapacity(sensor)>=2,"actual multiple chain shape overlap");
    roots={};check(backend.overlaps(w,overlap_seen,&roots)&&roots.count==1,"native chain sensor dedup");
    const auto old=c.bodies[0];check(backend.remove(w,0)&&!c.chain_roots&&!c.chain_segments&&!c.multi_shape_bodies,"retire exact multi chain root");
    roots={};check(backend.overlaps(w,overlap_seen,&roots)&&!roots.count,"stale prior chain snapshot skipped");
    check(backend.add_chain(w,0,fixed,{{{},0},{}},*line)&&!B2_ID_EQUALS(old,c.bodies[0])&&c.chain_segments==1&&!c.multi_shape_bodies,"actual one-segment chain reuses root, no ghost fixture");
    exact_segments(c,0,*line);
    roots={};check(backend.overlaps(w,overlap_seen,&roots)&&!roots.count,"stale prior shape IDs cannot resolve recycled native chain");
    check(backend.remove(w,0)&&backend.add_chain(w,0,fixed,{{{10,0},0},{}},*loop)&&c.chain_segments==4,"actual closed chain root");
    exact_segments(c,0,*loop);
    p::BackendHit2D hit{};
    check(backend.raycast(w,{{7,0},{10,0},1,1},&hit)&&hit.hit&&hit.slot==0&&backend.raycast(w,{{10,0},{7,0},1,1},&hit)&&!hit.hit,"native one-sided closed-loop ray exterior/ interior");
    backend.destroy(w);
    a::asset_release(as.server,h);a::asset_release(as.server,lh);a::asset_release(as.server,th);a::asset_release(as.server,lineh);a::asset_server_destroy(as.server);
}
void native_chain_ccd_and_limit(){
    const auto as=make_assets();
    const a::ChainPoint2D line_vertices[]{{3,0},{-3,0}};
    const a::ChainData2D line_author{line_vertices,2,a::ChainKind2D::open,{4,0},{-4,0}};
    const auto h=request(as,"native/ccd.chain",line_author);
    const auto *line=static_cast<const a::ChainData2D *>(a::asset_get(as.server,h,as.type));
    auto cfg=chain_config(as,2,1,16,16);cfg.gravity={};cfg.native_substeps=1;cfg.max_polygons=1;
    const auto backend=native_backend();auto *w=backend.create(cfg);check(w,"native chain fast-body fixture");
    const auto fixed=body(p::Motion::static_body),dynamic=body(p::Motion::dynamic_body);
    check(backend.add_chain(w,0,fixed,{{{},0},{}},*line),"actual finite chain");
    const p::BodyState2D front{{{0,.6f},0},{{0,-90},0}};
    const p::BodyState2D back{{{0,-.6f},0},{{0,90},0}};
    p::BodyState2D result{};
    check(backend.add(w,1,dynamic,circle(.1f),front,false)&&backend.step(w,1.f/60.f)&&backend.read(w,1,&result)&&
        result.pose.position.y>.05f&&result.pose.position.y<.6f,"actual native default static CCD front-side circle");
    const float stopped=result.pose.position.y;
    check(backend.remove(w,1)&&backend.add(w,1,dynamic,circle(.1f),back,false)&&backend.step(w,1.f/60.f)&&
        backend.read(w,1,&result)&&result.pose.position.y>.7f,"native back-side continuous circle passes one-sided chain");
    const float through=result.pose.position.y;
    const p::Polygon2D polygon{4,{{-.1f,-.1f},{.1f,-.1f},{.1f,.1f},{-.1f,.1f}}};
    check(backend.remove(w,1)&&backend.add_polygon(w,1,dynamic,front,polygon,false)&&backend.configure_ccd(w,1,true)&&
        backend.step(w,1.f/60.f)&&backend.read(w,1,&result)&&result.pose.position.y>.05f&&result.pose.position.y<.6f,
        "actual native bullet polygon stops on chain front");
    const float poly_stop=result.pose.position.y;
    check(backend.remove(w,1)&&backend.add_polygon(w,1,dynamic,back,polygon,false)&&backend.configure_ccd(w,1,true)&&
        backend.step(w,1.f/60.f)&&backend.read(w,1,&result)&&result.pose.position.y>.7f,"native bullet polygon passes back side");
    printf("Box2D3 chain CCD circle front %.5f back %.5f polygon front %.5f back %.5f\n",
        double(stopped),double(through),double(poly_stop),double(result.pose.position.y));
    backend.destroy(w);
    const a::ChainPoint2D triangle_vertices[]{{-2,-2},{2,-2},{0,2}};
    const a::ChainData2D triangle_author{triangle_vertices,3,a::ChainKind2D::loop};
    const auto th=request(as,"native/limit.chain",triangle_author);
    auto f=fixture();const auto actor=spawn_chain(f,source("native/limit.chain",th),{2,3});
    auto *world=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend);check(world,"actual authored triangle loop admission fixture");
    const auto error=p::physics2d_step(world);
    check(error.status==p::PhysicsStatus::backend_failed&&p::physics2d_stats(world).faulted&&
        pose(f,actor).translation.x==2&&pose(f,actor).translation.y==3,"native minimum-loop rejection never publishes fake geometry or ECS pose");
    p::physics2d_destroy(world);e::ecs_destroy(f.ecs);
    a::asset_release(as.server,h);a::asset_release(as.server,th);a::asset_server_destroy(as.server);
}
struct Witnesses {p::BackendContact2D values[16]{};bool seen[16]{};uint32_t count{},matched{};};
bool exact_contact(void *opaque,const p::BackendContact2D &p){
    auto &w=*static_cast<Witnesses *>(opaque);
    for(uint32_t i=0;i<w.count;++i){
        const auto &x=w.values[i];
        if(!w.seen[i]&&p.a==x.a&&p.b==x.b&&p.point.x==x.point.x&&p.point.y==x.point.y&&
            p.normal_a_to_b.x==x.normal_a_to_b.x&&p.normal_a_to_b.y==x.normal_a_to_b.y&&
            p.separation==x.separation&&p.normal_impulse==x.normal_impulse){
            w.seen[i]=true;++w.matched;return true;
        }
    }
    check(false,"actual chain final geometry and stored native feature impulse");return false;
}
void native_chain_contact_oracle(bool slope=false){
    const auto as=make_assets();const auto h=request(as,"native/contact.chain",terrain);
    const auto *data=static_cast<const a::ChainData2D *>(a::asset_get(as.server,h,as.type));
    auto cfg=chain_config(as,3,1,16,16);cfg.max_polygons=1;
    const auto backend=native_backend();auto *w=backend.create(cfg);check(w,"actual native chain contact oracle");
    auto &c=*static_cast<nd::Context *>(w);
    const auto fixed=body(p::Motion::static_body),dynamic=body(p::Motion::dynamic_body);
    const p::Polygon2D bevel{8,{{-.5f,-.3f},{-.3f,-.5f},{.3f,-.5f},{.5f,-.3f},{.5f,.3f},{.3f,.5f},{-.3f,.5f},{-.5f,.3f}}};
    check(backend.add_chain(w,0,fixed,{{{},0},{}},*data)&&
        backend.add(w,1,dynamic,circle(.3f),{{{-4,3},0},{}},false)&&
        backend.add_polygon(w,2,dynamic,{{{slope?1.f:4.f,3},.28f},{}},bevel,false),"actual native chain, circle and polygon");
    uint32_t circles=0,polygons=0,positive=0,unmatched=0,sloped_features=0;
    for(uint32_t tick=0;tick<240;++tick){
        check(backend.step(w,1.f/60.f),"actual native chain step");
        Witnesses expected{};
        for(uint32_t root=1;root<3;++root){
            b2ContactData stored[8]{};const int n=b2Body_GetContactData(c.bodies[root],stored,8);
            for(int j=0;j<n;++j){
                const auto &d=stored[j];const auto ba=b2Shape_GetBody(d.shapeIdA),bb=b2Shape_GetBody(d.shapeIdB);
                check(B2_ID_EQUALS(ba,c.bodies[0])&&B2_ID_EQUALS(bb,c.bodies[root])&&b2Shape_GetType(d.shapeIdA)==b2_chainSegmentShape,"actual native chain canonical pair");
                const auto chain=b2Shape_GetChainSegment(d.shapeIdA);const auto xa=b2Body_GetTransform(ba),xb=b2Body_GetTransform(bb);
                b2Manifold final{};
                if(root==1){const auto circle=b2Shape_GetCircle(d.shapeIdB);final=b2CollideChainSegmentAndCircle(&chain,xa,&circle,xb);}
                else{const auto polygon=b2Shape_GetPolygon(d.shapeIdB);b2SimplexCache cache{};final=b2CollideChainSegmentAndPolygon(&chain,xa,&polygon,xb,&cache);}
                for(int k=0;k<final.pointCount;++k){
                    const auto &p=final.points[k];if(p.separation>0){++positive;continue;}
                    bool matched=false;
                    for(int m=0;m<d.manifold.pointCount;++m){
                        const auto &stored_point=d.manifold.points[m];if(stored_point.id!=p.id)continue;
                        check(expected.count<16,"bounded actual native witnesses");
                        expected.values[expected.count++]={0,root,{p.point.x,p.point.y},{final.normal.x,final.normal.y},p.separation,stored_point.normalImpulse};
                        if(root==1)++circles;else{++polygons;if(fabsf(final.normal.x)>.1f)++sloped_features;}matched=true;break;
                    }
                    if(!matched)++unmatched;
                }
            }
        }
        check(backend.contacts(w,exact_contact,&expected)&&expected.matched==expected.count,"all real chain feature witnesses exactly matched");
        verify_native_pairs(backend,w,expected.values,expected.count);
    }
    check(circles&&polygons&&(!slope||sloped_features),"actual chain/circle and chain/polygon contacts observed, including slope");
    printf("Box2D3 chain native oracle slope=%d: %u circle and %u polygon exact witnesses, %u sloped features, %u positive excluded, %u unmatched excluded\n",int(slope),circles,polygons,sloped_features,positive,unmatched);
    backend.destroy(w);a::asset_release(as.server,h);a::asset_server_destroy(as.server);
}
#endif

}
int main(){native_geometry_and_revision();one_sided_and_kinematic();attached_native_joint();loop_and_rejections();
#if defined(VEINGINE_PHYSICS_HAS_BOX2D3)
    native_chain_geometry();native_chain_ccd_and_limit();native_chain_contact_oracle();native_chain_contact_oracle(true);
#endif
    puts("Physics2D native terrain chain PASS");}
