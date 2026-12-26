#include "veingine/renderer2d/system.hpp"
#include "veingine/animation/atlas_player.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/graphics/detail/error.hpp"
#include "veingine/algorithm/radix_sort.hpp"
#include "veingine/graphics/texture.hpp"
#include "veingine/renderer2d/camera.hpp"
#include "veingine/scene/visibility.hpp"
#include <math.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::renderer2d {
struct SpriteKey {
    uint32_t entity_index, index, texture;
    int32_t order;
    BlendMode blend;
};
struct RenderScratch {
    uint32_t max;
    const assets::AssetServer *assets;
    assets::AssetTypeId texture_type;
    SpriteKey *sprites;
    SpriteInstance *sprite_instances;
    RenderStats stats;
};
ecs::EcsStatus render_register(ecs::EcsWorld *w, const scene::SceneComponents &scene, RenderComponents *out) {
    if (!w || !out || !scene::scene_components_valid(w, scene))
        return ecs::ECS_INVALID;
    const ecs::EcsComponentDesc descs[]{{sizeof(Camera2D),alignof(Camera2D),ecs::ECS_ARCHETYPE},
                                       {sizeof(Sprite2D),alignof(Sprite2D),ecs::ECS_ARCHETYPE}};
    const scene::Transform identity{};
    const ecs::EcsBundleRequirement reqs[]{{0,scene.local,false,&identity},{1,scene.local,false,&identity}};
    ecs::EcsComponent registered[sizeof(descs)/sizeof(*descs)]{};
    const auto status=ecs::ecs_register_bundle(w,descs,sizeof(descs)/sizeof(*descs),reqs,sizeof(reqs)/sizeof(*reqs),registered);
    if(status==ecs::ECS_OK)*out={scene,registered[0],registered[1]};
    return status;
}
RenderScratch *render_create(uint32_t max, const assets::AssetServer *server,
                             assets::AssetTypeId texture_type) {
    if (!max || !server ||
        !assets::asset_type_matches(server, texture_type, graphics::texture_asset_type_tag()) ||
        size_t(max) > (SIZE_MAX - sizeof(RenderScratch)) / (sizeof(SpriteKey) + sizeof(SpriteInstance)))
        return nullptr;
    auto *r = static_cast<RenderScratch *>(calloc(1, sizeof(RenderScratch)));
    if (!r)
        return nullptr;
    r->max = max;
    r->assets = server;
    r->texture_type = texture_type;
    r->stats.allocated_bytes =
        sizeof(RenderScratch) + size_t(max) * (sizeof(SpriteKey) + sizeof(SpriteInstance));
    r->sprites = static_cast<SpriteKey *>(malloc(size_t(max) * sizeof(SpriteKey)));
    r->sprite_instances = static_cast<SpriteInstance *>(malloc(size_t(max) * sizeof(SpriteInstance)));
    if (!r->sprites || !r->sprite_instances) {
        render_destroy(r);
        return nullptr;
    }
    return r;
}
void render_destroy(RenderScratch *r) {
    if (!r)
        return;
    free(r->sprites);
    free(r->sprite_instances);
    free(r);
}
RenderStats render_stats(const RenderScratch *r) { return r ? r->stats : RenderStats{}; }
namespace {
bool valid_components(const ecs::EcsWorld *w, const RenderComponents &ids) {
    const ecs::EcsComponent components[]{ids.scene.local,      ids.scene.global, ids.scene.parent,
                                         ids.scene.visibility, ids.camera,       ids.sprite};
    for (size_t i = 0; i < sizeof(components) / sizeof(components[0]); ++i)
        for (size_t j = 0; j < i; ++j)
            if (components[i] == components[j])
                return false;
    return scene::scene_components_valid(w, ids.scene) &&
           ecs::ecs_component_matches(w, ids.camera,
                                      {sizeof(Camera2D), alignof(Camera2D), ecs::ECS_ARCHETYPE}) &&
           ecs::ecs_component_matches(w, ids.sprite,
                                      {sizeof(Sprite2D), alignof(Sprite2D), ecs::ECS_ARCHETYPE});
}
bool finite(renderer2d::Point2 p) { return isfinite(p.x) && isfinite(p.y); }
bool project_sprite(const Sprite2D &s, const scene::Matrix4 &m, const View2D &cam, float c, float sn,
                    renderer2d::SpriteInstance *out) {
    if (!scene::matrix_affine(m) || !finite(s.size) || s.size.x < 0 || s.size.y < 0 || !finite(s.anchor) ||
        !finite(s.uv_min) || !finite(s.uv_max) || s.blend > renderer2d::BlendMode::additive)
        return false;
    for (auto v : s.tint)
        if (!isfinite(v) || v < 0 || v > 1)
            return false;
    const auto p0 = scene::transform_point(m, {-s.anchor.x * s.size.x, -s.anchor.y * s.size.y, 0});
    const auto vx = scene::transform_vector(m, {s.size.x, 0, 0}),
               vy = scene::transform_vector(m, {0, s.size.y, 0});
    const float x = p0.x - cam.center.x, y = p0.y - cam.center.y;
    const renderer2d::Point2 origin{cam.viewport_center.x + (x * c + y * sn) * cam.zoom,
                                    cam.viewport_center.y + (-x * sn + y * c) * cam.zoom};
    c *= cam.zoom;
    sn *= cam.zoom;
    const renderer2d::Point2 ax{vx.x * c + vx.y * sn, -vx.x * sn + vx.y * c},
        ay{vy.x * c + vy.y * sn, -vy.x * sn + vy.y * c};
    if (!finite(origin) || !finite(ax) || !finite(ay) || !finite({origin.x + ax.x, origin.y + ax.y}) ||
        !finite({origin.x + ay.x, origin.y + ay.y}) ||
        !finite({origin.x + ax.x + ay.x, origin.y + ax.y + ay.y}))
        return false;
    *out = {origin, ax, ay, s.uv_min, s.uv_max, {s.tint[0], s.tint[1], s.tint[2], s.tint[3]}};
    return true;
}
// The sorted keys' indices are a permutation of the collected instance
// indices. Move whole payloads along each cycle and mark destinations by
// rewriting only the now-unneeded source index. One temporary per cycle;
// no second full instance array or visited bitmap. Keys are regenerated
// on every draw, and order/texture/blend are never altered here.
void reorder_instances(RenderScratch &r,uint32_t count){
    for(uint32_t i=0;i<count;++i){
        if(r.sprites[i].index==i)continue;
        const auto saved=r.sprite_instances[i];
        uint32_t destination=i;
        for(;;){
            const uint32_t source=r.sprites[destination].index;
            r.sprites[destination].index=destination;
            if(source==i){r.sprite_instances[destination]=saved;break;}
            r.sprite_instances[destination]=r.sprite_instances[source];
            destination=source;
        }
    }
}
bool offscreen(const renderer2d::SpriteInstance &i, int w, int h) {
    const float minx = i.origin.x + fminf(0, i.axis_x.x) + fminf(0, i.axis_y.x),
                maxx = i.origin.x + fmaxf(0, i.axis_x.x) + fmaxf(0, i.axis_y.x),
                miny = i.origin.y + fminf(0, i.axis_x.y) + fminf(0, i.axis_y.y),
                maxy = i.origin.y + fmaxf(0, i.axis_x.y) + fmaxf(0, i.axis_y.y);
    return maxx <= 0 || maxy <= 0 || minx >= w || miny >= h;
}
uint32_t same_material_end(const SpriteKey *keys,uint32_t begin,uint32_t count){
    const auto key=keys[begin];
    uint32_t end=begin+1;
    while(end<count&&keys[end].texture==key.texture&&keys[end].blend==key.blend)++end;
    return end;
}
// Partition total painter order into contiguous runs of equal blend. A
// run ends before the first distinct texture that cannot fit. Never move
// sprites across one another, even when a later texture is already loaded.
bool draw_slot_runs(RenderScratch &r,uint32_t count,SpriteInstanceBatch *batch,
                    int width,int height,graphics::Viewport viewport,graphics::RenderError *error){
    const uint32_t limit=batch->slots.count;
    if(limit<2||limit>max_sprite_texture_slots)
        return graphics::detail::render_fail(error,"invalid ECS sprite slot budget");
    uint32_t textures[max_sprite_texture_slots];
    for(uint32_t begin=0;begin<count;){
        const auto key=r.sprites[begin];
        uint32_t end=same_material_end(r.sprites,begin,count);
        const auto *instances=r.sprite_instances+begin;
        bool drawn{};
        // A whole blend run with one texture needs neither slot writes
        // nor the optional shader or GPU byte stream.
        if(end==count||r.sprites[end].blend!=key.blend){
            drawn=sprite_instance_batch_draw(batch,key.texture,instances,end-begin,width,height,viewport,key.blend,error);
        }else{
            uint32_t used=1;textures[0]=key.texture;
            for(uint32_t i=begin;i<end;++i)r.sprites[i].index=0;
            while(end<count&&r.sprites[end].blend==key.blend){
                auto &next=r.sprites[end];
                uint32_t slot=0;
                while(slot<used&&textures[slot]!=next.texture)++slot;
                if(slot==used){
                    if(used==limit)break;
                    textures[used++]=next.texture;
                }
                // Source index has no use after the completed permutation.
                next.index=slot;
                ++end;
            }
            // The scanned run's keys are dead. Compact slot bytes forward
            // inside those exact records: a byte at offset j never
            // overwrites a later record's unread index.
            auto *slots=reinterpret_cast<uint8_t *>(r.sprites+begin);
            for(uint32_t i=begin;i<end;++i)slots[i-begin]=uint8_t(r.sprites[i].index);
            drawn=sprite_instance_batch_draw_slots(batch,textures,used,instances,slots,end-begin,
                                                   width,height,viewport,key.blend,error);
        }
        if(!drawn)return false;
        ++r.stats.draw_calls;r.stats.submitted+=end-begin;begin=end;
    }
    return true;
}
} // namespace
bool render_draw(RenderScratch *r, ecs::EcsWorld *w, const RenderComponents &ids, ecs::EcsEntity camera,
                 renderer2d::SpriteInstanceBatch *batch, int width, int height, graphics::Viewport viewport,
                 graphics::RenderError *error, const AtlasBinding *atlas) {
    if (!r || !w || !batch || !batch->vao || width <= 0 || height <= 0 || viewport.width <= 0 ||
        viewport.height <= 0 || !valid_components(w, ids))
        return graphics::detail::render_fail(error, "invalid ECS 2D render");
    animation::AtlasReadPass atlas_pass{};
    if(atlas&&(!animation::atlas_component_matches(w,atlas->player)||
       !animation::atlas_read_begin(&atlas_pass,r->assets,atlas->type)))
        return graphics::detail::render_fail(error,"invalid ECS atlas binding");
    const auto *c = static_cast<const Camera2D *>(ecs::ecs_get_const(w, camera, ids.camera));
    const auto *g =
        static_cast<const scene::GlobalTransform *>(ecs::ecs_get_const(w, camera, ids.scene.global));
    if (!c || !g || !scene::matrix_affine(g->matrix) || !finite(c->viewport_center) || !isfinite(c->zoom) ||
        c->zoom <= 0 || hypotf(g->matrix.values[0], g->matrix.values[1]) <= 0)
        return graphics::detail::render_fail(error, "invalid ECS camera 2D");
    const View2D cam{{g->matrix.values[12], g->matrix.values[13]},
                     c->viewport_center,
                     c->zoom,
                     atan2f(g->matrix.values[1], g->matrix.values[0])};
    const float cos_rotation = cosf(cam.rotation), sin_rotation = sinf(cam.rotation);
    ecs::EcsQuery query{};
    if (ecs::ecs_query_begin(w, {&ids.sprite, 1}, {}, &query) != ecs::ECS_OK)
        return graphics::detail::render_fail(error, "sprite query");
    r->stats = {0, 0, 0, 0, r->stats.allocated_bytes,0,0};
    uint32_t count = 0;
    // The AssetServer is not pumped/released during this exclusive draw.
    // Reuse the most recent exact handle only inside this pass, including
    // failed lookups. Never retain a backend object or stale revision.
    assets::AssetHandle last_texture{};
    uint32_t last_id{};
    bool cached=false;
    ecs::EcsBatch rows{};
    ecs::EcsStatus status{};
    while ((status = ecs::ecs_query_next(&query, &rows)) == ecs::ECS_OK) {
        size_t ss{}, gs{};
        auto *sprites = static_cast<const Sprite2D *>(ecs::ecs_batch_column_const(&rows, ids.sprite, &ss));
        auto *transforms =
            static_cast<const scene::GlobalTransform *>(ecs::ecs_batch_column_const(&rows, ids.scene.global, &gs));
        if (!sprites || !transforms || ss != sizeof(Sprite2D) || gs != sizeof(scene::GlobalTransform))
            return graphics::detail::render_fail(error, "sprite missing global transform");
        size_t as{};
        const auto *players=atlas?static_cast<const animation::AtlasPlayer *>(
            ecs::ecs_batch_column_const(&rows,atlas->player,&as)):nullptr;
        if(players&&as!=sizeof(animation::AtlasPlayer))
            return graphics::detail::render_fail(error,"invalid ECS atlas player column");
        scene::VisibilityBatch visibility{};
        const bool prepared=scene::scene_visibility_batch(rows,ids.scene,&visibility);
        for (uint32_t i = 0; i < rows.count; ++i) {
            if (!(prepared?scene::scene_visible_at(visibility,i):scene::scene_visible(w,rows.entities[i],ids.scene))) {
                ++r->stats.culled;
                continue;
            }
            const auto h=sprites[i].texture;
            if(!cached||h.owner!=last_texture.owner||h.slot!=last_texture.slot||h.generation!=last_texture.generation){
                const auto *tex=static_cast<const graphics::Texture *>(assets::asset_get(r->assets,h,r->texture_type));
                last_texture=h;last_id=tex?tex->id:0;cached=true;
                ++r->stats.texture_lookups;
            }
            if (!last_id) {
                ++r->stats.unavailable;
                continue;
            }
            renderer2d::SpriteInstance instance{};
            if (!project_sprite(sprites[i], transforms[i].matrix, cam, cos_rotation, sin_rotation, &instance))
                return graphics::detail::render_fail(error, "invalid sprite component");
            if(players){
                animation::AtlasRect uv{};
                if(!animation::atlas_read_rect(&atlas_pass,players[i],&uv)){
                    ++r->stats.unavailable;continue;
                }
                instance.uv_min={uv.u0,uv.v0};instance.uv_max={uv.u1,uv.v1};
            }
            if (offscreen(instance, width, height)) {
                ++r->stats.culled;
                continue;
            }
            if (count == r->max)
                return graphics::detail::render_fail(error, "sprite render scratch limit");
            const auto &s = sprites[i];
            r->sprites[count] = {rows.entities[i].index, count, last_id, s.order, s.blend};
            r->sprite_instances[count++] = instance;
        }
    }
    r->stats.atlas_lookups=atlas_pass.lookups;
    if (status != ecs::ECS_END)
        return graphics::detail::render_fail(error, "stale sprite query");
    const bool sorted = algorithm::radix_sort_u64(r->sprites, count, [](const SpriteKey &key) {
        // Flip the sign bit so the unsigned high word follows signed
        // authored order; unique entity index retains the total painter key.
        return (uint64_t(uint32_t(key.order)^0x80000000u)<<32)|key.entity_index;
    });
    if(sorted)reorder_instances(*r,count);
    if(batch->slots.count>1)return draw_slot_runs(*r,count,batch,width,height,viewport,error);
    const auto *instances=r->sprite_instances;
    // Preserve painter order; merge only adjacent same material/texture.
    for (uint32_t i = 0; i < count;) {
        const auto key = r->sprites[i];
        const uint32_t end=same_material_end(r->sprites,i,count);
        if (!renderer2d::sprite_instance_batch_draw(batch, key.texture, instances + i, end - i, width, height,
                                                    viewport, key.blend, error))
            return false;
        ++r->stats.draw_calls;
        r->stats.submitted += end - i;
        i = end;
    }
    return true;
}
} // namespace veingine::renderer2d
