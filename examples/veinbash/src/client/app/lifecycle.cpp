#include "client/app/runtime.hpp"
#include "client/app/world_runtime.hpp"
#include "client/app/util.hpp"
#include "client/render/view.hpp"
#include "client/audio/audio.hpp"
#include "client/render/impact_fx.hpp"
#include "simulation/actors/actors.hpp"
#include "simulation/world/fog.hpp"
#include "simulation/economy/logistics.hpp"
#include "simulation/economy/construction.hpp"
#include "simulation/combat.hpp"
#include "simulation/orders.hpp"
#include "simulation/economy/recruitment.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include "veingine/graphics/device.hpp"
#include <stdlib.h>

namespace veingine::examples::veinbash::client {
bool init(Client &c, const RunOptions &options) {
    status(c,"Load authored client configuration");
    if(!client_assets_open(&c.assets,options.root,options.view)) return false;
    const auto *config=client_config(c.assets);
    if(!config || !pl::window_open(&c.window,{config->title,int(config->window_width),int(config->window_height),
                            3,3,0,c.smoke&&!c.visible_smoke,true},&c.window_error)) return false;
    status(c,"Preload content and visual assets into the same registry");
    if(!client_assets_preload(&c.assets,options.scenario,options.economy,options.visuals,options.environment)) return false;
    status(c, "Rasterize the font from confined AssetServer bytes");
    const auto *font_data = static_cast<const assets::RawBytes *>(
        assets::asset_get(c.assets.server, c.assets.font, c.assets.raw_type));
    const ui::UiCodepointRange glyphs[] = {{32, 126},{0x00a0,0x00ff},{0x0400,0x045f}};
    if (!font_data || ui::ui_font_build_memory(&c.font, font_data->bytes, font_data->size,
        {nullptr, 22, 1024, 1024, 384, glyphs, 3, '?'}) != ui::UI_OK) return false;
    // Atlas owns its raster/glyph data. Release temporary source bytes before
    // creating the world, which borrows content for a frozen read-only phase.
    font_data = nullptr;
    if (assets::asset_release(c.assets.server, c.assets.font) != assets::ASSET_OK) return false;
    c.assets.font = {};
    if (!client_audio_load(&c.audio,c.assets.server,options.audio)||
        !client_impact_fx_load(&c.impact_fx,c.assets.server,c.assets.srgb_type,options.impact_fx,&c.error)||!create_world(c)) return false;
    if(!client_audio_attach(c.audio,&c.world,c.logistics,c.camera,!c.smoke,&c.economy)||
       !client_impact_fx_attach(c.impact_fx,&c.world,c.logistics))return false;
    auto *owners=static_cast<ecs::EcsEntity *>(calloc(c.config->player_count,sizeof(ecs::EcsEntity)));
    if(!owners)return false;
    for(uint32_t i=0;i<c.config->player_count;++i)owners[i]=c.players[i].entity;
    c.fog=fog_create(c.world,owners,c.config->player_count,size_t(c.config->fog_budget_mib)*1024*1024);
    free(owners);
    c.fog_pixels=static_cast<uint8_t *>(malloc(map_cell_count(c.world.map)));
    if(!c.fog||!c.fog_pixels||!fog_update(c.fog,c.world,current_sight(c))||!fog_present(c)||
       !gfx::texture_create(&c.fog_texture,int(map_columns(c.world.map)),int(map_rows(c.world.map)),
          gfx::TextureFormat::mask8,gfx::TextureFilter::linear,c.fog_pixels,&c.error))return false;
    c.fog_uploaded=fog_revision(c.fog,c.config->local_player);
    const size_t marker_bytes=size_t(map_cell_count(c.world.map))*4;
    c.map_marks=static_cast<uint8_t *>(calloc(marker_bytes,1));
    c.map_marks_previous=static_cast<uint8_t *>(calloc(marker_bytes,1));
    if(!c.map_marks||!c.map_marks_previous||
        !gfx::texture_create(&c.minimap_marks,int(map_columns(c.world.map)),int(map_rows(c.world.map)),
          gfx::TextureFormat::rgba8,gfx::TextureFilter::nearest,c.map_marks,&c.error))return false;

    status(c, "Configure window, camera controls and HUD");
    SDL_SetWindowMinimumSize(c.window.handle, 960, 640);
    for (unsigned i = 0; i < INPUT_CONTROL_COUNT; ++i) {
        c.keys[i] = SDL_GetScancodeFromName(c.config->input[i]);
        if (c.keys[i] == SDL_SCANCODE_UNKNOWN)
            return false;
        for(unsigned j=0;j<i;++j)if(c.keys[i]==c.keys[j])return false;
    }
    for(unsigned i=0;i<PRODUCTION_CONTROL_COUNT;++i){
        c.production_keys[i]=SDL_GetScancodeFromName(c.config->production_input[i]);
        if(c.production_keys[i]==SDL_SCANCODE_UNKNOWN)return false;
        for(const auto key:c.keys)if(key==c.production_keys[i])return false;
        for(unsigned j=0;j<i;++j)if(c.production_keys[j]==c.production_keys[i])return false;
    }
    c.snap_enabled=c.config->placement_snap_enabled;
    c.snap_toggle_key=SDL_GetScancodeFromName(c.config->snap_toggle_input);
    if(c.snap_toggle_key==SDL_SCANCODE_UNKNOWN||c.snap_toggle_key==SDL_SCANCODE_ESCAPE)return false;
    for(const auto key:c.keys)if(key==c.snap_toggle_key)return false;
    for(const auto key:c.production_keys)if(key==c.snap_toggle_key)return false;
    for(uint32_t i=0;i<c.config->group_count;++i){
        c.group_keys[i]=SDL_GetScancodeFromName(c.config->group_input[i]);
        if(c.group_keys[i]==SDL_SCANCODE_UNKNOWN||c.group_keys[i]==SDL_SCANCODE_ESCAPE||c.group_keys[i]==c.snap_toggle_key)return false;
        for(auto key:c.keys)if(key==c.group_keys[i])return false;
        for(auto key:c.production_keys)if(key==c.group_keys[i])return false;
        for(uint32_t j=0;j<i;++j)if(c.group_keys[i]==c.group_keys[j])return false;
    }
    c.render =
        r3::render_create(c.world.max_entities, c.assets.server, c.assets.mesh_type, c.assets.texture_type,c.assets.material_type,c.config->actor_limit*actor_visual_capacity(c.assets));
    c.shadow=r3::shadow_create(c.world.max_entities,int(c.config->shadow_resolution),c.assets.server,c.assets.mesh_type,c.assets.texture_type,&c.error,c.assets.material_type,c.config->actor_limit*actor_visual_capacity(c.assets));
    if (!gfx::texture_create(&c.font_texture, int(c.font.width), int(c.font.height),
                            gfx::TextureFormat::mask8, gfx::TextureFilter::linear, c.font.pixels, &c.error))
        return false;
    c.font.font.texture = c.font_texture.id;
    ui::ui_font_release_pixels(&c.font);
    c.hud = ui::ui_create({hud_vertex_budget, 4096, 8, c.font_texture.id, {}, {.5f / c.font.width, .5f / c.font.height}});
    c.post = r3::post_create(&c.error);
    const bool ready = c.render && c.shadow && c.post && c.hud && r3::lit_program_create(&c.lit, &c.error) &&
                       ug::ui_gl_create(&c.hud_gl, &c.error)&&
                       client_portrait_create(&c.portrait,c.assets,c.config->portrait,&c.error)&&
                       client_weather_fx_create(&c.weather_fx,&c.error);
    if (ready){
        if(!c.smoke||c.visible_smoke)SDL_HideCursor();
        status(c, "Found HQ first. Choose green ground.");
    }
    return ready;
}
void cleanup(Client &c) {
    SDL_ShowCursor();free(c.deposit_bounds);free(c.deposit_bounds_valid);free(c.deposit_seen);
    ui::ui_destroy(c.hud);
    if (c.window.context) {
        client_impact_fx_destroy(c.impact_fx);
        c.impact_fx=nullptr;
        client_weather_fx_destroy(&c.weather_fx);
        client_portrait_destroy(&c.portrait);
        ug::ui_gl_destroy(&c.hud_gl);
        gfx::texture_destroy(&c.font_texture);
        gfx::texture_destroy(&c.fog_texture);gfx::texture_destroy(&c.minimap_marks);
        r3::lit_program_destroy(&c.lit);
        profile_destroy(&c.profile);
        r3::post_destroy(c.post);
        gfx::target_destroy(&c.hdr);
    }
    ui::ui_font_destroy(&c.font);
    r3::shadow_destroy(c.shadow);
    r3::render_destroy(c.render);
    scene::hierarchy_destroy(c.hierarchy);
    if (c.jobs.state)
        jobs::job_pool_close(&c.jobs);
    client_audio_detach(c.audio);
    orders_destroy(c.orders);
    combat_destroy(c.combat);
    recruitment_destroy(c.recruitment);
    construction_destroy(c.construction);
    logistics_destroy(c.logistics);
    actors_destroy(c.actors);
    fog_destroy(c.fog);free(c.fog_pixels);free(c.map_marks);free(c.map_marks_previous);
    world_destroy(&c.world);
    economy_definitions_destroy(&c.economy);
    selection_destroy(&c.selection);free(c.pending_sites);free(c.new_actors);free(c.command_members);free(c.gather_tools);
    free(c.players);
    free(c.owner_index);
    client_assets_destroy(&c.assets);
    client_audio_destroy(c.audio);
    pl::window_close(&c.window);
}
} // namespace veingine::examples::veinbash::client
