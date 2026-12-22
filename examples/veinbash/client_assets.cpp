#include "client_assets.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include "veingine/renderer3d/material.hpp"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash {
namespace {
bool ready(ClientAssets &a, assets::AssetHandle handle) {
    const auto start = SDL_GetTicks();
    while (SDL_GetTicks() - start < 5000) {
        assets::asset_pump(a.server, 8);
        assets::AssetInfo info{};
        if (assets::asset_info(a.server, handle, &info) != assets::ASSET_OK)
            return false;
        if (!info.pending)
            return info.state == assets::ASSET_READY;
        SDL_Delay(1);
    }
    return false;
}
bool request(ClientAssets &a, assets::AssetTypeId type, const char *path, assets::AssetHandle *out) {
    const auto status = assets::asset_request(a.server, type, path, 0, out);
    if (status != assets::ASSET_OK || !ready(a, *out)) {
        fprintf(stderr, "Asset unavailable: %s\n", path);
        return false;
    }
    return true;
}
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
                const uint16_t cost = map.costs[idx];
                const float *base = cost == 0 ? cfg->colors.blocked : cost > 1 ? cfg->colors.rough : cfg->colors.ground;
                // The authored ground map carries hue/value and weathering;
                // terrain palette only modulates surface categories relative to ground.
                float tint[3]{};
                for(unsigned channel=0;channel<3;++channel)
                    tint[channel]=cfg->colors.ground[channel]>0?fminf(1,base[channel]/cfg->colors.ground[channel]):1;
                // Material variation samples shared grid vertices, so equal-cost
                // adjacent cells have no artificial checkerboard seams.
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
                                        {tint[0],tint[1],tint[2]}, {n[0],n[1],n[2]}},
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
             ready(a, a.terrain);
    free(encoded);
    return ok;
}
bool minimap_asset(ClientAssets &a) {
    const auto *c = client_content(a);
    const auto *cfg = client_config(a);
    if (!c || !cfg)
        return false;
    const auto &map = c->terrain;
    const uint64_t count = uint64_t(map.columns) * map.rows;
    if (count > (SIZE_MAX - 8) / 4 || count * 4 + 8 > a.limits.max_host_bytes)
        return false;
    const size_t size = size_t(count) * 4 + 8;
    auto *data = static_cast<uint8_t *>(malloc(size));
    if (!data)
        return false;
    assets::write_u32_le(data, map.columns);
    assets::write_u32_le(data + 4, map.rows);
    for (size_t i = 0; i < count; ++i) {
        const auto cost = map.costs[i];
        const float *base = !cost ? cfg->colors.blocked : cost > 1 ? cfg->colors.rough : cfg->colors.ground;
        for (unsigned j = 0; j < 3; ++j)
            data[8 + i * 4 + j] = uint8_t(roundf(base[j] * 255));
        data[8 + i * 4 + 3] = 255;
    }
    const bool ok = assets::asset_request_memory(a.server, a.texture_type, "generated/minimap", 0, data, size,
                                                 &a.minimap) == assets::ASSET_OK &&
                    ready(a, a.minimap);
    free(data);
    return ok;
}

