#include "material_codec.hpp"
#include "veingine/renderer3d/system.hpp"
#include "render_resources.hpp"
#include "depth_order.hpp"
#include "lit_pass.hpp"
#include "point_light_pass.hpp"
#include "point_tiles.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/graphics/detail/error.hpp"
#include "veingine/algorithm/group_sort.hpp"
#include "veingine/renderer3d/asset.hpp"
#include "veingine/renderer3d/camera.hpp"
#include "veingine/scene/visibility.hpp"
#include <math.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::renderer3d {
struct MeshKey {
    Mesh3D *mesh;
    const graphics::Texture *albedo;
    uint32_t material_slot,material_generation; // owner already validated by the typed lookup
    const float *team; // Borrowed ECS tint only when shared material has a team mask.
    float tint[4];
    uint32_t index, frame_a, frame_b;
    float frame_mix;
    const SkinPalette *palette;
    const SkinRenderer *skin;
};
struct RenderScratch {
    uint32_t max, max_skinned,max_point_lights;
    float *points;
    detail::PointTileStorage *point_tiles;
    const assets::AssetServer *assets;
    assets::AssetTypeId mesh_type, texture_type, material_type;
    MeshKey *meshes;
    Instance3D *mesh_instances;
    void *batch; // One owner-thread upload batch, rigid or skinned.
    detail::MaterialStorage materials;
    RenderStats stats;
};
ecs::EcsStatus render_register(ecs::EcsWorld *w, const scene::SceneComponents &scene, RenderComponents *out) {
    if (!w || !out || !scene::scene_components_valid(w, scene))
        return ecs::ECS_INVALID;
    const ecs::EcsComponentDesc descs[]{
        {sizeof(Camera3D),alignof(Camera3D),ecs::ECS_ARCHETYPE},
        {sizeof(MeshRenderer),alignof(MeshRenderer),ecs::ECS_ARCHETYPE},
        {sizeof(DirectionalLight),alignof(DirectionalLight),ecs::ECS_ARCHETYPE},
        {sizeof(SkinRenderer),alignof(SkinRenderer),ecs::ECS_ARCHETYPE},
        {sizeof(PointLight),alignof(PointLight),ecs::ECS_SPARSE}};
    static_assert(sizeof(descs)/sizeof(*descs)==runtime_component_count);
    const scene::Transform identity{};
    const ecs::EcsBundleRequirement reqs[]{{0,scene.local,false,&identity},
                                          {1,scene.local,false,&identity},
                                          {2,scene.local,false,&identity},
                                          {4,scene.local,false,&identity}};
    ecs::EcsComponent registered[sizeof(descs)/sizeof(*descs)]{};
    const auto status=ecs::ecs_register_bundle(w,descs,sizeof(descs)/sizeof(*descs),reqs,sizeof(reqs)/sizeof(*reqs),registered);
    if(status==ecs::ECS_OK)*out={scene,registered[0],registered[1],registered[2],registered[3],registered[4]};
    return status;
}
RenderScratch *render_create(uint32_t max, const assets::AssetServer *server, assets::AssetTypeId mesh_type,
                             assets::AssetTypeId texture_type, assets::AssetTypeId material_type,
                             uint32_t max_skinned,uint32_t material_cache_entries,uint32_t max_point_lights,PointTileBudget point_tiles) {
    const bool tiled=point_tiles.tile_pixels||point_tiles.max_tiles||point_tiles.max_indices;
    if ((tiled&&(!max_point_lights||!detail::point_tile_budget_valid(point_tiles)))||
        !max || max_skinned > max || !server ||
        !assets::asset_type_matches(server, mesh_type, mesh_asset_type_tag()) ||
        !assets::asset_type_matches(server, texture_type, graphics::texture_asset_type_tag()) ||
        (material_type.index &&
         !assets::asset_type_matches(server, material_type, pbr_material_asset_type_tag())) ||
        (!material_type.index && (material_type.owner||material_cache_entries)) ||
        size_t(max) > (SIZE_MAX - sizeof(RenderScratch)) / (sizeof(MeshKey) + 2 * sizeof(Instance3D)) ||
        size_t(max_skinned) >
            (SIZE_MAX - sizeof(RenderScratch) - size_t(max) * (sizeof(MeshKey) + 2 * sizeof(Instance3D))) /
                sizeof(SkinInstance3D))
        return nullptr;
    auto *r = static_cast<RenderScratch *>(calloc(1, sizeof(RenderScratch)));
    if (!r)
        return nullptr;
    r->max = max;
    r->max_skinned = max_skinned;
    r->max_point_lights=max_point_lights;
    r->assets = server;
    r->mesh_type = mesh_type;
    r->texture_type = texture_type;
    r->material_type = material_type;
    const size_t rigid_bytes = size_t(max) * sizeof(Instance3D),
                 skin_bytes = size_t(max_skinned) * sizeof(SkinInstance3D);
    const size_t batch_bytes = rigid_bytes > skin_bytes ? rigid_bytes : skin_bytes;
    r->stats.allocated_bytes = sizeof(RenderScratch) +
                               size_t(max) * (sizeof(MeshKey) + sizeof(Instance3D)) + batch_bytes;
    constexpr size_t point_bytes=point_light_floats*sizeof(float);
    if(size_t(max_point_lights)>(SIZE_MAX-r->stats.allocated_bytes)/point_bytes){
        render_destroy(r);return nullptr;
    }
    const size_t points_bytes=size_t(max_point_lights)*point_bytes;
    r->stats.allocated_bytes+=points_bytes;
    if(tiled){
        r->point_tiles=detail::point_tile_storage_create(point_tiles,&r->stats.allocated_bytes);
        if(!r->point_tiles){render_destroy(r);return nullptr;}
    }
    if(!detail::material_storage_create(&r->materials,material_cache_entries,max,&r->stats.allocated_bytes)){
        render_destroy(r);return nullptr;
    }
    r->meshes = static_cast<MeshKey *>(malloc(size_t(max) * sizeof(MeshKey)));
    r->mesh_instances = static_cast<Instance3D *>(malloc(size_t(max) * sizeof(Instance3D)));
    r->batch = malloc(batch_bytes);
    if(points_bytes)r->points=static_cast<float *>(malloc(points_bytes));
    if (!r->meshes || !r->mesh_instances || !r->batch || (points_bytes&&!r->points)) {
        render_destroy(r);
        return nullptr;
    }
    return r;
}
void render_destroy(RenderScratch *r) {
    if (!r)
        return;
    free(r->meshes);
    free(r->mesh_instances);
    free(r->batch);
    free(r->points);
    detail::point_tile_storage_destroy(r->point_tiles);
    detail::material_storage_destroy(&r->materials);
    free(r);
}
RenderStats render_stats(const RenderScratch *r) { return r ? r->stats : RenderStats{}; }
namespace detail {
bool render_components_valid(const ecs::EcsWorld *w, const RenderComponents &ids) {
    const ecs::EcsComponent components[]{
        ids.scene.local, ids.scene.global, ids.scene.parent, ids.scene.visibility,
        ids.camera,      ids.mesh,         ids.light,        ids.skin,ids.point_light};
    for (size_t i = 0; i < sizeof(components) / sizeof(components[0]); ++i)
        for (size_t j = 0; j < i; ++j)
            if (components[i] == components[j])
                return false;
    return scene::scene_components_valid(w, ids.scene) &&
           ecs::ecs_component_matches(w, ids.camera,
                                      {sizeof(Camera3D), alignof(Camera3D), ecs::ECS_ARCHETYPE}) &&
           ecs::ecs_component_matches(w, ids.mesh,
                                      {sizeof(MeshRenderer), alignof(MeshRenderer), ecs::ECS_ARCHETYPE}) &&
           ecs::ecs_component_matches(
               w, ids.light, {sizeof(DirectionalLight), alignof(DirectionalLight), ecs::ECS_ARCHETYPE}) &&
           ecs::ecs_component_matches(w, ids.skin,
                                      {sizeof(SkinRenderer), alignof(SkinRenderer), ecs::ECS_ARCHETYPE}) &&
           ecs::ecs_component_matches(w,ids.point_light,{sizeof(PointLight),alignof(PointLight),ecs::ECS_SPARSE});
}
bool mesh_geometry_valid(const MeshRenderer &m, const Mesh3D &mesh, const scene::Matrix4 &mat) {
    if (!mesh.vao || !mesh.layout_valid || m.frame_a >= mesh.frames || m.frame_b >= mesh.frames ||
        !isfinite(m.frame_mix) || m.frame_mix < 0 || m.frame_mix > 1 || !scene::matrix_invertible(mat))
        return false;
    const auto *bounds = m.has_bounds ? &m.bounds : mesh.has_bounds ? &mesh.bounds : nullptr;
    if (bounds)
        for (unsigned i = 0; i < 3; ++i)
            if (!isfinite(bounds->min[i]) || !isfinite(bounds->max[i]) || bounds->min[i] > bounds->max[i])
                return false;
    return true;
}
const graphics::Texture *texture_asset(const assets::AssetServer *server, assets::AssetHandle handle) {
    assets::AssetInfo info{};
    if (!handle.generation || assets::asset_info(server, handle, &info) != assets::ASSET_OK ||
        !assets::asset_type_matches(server, info.type, graphics::texture_asset_type_tag()))
        return nullptr;
    return static_cast<const graphics::Texture *>(assets::asset_get(server, handle, info.type));
}
const graphics::TextureArray *texture_array_asset(const assets::AssetServer *server,
                                                  assets::AssetHandle handle) {
    assets::AssetInfo info{};
    if (!handle.generation || assets::asset_info(server, handle, &info) != assets::ASSET_OK ||
        !assets::asset_type_matches(server, info.type, graphics::texture_array_asset_type_tag()))
        return nullptr;
    return static_cast<const graphics::TextureArray *>(assets::asset_get(server, handle, info.type));
}
bool resolve_pbr_material(const assets::AssetServer *server, const PbrMaterialAsset &asset, Material3D *out,
                          bool *unavailable,uint64_t *dependency_lookups) {
    if (!server || !out || !unavailable)
        return false;
    *out = {};
    auto &m = *out;
    m.pbr=detail::material_draw_factors(asset);
    m.normal_motion=asset.normal_motion;
    m.bend=asset.bend;
    *unavailable = false;
    if (!pbr_factors_valid(m.pbr))
        return false;
    using graphics::TextureFormat;
    const assets::AssetHandle handles[]{asset.albedo, asset.orm, asset.normal, asset.emissive_map,
                                        asset.team_mask};
    const graphics::Texture **slots[]{&m.albedo, &m.orm, &m.normal, &m.emissive_map, &m.team_mask};
    for (unsigned i = 0; i < 5; ++i) {
        if (!handles[i].generation)
            continue;
        if(dependency_lookups)++*dependency_lookups;
        const auto *map = texture_asset(server, handles[i]);
        if (!map) {
            *unavailable = true;
            return false;
        }
        const auto format = i == 0 || i == 3 ? TextureFormat::srgb8_alpha8 : TextureFormat::rgba8;
        if (!map->id || (map->format != format && !(i == 4 && map->format == TextureFormat::mask8)))
            return false;
        *slots[i] = map;
    }
    m.layer_blend = asset.layer_blend;
    const assets::AssetHandle arrays[]{asset.layer_albedo, asset.layer_orm, asset.layer_normal};
    const graphics::TextureArray **array_slots[]{&m.layer_albedo, &m.layer_orm, &m.layer_normal};
    if (m.layer_blend.enabled)
        for (unsigned i = 0; i < 3; ++i) {
            if(dependency_lookups)++*dependency_lookups;
            const auto *array = texture_array_asset(server, arrays[i]);
            if (!array) {
                *unavailable = true;
                return false;
            }
            *array_slots[i] = array;
        }
    else if (arrays[0].generation || arrays[1].generation || arrays[2].generation)
        return false;
    if (asset.layer_control.generation) {
        if(dependency_lookups)++*dependency_lookups;
        m.layer_control = texture_asset(server, asset.layer_control);
        if (!m.layer_control) {
            *unavailable = true;
            return false;
        }
    }
    if (!pbr_layer_textures_valid(m))
        return false;
    return true;
}
} // namespace detail
namespace {
bool finite(scene::Vec3 v) { return isfinite(v.x) && isfinite(v.y) && isfinite(v.z); }
template <typename T> int compare_value(T a, T b) { return a < b ? -1 : a > b ? 1 : 0; }
int compare(const MeshKey &a, const MeshKey &b) {
    if (a.mesh != b.mesh)
        return uintptr_t(a.mesh) < uintptr_t(b.mesh) ? -1 : 1;
    if (a.albedo != b.albedo)
        return uintptr_t(a.albedo) < uintptr_t(b.albedo) ? -1 : 1;
    if(a.material_slot!=b.material_slot)return compare_value(a.material_slot,b.material_slot);
    if(a.material_generation!=b.material_generation)return compare_value(a.material_generation,b.material_generation);
    // Appearance is an optional instance stream, not a batching key.
    // Material, geometry, palette and uniform frame state still must match.
    if (a.palette != b.palette)
        return compare_value(uintptr_t(a.palette), uintptr_t(b.palette));
    if (a.frame_a != b.frame_a)
        return a.frame_a < b.frame_a ? -1 : 1;
    if (a.frame_b != b.frame_b)
        return a.frame_b < b.frame_b ? -1 : 1;
    if (a.frame_mix != b.frame_mix)
        return a.frame_mix < b.frame_mix ? -1 : 1;
    return 0;
}
bool appearance_differs(const MeshKey &a,const MeshKey &b){
    for(unsigned i=0;i<4;++i)if(a.tint[i]!=b.tint[i])return true;
    if(bool(a.team)!=bool(b.team))return true;
    if(a.team)for(unsigned i=0;i<3;++i)if(a.team[i]!=b.team[i])return true;
    return false;
}
struct MeshCollection {
    detail::PassResources resources{};
    const Frustum *frustum{};
    const Matrix4 *vp{};
    unsigned depth_row{3};
    graphics::RenderError *error{};
    uint32_t opaque_count{},transparent_begin{},skinned_count{};
};
bool collect_mesh(RenderScratch *r, const MeshRenderer &m, const scene::Matrix4 &mat,
                  assets::AssetHandle mesh_handle, const SkinRenderer *skin,MeshCollection &collection) {
    auto &resources=collection.resources;
    auto *error=collection.error;
    const auto *mesh=detail::typed_lookup(resources.meshes,r->assets,mesh_handle,r->mesh_type,r->stats.mesh_lookups);
    const auto *tex=m.albedo.generation?detail::typed_lookup(resources.albedo,r->assets,m.albedo,r->texture_type,r->stats.albedo_lookups):nullptr;
    if (!mesh || (m.albedo.generation && !tex)) {
        ++r->stats.unavailable;
        return true;
    }
    if (!detail::mesh_geometry_valid(m, *mesh, mat) || (tex && (!tex->id || !mesh->textured)))
        return graphics::detail::render_fail(error, "invalid mesh component");
    for (float c : m.tint)
        if (!isfinite(c))
            return graphics::detail::render_fail(error, "invalid mesh tint");
    const auto *bounds = m.has_bounds ? &m.bounds : mesh->has_bounds ? &mesh->bounds : nullptr;
    auto *material_slot=m.material.generation&&r->material_type.index?
        &detail::material_lookup(resources.materials,r->assets,m.material,r->material_type,r->stats):nullptr;
    const auto *pbr=material_slot?material_slot->asset:nullptr;
    Bounds3D expanded{};
    if(pbr&&pbr->bend.amplitude>0){
        if(mesh->joint_count||(bounds&&!pbr_bend_bounds(&expanded,*bounds,pbr->bend)))
            return graphics::detail::render_fail(error,"invalid bent mesh bounds");
        if(bounds)bounds=&expanded;
    }
    if(bounds&&!renderer3d::frustum_visible(*collection.frustum,*bounds,mat.values)){
        ++r->stats.culled;return true;
    }
    const float *team{};
    if (m.material.generation) {
        if (m.albedo.generation || !r->material_type.index)
            return graphics::detail::render_fail(error, "invalid shared material reference");
        if(!pbr){++r->stats.unavailable;return true;}
        const auto &material=detail::material_resolve(*material_slot,r->assets,r->stats);
        if(!material.valid){
            if(material.unavailable){++r->stats.unavailable;return true;}
            return graphics::detail::render_fail(error,"invalid shared PBR material");
        }
        const auto &resolved=material.value;
        if(!mesh->textured&&material.needs_uv)
            return graphics::detail::render_fail(error, "PBR map requires textured mesh");
        for (float c : m.tint)
            if (c < 0 || c > 1)
                return graphics::detail::render_fail(error, "invalid PBR tint");
        if (resolved.team_mask) {
            for (float c : m.team_color)
                if (!isfinite(c) || c < 0 || c > 1)
                    return graphics::detail::render_fail(error, "invalid team color");
            team = m.team_color;
        }
    }
    const SkinPalette *palette{};
    if (mesh->joint_count) {
        uint32_t a{}, b{};
        bool unavailable{};
        if(!skin||!detail::resolve_skin(resources.palettes,r->assets,*mesh,*skin,&palette,&a,&b,&unavailable,r->stats)){
            if (unavailable) {
                ++r->stats.unavailable;
                return true;
            }
            return graphics::detail::render_fail(error, "invalid skinned mesh reference");
        }
        if (collection.skinned_count == r->max_skinned)
            return graphics::detail::render_fail(error, "skinned render scratch limit");
        ++collection.skinned_count;
    } else if (skin)
        return graphics::detail::render_fail(error, "skin component on rigid mesh");
    if (collection.opaque_count == collection.transparent_begin)
        return graphics::detail::render_fail(error, "mesh render scratch limit");
    const bool transparent=pbr&&pbr->alpha_blend;
    uint32_t slot=collection.opaque_count;
    if(transparent){
        slot=collection.transparent_begin-1;
        // Perspective clip W equals positive view depth; orthographic clip Z
        // increases with depth. Project the transformed local bounds center.
        const auto *v=mat.values;
        double world[3]{v[12],v[13],v[14]};
        if(bounds)for(unsigned j=0;j<3;++j){
            const double center=(double(bounds->min[j])+bounds->max[j])*.5;
            for(unsigned k=0;k<3;++k)world[k]+=double(v[j*4+k])*center;
        }
        const auto row=collection.depth_row;
        const double depth=double(collection.vp->values[row])*world[0]+double(collection.vp->values[4+row])*world[1]+
            double(collection.vp->values[8+row])*world[2]+collection.vp->values[12+row];
        if(!isfinite(depth))return graphics::detail::render_fail(error,"invalid transparent mesh depth");
        // Reuse existing upload staging until both key ranges have been sorted.
        static_assert(sizeof(Instance3D)>=sizeof(double));
        static_cast<double *>(r->batch)[slot]=depth;
        collection.transparent_begin=slot;
    }else ++collection.opaque_count;
    // Render pass owns backend mutation of mesh frame/instance caches; asset data remains pinned.
    r->meshes[slot] = {const_cast<Mesh3D *>(mesh),
                        tex,
                        pbr?m.material.slot:0u,
                        pbr?m.material.generation:0u,
                        team,
                        {m.tint[0], m.tint[1], m.tint[2], m.tint[3]},
                        slot,
                        m.frame_a,
                        m.frame_b,
                        m.frame_mix,
                        palette,
                        skin};
    memcpy(r->mesh_instances[slot].transform, mat.values, sizeof(mat.values));
    return true;
}
void sort_transparent_keys(RenderScratch *r,uint32_t begin){
    const uint32_t count=r->max-begin;
    if(count<2)return;
    // Existing upload staging: full depth array, compact sortable keys and
    // two permutations. All sorting ends before staging reuse by uploads.
    static_assert(sizeof(Instance3D)>=sizeof(double)+sizeof(uint64_t)+2*sizeof(uint32_t));
    static_assert(sizeof(double)%alignof(uint64_t)==0);
    const auto *depths=static_cast<const double *>(r->batch)+begin;
    auto *keys=reinterpret_cast<uint64_t *>(static_cast<unsigned char *>(r->batch)+size_t(r->max)*sizeof(double));
    auto *scratch=reinterpret_cast<uint32_t *>(keys+count);
    detail::sort_depth_tail(r->meshes+begin,depths,count,keys,scratch);
}
bool draw_collected(RenderScratch *r,uint32_t opaque_count,uint32_t transparent_begin,detail::MaterialCache &material_cache,
                    const Matrix4 &vp, const View3D &view, const DirectionalLightParams &lighting,
                    const LitProgram &program, const DirectionalShadow *shadow,
                    graphics::RenderError *error, double visual_seconds,const PbrWind *wind,PointLightSpan points) {
    if(!detail::lit_points_bind(program,points,error,r->point_tiles))return false;
    const bool sorted = algorithm::group_sort(
        r->meshes, opaque_count, [](const MeshKey &a, const MeshKey &b) { return compare(a, b); });
    const uint32_t transparent_count=r->max-transparent_begin;
    sort_transparent_keys(r,transparent_begin);
    scene::Matrix4 identity{};
    scene::transform_matrix(scene::Transform{}, &identity);
    const float camera_position[]{view.eye.x, view.eye.y, view.eye.z};
    detail::AlphaBlendState alpha{};
    const auto draw=[&](){
        for (uint32_t i = 0; i < opaque_count+transparent_count;) {
            const bool blended=i>=opaque_count;
            // Keep the depth-sorted transparent sequence intact. OpenGL instanced
            // draws submit each instance in index order; only adjacent equivalent
            // keys can coalesce. Never reorder by material to enlarge a batch.
            const uint32_t start=blended?transparent_begin+i-opaque_count:i;
            const auto &m = r->meshes[start];
            uint32_t end = start + 1;
            bool varying=false;
            const uint32_t limit=blended?r->max:opaque_count;
            while (end < limit && !compare(m, r->meshes[end])){
                varying=varying||appearance_differs(m,r->meshes[end]);
                ++end;
            }
            if (!renderer3d::mesh_select_frames(m.mesh, m.frame_a, m.frame_b, error))
                return false;
            const bool instanced = m.palette || end - start > 1;
            if (m.palette) {
                auto *batch = static_cast<SkinInstance3D *>(r->batch);
                for (uint32_t j = start; j < end; ++j) {
                    const auto &key = r->meshes[j];
                    const auto &skin = *key.skin;
                    auto &payload = batch[j - start];
                    payload.instance = r->mesh_instances[key.index];
                    if (!skin_palette_offsets(*m.palette, m.mesh->joint_count, skin.frame_a, skin.frame_b,
                                              skin.mix, &payload.frame_a, &payload.frame_b))
                        return graphics::detail::render_fail(error, "skin pose changed during draw");
                    payload.mix = skin.mix;
                }
                if (!mesh_upload_skin_instances(m.mesh, batch, end - start, graphics::BufferUsage::stream, error))
                    return false;
            } else if (instanced) {
                const Instance3D *instances = r->mesh_instances + start;
                if (sorted||blended) {
                    auto *batch = static_cast<Instance3D *>(r->batch);
                    for (uint32_t j = start; j < end; ++j)
                        batch[j - start] = r->mesh_instances[r->meshes[j].index];
                    instances = batch;
                }
                if (!mesh_upload_instances(m.mesh, instances, end - start, graphics::BufferUsage::stream, error))
                    return false;
            }
            if(varying){
                // The previous transform upload has copied its source. Reuse
                // the same bounded staging storage, not a second CPU frame pool.
                static_assert(sizeof(InstanceAppearance3D)<=sizeof(Instance3D));
                auto *appearance=static_cast<InstanceAppearance3D *>(r->batch);
                for(uint32_t j=start;j<end;++j){
                    auto &entry=appearance[j-start];entry={};
                    const auto &key=r->meshes[j];
                    memcpy(entry.tint,key.tint,sizeof(entry.tint));
                    if(key.team)memcpy(entry.team_color,key.team,sizeof(entry.team_color));
                }
                if(!mesh_upload_instance_appearance(m.mesh,appearance,end-start,graphics::BufferUsage::stream,error))
                    return false;
                r->stats.appearance_instances+=end-start;
                r->stats.appearance_bytes+=uint64_t(end-start)*sizeof(InstanceAppearance3D);
            }
            Material3D material{};
            if(m.material_generation){
                const assets::AssetHandle handle{r->material_type.owner,m.material_slot,m.material_generation};
                auto &slot=detail::material_lookup(material_cache,r->assets,handle,r->material_type,r->stats);
                const auto &resolved=detail::material_resolve(slot,r->assets,r->stats);
                if(!resolved.valid)return graphics::detail::render_fail(error,"PBR asset changed during draw");
                material=resolved.value;
                if (m.team)
                    memcpy(material.pbr.team_color, m.team, sizeof(material.pbr.team_color));
            } else
                material.albedo = m.albedo;
            memcpy(material.tint, m.tint, sizeof(material.tint));
            if (!detail::lit_draw_scoped(blended?&alpha:nullptr,program, *m.mesh, material, lighting, shadow, vp.values,
                                      instanced ? identity.values : r->mesh_instances[m.index].transform, m.frame_mix,
                                      instanced, error, camera_position, m.palette, visual_seconds,wind,nullptr,view.orthographic_height>0))
                return false;
            ++r->stats.draw_calls;
            r->stats.submitted += end - start;
            r->stats.triangles += detail::mesh_triangle_count(*m.mesh) * (end - start);
            i += end-start;
        }
        return true;
    };
    const bool success=draw();
    const bool restored=detail::alpha_blend_end(alpha,success?error:nullptr);
    return success&&restored;
}
} // namespace
bool render_material_resolve(const assets::AssetServer *server,const PbrMaterialAsset &asset,Material3D *out){
    bool unavailable{};return detail::resolve_pbr_material(server,asset,out,&unavailable);
}
bool render_light_resolve(const ecs::EcsWorld *w,const RenderComponents &ids,ecs::EcsEntity light,DirectionalLightParams *out){
    if(!w||!out)return false;
    const auto *l=static_cast<const DirectionalLight *>(ecs::ecs_get_const(w,light,ids.light));
    const auto *lg=static_cast<const scene::GlobalTransform *>(ecs::ecs_get_const(w,light,ids.scene.global));
    if(!l||!lg||!scene::matrix_affine(lg->matrix))return false;
    const auto direction=scene::transform_vector(lg->matrix,{0,0,1});
    if(!finite(direction)||hypotf(hypotf(direction.x,direction.y),direction.z)<=0)return false;
    *out={{direction.x,direction.y,direction.z},{l->color[0],l->color[1],l->color[2]},
          {l->ambient[0],l->ambient[1],l->ambient[2]},l->environment};return true;
}
bool render_draw(RenderScratch *r, ecs::EcsWorld *w, const RenderComponents &ids, ecs::EcsEntity camera,
                 ecs::EcsEntity light, const renderer3d::LitProgram &program,
                 const renderer3d::DirectionalShadow *shadow, graphics::RenderError *error,double visual_seconds,const PbrWind *wind) {
    if (!r || !w || !program.id || !detail::render_components_valid(w, ids))
        return graphics::detail::render_fail(error, "invalid ECS 3D render");
    DirectionalLightParams lighting{};
    View3D view{};
    if (!render_camera_resolve(w,ids,camera,&view)||!render_light_resolve(w,ids,light,&lighting))
        return graphics::detail::render_fail(error, "missing ECS camera/light");
    renderer3d::Matrix4 vp{};
    renderer3d::Frustum frustum{};
    if (!renderer3d::camera3d_matrix(&vp, view) || !renderer3d::frustum_create(&frustum, vp.values))
        return graphics::detail::render_fail(error, "invalid ECS camera 3D");
    ecs::EcsQuery query{};
    if (ecs::ecs_query_begin(w, {&ids.mesh, 1}, {}, &query) != ecs::ECS_OK)
        return graphics::detail::render_fail(error, "mesh query");
    r->stats = {0, 0, 0, 0, r->stats.allocated_bytes};
    if(program.point_capacity){
        const uint32_t capacity=r->max_point_lights<program.point_capacity?r->max_point_lights:program.point_capacity;
        if(!detail::collect_point_lights(w,ids,frustum,r->points,capacity,&r->stats.point_lights,
                                         &r->stats.point_lights_culled,error))return false;
        if(program.point_tiles.tile_pixels&&r->stats.point_lights){
            if(!detail::point_tile_world_prepare(program,r->point_tiles,vp,{r->points,r->stats.point_lights},error))return false;
            r->stats.point_tiles=r->point_tiles->frame.tile_count;
            r->stats.point_tile_indices=r->point_tiles->frame.index_count;
        }
    }
    MeshCollection collection{};collection.frustum=&frustum;collection.vp=&vp;collection.depth_row=view.orthographic_height>0?2u:3u;collection.error=error;collection.transparent_begin=r->max;
    detail::material_cache_begin(collection.resources.materials,r->materials);
    ecs::EcsBatch rows{};
    ecs::EcsStatus status{};
    while ((status = ecs::ecs_query_next(&query, &rows)) == ecs::ECS_OK) {
        size_t ms{}, gs{}, ss{};
        const auto *skins = static_cast<const SkinRenderer *>(ecs::ecs_batch_column_const(&rows, ids.skin, &ss));
        if (skins && ss != sizeof(SkinRenderer))
            return graphics::detail::render_fail(error, "invalid skin column");
        auto *meshes = static_cast<const MeshRenderer *>(ecs::ecs_batch_column_const(&rows, ids.mesh, &ms));
        auto *transforms =
            static_cast<const scene::GlobalTransform *>(ecs::ecs_batch_column_const(&rows, ids.scene.global, &gs));
        if (!meshes || !transforms || ms != sizeof(MeshRenderer) || gs != sizeof(scene::GlobalTransform))
            return graphics::detail::render_fail(error, "mesh missing global transform");
        scene::VisibilityBatch visibility{};
        const bool prepared=scene::scene_visibility_batch(rows,ids.scene,&visibility);
        for (uint32_t i = 0; i < rows.count; ++i) {
            const auto &m = meshes[i];
            const auto &mat = transforms[i].matrix;
            if (!(prepared?scene::scene_visible_at(visibility,i):scene::scene_visible(w,rows.entities[i],ids.scene))) {
                ++r->stats.culled;
                continue;
            }
            if (!collect_mesh(r,m,mat,m.mesh,skins?&skins[i]:nullptr,collection))
                return false;
        }
    }
    if (status != ecs::ECS_END)
        return graphics::detail::render_fail(error, "stale mesh query");
    return draw_collected(r,collection.opaque_count,collection.transparent_begin,collection.resources.materials,vp,view,lighting,program,shadow,error,visual_seconds,wind,{r->points,r->stats.point_lights});
}
bool render_draw_entities(RenderScratch *r, ecs::EcsWorld *w, const RenderComponents &ids,
                          const RenderItem *items, uint32_t item_count, const View3D &view,
                          const DirectionalLightParams &lighting, const LitProgram &program,
                          graphics::RenderError *error, double visual_seconds) {
    if (!r || !w || !program.id || (item_count && !items) || item_count > r->max ||
        !detail::render_components_valid(w, ids))
        return graphics::detail::render_fail(error, "invalid explicit render items");
    Matrix4 vp{};
    Frustum frustum{};
    if (!camera3d_matrix(&vp,view) || !frustum_create(&frustum,vp.values))
        return graphics::detail::render_fail(error,"invalid explicit render view");
    r->stats={0,0,0,0,r->stats.allocated_bytes};
    MeshCollection collection{};collection.frustum=&frustum;collection.vp=&vp;collection.depth_row=view.orthographic_height>0?2u:3u;collection.error=error;collection.transparent_begin=r->max;
    detail::material_cache_begin(collection.resources.materials,r->materials);
    for (uint32_t i=0;i<item_count;++i) {
        const auto &item=items[i];
        if (!scene::scene_visible(w,item.entity,ids.scene)) { ++r->stats.culled; continue; }
        const auto *mesh=static_cast<const MeshRenderer *>(ecs::ecs_get_const(w,item.entity,ids.mesh));
        const auto *transform=static_cast<const scene::GlobalTransform *>(ecs::ecs_get_const(w,item.entity,ids.scene.global));
        const auto *skin=static_cast<const SkinRenderer *>(ecs::ecs_get_const(w,item.entity,ids.skin));
        if (!mesh || !transform) return graphics::detail::render_fail(error,"explicit render item missing mesh/transform");
        if (!collect_mesh(r,*mesh,transform->matrix,item.mesh_override.generation?item.mesh_override:mesh->mesh,
                          skin,collection)) return false;
    }
    return draw_collected(r,collection.opaque_count,collection.transparent_begin,collection.resources.materials,vp,view,lighting,program,nullptr,error,visual_seconds,nullptr,{});
}

} // namespace veingine::renderer3d
