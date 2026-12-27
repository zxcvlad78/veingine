#include "veingine/renderer3d/system.hpp"
#include "veingine/ecs/component.hpp"

namespace veingine::renderer3d {
bool render_camera_resolve(const ecs::EcsWorld *w,const RenderComponents &ids,ecs::EcsEntity entity,View3D *out) {
    if(!w||!out||!ecs::ecs_component_matches(w,ids.camera,{sizeof(Camera3D),alignof(Camera3D),ecs::ECS_ARCHETYPE})||
       !ecs::ecs_component_matches(w,ids.scene.global,{sizeof(scene::GlobalTransform),alignof(scene::GlobalTransform),ecs::ECS_ARCHETYPE}))
        return false;
    const auto *c=static_cast<const Camera3D *>(ecs::ecs_get_const(w,entity,ids.camera));
    const auto *g=static_cast<const scene::GlobalTransform *>(ecs::ecs_get_const(w,entity,ids.scene.global));
    if(!c||!g||!scene::matrix_affine(g->matrix))return false;
    const auto eye=scene::transform_point(g->matrix,{}),target=scene::transform_point(g->matrix,{0,0,-1}),
        up=scene::transform_vector(g->matrix,{0,1,0});
    *out={{eye.x,eye.y,eye.z},{target.x,target.y,target.z},{up.x,up.y,up.z},
        c->vertical_fov,c->aspect,c->near_plane,c->far_plane,c->orthographic_height};
    return true;
}
} // namespace veingine::renderer3d
