#include "veingine/scene/transform.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/scene/visibility.hpp"
#include <float.h>
#include <math.h>
namespace veingine::scene {
ecs::EcsStatus scene_register(ecs::EcsWorld *w,SceneComponents *out){
    if(!w||!out)return ecs::ECS_INVALID;
    const ecs::EcsComponentDesc descs[]{
        {sizeof(Transform),alignof(Transform),ecs::ECS_ARCHETYPE},
        {sizeof(GlobalTransform),alignof(GlobalTransform),ecs::ECS_ARCHETYPE},
        {sizeof(Parent),alignof(Parent),ecs::ECS_ARCHETYPE},
        {sizeof(Visibility),alignof(Visibility),ecs::ECS_SPARSE}
    };
    static_assert(sizeof(descs)/sizeof(*descs)==scene_component_count);
    const ecs::EcsBundleRequirement requirements[]{{0,1,true,nullptr},{0,2,true,nullptr}};
    ecs::EcsComponent ids[sizeof(descs)/sizeof(*descs)]{};
    const auto status=ecs::ecs_register_bundle(w,descs,sizeof(descs)/sizeof(*descs),requirements,
                                              sizeof(requirements)/sizeof(*requirements),ids);
    if(status==ecs::ECS_OK)*out={ids[0],ids[1],ids[2],ids[3]};
    return status;
}
bool scene_components_valid(const ecs::EcsWorld *w, const SceneComponents &ids) {
    return ecs::ecs_component_matches(w, ids.local,
                                      {sizeof(Transform), alignof(Transform), ecs::ECS_ARCHETYPE}) &&
           ecs::ecs_component_matches(
               w, ids.global, {sizeof(GlobalTransform), alignof(GlobalTransform), ecs::ECS_ARCHETYPE}) &&
           ecs::ecs_component_matches(w, ids.parent, {sizeof(Parent), alignof(Parent), ecs::ECS_ARCHETYPE}) &&
           ecs::ecs_component_matches(w, ids.visibility,
                                      {sizeof(Visibility), alignof(Visibility), ecs::ECS_SPARSE});
}
static bool visibility_ids(const ecs::EcsWorld *w,const SceneComponents &ids){
    return ecs::ecs_component_matches(w,ids.visibility,{sizeof(Visibility),alignof(Visibility),ecs::ECS_SPARSE})&&
           ecs::ecs_component_matches(w,ids.parent,{sizeof(Parent),alignof(Parent),ecs::ECS_ARCHETYPE});
}
static bool visibility_chain(const ecs::EcsWorld *w,ecs::EcsEntity e,ecs::EcsComponent visibility,ecs::EcsComponent parent_id,const ecs::EcsSparseReadView *view=nullptr){
    // Inherit visibility along the actual ECS hierarchy. Brent cycle
    // detection fails closed for malformed hierarchies without scratch.
    auto checkpoint=e; uint64_t power=1, distance=0;
    for(;;){
        if(!ecs::ecs_alive(w,e))return false;
        const auto *v=static_cast<const Visibility *>(view?ecs::ecs_sparse_read_at(*view,e):
                                                         ecs::ecs_get_const(w,e,visibility));
        if(v&&!v->visible)return false;
        const auto *parent=static_cast<const Parent *>(ecs::ecs_get_const(w,e,parent_id));
        if(!parent||!parent->entity.generation)return true;
        e=parent->entity;
        if(e.index==checkpoint.index&&e.generation==checkpoint.generation)return false;
        if(++distance==power){checkpoint=e;power*=2;distance=0;}
    }
}
bool scene_visible(const ecs::EcsWorld *w,ecs::EcsEntity e,const SceneComponents &ids){
    return visibility_ids(w,ids)&&visibility_chain(w,e,ids.visibility,ids.parent);
}
bool scene_visibility_batch(const ecs::EcsBatch &batch,const SceneComponents &ids,VisibilityBatch *out){
    if(!out)return false;
    *out={};
    if(!visibility_ids(batch.world,ids))return false;
    size_t stride{};
    const auto *parents=static_cast<const Parent *>(ecs::ecs_batch_column_const(&batch,ids.parent,&stride));
    if(!parents||stride!=sizeof(Parent))return false;
    ecs::EcsSparseReadView visibility{};
    if(!ecs::ecs_sparse_read_begin(batch.world,ids.visibility,&visibility)||visibility.version!=batch.version)
        return false;
    *out={batch.world,batch.entities,parents,visibility,ids.visibility,ids.parent,batch.count};
    return true;
}
bool scene_visible_at(const VisibilityBatch &batch,uint32_t row){
    if(!batch.world||!batch.entities||!batch.parents||row>=batch.count)return false;
    // The verified live row owns its Parent. Only ancestors need arbitrary
    // entity liveness/Parent lookup and cycle detection.
    const auto *v=static_cast<const Visibility *>(ecs::ecs_sparse_read_at(batch.visibility,batch.entities[row]));
    if(v&&!v->visible)return false;
    const auto parent=batch.parents[row].entity;
    return !parent.generation||visibility_chain(batch.world,parent,batch.visibility_component,batch.parent,&batch.visibility);
}
static bool finite(Vec3 v) { return isfinite(v.x) && isfinite(v.y) && isfinite(v.z); }
bool transform_matrix(const Transform &t, Matrix4 *out) {
    if (!out || !finite(t.translation) || !finite(t.scale))
        return false;
    const auto q = t.rotation;
    // A real quaternion with no vector part represents identity regardless
    // of the finite nonzero scalar magnitude. Keep exact TRS validation while
    // avoiding normalization and nine rotation products for unrotated roots.
    if (q.x == 0 && q.y == 0 && q.z == 0 && isfinite(q.w) && q.w != 0) {
        *out = {{t.scale.x, 0, 0, 0, 0, t.scale.y, 0, 0, 0, 0, t.scale.z, 0, t.translation.x, t.translation.y,
                 t.translation.z, 1}};
        return true;
    }
    const double n = double(q.x) * q.x + double(q.y) * q.y + double(q.z) * q.z + double(q.w) * q.w;
    if (!isfinite(n) || n <= 0)
        return false;
    const double inv = 1 / sqrt(n), x = q.x * inv, y = q.y * inv, z = q.z * inv, w = q.w * inv;
    const double raw[] = {(1 - 2 * (y * y + z * z)) * t.scale.x,
                          2 * (x * y + z * w) * t.scale.x,
                          2 * (x * z - y * w) * t.scale.x,
                          0,
                          2 * (x * y - z * w) * t.scale.y,
                          (1 - 2 * (x * x + z * z)) * t.scale.y,
                          2 * (y * z + x * w) * t.scale.y,
                          0,
                          2 * (x * z + y * w) * t.scale.z,
                          2 * (y * z - x * w) * t.scale.z,
                          (1 - 2 * (x * x + y * y)) * t.scale.z,
                          0,
                          t.translation.x,
                          t.translation.y,
                          t.translation.z,
                          1};
    Matrix4 m{};
    for (unsigned i = 0; i < 16; ++i) {
        if (!isfinite(raw[i]) || fabs(raw[i]) > FLT_MAX)
            return false;
        m.values[i] = float(raw[i]);
    }
    *out = m;
    return true;
}
bool matrix_affine(const Matrix4 &m) {
    for (float v : m.values)
        if (!isfinite(v))
            return false;
    return m.values[3] == 0 && m.values[7] == 0 && m.values[11] == 0 && m.values[15] == 1;
}
// A product of two IEEE binary32 inputs is exact in binary64. Multiply
// the third using an error-free FMA residual, then grow a short expansion
// using TwoSum. This avoids classifying dependent float columns as invertible
// when large triple products cancel after ordinary double rounding.
static unsigned expansion_add(double *expansion,unsigned count,double value){
    unsigned written=0;
    for(unsigned i=0;i<count;++i){
        const double x=expansion[i],sum=value+x;
        const double b=sum-value;
        const double error=(value-(sum-b))+(x-b);
        if(error!=0)expansion[written++]=error;
        value=sum;
    }
    if(value!=0||!written)expansion[written++]=value;
    return written;
}
static bool exact_det_nonzero(const float *v){
    // Six triple products; each contributes at most two nonoverlapping terms.
    const unsigned triples[][3]{{0,5,10},{0,6,9},{4,1,10},{4,2,9},{8,1,6},{8,2,5}};
    double expansion[12]{};unsigned count=0;
    for(unsigned i=0;i<6;++i){
        const auto *t=triples[i];
        const double ab=double(v[t[0]])*v[t[1]];
        const double high=ab*v[t[2]],low=fma(ab,double(v[t[2]]),-high);
        const double sign=(i==1||i==2||i==5)?-1.:1.;
        count=expansion_add(expansion,count,low*sign);
        count=expansion_add(expansion,count,high*sign);
    }
    return count&&expansion[count-1]!=0;
}
bool matrix_invertible(const Matrix4 &m){
    if(!matrix_affine(m))return false;
    const auto *v=m.values;
    if(v[1]==0&&v[2]==0&&v[4]==0&&v[6]==0&&v[8]==0&&v[9]==0)
        return v[0]!=0&&v[5]!=0&&v[10]!=0;
    const double a=double(v[5])*v[10],b=double(v[6])*v[9];
    const double c=double(v[1])*v[10],d=double(v[2])*v[9];
    const double e=double(v[1])*v[6],f=double(v[2])*v[5];
    const double det=double(v[0])*(a-b)-double(v[4])*(c-d)+double(v[8])*(e-f);
    const double permanent=fabs(v[0])*(fabs(a)+fabs(b))+fabs(v[4])*(fabs(c)+fabs(d))+
        fabs(v[8])*(fabs(e)+fabs(f));
    // Conservative bound exceeding the accumulated roundoff of this
    // fixed three-product expression; near cancellation use the exact test.
    if(fabs(det)>16.*DBL_EPSILON*permanent)return true;
    return permanent!=0&&exact_det_nonzero(v);
}
bool matrix_compose(const Matrix4 &p, const Matrix4 &l, Matrix4 *out) {
    if (!out)
        return false;
    Matrix4 m{};
    for (unsigned c = 0; c < 4; ++c)
        for (unsigned r = 0; r < 4; ++r) {
            double v = 0;
            for (unsigned k = 0; k < 4; ++k)
                v += double(p.values[k * 4 + r]) * l.values[c * 4 + k];
            if (!isfinite(v) || fabs(v) > FLT_MAX)
                return false;
            m.values[c * 4 + r] = float(v);
        }
    *out = m;
    return true;
}
static float finite_narrow(double v){
    if(v>FLT_MAX)return INFINITY;
    if(v< -FLT_MAX)return -INFINITY;
    return float(v);
}
static Vec3 apply_transform(const Matrix4 &m,Vec3 v,bool point){
    Vec3 result{};float *out[]{&result.x,&result.y,&result.z};
    for(unsigned i=0;i<3;++i){
        // Avoid intermediate float overflow (including translation that
        // cancels a large linear result) and round only the final coordinate.
        const double sum=double(m.values[i])*v.x+double(m.values[4+i])*v.y+
            double(m.values[8+i])*v.z+(point?m.values[12+i]:0.f);
        *out[i]=finite_narrow(sum);
    }
    return result;
}
Vec3 transform_vector(const Matrix4 &m,Vec3 v){return apply_transform(m,v,false);}
Vec3 transform_point(const Matrix4 &m,Vec3 v){return apply_transform(m,v,true);}
bool transform_xy_plane(const Matrix4 &m,float x,float y,float sx,float sy,PlaneXY *out){
    if(!out||!matrix_affine(m)||!isfinite(x)||!isfinite(y)||!isfinite(sx)||!isfinite(sy))return false;
    PlaneXY plane{};
    for(unsigned i=0;i<2;++i){
        // Only the two XY rows and nonzero local terms contribute. As in
        // transform_point/vector, use binary64 intermediates before narrowing.
        plane.origin[i]=finite_narrow(double(m.values[i])*x+double(m.values[4+i])*y+m.values[12+i]);
        plane.axis_x[i]=finite_narrow(double(m.values[i])*sx);
        plane.axis_y[i]=finite_narrow(double(m.values[4+i])*sy);
    }
    *out=plane;return true;
}
} // namespace veingine::scene
