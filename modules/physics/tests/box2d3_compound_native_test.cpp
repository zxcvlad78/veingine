#include "fixture2d.hpp"
#include "veingine/physics/box2d3.hpp"
#include "../src/box2d3_internal.hpp"

namespace p=veingine::physics;
namespace d=veingine::physics::box2d3_detail;
using namespace veingine::physics::test;
namespace {
struct Seen {uint32_t count{},slots{};};
bool volume(void *opaque,uint32_t slot){
    auto &s=*static_cast<Seen *>(opaque);
    check(slot<3&&!(s.slots&(1u<<slot)),"root returned at most once");
    ++s.count;s.slots|=1u<<slot;return true;
}
bool stop(void *opaque,uint32_t slot){volume(opaque,slot);return false;}
bool overlap(void *opaque,const p::BackendOverlap2D &pair){
    auto &s=*static_cast<Seen *>(opaque);
    check((pair.a==0&&pair.b==1)||(pair.a==1&&pair.b==0),"actual exact compound pair");
    check(!s.count,"sensor root pair emitted once");
    ++s.count;return true;
}
int native_overlaps(const d::Context &c,b2BodyId root){
    b2ShapeId shapes[2]{};check(b2Body_GetShapes(root,shapes,2)==2,"actual sensor fixture count");
    int count=0;
    for(const auto shape:shapes){
        b2ShapeId hits[4]{};
        const int n=b2Shape_GetSensorOverlaps(shape,hits,4);
        for(int i=0;i<n;++i)check(B2_ID_EQUALS(b2Shape_GetBody(hits[i]),c.bodies[1]),"native visitor exact compound root");
        count+=n;
    }
    return count;
}
void root_query_and_lifecycle(){
    const auto backend=p::box2d3_backend();auto cfg=config2_v3(3);cfg.gravity={};cfg.compounds={2,4,2};
    cfg.max_constraints=1;cfg.max_constraint_anchor=4;cfg.max_constraint_length=4;cfg.max_constraint_angle=4;
    auto *w=backend.create(cfg);check(w,"actual compound native context");
    auto &c=*static_cast<d::Context *>(w);
    check(!c.geometry_scratch&&!c.shape_scratch&&!c.seen_slots,"dormant native optional storage");
    const p::BackendCompoundChild2D zone[]{{circle(1),{{-.25f,0},0},nullptr},{circle(1),{{.25f,0},0},nullptr}};
    const p::BackendCompoundChild2D actor[]{{circle(.5f),{{-.25f,0},0},nullptr},{circle(.5f),{{.25f,0},0},nullptr}};
    const auto fixed=body(p::Motion2D::static_body),dynamic=body(p::Motion2D::dynamic_body);
    check(backend.add_compound(w,0,fixed,{{{},0},{}},zone,2,true)&&
        backend.add_compound(w,1,dynamic,{{{.3f,0},0},{}},actor,2,false)&&
        c.compound_roots==2&&c.compound_children==4&&c.multi_shape_bodies==2&&
        c.geometry_capacity==2&&c.shape_scratch_capacity==2&&!c.seen_slots,"actual native compound admission and lazy root dedup");
    check(!backend.add_compound(w,2,fixed,{{{},0},{}},zone,1,false)&&
        !backend.add_compound(w,2,fixed,{{{},0},{}},zone,0,false),"bounded configured root/child cap");
    check(backend.step(w,1.f/60.f)&&native_overlaps(c,c.bodies[0])==4,"actual SDK has four fixture overlaps");
    Seen seen{};check(backend.overlaps(w,overlap,&seen)&&seen.count==1&&c.seen_slots,"actual four fixture pairs deduplicate to one root");
    p::OverlapQuery2D q{circle(3),{{},0},1,1,p::SensorRayMode::include};
    c.seen_epoch=UINT32_MAX; // exercise epoch rollover and stale mark removal
    seen={};check(backend.query_overlap(w,q,UINT32_MAX,volume,&seen)&&seen.count==2&&seen.slots==3&&c.seen_epoch==1,"native multi-fixture volume returns two roots not four fixtures even across epoch rollover");
    seen={};q.sensors=p::SensorRayMode::only;
    check(backend.query_overlap(w,q,UINT32_MAX,volume,&seen)&&seen.count==1&&seen.slots==1,"native sensor-only multi-fixture volume");
    seen={};q.sensors=p::SensorRayMode::exclude;
    check(backend.query_overlap(w,q,UINT32_MAX,volume,&seen)&&seen.count==1&&seen.slots==2,"native solid-only multi-fixture volume");
    seen={};q.sensors=p::SensorRayMode::include;
    check(backend.query_overlap(w,q,1,volume,&seen)&&seen.count==1&&seen.slots==1,"ignore exact compound root");
    seen={};check(backend.query_overlap(w,q,UINT32_MAX,stop,&seen)&&seen.count==1,"native global early stop");
    p::BackendHit2D hit{};
    check(backend.raycast(w,{{.3f,3},{.3f,-3},1,1,p::SensorRayMode::exclude},&hit)&&hit.hit&&hit.slot==1,"native ray reports actual compound root");
    check(backend.sweep(w,{circle(.1f),{.3f,3},{.3f,-3},0,1,1,p::SensorRayMode::exclude},UINT32_MAX,&hit)&&hit.hit&&hit.slot==1,"native sweep reports actual compound root");
    p::Constraint2D rod{};rod.kind=p::ConstraintKind2D::distance;rod.length=.3f;
    check(backend.add_constraint(w,0,0,1,rod)&&backend.step(w,1.f/60.f)&&native_overlaps(c,c.bodies[0])==4,"SDK actual overlaps independent of suppressing joint");
    seen={};check(backend.overlaps(w,overlap,&seen)&&!seen.count,"root suppression via native joint, no duplicate sibling visits");
    check(backend.remove_constraint(w,0)&&backend.step(w,1.f/60.f),"remove actual joint");
    seen={};check(backend.overlaps(w,overlap,&seen)&&seen.count==1,"native overlap restored");
    check(backend.remove(w,1)&&c.compound_roots==1&&c.multi_shape_bodies==1,"retire native visitor shapes");
    seen={};check(backend.overlaps(w,overlap,&seen)&&!seen.count,"stale destroyed native shapes omitted before next step");
    check(backend.add_compound(w,1,dynamic,{{{.3f,0},0},{}},actor,1,false)&&
        c.compound_roots==2&&c.compound_children==3&&c.multi_shape_bodies==1,"one-child compound counts as root, not multi-proxy");
    seen={};check(backend.overlaps(w,overlap,&seen)&&!seen.count,"old overlap cannot resolve to recycled native generation");
    check(backend.remove(w,0)&&c.compound_roots==1&&c.compound_children==1&&!c.multi_shape_bodies&&
        backend.add(w,0,fixed,circle(1),{{{},0},{}},true)&&backend.step(w,1.f/60.f),"return to single-shape fast path with retained scratch");
    seen={};check(backend.overlaps(w,overlap,&seen)&&seen.count==1,"cached native hit buffer survives reduced shape budget");
    check(backend.remove(w,1)&&!c.compound_roots&&!c.compound_children,"single-child compound root retired exactly");
    backend.destroy(w);
}
void stale_multi_snapshot_budget(){
    const auto backend=p::box2d3_backend();auto cfg=config2_v3(2);cfg.gravity={};cfg.compounds={1,4,4};
    auto *w=backend.create(cfg);check(w,"native historical multi snapshot fixture");
    auto &c=*static_cast<d::Context *>(w);
    const p::BackendCompoundChild2D child[]{{circle(.2f),{{-.3f,0},0},nullptr},{circle(.2f),{{-.1f,0},0},nullptr},
        {circle(.2f),{{.1f,0},0},nullptr},{circle(.2f),{{.3f,0},0},nullptr}};
    const auto fixed=body(p::Motion2D::static_body);
    check(backend.add(w,0,fixed,circle(1),{{{},0},{}},true)&&
        backend.add_compound(w,1,fixed,{{{},0},{}},child,4,false)&&backend.step(w,1.f/60.f),"actual four native visitor shapes");
    b2ShapeId sensor{};check(b2Body_GetShapes(c.bodies[0],&sensor,1)==1&&b2Shape_GetSensorCapacity(sensor)==4,"actual SDK snapshot exceeds body count");
    check(backend.remove(w,1)&&!c.multi_shape_bodies,"retire last multi root before next solve");
    Seen s{};
    check(backend.overlaps(w,overlap,&s)&&!s.count,"stale larger historical snapshot accepted, destroyed shapes omitted");
    backend.destroy(w);
}
void native_mass_and_invalid_geometry(){
    const auto backend=p::box2d3_backend();auto cfg=config2_v3(1);cfg.gravity={};cfg.compounds={1,3,3};
    auto *w=backend.create(cfg);check(w,"native asymmetric compound world");
    auto &c=*static_cast<d::Context *>(w);
    auto b=body(p::Motion2D::dynamic_body);b.mass=5;
    const p::BackendCompoundChild2D children[]{{circle(.5f),{},nullptr},{circle(.25f),{{2,0},0},nullptr}};
    const p::BackendCompoundChild2D invalid[]{{circle(.5f),{},nullptr},{{p::Shape2D::edge,{1,0}},{{2,0},0},nullptr}};
    const p::BodyState2D state{{{},0},{{2,0},1}};
    check(!backend.add_compound(w,0,b,state,invalid,2,false)&&B2_IS_NULL(c.bodies[0])&&!c.compound_roots,"zero-area dynamic child rejected before native publication");
    const p::Polygon2D tiny{3,{{0,0},{.015f,0},{0,.015f}}};
    const p::BackendCompoundChild2D welded[]{{circle(.5f),{},nullptr},{{p::Shape2D::polygon,{}},{{2,0},0},&tiny}};
    check(!backend.add_compound(w,0,b,state,welded,2,false)&&B2_IS_NULL(c.bodies[0]),"native compound hull cannot silently weld authored vertices");
    check(backend.add_compound(w,0,b,state,children,2,false),"actual native compound mass");
    const auto mass=b2Body_GetMassData(c.bodies[0]);p::BodyState2D result{};
    check(fabsf(mass.mass-5)<.0001f&&fabsf(mass.center.x-.4f)<.0001f&&fabsf(mass.center.y)<.0001f&&
        fabsf(mass.rotationalInertia-3.73125f)<.001f&&backend.read(w,0,&result)&&
        result.velocity.linear.x==2&&result.velocity.angular==1,"actual native aggregate mass, inertia and COM velocity");
    printf("Box2D3 native compound mass %.5f COM %.5f %.5f inertia %.5f; four actual sensor pairs deduplicated\n",
        double(mass.mass),double(mass.center.x),double(mass.center.y),double(mass.rotationalInertia));
    check(backend.remove(w,0),"retire asymmetric native compound");
    const p::BackendCompoundChild2D inaccurate[]{{circle(.01f),{{4,0},0},nullptr},{circle(.01f),{{4.02f,0},0},nullptr}};
    check(!backend.add_compound(w,0,b,state,inaccurate,2,false)&&B2_IS_NULL(c.bodies[0]),
        "native aggregate positive but inaccurate inertia rejected");
    const p::Polygon2D triangle{3,{{0,0},{2,0},{0,1}}};
    const p::Pose2D local{{1.2f,-.3f},.4f};
    const p::BackendCompoundChild2D mixed[]{{circle(.5f),{{-1,0},0},nullptr},{{p::Shape2D::polygon,{}},local,&triangle}};
    check(backend.add_compound(w,0,b,state,mixed,2,false),"actual mixed rotated polygon/circle compound");
    const auto combined=b2Body_GetMassData(c.bodies[0]);
    const double area_circle=double(B2_PI)*.25,density=5./(area_circle+1);
    const double mc=density*area_circle,mp=density;
    const double px=local.position.x+cos(double(local.angle))*2./3-sin(double(local.angle))/3;
    const double py=local.position.y+sin(double(local.angle))*2./3+cos(double(local.angle))/3;
    const double cx=(-mc+mp*px)/5,cy=mp*py/5;
    const double ix=-1-cx,iy=-cy,jx=px-cx,jy=py-cy;
    const double inertia=mc*(.125+ix*ix+iy*iy)+mp*(5./18+jx*jx+jy*jy);
    check(fabs(combined.mass-5)<.0001&&fabs(combined.center.x-cx)<.0001&&fabs(combined.center.y-cy)<.0001&&
        fabs(combined.rotationalInertia-inertia)<.001,"actual mixed fixture native mass against analytic COM and inertia");
    printf("Box2D3 mixed compound COM %.5f %.5f inertia %.5f; inaccurate aggregate rejected\n",
        double(combined.center.x),double(combined.center.y),double(combined.rotationalInertia));
    backend.destroy(w);
}
}
int main(){root_query_and_lifecycle();stale_multi_snapshot_budget();native_mass_and_invalid_geometry();puts("Box2D3 native compound mass, query/dedup, bounds and exact lifecycle PASS");}