const VisualConfig *visuals(const ClientAssets &a) {
    return static_cast<const VisualConfig *>(assets::asset_get(a.server,a.visuals,a.visual_type));
}
bool optional_texture(ClientAssets &a,assets::AssetTypeId type,const char *path,assets::AssetHandle *out) {
    return !*path || request(a,type,path,out);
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
        m.metallic=value.metallic;m.roughness=value.roughness;m.ao=value.ao;
        m.normal_scale=value.normal_scale;m.team_strength=value.team_strength;
        memcpy(m.emissive,value.emissive,sizeof(m.emissive));
        if(value.layered.enabled){
            const auto &src=value.layered;auto &b=m.layer_blend;
            b.enabled=true;b.world_uv=src.world_uv;b.fallback_layer=src.fallback_layer;
            b.relief_width=src.relief_width;b.relief_strength=src.relief_strength;
            b.noise_frequency=src.noise_frequency;b.noise_strength=src.noise_strength;
            b.macro_frequency=src.macro_frequency;b.macro_strength=src.macro_strength;
            for(unsigned k=0;k<4;++k){
                const auto &r=src.rules[k];
                b.layers[k]={r.height_min,r.height_max,r.height_width,r.slope_min,r.slope_max,r.slope_width,r.uv_scale,r.weight};
            }
            if(!request(a,a.array_srgb_type,src.albedo,&m.layer_albedo)||
               !request(a,a.array_linear_type,src.orm,&m.layer_orm)||
               !request(a,a.array_linear_type,src.normal,&m.layer_normal)){ok=false;break;}
        }
        char key[256]{};const int n=snprintf(key,sizeof(key),"generated/material/%s",value.id);
        ok=n>0&&size_t(n)<sizeof(key)&&
            optional_texture(a,a.srgb_type,value.albedo,&m.albedo)&&
            optional_texture(a,a.texture_type,value.orm,&m.orm)&&
            optional_texture(a,a.texture_type,value.normal,&m.normal)&&
            optional_texture(a,a.srgb_type,value.emissive_map,&m.emissive_map)&&
            optional_texture(a,a.texture_type,value.team_mask,&m.team_mask)&&
            renderer3d::pbr_material_asset_encode(encoded,size,m)&&
            assets::asset_request_memory(a.server,a.material_type,key,0,encoded,size,&a.materials[i])==assets::ASSET_OK&&
            ready(a,a.materials[i]);
        if(!ok)fprintf(stderr,"Material unavailable: %s\n",value.id);
    }
    free(encoded);
    v=visuals(a);
    if(!ok||!v||v->terrain_material>=a.material_count)return false;
    a.terrain_material=a.materials[v->terrain_material];return true;
}
bool bind_material(const ClientAssets &a,const char *mesh,assets::AssetHandle *out){
    const auto *v=visuals(a);uint32_t id{};
    if(!v||!visual_find_material(*v,mesh,&id)||id>=a.material_count){fprintf(stderr,"Missing material binding: %s\n",mesh);return false;}
    *out=a.materials[id];return true;
}
} // namespace
const Content *client_content(const ClientAssets &a) {
    return static_cast<const Content *>(assets::asset_get(a.server, a.content, a.content_type));
}
const EconomyContent *client_economy(const ClientAssets &a) {
    return static_cast<const EconomyContent *>(assets::asset_get(a.server,a.economy,a.economy_type));
}
const VisualConfig *client_visuals(const ClientAssets &a){return visuals(a);}
const ClientConfig *client_config(const ClientAssets &a) {
    return static_cast<const ClientConfig *>(assets::asset_get(a.server, a.config, a.config_type));
}
bool client_assets_create(ClientAssets *out, const char *root, const char *scenario,
                          const char *view_config, const char *economy_config, const char *visual_config) {
    if (!out || !root || !scenario || !view_config || !economy_config || !visual_config)
        return false;
    auto &a = *out; // Settings are borrowed by loader, so never move this object.
    a.server = assets::asset_server_create(
        {root, a.limits.max_entries + 64, 11, 8, 1, 1024, 16 * 1024 * 1024, 128 * 1024 * 1024, 4096});
    if (!a.server)
        return false;
    if (assets::asset_register(a.server, content_asset_loader(&a.limits), &a.content_type) !=
            assets::ASSET_OK ||
        assets::asset_register(a.server, client_config_loader(), &a.config_type) != assets::ASSET_OK ||
        assets::asset_register(a.server, renderer3d::mesh_file_asset_loader(&a.mesh_settings),
                               &a.mesh_type) != assets::ASSET_OK ||
        assets::asset_register(a.server, graphics::texture_asset_loader(&a.texture_settings),
                               &a.texture_type) != assets::ASSET_OK ||
        assets::asset_register(a.server, assets::raw_bytes_asset_loader(), &a.raw_type) != assets::ASSET_OK ||
        assets::asset_register(a.server,economy_content_asset_loader(&a.limits),&a.economy_type)!=assets::ASSET_OK||
        assets::asset_register(a.server,visual_config_loader(),&a.visual_type)!=assets::ASSET_OK||
        assets::asset_register(a.server,graphics::texture_asset_loader(&a.srgb_settings),&a.srgb_type)!=assets::ASSET_OK||
        assets::asset_register(a.server,renderer3d::pbr_material_asset_loader(),&a.material_type)!=assets::ASSET_OK||
        assets::asset_register(a.server,graphics::texture_array_asset_loader(&a.texture_settings),&a.array_linear_type)!=assets::ASSET_OK||
        assets::asset_register(a.server,graphics::texture_array_asset_loader(&a.srgb_settings),&a.array_srgb_type)!=assets::ASSET_OK||
        !request(a, a.content_type, scenario, &a.content) ||
        !request(a, a.config_type, view_config, &a.config)||
        !request(a,a.economy_type,economy_config,&a.economy)||
        !request(a,a.visual_type,visual_config,&a.visuals)||!create_materials(a))
        return false;
    const auto *c = client_content(a);
    if (!c)
        return false;
    a.actor_count = c->actor_count;
    a.building_count = c->building_count;
    a.actors = static_cast<assets::AssetHandle *>(calloc(a.actor_count, sizeof(assets::AssetHandle)));
    a.buildings = static_cast<assets::AssetHandle *>(calloc(a.building_count, sizeof(assets::AssetHandle)));
    a.actor_materials=static_cast<assets::AssetHandle *>(calloc(a.actor_count,sizeof(assets::AssetHandle)));
    a.building_materials=static_cast<assets::AssetHandle *>(calloc(a.building_count,sizeof(assets::AssetHandle)));
    if ((a.actor_count && (!a.actors||!a.actor_materials)) || (a.building_count && (!a.buildings||!a.building_materials)))
        return false;
    char path[1024]{};
    // Copy each key while reading the server, release the borrowed pointer
    // before every request/pump publication boundary.
    for (uint32_t i = 0; i < a.actor_count; ++i) {
        const auto *def = client_content(a);
        const char *mesh = def->actors[i].mesh;
        if (strlen(mesh) >= sizeof(path))
            return false;
        strcpy(path, mesh);
        if (!bind_material(a,path,&a.actor_materials[i]) || !request(a, a.mesh_type, path, &a.actors[i]))
            return false;
    }
    for (uint32_t i = 0; i < a.building_count; ++i) {
        const auto *def = client_content(a);
        const char *mesh = def->buildings[i].mesh;
        if (strlen(mesh) >= sizeof(path))
            return false;
        strcpy(path, mesh);
        if (!bind_material(a,path,&a.building_materials[i]) || !request(a, a.mesh_type, path, &a.buildings[i]))
            return false;
    }
    const auto *econ=client_economy(a);
    if(!econ)return false;
    a.deposit_count=econ->deposit_count;
    a.deposit_meshes=static_cast<assets::AssetHandle *>(calloc(a.deposit_count,sizeof(assets::AssetHandle)));
    a.deposit_materials=static_cast<assets::AssetHandle *>(calloc(a.deposit_count,sizeof(assets::AssetHandle)));
    if(a.deposit_count&&(!a.deposit_meshes||!a.deposit_materials))return false;
    for(uint32_t i=0;i<a.deposit_count;++i){
        const auto *raw=client_economy(a);const auto *v=visuals(a);
        if(!raw||!v)return false;
        const char *mesh=visual_find_deposit_model(*v,raw->deposits[i].resource);
        if(!mesh||strlen(mesh)>=sizeof(path)){fprintf(stderr,"Missing deposit model\n");return false;}
        strcpy(path,mesh);
        if(!bind_material(a,path,&a.deposit_materials[i])||!request(a,a.mesh_type,path,&a.deposit_meshes[i]))return false;
    }
    const auto *v=visuals(a);if(!v)return false;
    a.scenery_count=v->scenery_count;
    a.scenery_meshes=static_cast<assets::AssetHandle *>(calloc(a.scenery_count,sizeof(assets::AssetHandle)));
    a.scenery_materials=static_cast<assets::AssetHandle *>(calloc(a.scenery_count,sizeof(assets::AssetHandle)));
    if(a.scenery_count&&(!a.scenery_meshes||!a.scenery_materials))return false;
    for(uint32_t i=0;i<a.scenery_count;++i){
        v=visuals(a);if(!v)return false;
        strcpy(path,v->scenery[i].mesh);
        if(!bind_material(a,path,&a.scenery_materials[i])||!request(a,a.mesh_type,path,&a.scenery_meshes[i]))return false;
    }
    const auto *cfg = client_config(a);
    if (!cfg)
        return false;
    strcpy(path, cfg->ruin_mesh);
    if (!bind_material(a,path,&a.ruin_material) || !request(a, a.mesh_type, path, &a.ruin)) return false;
    cfg = client_config(a);
    if (!cfg) return false;
    strcpy(path, cfg->font);
    return request(a, a.raw_type, path, &a.font) && terrain_asset(a) && minimap_asset(a);
}
void client_assets_destroy(ClientAssets *a) {
    if (!a)
        return;
    assets::asset_server_destroy(a->server);
    free(a->deposit_meshes);free(a->deposit_materials);free(a->scenery_meshes);free(a->scenery_materials);
    free(a->actors);
    free(a->buildings);
    free(a->actor_materials);free(a->building_materials);free(a->materials);
    *a = {};
}
} // namespace veingine::examples::veinbash
