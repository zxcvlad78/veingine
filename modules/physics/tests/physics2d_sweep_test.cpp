#include "fixture2d.hpp"
namespace p=veingine::physics;namespace e=veingine::ecs;namespace s=veingine::scene;
using namespace veingine::physics::test;
namespace {
p::Sweep2D cast(p::Collider2D shape,p::Vec2 from,p::Vec2 to){return {shape,from,to,0,1,1};}
p::PhysicsHit2D sweep(p::PhysicsWorld2D *w,const p::Sweep2D &q,e::EcsEntity ignore={}){
    p::PhysicsHit2D h{};check(p::physics2d_sweep(w,q,&h,ignore).status==p::PhysicsStatus::ok,"real native 2D sweep");return h;
}
void native_primitives_and_filters(){
    auto f=fixture();auto cfg=config2(4);cfg.gravity={};
    const auto wall=spawn2(f,body(p::Motion::static_body),rectangle({.1f,.5f}),{0,0});
    const auto sensor=spawn2(f,body(p::Motion::static_body),rectangle({.1f,.5f}),{-1.5f,0});
    check(e::ecs_add(f.ecs,sensor,f.ids.sensor2d,nullptr)==e::ECS_OK,"actual sensor");
    const auto filtered=spawn2(f,body(p::Motion::static_body,2,2),rectangle({.1f,.5f}),{-2,0});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d_backend());check(w,"native sweep world");steps2(w,1);
    auto q=cast(circle(.2f),{-3,0},{3,0});
    const auto ball=sweep(w,q);
    check(ball.hit&&ball.entity==wall&&!ball.sensor&&fabsf(ball.fraction-.45f)<.005f&&fabsf(ball.position.x+.1f)<.025f&&ball.normal.x<-.98f,"circle TOI against true wall");
    q.from.y=q.to.y=.65f;const auto grazing=sweep(w,q);
    check(!ray2(w,{-3,.65f},{3,.65f}).hit&&grazing.hit&&grazing.entity==wall&&grazing.normal.y>.4f&&grazing.fraction>.44f&&grazing.fraction<.49f,"circle corner hits where point ray misses");
    q.from.y=q.to.y=.75f;check(!sweep(w,q).hit,"circle beyond actual contour misses");
    q.from.y=q.to.y=0;q.sensors=p::SensorRayMode::include;
    auto h=sweep(w,q);check(h.hit&&h.entity==sensor&&h.sensor&&fabsf(h.fraction-.2f)<.005f,"nearest enabled sensor");
    q.sensors=p::SensorRayMode::only;check(sweep(w,q).entity==sensor&&!sweep(w,q,sensor).hit,"sensor-only and ignored actual sensor");
    q.sensors=p::SensorRayMode::include;check(sweep(w,q,sensor).entity==wall,"ignore exact sensor, find wall");
    q.group=q.mask=2;check(sweep(w,q).entity==filtered,"mutual group/mask");
    q.group=q.mask=1;q.sensors=p::SensorRayMode::exclude;
    auto b=cast(rectangle({.4f,.1f}),{-3,0},{3,0});
    const auto long_box=sweep(w,b);b.angle=1.57079632679f;const auto rotated=sweep(w,b);
    check(long_box.hit&&rotated.hit&&long_box.entity==wall&&rotated.entity==wall&&fabsf(long_box.fraction-2.5f/6)<.008f&&fabsf(rotated.fraction-2.8f/6)<.008f,"true oriented cast box extent");
    // Start overlapping actual wall; it is ignored per candidate, not an
    // invented contact at fraction zero. Sensor further on still found.
    q.from={0,0};q.to={-3,0};q.sensors=p::SensorRayMode::include;
    h=sweep(w,q);check(h.hit&&h.entity==sensor&&h.fraction>0,"initial overlap skipped, later target found");
    q.sensors=p::SensorRayMode::exclude;check(!sweep(w,q).hit,"only initial solid overlap is not a sweep hit");
    printf("2D native circle %.5f, grazing %.5f, oriented boxes %.5f/%.5f; initial overlap ignored\n",double(ball.fraction),double(grazing.fraction),double(long_box.fraction),double(rotated.fraction));
    q=cast(circle(.2f),{-3,0},{3,0});
    p::PhysicsHit2D untouched{wall,.8f,{}, {},true,false};
    auto invalid=q;invalid.shape.dimensions.x=-1;
    check(p::physics2d_sweep(w,invalid,&untouched).status==p::PhysicsStatus::invalid&&untouched.fraction==.8f,"invalid shape preserves output");
    invalid=q;invalid.from=invalid.to;check(p::physics2d_sweep(w,invalid,&untouched).status==p::PhysicsStatus::invalid,"zero translation rejected");
    invalid=q;invalid.from={};invalid.to={1e-30f,0};check(p::physics2d_sweep(w,invalid,&untouched).status==p::PhysicsStatus::invalid&&
        p::physics2d_raycast(w,{{},{1e-30f,0},1,1},&untouched).status==p::PhysicsStatus::invalid&&untouched.fraction==.8f,"underflow planar normalization rejected for both queries");
    invalid=q;invalid.angle=NAN;check(p::physics2d_sweep(w,invalid,&untouched).status==p::PhysicsStatus::invalid,"nonfinite orientation");
    invalid=q;invalid.sensors=p::SensorRayMode(255);check(p::physics2d_sweep(w,invalid,&untouched).status==p::PhysicsStatus::invalid,"bad sensor mode");
    invalid=q;invalid.group=65536;check(p::physics2d_sweep(w,invalid,&untouched).status==p::PhysicsStatus::invalid,"native filter width");
    invalid=q;invalid.shape={p::Shape2D::chain,{}};check(p::physics2d_sweep(w,invalid,&untouched).status==p::PhysicsStatus::unsupported,"no chain cast source approximation");
    invalid=q;invalid.shape={p::Shape2D::compound,{}};check(p::physics2d_sweep(w,invalid,&untouched).status==p::PhysicsStatus::unsupported,"no compound cast source approximation");
    q.mask=0;check(!sweep(w,q).hit,"empty filter mask");q.mask=1;
    check(e::ecs_despawn(f.ecs,wall)==e::ECS_OK,"actual target removed before synchronization");
    check(p::physics2d_sweep(w,q,&untouched).status==p::PhysicsStatus::stale&&untouched.fraction==.8f,"stale hit fails closed");
    check(p::physics2d_sweep(w,q,&untouched,wall).status==p::PhysicsStatus::stale,"stale ignored entity rejected");
    check(p::physics2d_sweep(w,q,&untouched,{1,0}).status==p::PhysicsStatus::invalid,"malformed ignore ID");
    const auto replacement=spawn2(f,body(p::Motion::static_body),rectangle({.1f,.5f}),{0,0});
    check(replacement.index==wall.index&&replacement.generation!=wall.generation&&p::physics2d_sweep(w,q,&untouched).status==p::PhysicsStatus::stale,"recycled ECS index cannot resolve old native hit");
    steps2(w,1);check(sweep(w,q).entity==replacement,"actual rebound current generation");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void convex_and_compound(){
    auto f=fixture();auto cfg=config2(5);cfg.gravity={};cfg.compounds={1,2,2};cfg.max_polygons=1;
    const auto root=spawn2(f,body(p::Motion::static_body),{p::Shape2D::compound,{}},{0,0});
    for(uint32_t i=0;i<2;++i){
        e::EcsEntity child{};const s::Parent relation{root};s::Transform local{};local.translation.x=i?2.f:-2.f;
        const auto shape=rectangle({.5f,.5f});
        check(e::ecs_spawn(f.ecs,{&f.ids.compound_child2d,1},&child)==e::ECS_OK&&e::ecs_set(f.ecs,child,f.ids.collider2d,&shape)==e::ECS_OK&&
            e::ecs_set(f.ecs,child,f.scene.local,&local)==e::ECS_OK&&e::ecs_set(f.ecs,child,f.scene.parent,&relation)==e::ECS_OK,"authored compound fixtures");
    }
    const auto outside=spawn2(f,body(p::Motion::static_body,2,2),circle(.05f),{.85f,5.1f});
    const auto inside=spawn2(f,body(p::Motion::static_body,4,4),circle(.05f),{.1f,5.1f});
    const auto polygon_target=spawn2(f,body(p::Motion::static_body),{p::Shape2D::polygon,{}},{10,0});
    const p::Polygon2D authored{3,{{0,0},{2,0},{0,1}}};
    check(e::ecs_add(f.ecs,polygon_target,f.ids.polygon2d,&authored)==e::ECS_OK,"actual polygon target source");
    const auto edge=spawn2(f,body(p::Motion::static_body),{p::Shape2D::edge,{1,0}},{15,0});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d_backend());check(w,"real compound and polygon cast");steps2(w,1);
    auto q=cast(circle(.2f),{0,3},{0,-3});check(!sweep(w,q).hit,"compound gap not root AABB");
    q.from.x=q.to.x=-2;auto h=sweep(w,q);check(h.entity==root&&fabsf(h.position.y-.5f)<.025f&&h.normal.y>.98f,"true compound child geometry");
    q.from={-2,0};q.to={3,0};h=sweep(w,q);check(h.entity==root&&h.fraction>.6f&&h.fraction<.7f&&!sweep(w,q,root).hit,"skip overlapping first child but contact later child of same root");
    const p::Polygon2D triangle{3,{{0,0},{1,0},{0,1}}};
    q=cast({p::Shape2D::polygon,{}},{0,4},{0,4.4f});q.polygon=&triangle;q.group=q.mask=2;
    check(!sweep(w,q).hit,"true swept triangle excludes enclosing AABB corner");
    auto box_query=cast(rectangle({.5f,.5f}),{.5f,4.5f},{.5f,4.9f});box_query.group=box_query.mask=2;
    check(sweep(w,box_query).entity==outside,"enclosing box would hit actual corner target");
    q.group=q.mask=4;const auto tri=sweep(w,q);check(tri.entity==inside&&tri.fraction>0&&tri.fraction<.9f,"actual convex triangle hits supported sloped edge");
    auto bad=triangle;bad.vertices[2]={2,0};q.polygon=&bad;p::PhysicsHit2D untouched{inside,.7f,{}, {},true,false};
    check(p::physics2d_sweep(w,q,&untouched).status==p::PhysicsStatus::invalid&&untouched.fraction==.7f,"degenerate polygon source rejected before native");
    q.polygon=nullptr;check(p::physics2d_sweep(w,q,&untouched).status==p::PhysicsStatus::invalid,"missing polygon source");
    q=cast(circle(.2f),{0,1},{0,2});q.polygon=&triangle;check(p::physics2d_sweep(w,q,&untouched).status==p::PhysicsStatus::invalid,"unused polygon source rejected");
    auto target_cast=cast(circle(.1f),{11,3},{11,-2});const auto slope=sweep(w,target_cast);
    check(slope.entity==polygon_target&&fabsf(slope.position.y-.5f)<.1f&&slope.normal.y>.8f,"actual convex target slope");
    target_cast.from={11.8f,1.8f};target_cast.to={11.8f,.8f};check(!sweep(w,target_cast).hit,"polygon target bounding corner is empty");
    target_cast.from={15,2};target_cast.to={15,-2};check(sweep(w,target_cast).entity==edge,"actual standalone edge front sweep");
    target_cast.from={15,-2};target_cast.to={15,2};check(sweep(w,target_cast).entity==edge,"actual two-sided edge reverse sweep");
    target_cast.from={16.3f,2};target_cast.to={16.3f,-2};check(!sweep(w,target_cast).hit,"finite edge endpoint not extended");
    printf("2D native compound later-child fraction %.5f, actual triangle sloped support %.5f\n",double(h.fraction),double(tri.fraction));
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void moving_and_query_independent(){
    auto a=fixture(),b=fixture();auto cfg=config2(3);cfg.gravity={};cfg.max_contact_pairs=3;
    auto setup=[](Fixture &f,e::EcsEntity *kin){
        spawn2(f,body(p::Motion::static_body),rectangle({.1f,2}),{2,0});
        const auto ent=spawn2(f,body(p::Motion::dynamic_body),circle(.25f),{-2,0},7,0,{{60,0},0});
        *kin=spawn2(f,body(p::Motion::kinematic_body),circle(.25f),{-2,3},7,0,{{60,0},0});
        return ent;
    };
    e::EcsEntity ka{},kb{};const auto ea=setup(a,&ka),eb=setup(b,&kb);
    auto *wa=p::physics2d_create(a.ecs,a.scene,a.ids,cfg,p::box2d_backend()),*wb=p::physics2d_create(b.ecs,b.scene,b.ids,cfg,p::box2d_backend());check(wa&&wb,"actual moving worlds");
    steps2(wa,1);steps2(wb,1);
    check(fabsf(pose(b,eb).translation.x+1)<.01f&&fabsf(pose(b,kb).translation.x+1)<.01f,"native final moving targets");
    const auto q=cast(circle(.15f),{-1,1},{-1,-1});check(sweep(wb,q).entity==eb&&sweep(wb,q,eb).hit==false,"committed actual dynamic pose and ignore");
    auto old=q;old.from.x=old.to.x=-2;check(!sweep(wb,old).hit,"old dynamic pose not queried");
    const auto kq=cast(circle(.15f),{-1,4},{-1,2});check(sweep(wb,kq).entity==kb,"committed actual kinematic pose");
    for(uint32_t i=0;i<10;++i){
        steps2(wa,1);steps2(wb,1);
        const auto pos=pose(b,eb);auto probe=cast(circle(.15f),{pos.translation.x,pos.translation.y+1},{pos.translation.x,pos.translation.y-1});
        (void)sweep(wb,probe);(void)ray2(wb,probe.from,probe.to);
        const auto x=pose(a,ea),y=pose(b,eb);const auto va=velocity2(a,ea),vb=velocity2(b,eb);
        check(x.translation.x==y.translation.x&&x.translation.y==y.translation.y&&va.linear.x==vb.linear.x&&va.linear.y==vb.linear.y&&
            p::physics2d_stats(wa).contact_pairs==p::physics2d_stats(wb).contact_pairs,"query interleaving leaves native trajectory and committed contacts unchanged");
    }
    p::physics2d_destroy(wa);p::physics2d_destroy(wb);e::ecs_destroy(a.ecs);e::ecs_destroy(b.ecs);
}
bool wrong_normal(void *,const p::Sweep2D &,uint32_t,p::BackendHit2D *out){*out={0,.5f,{},{10,0},true};return true;}
bool wrong_filter(void *,const p::Sweep2D &,uint32_t,p::BackendHit2D *out){*out={0,.5f,{},{-1,0},true};return true;}
bool wrong_hit(void *,const p::Sweep2D &,uint32_t slot,p::BackendHit2D *out){*out={slot,.5f,{},{-1,0},true};return true;}
void optional_backend_and_bad_result(){
    auto f=fixture();auto cfg=config2(1);cfg.gravity={};const auto ent=spawn2(f,body(p::Motion::static_body),circle(.5f),{0,0});
    auto backend=p::box2d_backend();backend.capabilities&=~p::physics2d_sweeps;backend.sweep=nullptr;
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"optional absent native sweeps");steps2(w,1);
    const auto q=cast(circle(.2f),{-2,0},{2,0});p::PhysicsHit2D untouched{ent,.7f,{}, {},true,false};
    check(p::physics2d_sweep(w,q,&untouched).status==p::PhysicsStatus::unsupported&&untouched.fraction==.7f,"missing capability fail closed");
    p::physics2d_destroy(w);backend=p::box2d_backend();backend.sweep=wrong_normal;
    w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"incorrect normal backend fixture");steps2(w,1);
    check(p::physics2d_sweep(w,q,&untouched).status==p::PhysicsStatus::backend_failed&&p::physics2d_stats(w).faulted&&untouched.fraction==.7f,"nonunit normal backend result faults");
    p::physics2d_destroy(w);backend=p::box2d_backend();backend.sweep=wrong_filter;
    w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"incorrect filter backend fixture");steps2(w,1);
    auto masked=q;masked.mask=0;
    check(p::physics2d_sweep(w,masked,&untouched).status==p::PhysicsStatus::backend_failed&&p::physics2d_stats(w).faulted&&untouched.fraction==.7f,"invalid filtered backend hit faults without publishing");
    p::physics2d_destroy(w);backend=p::box2d_backend();backend.sweep=wrong_hit;
    w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"trusted backend fixture");steps2(w,1);
    check(p::physics2d_sweep(w,q,&untouched,ent).status==p::PhysicsStatus::backend_failed&&p::physics2d_stats(w).faulted&&untouched.fraction==.7f,"backend returning ignored slot faults without publishing");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
}
int main(){native_primitives_and_filters();convex_and_compound();moving_and_query_independent();optional_backend_and_bad_result();puts("Native 2D convex sweeps PASS");}
