#include "client/assets/assets.hpp"
#include "client/assets/startup.hpp"
#include "client/ui/minimap_data.hpp"
#include "presentation/surface/terrain_paint.hpp"
#include "presentation/surface/water.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/assets/pack.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include "veingine/renderer3d/material.hpp"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash {
namespace {
bool terrain_asset(ClientAssets &a) {
    const auto *c = client_content(a);
    const auto *cfg = client_config(a);
    if (!c || !cfg)
        return false;
    const auto &map = c->terrain;
    const uint64_t count = uint64_t(map.columns) * map.rows * 6;
    if (count > UINT32_MAX || count > SIZE_MAX / sizeof(assets::TexturedMeshVertex))
        return false;
    const auto bytes = assets::mesh_asset_size(size_t(count), 1, 0, true);
    if (!bytes || bytes > a.limits.max_host_bytes)
        return false;
    auto *vertices = static_cast<assets::TexturedMeshVertex *>(malloc(size_t(count) * sizeof(assets::TexturedMeshVertex)));
    auto *encoded = static_cast<uint8_t *>(malloc(bytes));
    bool ok = vertices && encoded;
    if (ok) {
        size_t out = 0;
        for (uint32_t z = 0; ok&&z < map.rows; ++z)
            for (uint32_t x = 0; ok&&x < map.columns; ++x) {
                const auto idx = x + z * map.columns;
                // Material rules and generated control map determine colour;
                // navigation costs are not a hidden colour/category switch.
                constexpr unsigned vx[]{0, 0, 1, 0, 1, 1}, vz[]{0, 1, 1, 0, 1, 0};
                const float px = float(x) * map.cell_size - c->map_width * .5f,
                            pz = float(z) * map.cell_size - c->map_depth * .5f;
                const float xx[] = {px, px, px + map.cell_size, px, px + map.cell_size, px + map.cell_size};
                const float zz[] = {pz, pz + map.cell_size, pz + map.cell_size, pz, pz + map.cell_size, pz};
                float normals[2][3]{};
                if(!terrain_triangle_normal(map,idx,true,normals[0])||!terrain_triangle_normal(map,idx,false,normals[1])){ok=false;break;}
                for (unsigned i = 0; i < 6; ++i) {
                    float elevation{};
                    if(!terrain_vertex_height(map,x+vx[i],z+vz[i],&elevation)){ok=false;break;}
                    const auto *n=normals[i/3];
                    vertices[out++] = {{{xx[i],elevation,zz[i]},
                                        {1,1,1}, {n[0],n[1],n[2]}},
                                       {float(x%cfg->terrain_texture_cells+vx[i])/cfg->terrain_texture_cells,
                                        float(z%cfg->terrain_texture_cells+vz[i])/cfg->terrain_texture_cells}};
                }
            }
        ok = ok&&out==count&&assets::mesh_asset_encode(encoded, bytes, vertices, size_t(count), 1, nullptr, 0, true);
    }
    free(vertices);
    if (ok)
        ok = assets::asset_request_memory(a.server, a.mesh_type, "generated/terrain.mesh", 0, encoded, bytes,
                                          &a.terrain) == assets::ASSET_OK &&
             asset_ready(a.server, a.terrain);
    free(encoded);
    return ok;
}
bool water_asset(ClientAssets &a){
    const auto *c=client_content(a);const auto *v=client_visuals(a);
    if(!c||!v)return false;
    if(!c->terrain.water_enabled)return true;
    if(!v->water.enabled||v->water.material>=a.material_count)return false;
    uint8_t *bytes{};size_t size{};
    if(!water_surface_mesh(c->terrain,v->water.style,a.limits.max_host_bytes,&bytes,&size))return false;
    a.water_material=a.materials[v->water.material];
    if(!size)return true;
    const bool ok=assets::asset_request_memory(a.server,a.mesh_type,"generated/water.mesh",0,bytes,size,&a.water_mesh)==assets::ASSET_OK&&asset_ready(a.server,a.water_mesh);
    free(bytes);return ok;
}
bool minimap_asset(ClientAssets &a){
    const auto *c=client_content(a);const auto *cfg=client_config(a);const auto *visual=client_visuals(a);
    if(!c||!cfg||!visual)return false;
    uint8_t *data{};size_t size{};
    if(!minimap_base_data(*c,cfg->colors,visual->water.minimap,a.limits.max_host_bytes,&data,&size))return false;
    const bool ok=assets::asset_request_memory(a.server,a.texture_type,"generated/minimap",0,data,size,&a.minimap)==assets::ASSET_OK&&
                  asset_ready(a.server,a.minimap);
    free(data);return ok;
}

const VisualConfig *visuals(const ClientAssets &a) {
    return static_cast<const VisualConfig *>(assets::asset_get(a.server,a.visuals,a.visual_type));
}
bool create_materials(ClientAssets &a) {
    const auto *v=visuals(a);if(!v)return false;
    a.material_count=v->material_count;
    a.materials=static_cast<assets::AssetHandle *>(calloc(a.material_count,sizeof(assets::AssetHandle)));
    if(!a.materials)return false;
    const size_t size=renderer3d::pbr_material_asset_size();
    auto *encoded=static_cast<uint8_t *>(malloc(size));if(!encoded)return false;
    bool ok=true;
    for(uint32_t i=0;ok&&i<a.material_count;++i){
        // Copy the cold authored definition before requesting/pumping further assets.
        const auto *current=visuals(a);if(!current){ok=false;break;}
        const auto value=current->materials[i];
        renderer3d::PbrMaterialAsset m{};m.encode_srgb=false;
        m.alpha_cutoff=value.alpha_cutoff;m.double_sided=value.double_sided;m.alpha_blend=value.alpha_blend;
        m.environment_specular=value.environment_specular;
        m.normal_motion={value.normal_scale_a,value.normal_scale_b,{value.normal_rate_a[0],value.normal_rate_a[1]},
            {value.normal_rate_b[0],value.normal_rate_b[1]},value.normal_mix};
        m.bend={value.bend_amplitude,value.bend_base,value.bend_height,value.bend_frequency,value.bend_rate,
                {value.bend_direction[0],value.bend_direction[1]}};
        m.metallic=value.metallic;m.roughness=value.roughness;m.ao=value.ao;
        m.normal_scale=value.normal_scale;m.team_strength=value.team_strength;
        memcpy(m.emissive,value.emissive,sizeof(m.emissive));
        if(value.layered.enabled){
            const auto &src=value.layered;auto &b=m.layer_blend;
            b.enabled=true;b.world_uv=src.world_uv;b.fallback_layer=src.fallback_layer;
            b.relief_width=src.relief_width;b.relief_strength=src.relief_strength;
            b.noise_frequency=src.noise_frequency;b.noise_strength=src.noise_strength;
            b.macro_frequency=src.macro_frequency;b.macro_strength=src.macro_strength;
            b.patch_mask=src.patch_mask;b.patch_seed=src.patch_seed;b.patch_metres=src.patch_metres;b.patch_overlap=src.patch_overlap;
            for(unsigned k=0;k<4;++k){
                const auto &r=src.rules[k];
                b.layers[k]={r.height_min,r.height_max,r.height_width,r.slope_min,r.slope_max,r.slope_width,r.uv_scale,r.weight};
            }
            if(src.path_control){
                const auto *c=client_content(a);
                uint8_t *pixels{};size_t bytes{};
                if(!c||!path_control_texture(*c,src.control_density,src.path_fade,src.path_layer,a.limits.max_host_bytes,&pixels,&bytes,src.path_edge_variation,src.path_noise_frequency)){ok=false;break;}
                if(!shore_control_apply(*c,src.shore,a.limits.max_host_bytes,pixels,bytes)||!biome_control_apply(*c,pixels,bytes)){free(pixels);ok=false;break;}
                b.control_origin[0]=-c->map_width*.5f;b.control_origin[1]=-c->map_depth*.5f;
                b.control_extent[0]=c->map_width;b.control_extent[1]=c->map_depth;b.control_strength=src.control_strength;
                char control_key[256]{};const int n=snprintf(control_key,sizeof(control_key),"generated/terrain_control/%s.tex",value.id);
                const bool loaded=n>0&&size_t(n)<sizeof(control_key)&&
                    assets::asset_request_memory(a.server,a.texture_type,control_key,0,pixels,bytes,&m.layer_control)==assets::ASSET_OK&&asset_ready(a.server,m.layer_control);
                free(pixels);
                if(!loaded){ok=false;break;}
            }
        }
        // Every texture row is independent, its path belongs to the local
        // authored-value copy. Keep the original retained handle mapping;
        // the material is encoded only after every required row is ready.
        const auto &layers=value.layered;
        StartupAssetRequest textures[]{
            {a.array_srgb_type,layers.enabled?layers.albedo:nullptr},
            {a.array_linear_type,layers.enabled?layers.orm:nullptr},
            {a.array_linear_type,layers.enabled?layers.normal:nullptr},
            {a.srgb_type,*value.albedo?value.albedo:nullptr,graphics::texture_alpha_cutoff_variant(value.alpha_cutoff)},
            {a.texture_type,*value.orm?value.orm:nullptr},
            {a.texture_type,*value.normal?value.normal:nullptr},
            {a.srgb_type,*value.emissive_map?value.emissive_map:nullptr},
            {a.texture_type,*value.team_mask?value.team_mask:nullptr}
        };
        if(!request_ready_group(a.server,textures,sizeof(textures)/sizeof(*textures))){ok=false;break;}
        m.layer_albedo=textures[0].handle;m.layer_orm=textures[1].handle;m.layer_normal=textures[2].handle;
        m.albedo=textures[3].handle;m.orm=textures[4].handle;m.normal=textures[5].handle;
        m.emissive_map=textures[6].handle;m.team_mask=textures[7].handle;
        char key[256]{};const int n=snprintf(key,sizeof(key),"generated/material/%s",value.id);
        ok=n>0&&size_t(n)<sizeof(key)&&
            renderer3d::pbr_material_asset_encode(encoded,size,m)&&
            assets::asset_request_memory(a.server,a.material_type,key,0,encoded,size,&a.materials[i])==assets::ASSET_OK&&
            asset_ready(a.server,a.materials[i]);
        if(!ok)fprintf(stderr,"Material unavailable: %s\n",value.id);
    }
    free(encoded);
    v=visuals(a);
    if(!ok||!v||v->terrain_material>=a.material_count)return false;
    a.terrain_material=a.materials[v->terrain_material];return true;
}
bool load_bound_mesh(ClientAssets &a,const char *mesh,assets::AssetHandle *out,assets::AssetHandle *material) {
    const auto *v=visuals(a);uint32_t index{};
    if(!v||!visual_find_binding(*v,mesh,&index)||index>=a.binding_count||v->bindings[index].material>=a.material_count){
        fprintf(stderr,"Missing material binding: %s\n",mesh);return false;}
    *material=a.materials[v->bindings[index].material];
    // Each distinct mesh acquires exactly one lease. Thousands of authored
    // scene instances share that handle; no per-instance asset requests.
    if(!a.binding_meshes[index].generation&&!request_ready(a.server,a.mesh_type,mesh,&a.binding_meshes[index]))return false;
    *out=a.binding_meshes[index];return true;
}
// Resolve optional fitted geometry from another real authored equipment slot.
// All alternatives share the same item, core slot and original skeleton.
bool load_wearable_fits(ClientAssets &a,const ActorSkinAsset &skin,uint32_t actor,uint32_t wearable,
                        const VisualWearableDef &item,WearableMeshAsset &out){
    if(!item.fit_count)return true;
    const auto *current=client_content(a);const auto *raw=client_economy(a);
    const auto *layout=current&&raw?economy_inventory_layout(*raw,current->actors[actor]->id):nullptr;
    if(!layout)return false;
    uint32_t fit=0;while(fit<layout->slot_count&&strcmp(layout->slots[fit].id,item.fit_slot))++fit;
    if(fit>=layout->slot_count||fit==out.slot){
        fprintf(stderr,"Wearable %s references invalid fit slot %s\n",item.resource,item.fit_slot);return false;
    }
    out.fit_slot=fit;out.fit_count=item.fit_count;
    out.fits=static_cast<WearableFitAsset *>(calloc(out.fit_count,sizeof(WearableFitAsset)));
    if(!out.fits)return false;
    for(uint32_t k=0;k<out.fit_count;++k){
        // Asset requests may refresh resident pointers; never retain an
        // authored array element across another load.
        current=client_content(a);const auto *v=visuals(a);raw=client_economy(a);
        const auto *rd=current&&v?visual_find_actor_rig(*v,current->actors[actor]->id):nullptr;
        layout=current&&raw?economy_inventory_layout(*raw,current->actors[actor]->id):nullptr;
        if(!layout||!rd||wearable>=rd->wearable_count||k>=rd->wearables[wearable].fit_count||fit>=layout->slot_count)return false;
        const auto def=rd->wearables[wearable].fits[k];auto &f=out.fits[k];bool allowed=false;
        for(uint32_t g=0;g<layout->slots[fit].item_count;++g)allowed|=!strcmp(layout->slots[fit].items[g],def.resource);
        if(!allowed||!content_find_resource(*current,def.resource,&f.resource)){
            fprintf(stderr,"Wearable %s fit requires %s in incompatible slot %s\n",item.resource,def.resource,item.fit_slot);return false;
        }
        if(!load_bound_mesh(a,def.mesh,&f.mesh,&f.material))return false;
        const auto *fm=static_cast<const renderer3d::Mesh3D *>(assets::asset_get(a.server,f.mesh,a.mesh_type));
        const auto *rig=static_cast<const animation::RigData *>(assets::asset_get(a.server,skin.rig,a.rig_type));
        if(!fm||!rig||fm->joint_count!=rig->joint_count||!assets::skeleton_layout_matches(fm->skeleton,skin.skeleton)){
            fprintf(stderr,"Wearable fit rig mismatch: %s\n",def.mesh);return false;
        }
    }
    qsort(out.fits,out.fit_count,sizeof(WearableFitAsset),[](const void *a,const void *b){
        const auto x=static_cast<const WearableFitAsset *>(a)->resource,y=static_cast<const WearableFitAsset *>(b)->resource;
        return x==y?0:x<y?-1:1;
    });
    for(uint32_t k=1;k<out.fit_count;++k)if(out.fits[k-1].resource==out.fits[k].resource)return false;
    return true;
}
bool section_slot(const EconomyContent &economy,const Content &content,const PrefabDefinition &prefab,const ActorSkinAsset &skin,
                  const char *slot_key,const char *resource_key,uint32_t *slot,uint32_t *resource,bool require_core){
    if(!*slot_key||!*resource_key)return false;
    const auto *layout=economy_inventory_layout(economy,prefab.id);
    if(!layout||!content_find_resource(content,resource_key,resource))return false;
    uint32_t i=0;while(i<layout->slot_count&&strcmp(layout->slots[i].id,slot_key))++i;
    if(i==layout->slot_count)return false;
    for(uint32_t j=0;j<skin.wearable_count;++j)if(skin.wearables[j].slot==i&&skin.wearables[j].resource==*resource){
        if(require_core&&!skin.wearables[j].mesh.generation)return false;
        *slot=i;return true;
    }
    return false;
}
bool load_region_sections(ClientAssets &a,uint32_t actor){
    const auto *content=client_content(a);const auto *v=visuals(a);
    if(!content||!v||actor>=content->actor_count)return false;
    const auto *rig=visual_find_actor_rig(*v,content->actors[actor]->id);
    if(!rig)return false;
    auto &skin=a.skins[actor];skin.section_count=rig->section_count;
    if(!skin.section_count)return true;
    skin.sections=static_cast<RegionSectionAsset *>(calloc(skin.section_count,sizeof(RegionSectionAsset)));
    if(!skin.sections)return false;
    for(uint32_t i=0;i<skin.section_count;++i){
        content=client_content(a);v=visuals(a);const auto *economy=client_economy(a);
        rig=content&&v?visual_find_actor_rig(*v,content->actors[actor]->id):nullptr;
        if(!rig||!economy||i>=rig->section_count)return false;
        const auto item=rig->sections[i];auto &out=skin.sections[i];out={};
        const auto &prefab=*content->actors[actor];
        if((*item.slot&&!section_slot(*economy,*content,prefab,skin,item.slot,item.resource,&out.slot,&out.resource,false))||
           (*item.cover_slot&&!section_slot(*economy,*content,prefab,skin,item.cover_slot,item.cover_resource,&out.cover_slot,&out.cover_resource,true))){
            fprintf(stderr,"Region section has no compatible wearable or visible cover: %s.%s\n",item.component,item.field);return false;
        }
        auto load=[&](const char *name,assets::AssetHandle *mesh,assets::AssetHandle *material){
            if(!*name)return true;
            if(!load_bound_mesh(a,name,mesh,material))return false;
            const auto *native=static_cast<const renderer3d::Mesh3D *>(assets::asset_get(a.server,*mesh,a.mesh_type));
            if(!native||!native->joint_count||!assets::skeleton_layout_matches(native->skeleton,skin.skeleton)){
                fprintf(stderr,"Region section rig mismatch: %s\n",name);return false;
            }
            return true;
        };
        if(!load(item.present,&out.present,&out.present_material)||!load(item.missing,&out.missing,&out.missing_material))return false;
    }
    return true;
}
bool create_mesh_lods(ClientAssets &a){
    const auto *v=visuals(a);if(!v)return false;
    for(uint32_t i=0;i<v->binding_count;++i){
        const auto count=v->bindings[i].lod_count;
        if(!count)continue;
        if(count>size_t(PTRDIFF_MAX)/sizeof(*a.lod_triangles)-a.lod_triangle_capacity)return false;
        a.lod_triangle_capacity+=count;
        ++a.lod_count;
    }
    a.lod_sets=static_cast<renderer3d::MeshLodSet *>(calloc(a.lod_count,sizeof(renderer3d::MeshLodSet)));
    if(a.lod_count){
        a.lod_offsets=static_cast<size_t *>(calloc(a.lod_count,sizeof(*a.lod_offsets)));
        a.lod_triangles=static_cast<uint64_t *>(calloc(a.lod_triangle_capacity,sizeof(*a.lod_triangles)));
        if(!a.lod_sets||!a.lod_offsets||!a.lod_triangles)return false;
    }
    uint32_t out=0;
    for(uint32_t i=0;i<a.binding_count;++i){
        v=visuals(a);if(!v)return false;
        const auto &binding=v->bindings[i];if(!binding.lod_count)continue;
        const uint32_t count=binding.lod_count,material_index=binding.material;
        if(material_index>=a.material_count)return false;
        auto *levels=static_cast<renderer3d::MeshLodLevel *>(calloc(count,sizeof(renderer3d::MeshLodLevel)));
        if(!levels)return false;
        auto &set=a.lod_sets[out++];set.levels=levels;set.count=count;set.hysteresis=binding.lod_hysteresis;
        // A wearable may share its parent's rig but have its own LOD set.
        // Bound by the union of each authoring rig that references this mesh.
        bool skinned=false;
        for(uint32_t r=0;r<v->actor_rig_count;++r){
            const auto &rig=v->actor_rigs[r];bool bound=!strcmp(rig.mesh,binding.mesh);
            for(uint32_t j=0;j<rig.wearable_count&&!bound;++j){
                const auto &w=rig.wearables[j];bound=!strcmp(w.mesh,binding.mesh);
                for(uint32_t k=0;k<w.fit_count&&!bound;++k)bound=!strcmp(w.fits[k].mesh,binding.mesh);
            }
            for(uint32_t j=0;j<rig.cosmetic_count&&!bound;++j)
                for(uint32_t k=0;k<rig.cosmetics[j].choice_count&&!bound;++k)
                    bound=!strcmp(rig.cosmetics[j].choices[k].mesh,binding.mesh);
            for(uint32_t j=0;j<rig.cargo_count&&!bound;++j)bound=!strcmp(rig.cargo[j].mesh,binding.mesh);
            for(uint32_t j=0;j<rig.section_count&&!bound;++j)bound=!strcmp(rig.sections[j].present,binding.mesh)||!strcmp(rig.sections[j].missing,binding.mesh);
            if(!bound)continue;
            for(unsigned k=0;k<3;++k){
                if(!skinned||rig.bounds_min[k]<set.bounds.min[k])set.bounds.min[k]=rig.bounds_min[k];
                if(!skinned||rig.bounds_max[k]>set.bounds.max[k])set.bounds.max[k]=rig.bounds_max[k];
            }
            skinned=true;
        }
        for(uint32_t j=0;j<count;++j){
            v=visuals(a);if(!v||v->bindings[i].lod_count!=count)return false;
            const auto def=v->bindings[i].lods[j];levels[j].min_pixels=def.min_pixels;
            if(j==0){assets::AssetHandle material{};if(!load_bound_mesh(a,def.mesh,&levels[j].mesh,&material))return false;}
            else if(!request_ready(a.server,a.mesh_type,def.mesh,&levels[j].mesh))return false;
            const auto *mesh=static_cast<const renderer3d::Mesh3D *>(assets::asset_get(a.server,levels[j].mesh,a.mesh_type));
            if(!mesh||(!skinned&&!mesh->has_bounds)||(skinned!=(mesh->joint_count!=0)))return false;
            if(!skinned){
                for(unsigned k=0;k<3;++k){
                    if(!j||mesh->bounds.min[k]<set.bounds.min[k])set.bounds.min[k]=mesh->bounds.min[k];
                    if(!j||mesh->bounds.max[k]>set.bounds.max[k])set.bounds.max[k]=mesh->bounds.max[k];
                }
            }
        }
        const auto *material=static_cast<const renderer3d::PbrMaterialAsset *>(
            assets::asset_get(a.server,a.materials[material_index],a.material_type));
        if(!material||(material->bend.amplitude>0&&(skinned||
            !renderer3d::pbr_bend_bounds(&set.bounds,set.bounds,material->bend))))return false;
    }
    return out==a.lod_count&&client_prepare_lods(a);
}
} // namespace
const Content *client_content(const ClientAssets &a) {
    return static_cast<const Content *>(assets::asset_get(a.server, a.content, a.content_type));
}
const EconomyContent *client_economy(const ClientAssets &a) {
    return static_cast<const EconomyContent *>(assets::asset_get(a.server,a.economy,a.economy_type));
}
const VisualConfig *client_visuals(const ClientAssets &a){return visuals(a);}
bool client_bound_mesh(const ClientAssets &a,const char *name,assets::AssetHandle *mesh,assets::AssetHandle *material) {
    const auto *v=visuals(a);uint32_t index{};
    if(!mesh||!material||!v||!visual_find_binding(*v,name,&index)||index>=a.binding_count||
       v->bindings[index].material>=a.material_count||!a.binding_meshes[index].generation)return false;
    *mesh=a.binding_meshes[index];*material=a.materials[v->bindings[index].material];return true;
}
const ClientConfig *client_config(const ClientAssets &a) {
    return static_cast<const ClientConfig *>(assets::asset_get(a.server, a.config, a.config_type));
}
bool client_assets_open(ClientAssets *out,const char *root,const char *view_config,const char *pack) {
    if(!out||out->server||((root==nullptr)==(pack==nullptr))||!view_config)return false;
    auto &a = *out; // Settings are borrowed by loader, so never move this object.
    // Immutable client setup registers 16 visual/content loaders, 2 audio
    // loaders and 1 authored particle definition. This is a technical registry cap.
    constexpr uint32_t startup_types=16+2+1+1+1+1; // session catalog and command schemas
    const assets::AssetConfig config{root,a.limits.max_entries+128+session_schema_file_limit,startup_types,startup_pending,1,startup_path_bytes,16*1024*1024,128*1024*1024,4096};
    // Bound the TOC by the same client host budget; individual entries remain
    // limited by the same max_source_bytes as loose files. Count and per-entry
    // limits also bound the total payload independently of the archive size.
    const assets::PackLimits pack_limits{config.max_assets,a.limits.max_host_bytes,config.max_path_bytes,config.max_source_bytes,uint64_t(INT64_MAX)};
    a.server=pack?assets::asset_server_create_packed(config,pack,pack_limits):assets::asset_server_create(config);
    return a.server && assets::asset_register(a.server, client_config_loader(), &a.config_type)==assets::ASSET_OK &&
           request_ready(a.server,a.config_type,view_config,&a.config);
}
bool client_assets_preload_ui(ClientAssets *out) {
    if(!out||!out->server||!client_config(*out))return false;
    auto &a=*out;
    char path[1024]{};
    const ClientConfig *cfg{};
    if(assets::asset_register(a.server,assets::raw_bytes_asset_loader(),&a.raw_type)!=assets::ASSET_OK||
       assets::asset_register(a.server,graphics::texture_asset_loader(&a.hud_settings),&a.hud_texture_type)!=assets::ASSET_OK||
       assets::asset_register(a.server,match_config_loader(),&a.match_type)!=assets::ASSET_OK)return false;
    cfg=client_config(a);if(!cfg)return false;
    strcpy(path, cfg->font);
    if(!request_ready(a.server,a.raw_type,path,&a.font))return false;
    cfg=client_config(a);
    if(!cfg||strlen(cfg->hud_art.atlas)>=sizeof(path))return false;
    strcpy(path,cfg->hud_art.atlas);
    if(!request_ready(a.server,a.hud_texture_type,path,&a.hud_atlas))return false;
    cfg=client_config(a);
    const auto *atlas=static_cast<const graphics::Texture *>(assets::asset_get(a.server,a.hud_atlas,a.hud_texture_type));
    if(!cfg||!atlas||atlas->width!=int(cfg->hud_art.columns*cfg->hud_art.tile_size)||
       atlas->height!=int(cfg->hud_art.rows*cfg->hud_art.tile_size)){fprintf(stderr,"HUD atlas dimensions mismatch\n");return false;}
    return true;
}
bool client_assets_load_menu_background(ClientAssets &a){
    const auto *cfg=client_config(a);
    if(!a.server||!cfg||a.menu_background.generation)return false;
    return !cfg->menu.background[0]||request_ready(a.server,a.hud_texture_type,cfg->menu.background,&a.menu_background);
}
bool client_assets_release_menu_background(ClientAssets &a){
    if(!a.menu_background.generation)return true;
    if(assets::asset_release(a.server,a.menu_background)!=assets::ASSET_OK)return false;
    a.menu_background={};return true;
}
bool client_assets_load_catalog(ClientAssets &a,const char *path){
    return a.server&&path&&!a.catalog.generation&&assets::asset_register(a.server,session_catalog_loader(),&a.catalog_type)==assets::ASSET_OK&&
        request_ready(a.server,a.catalog_type,path,&a.catalog);
}
const SessionCatalog *client_session_catalog(const ClientAssets &a){
    return static_cast<const SessionCatalog *>(assets::asset_get(a.server,a.catalog,a.catalog_type));
}
const MatchConfig *client_match_config(const ClientAssets &a){
    return static_cast<const MatchConfig *>(assets::asset_get(a.server,a.match,a.match_type));
}
bool client_assets_select_match(ClientAssets *out,const char *path){
    if(!out||!out->server||!path||!*path)return false;
    auto &a=*out;assets::AssetHandle next{};
    if(!request_ready(a.server,a.match_type,path,&next))return false;
    if(a.match.generation&&assets::asset_release(a.server,a.match)!=assets::ASSET_OK){
        assets::asset_release(a.server,next);return false;
    }
    a.match=next;return true;
}
void client_authority_release(ClientAssets &a,assets::AssetHandle (&leases)[SESSION_ROLE_COUNT]){
    for(auto &h:leases)if(h.generation){assets::asset_release(a.server,h);h={};}
}
bool client_authority_sources(ClientAssets &a,const SessionPaths &paths,uint64_t selection,assets::AssetHandle (&leases)[SESSION_ROLE_COUNT],uint64_t *fingerprint,const char *const *schema_keys,uint32_t schema_count){
    if(!a.server||!selection||!fingerprint)return false;
    for(auto h:leases)if(h.generation)return false;
    for(auto role:session_authority_roles)
        if(!request_ready(a.server,a.raw_type,paths.paths[role],leases+role)){client_authority_release(a,leases);return false;}
    SessionSourceBytes bytes[SESSION_ROLE_COUNT]{};
    for(auto role:session_authority_roles){
        const auto *raw=static_cast<const assets::RawBytes *>(assets::asset_get(a.server,leases[role],a.raw_type));
        if(!raw){client_authority_release(a,leases);return false;}
        bytes[role]={paths.paths[role],raw->bytes,raw->size};
    }
    uint64_t base{};
    if(!session_role_fingerprint(selection,session_authority_mask,bytes,&base)||
       !session_schemas_load(a.schemas,a.server,a.raw_type,schema_keys,schema_count,a.limits,base,fingerprint,
           [](assets::AssetServer *server,assets::AssetHandle h,void *){return asset_ready(server,h);},nullptr)){
        client_authority_release(a,leases);return false;
    }
    return true;
}
bool client_assets_preload(ClientAssets *out,const char *scenario,const char *match_config,const char *economy_config,
                           const char *visual_config, const char *environment_config,const assets::AssetHandle *authority) {
    if (!out || !out->server || !scenario || !match_config || !economy_config || !visual_config || !environment_config || !client_config(*out)) return false;
    auto &a = *out;
    a.mesh_settings.skin_influence_bounds=client_config(a)->inventory_popup.physical.inspect.present;
    if(authority&&a.match.generation){
        if(assets::asset_release(a.server,a.match)!=assets::ASSET_OK)return false;
        a.match={};
    }
    auto load_role=[&](SessionRole role,assets::AssetTypeId type,const char *path,assets::AssetHandle *handle){
        if(!authority)return request_ready(a.server,type,path,handle);
        const auto *source=static_cast<const assets::RawBytes *>(assets::asset_get(a.server,authority[role],a.raw_type));
        if(!source||!source->bytes||!source->size||handle->generation)return false;
        return assets::asset_request_memory(a.server,type,path,0,source->bytes,source->size,handle)==assets::ASSET_OK&&asset_ready(a.server,*handle);
    };
    if (assets::asset_register(a.server, content_asset_loader(&a.limits), &a.content_type) !=
            assets::ASSET_OK ||
        assets::asset_register(a.server, renderer3d::mesh_file_asset_loader(&a.mesh_settings),
                               &a.mesh_type) != assets::ASSET_OK ||
        assets::asset_register(a.server, graphics::texture_asset_loader(&a.texture_settings),
                               &a.texture_type) != assets::ASSET_OK ||
        assets::asset_register(a.server,economy_content_asset_loader(&a.limits),&a.economy_type)!=assets::ASSET_OK||
        assets::asset_register(a.server,visual_config_loader(),&a.visual_type)!=assets::ASSET_OK||
        assets::asset_register(a.server,graphics::texture_asset_loader(&a.srgb_settings),&a.srgb_type)!=assets::ASSET_OK||
        assets::asset_register(a.server,renderer3d::pbr_material_asset_loader(),&a.material_type)!=assets::ASSET_OK||
        assets::asset_register(a.server,graphics::texture_array_asset_loader(&a.texture_settings),&a.array_linear_type)!=assets::ASSET_OK||
        assets::asset_register(a.server,graphics::texture_array_asset_loader(&a.srgb_settings),&a.array_srgb_type)!=assets::ASSET_OK||
        assets::asset_register(a.server,animation::rig_asset_loader(),&a.rig_type)!=assets::ASSET_OK||
        assets::asset_register(a.server,renderer3d::skin_palette_asset_loader(),&a.skin_palette_type)!=assets::ASSET_OK||
        assets::asset_register(a.server,environment_config_loader(),&a.environment_type)!=assets::ASSET_OK||
        !(authority?load_role(SESSION_MATCH,a.match_type,match_config,&a.match):client_assets_select_match(&a,match_config))||
        !load_role(SESSION_ENVIRONMENT,a.environment_type,environment_config,&a.environment)||
        !load_role(SESSION_SCENARIO,a.content_type,scenario,&a.content)||
        !load_role(SESSION_ECONOMY,a.economy_type,economy_config,&a.economy)||
        !request_ready(a.server,a.visual_type,visual_config,&a.visuals)||!create_materials(a))
        return false;
    const auto *c = client_content(a);
    if (!c)
        return false;
    // Resolve only actual authored pins once, in the chosen presentation
    // order. A mod may replace the scenario and omit a base resource.
    const auto *hud_config=client_config(a);if(!hud_config)return false;
    const auto &hud=hud_config->hud_art;
    if(hud.top_resource_count){
        if(size_t(hud.top_resource_count)>SIZE_MAX/sizeof(uint32_t))return false;
        a.top_resources=static_cast<uint32_t *>(malloc(size_t(hud.top_resource_count)*sizeof(uint32_t)));
        if(!a.top_resources)return false;
        for(uint32_t i=0;i<hud.top_resource_count;++i){
            uint32_t resource{};
            if(content_find_resource(*c,hud.top_resources[i].key,&resource))a.top_resources[a.top_resource_count++]=resource;
            else fprintf(stderr,"Top resource unavailable in selected map: %s\n",hud.top_resources[i].key);
        }
    }
    const auto *draw_config=visuals(a);if(!draw_config)return false;
    a.binding_count=draw_config->binding_count;
    a.binding_meshes=static_cast<assets::AssetHandle *>(calloc(a.binding_count,sizeof(assets::AssetHandle)));
    if(a.binding_count&&!a.binding_meshes)return false;
    for(uint32_t i=0;i<draw_config->actor_profile_ref_count;++i){
        uint32_t actor{};
        if(!content_find_actor(*c,draw_config->actor_profile_refs[i].prefab,&actor)){
            fprintf(stderr,"Unknown actor visual prefab: %s\n",draw_config->actor_profile_refs[i].prefab);return false;
        }
    }
    a.actor_count = c->actor_count;
    a.building_count = c->building_count;
    a.actors = static_cast<assets::AssetHandle *>(calloc(a.actor_count, sizeof(assets::AssetHandle)));
    a.buildings = static_cast<assets::AssetHandle *>(calloc(a.building_count, sizeof(assets::AssetHandle)));
    a.skins=static_cast<ActorSkinAsset *>(calloc(a.actor_count,sizeof(ActorSkinAsset)));
    a.actor_materials=static_cast<assets::AssetHandle *>(calloc(a.actor_count,sizeof(assets::AssetHandle)));
    a.building_materials=static_cast<assets::AssetHandle *>(calloc(a.building_count,sizeof(assets::AssetHandle)));
    a.site_meshes=static_cast<assets::AssetHandle *>(calloc(a.building_count,sizeof(assets::AssetHandle)));
    a.site_materials=static_cast<assets::AssetHandle *>(calloc(a.building_count,sizeof(assets::AssetHandle)));
    if ((a.actor_count && (!a.actors||!a.actor_materials||!a.skins)) || (a.building_count && (!a.buildings||!a.building_materials||!a.site_meshes||!a.site_materials)))
        return false;
    char path[1024]{};
    // Copy each key while reading the server, release the borrowed pointer
    // before every request/pump publication boundary.
    for (uint32_t i = 0; i < a.actor_count; ++i) {
        const auto *prefab_catalog=client_content(a);
        const auto *v=visuals(a);
        if(!prefab_catalog||!v||i>=prefab_catalog->actor_count)return false;
        const auto &prefab=*prefab_catalog->actors[i];
        const auto *rig_def=visual_find_actor_rig(*v,prefab.id);
        const char *static_mesh=prefab_mesh(prefab);
        const auto *match=client_match_config(a);
        const auto *appearance=prefab_appearance(prefab);
        const auto *layout=match&&appearance?match_appearance_layout(*match,appearance->race):nullptr;
        // An animated actor's sole body mesh lives in visual authoring;
        // an optional static prefab mesh remains independent. Neither is a
        // name-based fallback to some other prefab's animation profile.
        if(rig_def&&static_mesh){
            fprintf(stderr,"Conflicting static mesh and actor visual profile: %s\n",prefab.id);return false;
        }
        if(!rig_def&&layout&&layout->count)return false;
        const bool animated=rig_def!=nullptr;
        const char *mesh=animated?rig_def->mesh:static_mesh;
        if(!mesh)continue;
        if(strlen(mesh)>=sizeof(path))return false;
        strcpy(path,mesh);
        if(!load_bound_mesh(a,path,&a.actors[i],&a.actor_materials[i]))return false;
        if(!animated){
            const auto *loaded=static_cast<const renderer3d::Mesh3D *>(assets::asset_get(a.server,a.actors[i],a.mesh_type));
            if(!loaded||loaded->joint_count){fprintf(stderr,"Animated body missing an explicit actor visual profile: %s\n",path);return false;}
            continue;
        }
        // Reacquire borrowed payloads after possible AssetServer publication.
        prefab_catalog=client_content(a);v=visuals(a);
        rig_def=prefab_catalog&&v?visual_find_actor_rig(*v,prefab_catalog->actors[i]->id):nullptr;
        match=client_match_config(a);
        appearance=prefab_catalog?prefab_appearance(*prefab_catalog->actors[i]):nullptr;
        layout=match&&appearance?match_appearance_layout(*match,appearance->race):nullptr;
        if(!rig_def||strcmp(rig_def->mesh,path))return false;
        if(!visual_appearance_matches(*rig_def,layout))return false;
        // The native geometry and animation files are independent typed assets.
        // Store only resident handles, never borrowed pointers across a request.
        const auto def_copy=*rig_def;auto &skin=a.skins[i];
        skin.idle_clip=def_copy.idle_clip;skin.move_clip=def_copy.move_clip;
        skin.corpse_clip=def_copy.corpse_clip;skin.corpse_time=def_copy.corpse_time;skin.corpse_roll=def_copy.corpse_roll;skin.corpse_offset=def_copy.corpse_offset;
        skin.construct_clip=def_copy.construct_clip;skin.handle_clip=def_copy.handle_clip;skin.attack_clip=def_copy.attack_clip;
        skin.move_speed=def_copy.move_speed;skin.transition_seconds=def_copy.transition_seconds;
        skin.forward_yaw=def_copy.forward_yaw;skin.turn_speed=def_copy.turn_speed;
        skin.pickup_contact=def_copy.pickup_contact;skin.drop_contact=def_copy.drop_contact;
        skin.footfall_count=def_copy.footfall_count;
        skin.footfall_phases=static_cast<float *>(malloc(size_t(skin.footfall_count)*sizeof(float)));
        if(skin.footfall_count&&!skin.footfall_phases)return false;
        if(skin.footfall_count)memcpy(skin.footfall_phases,def_copy.footfall_phases,size_t(skin.footfall_count)*sizeof(float));
        memcpy(skin.bounds.min,def_copy.bounds_min,sizeof(skin.bounds.min));
        memcpy(skin.bounds.max,def_copy.bounds_max,sizeof(skin.bounds.max));
        if(!request_ready(a.server,a.rig_type,def_copy.rig,&skin.rig)||!request_ready(a.server,a.skin_palette_type,def_copy.rig,&skin.palette))return false;
        const auto *rig=static_cast<const animation::RigData *>(assets::asset_get(a.server,skin.rig,a.rig_type));
        const auto *palette=renderer3d::skin_palette_asset(a.server,skin.palette);
        const auto *body=static_cast<const renderer3d::Mesh3D *>(assets::asset_get(a.server,a.actors[i],a.mesh_type));
        if(!rig||!palette||!body||body->joint_count!=rig->joint_count||
           !assets::skeleton_layout_matches(body->skeleton,rig->layout)||
           !renderer3d::skin_palette_matches_rig(*palette,*rig)||
           skin.idle_clip>=rig->clip_count||skin.move_clip>=rig->clip_count)return false;
        skin.skeleton=rig->layout;
        const auto duration=[&](uint32_t clip,float *seconds){
            *seconds=0;
            if(clip==UINT32_MAX)return true;
            if(clip>=rig->clip_count)return false;
            const auto &animation=rig->clips[clip];
            *seconds=float(animation.frame_count)/animation.sample_rate;
            return isfinite(*seconds)&&*seconds>0;
        };
        const auto *current_content=client_content(a);
        if(!current_content||
           (prefab_attack_period_ns(*current_content->actors[i])&&skin.attack_clip==UINT32_MAX)||
           (skin.construct_clip!=UINT32_MAX&&skin.construct_clip>=rig->clip_count)||
           !duration(skin.attack_clip,&skin.attack_clip_seconds)||
           !duration(skin.move_clip,&skin.move_clip_seconds)||
           !duration(skin.handle_clip,&skin.handle_clip_seconds))return false;
        float corpse_duration{};
        if(!duration(skin.corpse_clip,&corpse_duration)||(skin.corpse_clip!=UINT32_MAX&&skin.corpse_time>=corpse_duration))return false;
        memcpy(skin.cargo_bounds.min,def_copy.cargo_bounds_min,sizeof(skin.cargo_bounds.min));
        memcpy(skin.cargo_bounds.max,def_copy.cargo_bounds_max,sizeof(skin.cargo_bounds.max));
        skin.cargo_count=def_copy.cargo_count;
        skin.cargo=static_cast<CargoMeshAsset *>(calloc(skin.cargo_count,sizeof(CargoMeshAsset)));
        if(skin.cargo_count&&!skin.cargo)return false;
        for(uint32_t j=0;j<skin.cargo_count;++j){
            const auto *current=client_content(a);v=visuals(a);
            const auto *rd=current&&v?visual_find_actor_rig(*v,current->actors[i]->id):nullptr;
            if(!rd||j>=rd->cargo_count)return false;
            const auto item=rd->cargo[j];auto &e=skin.cargo[j];e.corpse_ground_offset=item.corpse_ground_offset;
            if(!content_find_resource(*current,item.resource,&e.resource)||!prefab_cargo_visible(*current->resources[e.resource])||!load_bound_mesh(a,item.mesh,&e.mesh,&e.material))return false;
            const auto *mesh=static_cast<const renderer3d::Mesh3D *>(assets::asset_get(a.server,e.mesh,a.mesh_type));
            rig=static_cast<const animation::RigData *>(assets::asset_get(a.server,skin.rig,a.rig_type));
            if(!mesh||!rig||mesh->joint_count!=rig->joint_count||
               !assets::skeleton_layout_matches(mesh->skeleton,skin.skeleton)){fprintf(stderr,"Cargo rig mismatch: %s\n",item.mesh);return false;}
        }
        // Wearables are independently weighted meshes, restricted to a real
        // inventory slot and an allowed authored item of this actor definition.
        skin.wearable_count=def_copy.wearable_count;
        skin.wearables=static_cast<WearableMeshAsset *>(calloc(skin.wearable_count,sizeof(WearableMeshAsset)));
        if(skin.wearable_count&&!skin.wearables)return false;
        for(uint32_t j=0;j<skin.wearable_count;++j){
            const auto *current=client_content(a);v=visuals(a);
            const auto *raw=client_economy(a);
            const auto *rd=current&&v?visual_find_actor_rig(*v,current->actors[i]->id):nullptr;
            if(!current||!raw||!rd||j>=rd->wearable_count)return false;
            const auto *layout=economy_inventory_layout(*raw,current->actors[i]->id);
            if(!layout)return false;
            const auto item=rd->wearables[j];const auto &actor=*layout;
            uint32_t slot=0;
            while(slot<actor.slot_count&&strcmp(actor.slots[slot].id,item.slot))++slot;
            if(slot==actor.slot_count)return false;
            bool allowed=false;
            for(uint32_t k=0;k<actor.slots[slot].item_count;++k)allowed|=!strcmp(actor.slots[slot].items[k],item.resource);
            auto &out=skin.wearables[j];out.slot=slot;out.work_clip=item.work_clip;out.work_contact=item.work_contact;
            if(!allowed||!content_find_resource(*current,item.resource,&out.resource)||
               (*item.mesh&&!load_bound_mesh(a,item.mesh,&out.mesh,&out.material)))return false;
            rig=static_cast<const animation::RigData *>(assets::asset_get(a.server,skin.rig,a.rig_type));
            if(!rig)return false;
            if(!*item.mesh){if(!duration(out.work_clip,&out.work_clip_seconds))return false;continue;}
            const auto *mesh=static_cast<const renderer3d::Mesh3D *>(assets::asset_get(a.server,out.mesh,a.mesh_type));
            if(!mesh||!rig||mesh->joint_count!=rig->joint_count||
               !assets::skeleton_layout_matches(mesh->skeleton,skin.skeleton)||!duration(out.work_clip,&out.work_clip_seconds)){fprintf(stderr,"Wearable rig mismatch: %s\n",item.mesh);return false;}
            if(!load_wearable_fits(a,skin,i,j,item,out))return false;
        }
        if(skin.wearable_count)qsort(skin.wearables,skin.wearable_count,sizeof(WearableMeshAsset),[](const void *x,const void *y){
            const auto &a=*static_cast<const WearableMeshAsset *>(x),&b=*static_cast<const WearableMeshAsset *>(y);
            if(a.slot!=b.slot)return a.slot<b.slot?-1:1;
            return a.resource==b.resource?0:a.resource<b.resource?-1:1;
        });
        for(uint32_t begin=0;begin<skin.wearable_count;){
            const auto &first=skin.wearables[begin];bool has_core=first.mesh.generation!=0;
            uint32_t end=begin+1;
            for(;end<skin.wearable_count&&skin.wearables[end].slot==first.slot;++end){
                if(skin.wearables[end-1].resource==skin.wearables[end].resource)return false;
                has_core|=skin.wearables[end].mesh.generation!=0;
            }
            if(has_core)++skin.wearable_core_slot_count;
            begin=end;
        }
        // Optional per actual tool/slot/output resource binding. Resolve a
        // compact immutable array once, with the native work policy and actual
        // rig frame range, not a race name or assumed clip number.
        skin.ground_pickup_count=def_copy.ground_pickup_count;
        if(skin.ground_pickup_count){
            skin.ground_pickups=static_cast<GroundPickupAsset *>(calloc(skin.ground_pickup_count,sizeof(GroundPickupAsset)));
            const auto *current=client_content(a);v=visuals(a);const auto *raw=client_economy(a);
            const auto *rd=current&&v?visual_find_actor_rig(*v,current->actors[i]->id):nullptr;
            const auto *layout=current&&raw?economy_inventory_layout(*raw,current->actors[i]->id):nullptr;
            rig=static_cast<const animation::RigData *>(assets::asset_get(a.server,skin.rig,a.rig_type));
            if(!skin.ground_pickups||!rd||!layout||!rig||!prefab_physical_inventory(*current->actors[i])||rd->ground_pickup_count!=skin.ground_pickup_count)return false;
            for(uint32_t j=0;j<skin.ground_pickup_count;++j){
                const auto &def=rd->ground_pickups[j];auto &out=skin.ground_pickups[j];out.clip=def.clip;out.contact_frame=def.contact_frame;
                if(!content_find_resource(*current,def.tool,&out.tool)||!content_find_resource(*current,def.resource,&out.resource)||out.clip>=rig->clip_count)return false;
                uint32_t slot=0;while(slot<layout->slot_count&&strcmp(layout->slots[slot].id,def.slot))++slot;
                if(slot==layout->slot_count)return false;
                out.slot=slot;bool staged=false,rendered=false;
                for(uint32_t k=0;k<layout->slots[slot].work_count;++k){const auto &work=layout->slots[slot].work[k];
                    if(strcmp(work.resource,def.tool)||!work.output_slot||!work.pickup_ns)continue;
                    for(uint32_t g=0;g<layout->slot_count;++g)if(!strcmp(layout->slots[g].id,work.output_slot))
                        for(uint32_t q=0;q<layout->slots[g].item_count;++q)if(!strcmp(layout->slots[g].items[q],def.resource))staged=true;
                }
                for(uint32_t k=0;k<skin.wearable_count;++k)if(skin.wearables[k].slot==slot&&skin.wearables[k].resource==out.tool&&skin.wearables[k].work_clip!=UINT32_MAX)rendered=true;
                const auto &clip=rig->clips[out.clip];
                if(!staged||!rendered||clip.frame_count<2||out.contact_frame>=clip.frame_count||!isfinite(clip.sample_rate)||clip.sample_rate<=0){
                    fprintf(stderr,"Invalid authored finite pickup binding: %s / %s\n",def.tool,def.resource);return false;
                }
                out.seconds=double(clip.frame_count-1)/clip.sample_rate;out.contact=double(out.contact_frame)/double(clip.frame_count-1);
            }
        }
        if(!load_region_sections(a,i))return false;
        // Intrinsic cosmetic groups are not inventory. A blank choice means
        // no geometry; optional wardrobe slot occlusion is resolved by ID.
        skin.cosmetic_count=def_copy.cosmetic_count;skin.cosmetic_combinations=1;
        skin.cosmetics=static_cast<CosmeticGroupAsset *>(calloc(skin.cosmetic_count,sizeof(CosmeticGroupAsset)));
        if(skin.cosmetic_count&&!skin.cosmetics)return false;
        for(uint32_t j=0;j<skin.cosmetic_count;++j){
            const auto *current=client_content(a);v=visuals(a);
            const auto *raw=client_economy(a);
            const auto *rd=current&&v?visual_find_actor_rig(*v,current->actors[i]->id):nullptr;
            if(!current||!raw||!rd||j>=rd->cosmetic_count)return false;
            const auto &group=rd->cosmetics[j];auto &out=skin.cosmetics[j];
            out.hidden_by_slot=UINT32_MAX;out.choice_count=group.choice_count;
            if(!out.choice_count||skin.cosmetic_combinations>(UINT64_MAX-1)/out.choice_count)return false;
            skin.cosmetic_combinations*=out.choice_count;
            if(group.hidden_by_slot[0]){
                const auto *layout=economy_inventory_layout(*raw,current->actors[i]->id);if(!layout)return false;
                const auto &actor=*layout;uint32_t slot=0;
                while(slot<actor.slot_count&&strcmp(actor.slots[slot].id,group.hidden_by_slot))++slot;
                if(slot==actor.slot_count)return false;
                out.hidden_by_slot=slot;
            }
            out.choices=static_cast<CosmeticChoiceAsset *>(calloc(out.choice_count,sizeof(CosmeticChoiceAsset)));
            if(!out.choices)return false;
            for(uint32_t k=0;k<out.choice_count;++k){
                current=client_content(a);v=visuals(a);
                rd=current&&v?visual_find_actor_rig(*v,current->actors[i]->id):nullptr;
                if(!rd||j>=rd->cosmetic_count||k>=rd->cosmetics[j].choice_count)return false;
                const auto item=rd->cosmetics[j].choices[k];
                if(!item.mesh[0])continue;
                auto &choice=out.choices[k];
                if(!load_bound_mesh(a,item.mesh,&choice.mesh,&choice.material))return false;
                const auto *mesh=static_cast<const renderer3d::Mesh3D *>(assets::asset_get(a.server,choice.mesh,a.mesh_type));
                rig=static_cast<const animation::RigData *>(assets::asset_get(a.server,skin.rig,a.rig_type));
                if(!mesh||!rig||mesh->joint_count!=rig->joint_count||
               !assets::skeleton_layout_matches(mesh->skeleton,skin.skeleton))return false;
            }
        }
    }
    for (uint32_t i = 0; i < a.building_count; ++i) {
        const auto *def = client_content(a);
        const char *mesh = prefab_mesh(*def->buildings[i]);
        if(!mesh)continue;
        if (strlen(mesh) >= sizeof(path))
            return false;
        strcpy(path, mesh);
        if (!load_bound_mesh(a,path,&a.buildings[i],&a.building_materials[i]))
            return false;
    }
    const auto *site_visual=visuals(a);if(!site_visual)return false;
    const uint32_t sites=site_visual->site_count;
    for(uint32_t i=0;i<sites;++i){
        c=client_content(a);site_visual=visuals(a);if(!c||!site_visual)return false;
        const auto definition=site_visual->sites[i];uint32_t index{};
        if(!content_find_building(*c,definition.building,&index)||index>=a.building_count||
           !load_bound_mesh(a,definition.mesh,&a.site_meshes[index],&a.site_materials[index]))return false;
    }
    c=client_content(a);if(!c)return false;
    const auto *bridge_visuals=visuals(a);
    // Authored bridge art can be shared by dry maps; only actual physical decks require a matching binding.
    if(!bridge_visuals||(c->terrain.bridge_count&&bridge_visuals->bridge_count!=c->terrain.bridge_count))return false;
    a.bridge_count=c->terrain.bridge_count;
    a.bridge_meshes=static_cast<assets::AssetHandle *>(calloc(a.bridge_count,sizeof(assets::AssetHandle)));
    a.bridge_materials=static_cast<assets::AssetHandle *>(calloc(a.bridge_count,sizeof(assets::AssetHandle)));
    if(a.bridge_count&&(!a.bridge_meshes||!a.bridge_materials))return false;
    for(uint32_t i=0;i<a.bridge_count;++i){
        bridge_visuals=visuals(a);if(!bridge_visuals)return false;
        const auto bridge=bridge_visuals->bridges[i];
        if(!load_bound_mesh(a,bridge.mesh,&a.bridge_meshes[i],&a.bridge_materials[i]))return false;
        const auto *mesh=static_cast<const renderer3d::Mesh3D *>(assets::asset_get(a.server,a.bridge_meshes[i],a.mesh_type));
        if(!mesh||!mesh->has_bounds||mesh->joint_count||mesh->bounds.min[0]>-bridge.span*.5f||
           mesh->bounds.max[0]<bridge.span*.5f||mesh->bounds.min[2]>-bridge.lane*.5f||
           mesh->bounds.max[2]<bridge.lane*.5f)return false;
    }
    c=client_content(a);if(!c)return false;
    const uint32_t object_count=c->object_count;
    for(uint32_t i=0;i<object_count;++i){
        c=client_content(a);if(!c)return false;
        const char *mesh=map_object_mesh(*c,c->objects[i]);
        if(!mesh)continue;
        if(strlen(mesh)>=sizeof(path))return false;
        strcpy(path,mesh);assets::AssetHandle mh{},mat{};
        if(!load_bound_mesh(a,path,&mh,&mat))return false;
    }
    const auto *econ=client_economy(a);
    if(!econ)return false;
    const uint32_t legacy_count=econ->deposit_count;
    a.deposit_count=legacy_count;
    c=client_content(a);if(!c)return false;
    for(uint32_t i=0;i<c->object_count;++i)if(c->objects[i].resource)++a.deposit_count;
    a.deposit_meshes=static_cast<assets::AssetHandle *>(calloc(a.deposit_count,sizeof(assets::AssetHandle)));
    a.deposit_materials=static_cast<assets::AssetHandle *>(calloc(a.deposit_count,sizeof(assets::AssetHandle)));
    if(a.deposit_count&&(!a.deposit_meshes||!a.deposit_materials))return false;
    for(uint32_t i=0;i<legacy_count;++i){
        const auto *raw=client_economy(a);const auto *v=visuals(a);
        if(!raw||!v)return false;
        const char *mesh=visual_find_deposit_model(*v,raw->deposits[i].resource);
        if(!mesh||strlen(mesh)>=sizeof(path)){fprintf(stderr,"Missing deposit model\n");return false;}
        strcpy(path,mesh);
        if(!load_bound_mesh(a,path,&a.deposit_meshes[i],&a.deposit_materials[i]))return false;
    }
    c=client_content(a);if(!c)return false;
    uint32_t deposit_index=legacy_count;
    for(uint32_t i=0;i<c->object_count;++i){
        const auto &object=c->objects[i];if(!object.resource)continue;
        const char *mesh=map_object_mesh(*c,object);
        if(mesh&&!client_bound_mesh(a,mesh,&a.deposit_meshes[deposit_index],&a.deposit_materials[deposit_index]))return false;
        ++deposit_index;
    }
    const auto *v=visuals(a);if(!v)return false;
    a.ground_model_count=v->ground_model_count;
    if(a.ground_model_count){
        a.ground_models=static_cast<GroundModelAsset *>(calloc(a.ground_model_count,sizeof(GroundModelAsset)));
        if(!a.ground_models)return false;
        for(uint32_t i=0;i<a.ground_model_count;++i){
            v=visuals(a);c=client_content(a);
            if(!v||!c||i>=v->ground_model_count)return false;
            const auto def=v->ground_models[i];auto &model=a.ground_models[i];
            if(!content_find_resource(*c,def.resource,&model.resource)||!load_bound_mesh(a,def.mesh,&model.mesh,&model.material)){
                fprintf(stderr,"Invalid ground resource model: %s\n",def.resource);return false;
            }
            const auto *mesh=static_cast<const renderer3d::Mesh3D *>(assets::asset_get(a.server,model.mesh,a.mesh_type));
            if(!mesh||!mesh->has_bounds||mesh->joint_count){fprintf(stderr,"Ground resource requires a rigid mesh: %s\n",def.resource);return false;}
        }
        qsort(a.ground_models,a.ground_model_count,sizeof(GroundModelAsset),[](const void *x,const void *y){
            const auto a=static_cast<const GroundModelAsset *>(x)->resource,b=static_cast<const GroundModelAsset *>(y)->resource;
            return a==b?0:a<b?-1:1;
        });
        for(uint32_t i=1;i<a.ground_model_count;++i)
            if(a.ground_models[i-1].resource==a.ground_models[i].resource)return false;
    }
    // Every actual physical slot can lead to a ground transaction. Fail at
    // session preload, not after a committed drop in a live match.
    c=client_content(a);econ=client_economy(a);
    if(!c||!econ)return false;
    if(c->storage_grid_profile)for(uint32_t i=0;i<econ->layout_count;++i){
        const auto &layout=econ->layouts[i];uint32_t actor{};
        if(!content_find_actor(*c,layout.prefab,&actor)||!prefab_physical_inventory(*c->actors[actor]))continue;
        for(uint32_t j=0;j<layout.slot_count;++j)for(uint32_t k=0;k<layout.slots[j].item_count;++k){
            const auto *key=layout.slots[j].items[k];uint32_t resource{};
            if(!content_find_resource(*c,key,&resource)||!client_ground_model(a,resource)){
                fprintf(stderr,"Missing ground model for physical slot item: %s\n",key);return false;
            }
        }
    }
    v=visuals(a);if(!v)return false;
    a.scenery_count=v->scenery_count;
    a.scenery_meshes=static_cast<assets::AssetHandle *>(calloc(a.scenery_count,sizeof(assets::AssetHandle)));
    a.scenery_materials=static_cast<assets::AssetHandle *>(calloc(a.scenery_count,sizeof(assets::AssetHandle)));
    if(a.scenery_count&&(!a.scenery_meshes||!a.scenery_materials))return false;
    for(uint32_t i=0;i<a.scenery_count;++i){
        v=visuals(a);if(!v)return false;
        strcpy(path,v->scenery[i].mesh);
        if(!load_bound_mesh(a,path,&a.scenery_meshes[i],&a.scenery_materials[i]))return false;
    }
    const auto *cfg = client_config(a);
    if (!cfg)
        return false;
    const auto art=cfg->cursor_art;
    StartupAssetRequest cursors[CURSOR_COUNT]{};
    for(uint32_t i=0;i<CURSOR_COUNT;++i)cursors[i]={a.hud_texture_type,art.paths[i]};
    if(!request_ready_group(a.server,cursors,CURSOR_COUNT))return false;
    for(const auto &row:cursors){
        const auto *tex=static_cast<const graphics::Texture *>(assets::asset_get(a.server,row.handle,a.hud_texture_type));
        if(!tex||tex->width<=int(art.hot_x)||tex->height<=int(art.hot_y)){
            for(const auto &owned:cursors)assets::asset_release(a.server,owned.handle);
            return false;
        }
    }
    for(uint32_t i=0;i<CURSOR_COUNT;++i)a.cursors[i]=cursors[i].handle;
    return terrain_asset(a)&&water_asset(a)&&minimap_asset(a)&&create_mesh_lods(a);
}
bool client_bind_regions(ClientAssets &a,const World &world){
    const auto *content=client_content(a);const auto *v=visuals(a);
    if(!content||content!=world.content||!v)return false;
    for(uint32_t actor=0;actor<a.actor_count;++actor){
        auto &skin=a.skins[actor];if(!skin.section_count)continue;
        const auto *rig=visual_find_actor_rig(*v,content->actors[actor]->id);
        if(!rig||rig->section_count!=skin.section_count)return false;
        for(uint32_t i=0;i<skin.section_count;++i){
            auto &section=skin.sections[i];const auto &raw=rig->sections[i];
            AnatomyRegionInfo info{};
            if(!anatomy_region_resolve(world,actor,raw.component,raw.field,&section.region)||
               !anatomy_region_info(world,section.region,&info)||
               (section.missing.generation&&!info.detachable)||
               (section.cover_slot!=UINT32_MAX&&!anatomy_region_replacement(world,actor,section.region,section.cover_slot,section.cover_resource))){
                fprintf(stderr,"Unbound anatomy region or incompatible replacement: %s.%s (%s)\n",raw.component,raw.field,rig->id);return false;
            }
            // V1 preserves its existing garment partition protocol. V2
            // requires independent physical item state for worn sections;
            // biology must never silently erase an intact garment.
            if(info.author_version!=1&&section.slot!=UINT32_MAX){
                fprintf(stderr,"Jointed anatomy wearable requires independent item section state: %s.%s (%s)\n",raw.component,raw.field,rig->id);return false;
            }
        }
    }
    return true;
}
void client_assets_destroy(ClientAssets *a) {
    if (!a || (a->server && !assets::asset_server_can_mutate(a->server)))
        return;
    // A canceled startup decoder may still borrow the pinned schema bundle.
    // Join workers first; then release consumers and leases normally.
    if(a->server&&assets::asset_server_quiesce(a->server)!=assets::ASSET_OK)return;
    console_assets_destroy(a->console,a->server);
    if(a->schemas.bundle){
        if(a->content.generation)assets::asset_release(a->server,a->content);
        session_schemas_release(a->schemas);
    }
    if(a->server&&assets::asset_server_destroy(a->server)==assets::ASSET_BUSY){
        fprintf(stderr,"Client AssetServer shutdown: immutable leases still live\n");
        return;
    }
    free(a->ground_models);free(a->deposit_meshes);free(a->deposit_materials);free(a->scenery_meshes);free(a->scenery_materials);
    if(a->skins)for(uint32_t i=0;i<a->actor_count;++i){
        auto &skin=a->skins[i];
        if(skin.wearables)for(uint32_t j=0;j<skin.wearable_count;++j)free(skin.wearables[j].fits);
        free(skin.cargo);free(skin.wearables);free(skin.ground_pickups);free(skin.sections);free(skin.footfall_phases);
        if(skin.cosmetics)for(uint32_t j=0;j<skin.cosmetic_count;++j)free(skin.cosmetics[j].choices);
        free(skin.cosmetics);
    }
    free(a->skins);
    if(a->lod_sets)for(uint32_t i=0;i<a->lod_count;++i)free(const_cast<renderer3d::MeshLodLevel *>(a->lod_sets[i].levels));
    free(a->lod_sets);
    free(a->lod_offsets);free(a->lod_triangles);
    free(a->binding_meshes);free(a->top_resources);
    free(a->bridge_meshes);free(a->bridge_materials);free(a->site_meshes);free(a->site_materials);
    free(a->actors);
    free(a->buildings);
    free(a->actor_materials);free(a->building_materials);free(a->materials);
    *a = {};
}
} // namespace veingine::examples::veinbash
