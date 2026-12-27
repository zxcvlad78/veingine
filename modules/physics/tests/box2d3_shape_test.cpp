#include "fixture2d.hpp"
#include "veingine/physics/box2d3.hpp"
#include "../src/box2d3_internal.hpp"

namespace p=veingine::physics;
namespace d=veingine::physics::box2d3_detail;
using namespace veingine::physics::test;
namespace {
b2ShapeId shape(const d::Context &c,uint32_t slot){
    b2ShapeId result{};
    check(b2Body_GetShapes(c.bodies[slot],&result,1)==1&&b2Shape_IsValid(result),"actual single native shape");
    return result;
}
struct Slots {uint32_t count{},slot{};};
bool volume(void *opaque,uint32_t slot){
    auto &s=*static_cast<Slots *>(opaque);++s.count;s.slot=slot;return true;
}
bool overlap(void *opaque,const p::BackendOverlap2D &pair){
    auto &s=*static_cast<Slots *>(opaque);
    check((pair.a==0&&pair.b==1)||(pair.a==1&&pair.b==0),"actual segment sensor root IDs");
    ++s.count;return true;
}
void native_polygon(){
    const auto backend=p::box2d3_backend();auto cfg=config2_v3(1);cfg.gravity={};cfg.max_polygons=1;
    auto *w=backend.create(cfg);check(w,"native polygon world");
    auto &c=*static_cast<d::Context *>(w);
    auto b=body(p::Motion2D::dynamic_body);b.mass=6;
    const p::BodyState2D state{{{},0},{{.7f,-.2f},1.3f}};
    const p::Polygon2D authored{3,{{0,0},{2,0},{0,1}}};
    const p::Polygon2D welded{3,{{0,0},{.015f,0},{0,.015f}}};
    const p::Polygon2D flat{3,{{0,0},{1,0},{.5f,.008f}}};
    check(p::polygon2d_valid(welded)&&p::polygon2d_valid(flat)&&
        !backend.add_polygon(w,0,b,state,welded,false)&&!backend.add_polygon(w,0,b,state,flat,false)&&
        B2_IS_NULL(c.bodies[0]),"strict authored hull would be welded or simplified, reject before native body");
    check(backend.add_polygon(w,0,b,state,authored,false),"actual native authored triangle");
    const auto id=shape(c,0);
    check(b2Shape_GetType(id)==b2_polygonShape,"actual native polygon, not enclosure");
    const auto polygon=b2Shape_GetPolygon(id);
    check(polygon.count==3&&polygon.radius==0,"exact native vertex count, zero rounding");
    for(uint32_t i=0;i<authored.count;++i){
        uint32_t found=0;
        for(int j=0;j<polygon.count;++j)if(polygon.vertices[j].x==authored.vertices[i].x&&polygon.vertices[j].y==authored.vertices[i].y)++found;
        check(found==1,"native authored vertex set exactly retained");
    }
    const auto m=b2Body_GetMassData(c.bodies[0]);
    p::BodyState2D read{};
    check(fabsf(m.mass-6)<.0001f&&fabsf(m.center.x-2.f/3)<.0001f&&
          fabsf(m.center.y-1.f/3)<.0001f&&fabsf(m.rotationalInertia-5.f/3)<.0001f&&
          backend.read(w,0,&read)&&read.velocity.linear.x==state.velocity.linear.x&&
          read.velocity.linear.y==state.velocity.linear.y&&read.velocity.angular==state.velocity.angular,
          "native center/inertia and COM velocity restored after actual fixture admission");
    Slots hits{};
    p::OverlapQuery2D q{circle(.1f),{{.25f,.25f},0},1,1,p::SensorRayMode::exclude};
    check(backend.query_overlap(w,q,UINT32_MAX,volume,&hits)&&hits.count==1&&hits.slot==0,"actual triangle interior volume");
    hits={};q.pose.position={1.7f,.8f};
    check(backend.query_overlap(w,q,UINT32_MAX,volume,&hits)&&!hits.count,"triangle empty AABB corner not a volume hit");
    p::BackendHit2D cast{};
    const p::Sweep2D sweep{circle(.1f),{1,2},{1,-1},0,1,1,p::SensorRayMode::exclude};
    check(backend.sweep(w,sweep,UINT32_MAX,&cast)&&cast.hit&&cast.slot==0&&cast.normal.y>.88f&&
        fabsf(cast.position.y-.5f)<.1f,"actual sloped polygon sweep");
    check(backend.remove(w,0)&&!b2Shape_IsValid(id),"native exact geometry retired");
    const p::Polygon2D shifted{3,{{80,0},{80.03f,0},{80,.03f}}};
    const p::Polygon2D inaccurate{3,{{2,0},{2.025f,0},{2,.025f}}};
    // Independent SDK probe found positive yet >1% inaccurate COM inertia
    // for the latter; native admission must reject both, not round silently.
    check(!backend.add_polygon(w,0,b,state,shifted,false)&&
        !backend.add_polygon(w,0,b,state,inaccurate,false)&&B2_IS_NULL(c.bodies[0]),
        "native cancellation and inaccurate positive inertia both rejected");
    auto translated=authored;for(uint32_t i=0;i<translated.count;++i)translated.vertices[i].x+=.5f;
    check(backend.add_polygon(w,0,b,state,translated,false)&&
        fabsf(b2Body_GetRotationalInertia(c.bodies[0])-5.f/3)<.0001f,"representable translated polygon retains actual COM inertia");
    printf("Box2D3 exact triangle mass %.5f COM %.5f %.5f inertia %.5f; invalid native mass rejected\n",
        double(m.mass),double(m.center.x),double(m.center.y),double(m.rotationalInertia));
    backend.destroy(w);
}
void native_edge(){
    const auto backend=p::box2d3_backend();auto cfg=config2_v3(2);cfg.gravity={};
    auto *w=backend.create(cfg);check(w,"native edge world");
    auto &c=*static_cast<d::Context *>(w);
    const auto edge=p::Collider2D{p::Shape2D::edge,{2,0}};
    const p::BodyState2D state{{{1,2},.4f},{{.5f,0},0}};
    check(!backend.add(w,0,body(p::Motion2D::dynamic_body),edge,state,false)&&
        !backend.add(w,0,body(p::Motion2D::static_body),{p::Shape2D::edge,{.001f,0}},state,false)&&
        backend.add(w,0,body(p::Motion2D::kinematic_body),edge,state,false),"actual two-sided finite kinematic segment, reject dynamic and native short edge");
    const auto id=shape(c,0);
    const auto segment=b2Shape_GetSegment(id);
    check(b2Shape_GetType(id)==b2_segmentShape&&segment.point1.x==-2&&segment.point2.x==2&&
        segment.point1.y==0&&segment.point2.y==0,"actual native endpoints, no thickness proxy");
    const auto xf=b2Body_GetTransform(c.bodies[0]);
    const auto at=[&](float x,float y){const auto v=b2TransformPoint(xf,{x,y});return p::Vec2{v.x,v.y};};
    const auto a=at(0,1),b=at(0,-1);
    p::BackendHit2D ray{},reverse{},cast{};
    check(backend.raycast(w,{a,b,1,1},&ray)&&ray.hit&&ray.slot==0&&fabsf(ray.fraction-.5f)<.00001f&&
          backend.raycast(w,{b,a,1,1},&reverse)&&reverse.hit&&reverse.slot==0&&fabsf(reverse.fraction-.5f)<.00001f&&
          ray.normal.x*reverse.normal.x+ray.normal.y*reverse.normal.y<-.999f,"native segment ray from both sides");
    check(backend.raycast(w,{at(2.2f,1),at(2.2f,-1),1,1},&ray)&&!ray.hit,"finite segment misses beyond endpoint");
    check(backend.sweep(w,{circle(.2f),a,b,0,1,1,p::SensorRayMode::exclude},UINT32_MAX,&cast),"native segment sweep executed");
    printf("segment cast hit=%d slot=%u fraction=%.7f point=(%.5f %.5f) normal=(%.5f %.5f)\n",int(cast.hit),cast.slot,double(cast.fraction),double(cast.position.x),double(cast.position.y),double(cast.normal.x),double(cast.normal.y));
    // Pinned distance.c target is radius minus linear slop, tolerance a quarter slop.
    const float fraction=(1-(.2f-d::native_linear_slop))*.5f;
    check(cast.hit&&cast.slot==0&&fabsf(cast.fraction-fraction)<=d::native_linear_slop*.125f,"real segment shape cast");
    Slots hits{};p::OverlapQuery2D q{circle(.2f),{at(0,.1f),0},1,1,p::SensorRayMode::exclude};
    check(backend.query_overlap(w,q,UINT32_MAX,volume,&hits)&&hits.count==1&&hits.slot==0,"segment intersects circle");
    hits={};q.pose.position=at(0,.3f);
    check(backend.query_overlap(w,q,UINT32_MAX,volume,&hits)&&!hits.count,"segment misses separated volume");
    p::BodyState2D moved{};check(backend.step(w,1.f/60.f)&&backend.read(w,0,&moved)&&
        fabsf(moved.pose.position.x-(1+.5f/60))<.0001f,"native moving edge");
    check(backend.remove(w,0)&&!b2Shape_IsValid(id),"native segment generation retired");
    check(backend.add(w,0,body(p::Motion2D::static_body),edge,{{{},0},{}},true)&&
          backend.add(w,1,body(p::Motion2D::dynamic_body),circle(.2f),{{{0,.1f},0},{}},false)&&
          backend.step(w,1.f/60.f),"actual segment sensor");
    hits={};check(backend.overlaps(w,overlap,&hits)&&hits.count==1,"actual segment sensor overlaps circle");
    check(backend.write(w,1,{{{0,.4f},0},{}},p::physics2d_write_position)&&backend.step(w,1.f/60.f),"move outside segment sensor");
    hits={};check(backend.overlaps(w,overlap,&hits)&&!hits.count,"actual segment sensor ends");
    backend.destroy(w);
}
}
int main(){native_polygon();native_edge();puts("Box2D3 exact polygon and finite segment native geometry PASS");}
