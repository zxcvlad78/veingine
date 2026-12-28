#include "point_light_pass.hpp"
#include "point_tiles.hpp"
#include "veingine/graphics/detail/gl.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/sparse_view.hpp"
#include "veingine/scene/visibility.hpp"
#include <float.h>
#include <limits.h>
#include <math.h>
#include <string.h>

namespace veingine::renderer3d {
using graphics::RenderError;
using graphics::detail::render_fail;
using graphics::detail::gl_begin;
using graphics::detail::gl_ok;

static bool point_source_valid(float range,const float intensity[3],float source_radius){
    if(!isfinite(range)||!isfinite(source_radius)||range<=0||source_radius<FLT_MIN||source_radius>range)return false;
    // Keep reciprocal and peak intensity representable. Zero intensity is valid.
    const double inv=1.0/double(source_radius);
    if(inv>FLT_MAX)return false;
    for(unsigned i=0;i<3;++i){
        const float value=intensity[i];
        if(!isfinite(value)||value<0||double(value)*inv>FLT_MAX||double(value)*inv*inv>FLT_MAX)return false;
    }
    return true;
}
bool point_light_valid(const PointLight &light){
    return point_source_valid(light.range,light.intensity,light.source_radius);
}
static bool point_record_valid(const float *values){
    for(unsigned i=0;i<3;++i)if(!isfinite(values[i]))return false;
    return point_source_valid(values[3],values+4,values[7]);
}
bool point_light_pack(float out[point_light_floats],const PointLightParams &light){
    const float values[]{light.position[0],light.position[1],light.position[2],light.range,
                         light.intensity[0],light.intensity[1],light.intensity[2],light.source_radius};
    if(!out||!point_record_valid(values))return false;
    memcpy(out,values,sizeof(values));return true;
}
bool detail::lit_points_bind(const LitProgram &p,PointLightSpan points,RenderError *e,const PointTileStorage *tiles){
    if(points.count>p.point_capacity||(points.count&&!points.data)||
       points.count>uint32_t(INT_MAX/2)||size_t(points.count)>SIZE_MAX/(point_light_floats*sizeof(float)))
        return render_fail(e,"point light span exceeds shader capacity");
    if(!p.point_capacity)return true;
    if(!p.id||p.point_count<0||p.point_data<0)return render_fail(e,"invalid point light program");
    for(uint32_t i=0;i<points.count;++i)
        if(!point_record_valid(points.data+size_t(i)*point_light_floats))
            return render_fail(e,"invalid point light");
    if(p.point_tiles.tile_pixels)return point_tile_gpu_bind(p,points,tiles,e);
    if(!gl_begin(e))return false;
    glUseProgram(p.id);
    glUniform1i(p.point_count,GLint(points.count));
    if(points.count)glUniform4fv(p.point_data,GLsizei(points.count*2),points.data);
    return gl_ok(e,"point lighting upload");
}

// A sphere cannot illuminate any visible fragment if a frustum plane lies
// entirely outside its range. Precompute plane lengths once; retain uncertain
// tangent cases using a conservative double-precision roundoff allowance.
static bool point_visible(const Frustum &frustum,const double lengths[6],const PointLightParams &light){
    for(unsigned i=0;i<6;++i){
        const auto &p=frustum.planes[i];
        const double a=p[0]*light.position[0],b=p[1]*light.position[1],c=p[2]*light.position[2];
        const double extent=lengths[i]*light.range;
        const double distance=p[3]+a+b+c+extent;
        if(distance < -16*DBL_EPSILON*(fabs(p[3])+fabs(a)+fabs(b)+fabs(c)+extent))return false;
    }
    return true;
}
bool detail::collect_point_lights(const ecs::EcsWorld *w,const RenderComponents &ids,
                                 const Frustum &frustum,float *packed,uint32_t capacity,
                                 uint32_t *count,uint32_t *culled,RenderError *e){
    if(!count||!culled||(capacity&&!packed)||size_t(capacity)>SIZE_MAX/(point_light_floats*sizeof(float)))
        return render_fail(e,"invalid point light collection");
    *count=*culled=0;
    ecs::EcsSparseReadView points{};
    if(!ecs::ecs_sparse_read_begin(w,ids.point_light,&points)||points.stride!=sizeof(PointLight))
        return render_fail(e,"point light sparse view");
    if(!points.count)return true;
    double lengths[6]{};
    for(unsigned i=0;i<6;++i){
        const auto &p=frustum.planes[i];lengths[i]=sqrt(p[0]*p[0]+p[1]*p[1]+p[2]*p[2]);
    }
    for(uint32_t i=0;i<points.count;++i){
        const auto entity=points.entities[i];
        const auto *global=static_cast<const scene::GlobalTransform *>(ecs::ecs_get_const(w,entity,ids.scene.global));
        // Preserve the hidden-invalid policy: an explicitly hidden source
        // does not participate, even if its authored data/global is invalid.
        // Valid off-frustum sources need no parent or visibility lookup.
        const bool affine=global&&scene::matrix_affine(global->matrix);
        if(!affine){
            if(!scene::scene_visible(w,entity,ids.scene)){++*culled;continue;}
            return render_fail(e,"point light missing affine global transform");
        }
        const auto &source=*reinterpret_cast<const PointLight *>(points.values+size_t(i)*points.stride);
        const auto *m=global->matrix.values;
        const PointLightParams light{{m[12],m[13],m[14]},source.range,
            {source.intensity[0],source.intensity[1],source.intensity[2]},source.source_radius};
        float values[point_light_floats];
        const bool valid=point_light_pack(values,light);
        if(valid&&!point_visible(frustum,lengths,light)){++*culled;continue;}
        if(!scene::scene_visible(w,entity,ids.scene)){++*culled;continue;}
        if(!valid)return render_fail(e,"invalid ECS point light");
        if(*count>=capacity)return render_fail(e,"visible point lights exceed pass capacity");
        memcpy(packed+size_t(*count)*point_light_floats,values,sizeof(values));
        ++*count;
    }
    return true;
}

} // namespace veingine::renderer3d
