#include "jolt_internal.hpp"
#include "veingine/assets/mesh.hpp"
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#include <math.h>
#include <float.h>
#include <limits.h>
#include <stdlib.h>

namespace veingine::physics::jolt_detail {
namespace {
struct ShapeSlot {
    JPH::RefConst<JPH::Shape> live{},prepared{};
    uint32_t refs{};
};
bool hull_input(const Collider3D &c,const assets::MeshData &mesh,uint32_t max_vertices){
    return c.shape==Shape3D::convex_mesh&&collider_valid(c)&&c.convex_margin==0&&
        mesh.frames==1&&mesh.vertices&&mesh.count>=4&&mesh.count<=max_vertices&&mesh.count<=INT_MAX;
}
JPH::RefConst<JPH::Shape> make_hull(const Context &c,const Collider3D &collider,const assets::MeshData &mesh,uint32_t max_vertices){
    if(!hull_input(collider,mesh,max_vertices))return {};
    JPH::ConvexHullShapeSettings settings;
    // Fill the SDK-owned settings array directly; no second vertex buffer.
    settings.mPoints.resize(mesh.count);
    float scale=1;
    for(uint32_t i=0;i<mesh.count;++i){
        const auto *v=assets::mesh_vertex(mesh,i).position;
        if(!isfinite(v[0])||!isfinite(v[1])||!isfinite(v[2])||
            fabsf(v[0])>c.limits.max_extent||fabsf(v[1])>c.limits.max_extent||fabsf(v[2])>c.limits.max_extent)return {};
        settings.mPoints[i]=JPH::Vec3(v[0],v[1],v[2]);
        scale=fmaxf(scale,fmaxf(fabsf(v[0]),fmaxf(fabsf(v[1]),fabsf(v[2]))));
    }
    // Jolt's convex radius shrinks its hull; it is NOT the engine's
    // outward margin. Request zero, and only tolerate FP roundoff.
    settings.mMaxConvexRadius=0;
    settings.mHullTolerance=FLT_EPSILON;
    const auto result=settings.Create();
    if(!result.IsValid())return {};
    JPH::RefConst<JPH::Shape> shape=result.Get().GetPtr();
    const auto &hull=static_cast<const JPH::ConvexHullShape &>(*shape);
    const auto com=hull.GetCenterOfMass();
    if(!isfinite(hull.GetVolume())||!(hull.GetVolume()>0)||hull.GetConvexRadius()!=0||
        !isfinite(com.GetX())||!isfinite(com.GetY())||!isfinite(com.GetZ()))return {};
    // The SDK's planes are relative to its computed COM. Reject any source
    // point outside them by more than the floating-point error bound; never
    // silently accept a hull simplified beyond native geometric precision.
    const float tolerance=8*FLT_EPSILON*scale;
    for(uint32_t i=0;i<mesh.count;++i)
        for(const auto &plane:hull.GetPlanes()){
            const float distance=plane.SignedDistance(settings.mPoints[i]-com);
            if(!isfinite(distance)||distance>tolerance)return {};
        }
    // The public engine's authored root is its local COM. Move the native
    // COM to that root while keeping actual hull geometry and translating
    // native inertia by the parallel-axis theorem (SDK decorator).
    if(com!=JPH::Vec3::sZero())shape=new JPH::OffsetCenterOfMassShape(shape.GetPtr(),-com);
    const auto mass=shape->GetMassProperties();
    if(!isfinite(mass.mMass)||!(mass.mMass>0))return {};
    for(uint32_t i=0;i<3;++i)for(uint32_t j=0;j<3;++j)
        if(!isfinite(mass.mInertia(i,j))||(i==j&&!(mass.mInertia(i,j)>0)))return {};
    return shape;
}
}
struct MeshState {
    ShapeSlot *shapes{};
    uint32_t *body_slots{},*prepared_slots{};
    uint32_t capacity{},prepared_count{},max_vertices{},max_triangles{};
};
bool create_meshes(Context &c,const MeshColliderConfig3D &cfg){
    const auto capacity=cfg.max_shapes;if(!capacity)return true;
    MeshState *m=nullptr;
    try{
        m=new MeshState{};m->capacity=capacity;m->max_vertices=cfg.max_vertices;m->max_triangles=cfg.max_triangles;
        m->shapes=new ShapeSlot[capacity]{};
        m->body_slots=new uint32_t[c.capacity]{};
        m->prepared_slots=new uint32_t[capacity];
        c.meshes=m;return true;
    }catch(...){if(m){delete[] m->prepared_slots;delete[] m->body_slots;delete[] m->shapes;delete m;}return false;}
}
void destroy_meshes(Context &c){
    auto *m=c.meshes;if(!m)return;
    delete[] m->prepared_slots;delete[] m->body_slots;delete[] m->shapes;delete m;c.meshes=nullptr;
}
void release_mesh_body(Context &c,uint32_t body_slot){
    auto *m=c.meshes;if(!m)return;
    const auto index=m->body_slots[body_slot];if(!index)return;
    m->body_slots[body_slot]=0;
    if(index>m->capacity||!m->shapes[index-1].refs){c.failed=true;return;}
    auto &slot=m->shapes[index-1];
    if(!--slot.refs)slot.live=nullptr;
}
namespace {
bool mesh_input(const Context &c,const MeshState &m,const Collider3D &collider,const assets::MeshData &mesh){
    if(collider.shape==Shape3D::convex_mesh)return hull_input(collider,mesh,m.max_vertices);
    return c.front_face_triangles&&triangle_input(collider,mesh,m.max_vertices,m.max_triangles);
}
JPH::RefConst<JPH::Shape> make_mesh(const Context &c,const MeshState &m,const Collider3D &collider,const assets::MeshData &mesh){
    if(!mesh_input(c,m,collider,mesh))return {};
    return collider.shape==Shape3D::convex_mesh?make_hull(c,collider,mesh,m.max_vertices):make_triangle(c,mesh);
}
}
bool prepare_mesh(void *opaque,uint32_t index,const Collider3D &collider,const assets::MeshData &mesh){
    auto &c=*static_cast<Context *>(opaque);auto *m=c.meshes;
    if(c.failed||!m||index>=m->capacity||m->prepared_count>=m->capacity||m->shapes[index].prepared!=nullptr)return false;
    try{
        auto shape=make_mesh(c,*m,collider,mesh);if(!shape)return false;
        m->shapes[index].prepared=shape;m->prepared_slots[m->prepared_count++]=index;return true;
    }catch(...){return false;}
}
void discard_prepared_meshes(void *opaque){
    auto *m=static_cast<Context *>(opaque)->meshes;if(!m)return;
    for(uint32_t i=0;i<m->prepared_count;++i)m->shapes[m->prepared_slots[i]].prepared=nullptr;
    m->prepared_count=0;
}
bool add_mesh(void *opaque,uint32_t body_slot,uint32_t index,const RigidBody3D &body,const Collider3D &collider,
              const BodyState3D &state,const assets::MeshData &mesh,bool sensor){
    auto &c=*static_cast<Context *>(opaque);auto *m=c.meshes;
    if(c.failed||!m||body_slot>=c.capacity||index>=m->capacity||valid_slot(c,body_slot)||
        m->body_slots[body_slot]||!physics_body_valid(body,collider)||!mesh_input(c,*m,collider,mesh))return false;
    auto &slot=m->shapes[index];
    if(slot.refs==UINT32_MAX||(slot.refs&&(!slot.live||(slot.prepared&&slot.prepared!=slot.live))))return false;
    try{
        // Core prepares new keys exactly once. Trusted callers using the
        // raw backend can also add a new hull without a preflight batch.
        auto shape=slot.refs?slot.live:slot.prepared;
        if(!shape)shape=make_mesh(c,*m,collider,mesh);
        if(!shape||!add_native_body(c,body_slot,body,shape.GetPtr(),state,sensor))return false;
        if(!slot.refs)slot.live=shape;
        ++slot.refs;m->body_slots[body_slot]=index+1;return true;
    }catch(...){return false;}
}
} // namespace veingine::physics::jolt_detail
