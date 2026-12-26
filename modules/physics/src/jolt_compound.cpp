#include "jolt_internal.hpp"
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#include <math.h>
#include <Jolt/Math/HalfFloat.h>

namespace veingine::physics::jolt_detail {
namespace {
struct Compound {
    JPH::RefConst<JPH::Shape> shape{};
    uint32_t *meshes{},mesh_count{},children{};
};
void destroy_record(Compound *r){if(r){delete[] r->meshes;delete r;}}
bool finite(JPH::Vec3Arg v){return isfinite(v.GetX())&&isfinite(v.GetY())&&isfinite(v.GetZ());}
bool valid_mass(const JPH::MassProperties &m){
    if(!isfinite(m.mMass)||!(m.mMass>0))return false;
    for(uint32_t i=0;i<3;++i)for(uint32_t j=0;j<3;++j)
        if(!isfinite(m.mInertia(i,j))||(i==j&&!(m.mInertia(i,j)>0)))return false;
    return true;
}
}
struct CompoundState {
    Compound **live{},**prepared{};
    uint32_t *tokens{};
    uint32_t capacity{},max_children{},max_per_body{};
    uint32_t live_count{},live_children{},prepared_count{},prepared_children{};
};
bool create_compounds(Context &c,const CompoundConfig3D &cfg){
    if(!cfg.max_compounds)return true;
    CompoundState *s=nullptr;
    try{
        s=new CompoundState{};
        s->capacity=cfg.max_compounds;s->max_children=cfg.max_children;s->max_per_body=cfg.max_children_per_body;
        s->live=new Compound *[c.capacity]{};
        s->prepared=new Compound *[s->capacity]{};
        s->tokens=new uint32_t[s->capacity];
        c.compounds=s;return true;
    }catch(...){if(s){delete[] s->tokens;delete[] s->prepared;delete[] s->live;delete s;}return false;}
}
void release_compound_body(Context &c,uint32_t slot){
    auto *s=c.compounds;if(!s)return;
    auto *r=s->live[slot];if(!r)return;
    s->live[slot]=nullptr;--s->live_count;s->live_children-=r->children;
    for(uint32_t i=0;i<r->mesh_count;++i)release_mesh(c,r->meshes[i]);
    destroy_record(r);
}
void discard_prepared_compounds(void *opaque){
    auto *s=static_cast<Context *>(opaque)->compounds;if(!s)return;
    for(uint32_t i=0;i<s->prepared_count;++i){
        auto &r=s->prepared[s->tokens[i]];destroy_record(r);r=nullptr;
    }
    s->prepared_count=s->prepared_children=0;
}
void destroy_compounds(Context &c){
    auto *s=c.compounds;if(!s)return;
    discard_prepared_compounds(&c);
    // Installed records are retired with their native bodies before this.
    delete[] s->tokens;delete[] s->prepared;delete[] s->live;delete s;c.compounds=nullptr;
}
namespace {
Compound *make_compound(Context &c,const BackendCompoundChild3D *children,uint32_t count){
    auto &s=*c.compounds;
    if(!children||!count||count>s.max_per_body||count>s.max_children||
       // Jolt's temporary tree sizes are uint32; the 64-byte conservative
       // bound covers every per-child temporary allocation in 5.7.0.
       count>UINT32_MAX/64u)return nullptr;
    auto *r=new Compound{};r->children=count;
    try{
        uint32_t meshes=0;for(uint32_t i=0;i<count;++i)if(children[i].mesh)++meshes;
        if(meshes)r->meshes=new uint32_t[meshes];
        JPH::StaticCompoundShapeSettings settings;
        settings.mSubShapes.reserve(count);
        for(uint32_t i=0;i<count;++i){
            const auto &child=children[i];
            const auto at=vec(child.local.translation);const auto rot=rotation(child.local.rotation);
            JPH::RefConst<JPH::Shape> shape;
            if(!collider_valid(child.collider)||!finite(at)||!rot.IsNormalized()){
                destroy_record(r);return nullptr;
            }
            if(child.collider.shape==Shape3D::convex_mesh&&child.mesh&&child.mesh_slot!=UINT32_MAX){
                shape=pin_compound_mesh(c,child.mesh_slot,child.collider,*child.mesh);
                r->meshes[r->mesh_count++]=child.mesh_slot;
            }else if(!child.mesh&&child.mesh_slot==UINT32_MAX){
                primitive(child.collider,[&]<class S>(auto... args){shape=new S(args...);return true;});
            }
            if(!shape||!valid_mass(shape->GetMassProperties())){destroy_record(r);return nullptr;}
            settings.AddShape(at,rot,shape.GetPtr());
        }
        // Native tree stores half-float child bounds. Refuse oversized
        // local geometry before publishing a tree with infinite node bounds.
        // The native COM is a convex combination of the child COMs. Bounds
        // relative to it cannot exceed the complete authored span.
        const float max_half=JPH::HalfFloatConversion::ToFloat(JPH::UVec4::sReplicate(JPH::HALF_FLT_MAX)).GetX();
        if(count>1){
            JPH::AABox bounds;
            for(const auto &child:settings.mSubShapes){
                const auto transform=JPH::Mat44::sRotationTranslation(child.mRotation,child.mPosition+child.mRotation*child.mShapePtr->GetCenterOfMass());
                bounds.Encapsulate(child.mShapePtr->GetWorldSpaceBounds(transform,JPH::Vec3::sOne()));
            }
            if(!finite(bounds.mMin)||!finite(bounds.mMax)||(bounds.mMax-bounds.mMin).ReduceMax()>max_half){
                destroy_record(r);return nullptr;
            }
        }
        const auto result=settings.Create(c.scratch);
        if(!result.IsValid()){destroy_record(r);return nullptr;}
        r->shape=result.Get().GetPtr();
        const auto com=r->shape->GetCenterOfMass();
        const auto bounds=r->shape->GetLocalBounds();
        // The SDK packs local rotations. Verify the resulting actual bounds
        // too, rather than relying solely on the uncompressed input span.
        if(!finite(com)||!finite(bounds.mMin)||!finite(bounds.mMax)||
           (count>1&&(bounds.mMin.Abs().ReduceMax()>max_half||bounds.mMax.Abs().ReduceMax()>max_half))){
            destroy_record(r);return nullptr;
        }
        if(com!=JPH::Vec3::sZero())r->shape=new JPH::OffsetCenterOfMassShape(r->shape.GetPtr(),-com);
        if(!valid_mass(r->shape->GetMassProperties())){destroy_record(r);return nullptr;}
        return r;
    }catch(...){destroy_record(r);return nullptr;}
}
bool install(Context &c,uint32_t slot,Compound *r,const RigidBody3D &body,const BodyState3D &state,bool sensor){
    auto &s=*c.compounds;
    if(!r||c.failed||slot>=c.capacity||valid_slot(c,slot)||s.live[slot]||
       s.live_count>=s.capacity||r->children>s.max_children-s.live_children)return false;
    uint32_t acquired=0;
    for(;acquired<r->mesh_count;++acquired)if(!retain_pinned_mesh(c,r->meshes[acquired]))break;
    if(acquired!=r->mesh_count||!add_native_body(c,slot,body,r->shape.GetPtr(),state,sensor)){
        while(acquired)release_mesh(c,r->meshes[--acquired]);
        return false;
    }
    s.live[slot]=r;++s.live_count;s.live_children+=r->children;
    // The native body owns the compound; the record only tracks shared mesh
    // slot references. Do not retain a redundant native root reference.
    r->shape=nullptr;return true;
}
}
bool prepare_compound(void *opaque,uint32_t token,const BackendCompoundChild3D *children,uint32_t count){
    auto &c=*static_cast<Context *>(opaque);auto *s=c.compounds;
    if(c.failed||!s||token>=s->capacity||s->prepared[token]||s->prepared_count>=s->capacity||
       count>s->max_children-s->prepared_children)return false;
    try{
        auto *r=make_compound(c,children,count);if(!r)return false;
        s->prepared[token]=r;s->tokens[s->prepared_count++]=token;s->prepared_children+=count;return true;
    }catch(...){return false;}
}
bool add_prepared_compound(void *opaque,uint32_t slot,uint32_t token,const RigidBody3D &body,const BodyState3D &state,bool sensor){
    auto &c=*static_cast<Context *>(opaque);auto *s=c.compounds;
    if(!s||token>=s->capacity||!install(c,slot,s->prepared[token],body,state,sensor))return false;
    s->prepared[token]=nullptr;return true;
}
bool add_compound(void *opaque,uint32_t slot,const RigidBody3D &body,const BodyState3D &state,const BackendCompoundChild3D *children,uint32_t count,bool sensor){
    auto &c=*static_cast<Context *>(opaque);auto *s=c.compounds;
    if(c.failed||!s||slot>=c.capacity||valid_slot(c,slot)||s->prepared_count||
       s->live_count>=s->capacity||count>s->max_children-s->live_children)return false;
    const auto first=mesh_prepared_count(c);
    Compound *r=nullptr;bool ok=false;
    try{r=make_compound(c,children,count);ok=install(c,slot,r,body,state,sensor);}catch(...){}
    if(!ok)destroy_record(r);
    discard_meshes_after(c,first);return ok;
}
} // namespace veingine::physics::jolt_detail
