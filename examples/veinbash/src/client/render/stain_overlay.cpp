#include "client/render/stain_overlay.hpp"
#include "client/assets/assets.hpp"
#include "simulation/match/match.hpp"
#include "presentation/surface/stain_view.hpp"
#include "presentation/surface/stain_geometry.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "client/render/ground_overlay_depth.hpp"
#include <math.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash {
namespace r3=renderer3d;
namespace {
struct Style {uint32_t fluid,surface,capacity;const VisualStainStyle *visual; r3::Material3D material;};
struct Bucket {uint32_t first,count,cursor;};
// One presentation ECS snapshot, borrowing only visible filtered read state.
// Backend geometry is a separate bounded renderer-facing resource.
struct StainSnapshot {const surface::StainRecord *rows;uint32_t count;uint64_t revision;};
bool add(size_t &n,size_t count,size_t item){if(count>(SIZE_MAX-n)/item)return false;n+=count*item;return true;}
bool pair_less(uint32_t f,uint32_t s,uint32_t other_f,uint32_t other_s){return f<other_f||(f==other_f&&s<other_s);}
uint32_t find_style(const Style *styles,uint32_t count,uint32_t fluid,uint32_t surface){uint32_t lo=0,hi=count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;const auto &s=styles[mid];if(pair_less(s.fluid,s.surface,fluid,surface))lo=mid+1;else hi=mid;}
    return lo<count&&styles[lo].fluid==fluid&&styles[lo].surface==surface?lo:UINT32_MAX;
}
}
struct ClientStainOverlay {
    MatchRuntime *match;const StainContent *catalog;StainView *view;ecs::EcsWorld *ecs;ecs::EcsComponent snapshot_id;ecs::EcsEntity snapshot;
    Style *styles;Bucket *buckets;r3::TexturedVertex3D *vertices;r3::Mesh3D mesh{};
    uint32_t style_count,wet_steps,bucket_count,capacity,draws,marks;size_t bytes;uint64_t uploaded,uploads;
};
namespace {
uint32_t bucket_for(const ClientStainOverlay &o,const surface::StainRecord &row){
    const uint32_t style=find_style(o.styles,o.style_count,row.key.fluid,row.surface);
    if(style==UINT32_MAX||!row.volume_ul||row.wet_ul>row.volume_ul||row.volume_ul>o.styles[style].capacity)return UINT32_MAX;
    const uint32_t wet=uint32_t(uint64_t(row.wet_ul)*(o.wet_steps-1)/row.volume_ul);
    return style*o.wet_steps+wet;
}
bool upload(ClientStainOverlay &o,const StainSnapshot &snapshot,graphics::RenderError *error){
    if(snapshot.revision==o.uploaded)return true;
    if(snapshot.count>o.capacity||(snapshot.count&&!snapshot.rows))return false;
    memset(o.buckets,0,size_t(o.bucket_count)*sizeof(Bucket));
    for(uint32_t i=0;i<snapshot.count;++i){const auto b=bucket_for(o,snapshot.rows[i]);if(b>=o.bucket_count)return false;++o.buckets[b].count;}
    uint32_t at=0;for(uint32_t i=0;i<o.bucket_count;++i){auto &b=o.buckets[i];b.first=b.cursor=at;at+=b.count*6;}
    static_assert(sizeof(assets::TexturedMeshVertex)==sizeof(r3::TexturedVertex3D));
    for(uint32_t i=0;i<snapshot.count;++i){const auto &row=snapshot.rows[i];const auto b=bucket_for(o,row);auto &batch=o.buckets[b];assets::TexturedMeshVertex vertices[6]{};
        if(!stain_geometry(o.match->world.content->terrain,*o.catalog,row,o.styles[b/o.wet_steps].capacity,vertices))return false;
        memcpy(o.vertices+batch.cursor,vertices,sizeof(vertices));batch.cursor+=6;
    }
    if(at&&!r3::mesh_upload_textured(&o.mesh,o.vertices,at,1,nullptr,0,graphics::BufferUsage::stream,error))return false;
    o.marks=snapshot.count;o.uploaded=snapshot.revision;++o.uploads;return true;
}
}
bool client_stain_overlay_create(ClientStainOverlay **out,ClientAssets &assets,MatchRuntime &match,const VisualConfig &visuals,ecs::EcsWorld *ecs,uint32_t player,graphics::RenderError *error){
    if(!out||*out||!ecs)return false;
    if(!match.stains)return !visuals.stains.count; // no hidden visuals when capability absent
    const auto *config=client_match_config(assets);const auto &v=visuals.stains;
    if(!config||!config->stains.fluid_count||!v.styles||!v.count||v.count!=config->stains.rule_count||!v.visible_limit||v.visible_limit>config->stains.max_marks||v.wet_steps<2||v.count>UINT32_MAX/v.wet_steps||v.visible_limit>INT_MAX/6)return false;
    const uint32_t bucket_count=v.count*v.wet_steps;size_t bytes=sizeof(ClientStainOverlay);
    // CPU vertices plus worst-case doubled GL streaming buffer allocation.
    if(!add(bytes,v.count,sizeof(Style))||!add(bytes,bucket_count,sizeof(Bucket))||!add(bytes,v.visible_limit,18*sizeof(r3::TexturedVertex3D))||bytes>v.bytes)return false;
    auto *o=static_cast<ClientStainOverlay *>(calloc(1,sizeof(ClientStainOverlay)));if(!o)return false;
    o->match=&match;o->catalog=&config->stains;o->ecs=ecs;o->style_count=v.count;o->wet_steps=v.wet_steps;o->bucket_count=bucket_count;o->capacity=v.visible_limit;o->uploaded=UINT64_MAX;o->bytes=bytes;
    auto fail=[&](){client_stain_overlay_destroy(o);return false;};
    o->styles=static_cast<Style *>(calloc(v.count,sizeof(Style)));o->buckets=static_cast<Bucket *>(calloc(bucket_count,sizeof(Bucket)));
    o->vertices=static_cast<r3::TexturedVertex3D *>(malloc(size_t(v.visible_limit)*6*sizeof(r3::TexturedVertex3D)));
    if(!o->styles||!o->buckets||!o->vertices)return fail();
    for(uint32_t i=0;i<v.count;++i){const auto &src=v.styles[i];auto &style=o->styles[i];style.visual=&src;
        if(src.material>=assets.material_count||!stain_fluid_find(*o->catalog,src.fluid,&style.fluid)||!stain_surface_find(*o->catalog,src.surface,&style.surface))return fail();
        const auto *material=static_cast<const r3::PbrMaterialAsset *>(assets::asset_get(assets.server,assets.materials[src.material],assets.material_type));
        if(!material||!r3::render_material_resolve(assets.server,*material,&style.material)||!style.material.albedo||!style.material.normal||!style.material.orm||
           style.material.pbr.alpha_cutoff||style.material.pbr.alpha_blend||style.material.layer_blend.enabled||style.material.bend.amplitude||style.material.pbr.encode_srgb)return fail();
    }
    algorithm::heap_sort(o->styles,v.count,[](const Style &a,const Style &b){return pair_less(a.fluid,a.surface,b.fluid,b.surface);});
    for(uint32_t i=0;i<v.count;++i){const auto &rule=o->catalog->rules[i];auto &style=o->styles[i];if(style.fluid!=rule.fluid||style.surface!=rule.surface)return fail();style.capacity=rule.capacity_ul;}
    const auto cells=map_cell_count(match.world.map);o->view=stain_view_create(match.stains,*o->catalog,cells,{v.visible_limit,v.dirty_limit,v.bytes-bytes});
    if(!o->view)return fail();
    const auto *fog=fog_cells(match.fog,player);if(!fog)return fail();
    for(uint32_t i=0;i<cells;++i)if(!stain_view_visibility(o->view,i,fog[i]==FOG_VISIBLE))return fail();
    const ecs::EcsComponentDesc desc{sizeof(StainSnapshot),alignof(StainSnapshot),ecs::ECS_ARCHETYPE};
    if(ecs::ecs_register(ecs,desc,&o->snapshot_id)!=ecs::ECS_OK||ecs::ecs_spawn(ecs,{&o->snapshot_id,1},&o->snapshot)!=ecs::ECS_OK||!r3::mesh_create(&o->mesh,error))return fail();
    *out=o;return true;
}
void client_stain_overlay_destroy(ClientStainOverlay *o){if(o){stain_view_destroy(o->view);if(o->snapshot.generation)ecs::ecs_despawn(o->ecs,o->snapshot);r3::mesh_destroy(&o->mesh);free(o->styles);free(o->buckets);free(o->vertices);free(o);}}
bool client_stain_overlay_visibility(ClientStainOverlay *o,uint32_t cell,bool visible){return !o||stain_view_visibility(o->view,cell,visible);}
bool client_stain_overlay_draw(ClientStainOverlay *o,const r3::RenderComponents &ids,ecs::EcsEntity light,const r3::LitProgram &program,const r3::DirectionalShadow *shadow,const r3::Matrix4 &vp,const r3::View3D &view,graphics::RenderError *error){
    if(!o)return true;
    o->draws=0;if(!stain_view_refresh(o->view))return false;
    auto *snapshot=static_cast<StainSnapshot *>(ecs::ecs_get(o->ecs,o->snapshot,o->snapshot_id));if(!snapshot)return false;
    const auto stats=stain_view_stats(o->view);if(snapshot->revision!=stats.revision||o->uploaded==UINT64_MAX){snapshot->rows=stain_view_rows(o->view,&snapshot->count);snapshot->revision=stats.revision;}
    if(!upload(*o,*snapshot,error))return false;
    if(!o->marks)return true;
    r3::DirectionalLightParams lighting{};scene::Matrix4 identity{};
    if(!r3::render_light_resolve(o->ecs,ids,light,&lighting)||!scene::transform_matrix(scene::Transform{},&identity))return false;
    const GLboolean blend=glIsEnabled(GL_BLEND);GLint src{},dst{},src_a{},dst_a{},eq{},eq_a{};
    const auto depth=ground_overlay_begin();
    glGetIntegerv(GL_BLEND_SRC_RGB,&src);glGetIntegerv(GL_BLEND_DST_RGB,&dst);glGetIntegerv(GL_BLEND_SRC_ALPHA,&src_a);glGetIntegerv(GL_BLEND_DST_ALPHA,&dst_a);
    glGetIntegerv(GL_BLEND_EQUATION_RGB,&eq);glGetIntegerv(GL_BLEND_EQUATION_ALPHA,&eq_a);
    glEnable(GL_BLEND);glBlendEquationSeparate(GL_FUNC_ADD,GL_FUNC_ADD);glBlendFuncSeparate(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_ZERO,GL_ONE);
    const float eye[]{view.eye.x,view.eye.y,view.eye.z};bool ok=true;
    for(uint32_t i=0;i<o->bucket_count&&ok;++i){const auto &b=o->buckets[i];if(!b.count)continue;const auto &style=o->styles[i/o->wet_steps];auto material=style.material;const auto &v=*style.visual;
        const float wet=float(i%o->wet_steps)/float(o->wet_steps-1);for(uint32_t k=0;k<3;++k)material.tint[k]=v.dry[k]+(v.wet[k]-v.dry[k])*wet;
        material.tint[3]=1;material.pbr.roughness=v.dry_roughness+(v.wet_roughness-v.dry_roughness)*wet;
        const r3::LitDrawRange range{b.first,b.count*6};ok=r3::lit_draw(program,o->mesh,material,lighting,shadow,vp.values,identity.values,0,false,error,eye,nullptr,0,nullptr,&range);if(ok)++o->draws;
    }
    ground_overlay_end(depth);
    glBlendEquationSeparate(GLenum(eq),GLenum(eq_a));glBlendFuncSeparate(GLenum(src),GLenum(dst),GLenum(src_a),GLenum(dst_a));if(!blend)glDisable(GL_BLEND);return ok;
}
StainOverlayStats client_stain_overlay_stats(const ClientStainOverlay *o){if(!o)return {};const auto stats=stain_view_stats(o->view);return {o->marks,o->draws,o->uploads,stats.revision,stats.cell_reads,stats.due_reads,o->bytes+stats.bytes,o->mesh.capacity};}
}
