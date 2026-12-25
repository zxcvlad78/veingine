#include "client/render/view.hpp"
#include "client/render/stain_overlay.hpp"
#include "client/app/util.hpp"
#include "client/ui/ui_draw.hpp"
#include "presentation/surface/terrain.hpp"
#include "simulation/world/fog.hpp"
#include "simulation/economy/logistics.hpp"
#include "veingine/scene/visibility.hpp"
#include "veingine/renderer3d/visibility.hpp"
#include "veingine/graphics/device.hpp"

namespace veingine::examples::veinbash::client {
float current_sight(const Client &c){const auto *sample=environment_sample(c.match->environment);return sample?sample->tone.sight:1.f;}
bool surveyed(const Client &c,float x,float z){
    return match_visible(*c.match,c.match->players[c.local_player].entity,x,z);
}
bool camera_view(Client &c) {
    if(c.pw<=0||c.ph<=0)return false;
    const auto &cfg=*c.config;const float h=c.height,p=cfg.camera_pitch;
    // The camera focus belongs to the playable viewport, not to the hidden
    // center underneath the bottom HUD. Solve perspective projection for
    // the ground-plane offset that places the focus at the field center.
    const float ndc=float(int(cfg.hud_height)-int(cfg.header_height))/fmaxf(1,float(c.h));
    const float slope=ndc*tanf(cfg.camera_fov*.5f),sin_pitch=sinf(p);
    const float divisor=sin_pitch-slope*cosf(p);
    const float shift=divisor>0?slope*(h/sin_pitch)/divisor:0;
    const float half=c.content->map_depth*.5f;
    const float target_z=clamp(c.cz+shift,-half,nextafterf(half,-INFINITY));
    float elevation{};if(!map_sample(c.match->world.map,c.cx,target_z,&elevation))return false;
    const float far_plane=4*fmaxf(c.content->map_width,c.content->map_depth)+cfg.max_height*3;
    c.view={{c.cx,elevation+h,target_z+h/tanf(p)},{c.cx,elevation,target_z},{0,1,0},cfg.camera_fov,float(c.pw)/c.ph,.15f,far_plane};
    return r3::camera3d_matrix(&c.vp,c.view);
}
bool camera_pose(Client &c) {
    auto *t=view_local(c,c.camera);if(!t||!camera_view(c))return false;
    const float p=c.config->camera_pitch;
    t->translation={c.view.eye.x,c.view.eye.y,c.view.eye.z};
    t->rotation={-sinf(p*.5f),0,0,cosf(p*.5f)};
    const r3::Camera3D cam{c.view.vertical_fov,c.view.aspect,c.view.near_plane,c.view.far_plane};
    return ecs::ecs_set(c.present.ecs,c.camera,c.render_ids.camera,&cam)==ecs::ECS_OK;
}
bool camera_hierarchy(Client &c) {
    if(scene::hierarchy_update(c.present.hierarchy,c.present.ecs,c.present.scene)!=scene::HIERARCHY_OK)return false;
    // Resource source positions are immutable. Cache conservative world AABBs
    // once, avoiding asset lookups and sparse ECS reads for every cursor ray.
    if(!c.deposit_bounds_ready){
        for(uint32_t i=0;i<c.match->economy.deposit_count;++i){
            const auto e=logistics_deposit_entity(c.match->logistics,i);
            const auto *mesh=static_cast<const r3::Mesh3D *>(assets::asset_get(c.assets.server,c.assets.deposit_meshes[i],c.assets.mesh_type));
            const auto *global=static_cast<const scene::GlobalTransform *>(ecs::ecs_get_const(c.present.ecs,presentation_proxy(c.present,e),c.present.scene.global));
            c.deposit_bounds_valid[i]=mesh&&mesh->has_bounds&&global&&r3::bounds_transform(&c.deposit_bounds[i],mesh->bounds,global->matrix.values);
        }
        c.deposit_bounds_ready=true;
    }
    return true;
}
bool camera(Client &c) { return camera_pose(c)&&camera_hierarchy(c); }
bool project(Client &c, scene::Vec3 p, r3::ScreenPoint3D *o) {
    return c.view_valid && r3::project3d(o, c.vp, {p.x, p.y, p.z}, float(c.w), float(c.h)) &&
           o->depth >= -1 && o->depth <= 1;
}
bool project_ground(Client &c,float x,float z,r3::ScreenPoint3D *o,float offset) {
    float h{};return map_sample(c.match->world.map,x,z,&h)&&project(c,{x,h+offset,z},o);
}
bool ground(Client &c, float x, float y, float *gx, float *gz) {
    r3::Ray3D ray{};
    if (!c.view_valid || !r3::camera3d_ray(&ray, c.view, x, y, float(c.w), float(c.h)))return false;
    const float o[]{ray.origin.x,ray.origin.y,ray.origin.z},d[]{ray.direction.x,ray.direction.y,ray.direction.z};
    double t{};
    if(!world_surface_raycast(c.content->terrain,o,d,&t))return false;
    *gx = float(double(o[0])+double(d[0])*t);
    *gz = float(double(o[2])+double(d[2])*t);
    uint32_t cell{};
    return map_world_to_cell(c.match->world.map, *gx, *gz, &cell);
}
const r3::Mesh3D *actor_mesh(Client &c, const ActorView &a) {
    if (a.definition >= c.assets.actor_count)
        return nullptr;
    return static_cast<const r3::Mesh3D *>(
        assets::asset_get(c.assets.server, c.assets.actors[a.definition], c.assets.mesh_type));
}
const r3::Bounds3D *actor_bounds(Client &c,const ActorView &a){
    if(a.definition>=c.assets.actor_count)return nullptr;
    const auto &skin=c.assets.skins[a.definition];
    if(skin.rig.generation)return &skin.bounds;
    const auto *mesh=actor_mesh(c,a);
    return mesh&&mesh->has_bounds?&mesh->bounds:nullptr;
}
scene::Vec3 actor_center(Client &c, const ActorView &a, const scene::Transform &t) {
    auto p=t.translation;
    const auto *bounds=actor_bounds(c,a);
    if(bounds)p.y+=(bounds->min[1]+bounds->max[1])*.5f*t.scale.y;
    return p;
}
ecs::EcsEntity pick(Client &c, float x, float y,double *hit_depth,bool hostile) {
    if(hit_depth)*hit_depth=INFINITY;
    r3::Ray3D ray{};
    if (!c.view_valid || !r3::camera3d_ray(&ray, c.view, x, y, float(c.w), float(c.h)))
        return {};
    ecs::EcsEntity hit{}, tolerance{};
    double depth = INFINITY;
    float nearest = c.config->pick_radius * c.config->pick_radius;
    visit_actors(c, [&](ecs::EcsEntity e, const ActorView &a, const scene::Transform &t) {
        const bool friendly=(a.owner == c.match->players[c.local_player].entity);
        if(a.definition>=c.assets.actor_count||!c.assets.actors[a.definition].generation||friendly==hostile||!world_alive(c.match->world,e)||(hostile&&!surveyed(c,t.translation.x,t.translation.z)))return;
        const auto *bounds = actor_bounds(c, a);
        const auto *global = static_cast<const scene::GlobalTransform *>(
            ecs::ecs_get_const(c.present.ecs,actor_visual_body(c.present,c.actor_visual_ids,e),c.present.scene.global));
        if (bounds && global) {
            r3::Bounds3D b{};
            double dist{};
            if (r3::bounds_transform(&b, *bounds, global->matrix.values) && r3::ray_bounds_intersect(ray,b,0,INFINITY,&dist) &&
                dist < depth) {
                depth = dist;
                hit = e;
            }
        }
        r3::ScreenPoint3D p{};
        if (project(c, actor_center(c, a, t), &p)) {
            float dx = p.x - x, dy = p.y - y, d = dx * dx + dy * dy;
            if (d < nearest) {
                nearest = d;
                tolerance = e;
            }
        }
    });
    if(hit_depth)*hit_depth=depth;
    return hit.generation ? hit : tolerance;
}
const BuildingView *owned_building(Client &c,ecs::EcsEntity e,BuildingView *out){
    const auto *b=world_building_view(c.match->world,e,out);
    return b&&(b->owner == c.match->players[c.local_player].entity)&&b->definition<c.assets.building_count?b:nullptr;
}
bool owned_building(Client &c,ecs::EcsEntity e){BuildingView b{};return owned_building(c,e,&b)!=nullptr;}
bool fog_present(Client &c){
    const auto owner=c.match->players[c.local_player].entity;
    if(!minimap_markers_begin(&c.minimap_cache))return false;
    bool ok=true;
    auto show=[&](ecs::EcsEntity e,bool visible){
        auto *v=static_cast<scene::Visibility *>(ecs::ecs_get(c.present.ecs,presentation_proxy(c.present,e),c.present.scene.visibility));
        if(!v){ok=false;return;}
        v->visible=visible;
    };
    for(uint32_t i=0;i<c.match->economy.deposit_count;++i){
        const auto e=logistics_deposit_entity(c.match->logistics,i);LogisticsAccess point{};
        if(!logistics_deposit_access(c.match->logistics,i,&point)){ok=false;continue;}
        const auto visibility=fog_point(c.match->fog,c.match->world,c.local_player,point.x,point.z);
        if(visibility==FOG_VISIBLE){
            uint64_t left{};
            if(!inventory_deposit_remaining(logistics_inventory(c.match->logistics),e,&left)){ok=false;continue;}
            c.deposit_seen[i]=left>0;
        }
        // In explored fog draw the last observed static silhouette. Do not
        // consult hidden current stock (which could reveal foreign work).
        show(e,visibility!=FOG_UNKNOWN&&c.deposit_seen[i]);
        ok=minimap_observe_deposit(c,e,point,visibility,c.deposit_seen[i])&&ok;
    }
    // The visibility writes are independent. Emit markers in the original
    // minimap order: deposits, buildings, then moving actors.
    visit_buildings(c,[&](ecs::EcsEntity e,const BuildingView &b,const scene::Transform &t){
        show(e,(b.owner == owner)||surveyed(c,t.translation.x,t.translation.z));
        if(b.definition<c.content->building_count){const auto &def=*c.content->buildings[b.definition];
            ok=minimap_observe_entity(c,e,b.owner,t,true,prefab_width(def),prefab_depth(def))&&ok;
        }
    });
    ok=minimap_markers_static_end(&c.minimap_cache)&&ok;
    visit_actors(c,[&](ecs::EcsEntity e,const ActorView &a,const scene::Transform &t){
        show(e,(a.owner == owner)||surveyed(c,t.translation.x,t.translation.z));
        ok=minimap_observe_entity(c,e,a.owner,t,false,0,0)&&ok;
    });
    // Corpses keep their real visible world proxies but never receive
    // minimap actor marks, exactly as the previous live-actor traversal.
    visit_corpses(c,[&](ecs::EcsEntity e,const ActorView &,const scene::Transform &t){
        show(e,surveyed(c,t.translation.x,t.translation.z));
    });
    const auto revision=fog_revision(c.match->fog,c.local_player);
    ok=minimap_markers_end(&c.minimap_cache,revision,c.config->fog_memory_darkness)&&ok;
    if(revision!=c.fog_uploaded){
        const auto *cells=fog_cells(c.match->fog,c.local_player);
        const uint8_t memory=uint8_t(lroundf(c.config->fog_memory_darkness*UINT8_MAX));
        for(uint32_t i=0;i<map_cell_count(c.match->world.map);++i){
            c.fog_pixels[i]=cells[i]==FOG_UNKNOWN?UINT8_MAX:cells[i]==FOG_EXPLORED?memory:0;
            ok=client_stain_overlay_visibility(c.stain_overlay,i,cells[i]==FOG_VISIBLE)&&ok;
        }
        // Initial upload happens once, thereafter only on a changed grid.
        if(c.fog_texture.id){
            ok=gfx::texture_update(c.fog_texture,c.fog_pixels,map_cell_count(c.match->world.map),&c.error)&&ok;
            if(ok)c.fog_uploaded=revision;
        }
    }
    return ok;
}
ecs::EcsEntity pick_building(Client &c,float x,float y,double *hit_depth){
    if(hit_depth)*hit_depth=INFINITY;
    r3::Ray3D ray{};if(!c.view_valid||!r3::camera3d_ray(&ray,c.view,x,y,float(c.w),float(c.h)))return {};
    ecs::EcsEntity hit{};double depth=INFINITY;
    visit_buildings(c,[&](ecs::EcsEntity e,const BuildingView &b,const scene::Transform &){
        if((b.owner != c.match->players[c.local_player].entity)||b.definition>=c.assets.building_count)return;
        const auto h=b.finished?c.assets.buildings[b.definition]:c.assets.site_meshes[b.definition];
        const auto *mesh=static_cast<const r3::Mesh3D *>(assets::asset_get(c.assets.server,h,c.assets.mesh_type));
        const auto *global=static_cast<const scene::GlobalTransform *>(ecs::ecs_get_const(c.present.ecs,presentation_proxy(c.present,e),c.present.scene.global));
        r3::Bounds3D bounds{};double d{};
        if(mesh&&mesh->has_bounds&&global&&r3::bounds_transform(&bounds,mesh->bounds,global->matrix.values)&&
           r3::ray_bounds_intersect(ray,bounds,0,INFINITY,&d)&&d<depth){depth=d;hit=e;}
    });
    if(hit_depth)*hit_depth=depth;
    return hit;
}
bool deposit_available(Client &c,uint32_t i){
    uint64_t remaining{};LogisticsAccess point{};
    return logistics_deposit_access(c.match->logistics,i,&point)&&surveyed(c,point.x,point.z)&&
        inventory_deposit_remaining(logistics_inventory(c.match->logistics),logistics_deposit_entity(c.match->logistics,i),&remaining)&&remaining>0;
}
uint32_t pick_deposit(Client &c,float x,float y,double *hit_depth){
    if(hit_depth)*hit_depth=INFINITY;
    r3::Ray3D ray{};
    if(!c.view_valid||!r3::camera3d_ray(&ray,c.view,x,y,float(c.w),float(c.h)))return UINT32_MAX;
    uint32_t hit=UINT32_MAX;double depth=INFINITY;
    if(!c.deposit_bounds_ready)return hit;
    for(uint32_t i=0;i<c.match->economy.deposit_count;++i){
        double d{};
        if(c.deposit_bounds_valid[i]&&r3::ray_bounds_intersect(ray,c.deposit_bounds[i],0,INFINITY,&d)&&d<depth&&deposit_available(c,i)){depth=d;hit=i;}
    }
    if(hit_depth)*hit_depth=depth;
    return hit;
}
} // namespace veingine::examples::veinbash::client
