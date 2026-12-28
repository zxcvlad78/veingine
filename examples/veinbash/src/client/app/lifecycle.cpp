#include "client/render/shadow_view.hpp"
#include "client/ui/hud_canvas.hpp"
#include "client/app/runtime.hpp"
#include "client/app/save_slots.hpp"
#include "client/ui/console_overlay.hpp"
#include "client/ui/inventory_popup.hpp"
#include "client/app/world_runtime.hpp"
#include "client/app/util.hpp"
#include "client/render/view.hpp"
#include "client/audio/audio.hpp"
#include "client/render/impact_fx.hpp"
#include "client/render/stain_overlay.hpp"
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
#include <unistd.h>

namespace veingine::examples::veinbash::client {
namespace {
bool fullscreen_now(const Client &c){return bool(SDL_GetWindowFlags(c.window.handle)&SDL_WINDOW_FULLSCREEN);}
bool set_fullscreen(Client &c,bool enabled){
    return SDL_SetWindowFullscreen(c.window.handle,enabled)&&SDL_SyncWindow(c.window.handle)&&fullscreen_now(c)==enabled;
}
}
bool init_shell(Client &c, const RunOptions &options) {
    status(c,"Load authored client configuration");
    if(!client_assets_open(&c.assets,options.root,options.view,options.asset_pack)) return false;
    const auto *config=client_config(c.assets);
    // An external SDL override may intentionally keep native composition UI.
    SDL_SetHint(SDL_HINT_IME_IMPLEMENTED_UI,"composition");
    if(!config || !pl::window_open(&c.window,{config->title,int(config->window_width),int(config->window_height),
                            3,3,0,(c.smoke&&!c.visible_smoke)||options.menu_smoke!=MenuSmoke::none,true},&c.window_error)) return false;
    status(c,"Load shared UI assets and validate selected match configuration");
    if(!client_assets_preload_ui(&c.assets)||!client_assets_select_match(&c.assets,options.match))return false;
    status(c, "Rasterize the font from confined AssetServer bytes");
    if(!hud_canvas_open(c.assets,c.font,c.font_texture,&c.hud,c.hud_gl,&c.error))return false;
    c.config=client_config(c.assets);
    c.match_config=client_match_config(c.assets);
    if(!c.config||!c.match_config)return false;
    c.settings={c.config->frame_hz,c.config->background_frame_hz,100,false};
    if(!settings_valid(c.settings,c.config->max_catchup,c.match_config->step_ns))return false;
    // Diagnostics never touch the user's persistent profile unless an explicit
    // test path was supplied. SDL provides the platform-specific private directory.
    if(options.settings_path)c.settings_path=SDL_strdup(options.settings_path);
    else if(!options.smoke&&options.menu_smoke==MenuSmoke::none){
        char *dir=SDL_GetPrefPath("Veingine","Veinbash");
        if(dir){c.settings_path=SDL_strdup(dir);SDL_free(dir);}
        if(c.settings_path){
            const auto len=strlen(c.settings_path);
            constexpr char filename[]="settings.vbs";
            char *path=static_cast<char *>(SDL_realloc(c.settings_path,len+sizeof(filename)));
            if(!path)return false;
            c.settings_path=path;memcpy(path+len,filename,sizeof(filename));
        }
    }
    if(options.settings_path&&!c.settings_path)return false;
    if(!options.smoke&&options.menu_smoke==MenuSmoke::none&&!c.settings_path)c.settings_warning=true;
    UserSettings stored{};
    if(c.settings_path){
        const auto read=settings_read(c.settings_path,c.config->max_catchup,c.match_config->step_ns,&stored);
        if(read==SettingsRead::ready){
            if(!stored.fullscreen||(set_fullscreen(c,true)))c.settings=stored;
            else { set_fullscreen(c,false);c.settings.fullscreen=fullscreen_now(c);c.settings_warning=true; }
        }else if(read==SettingsRead::invalid)c.settings_warning=true;
    }
    if(!save_directory_open(c,options.save_dir,options.smoke||options.menu_smoke!=MenuSmoke::none)){
        if(options.save_dir)return false;
        status(c,"Save directory unavailable");
    }
    SDL_SetWindowMinimumSize(c.window.handle,client_min_window_width,client_min_window_height);
    return c.config&&c.hud;
}
bool apply_settings(Client &c,const UserSettings &candidate,const char **error){
    if(error)*error=nullptr;
    auto fail=[error](const char *reason){if(error)*error=reason;return false;};
    if(!c.settings_path)return fail("Settings profile unavailable");
    if(!c.config||!c.match_config||!settings_valid(candidate,c.config->max_catchup,c.match_config->step_ns))
        return fail("Frame rate conflicts with match catch-up budget");
    const bool changed=candidate.fullscreen!=fullscreen_now(c);
    if(changed&&!set_fullscreen(c,candidate.fullscreen)){
        if(!set_fullscreen(c,c.settings.fullscreen))c.settings.fullscreen=fullscreen_now(c);
        return fail("Window mode rejected");
    }
    if(!settings_save(c.settings_path,candidate,c.config->max_catchup,c.match_config->step_ns)){
        if(changed&&!set_fullscreen(c,c.settings.fullscreen)){
            c.settings.fullscreen=fullscreen_now(c);return fail("Save failed; window mode rollback rejected");
        }
        return fail("Could not save settings");
    }
    c.settings=candidate;c.settings_warning=false;return true;
}
bool init_match(Client &c,const RunOptions &options){
    status(c,"Preload content and visual assets into the same registry");
    c.config=nullptr;c.match_config=nullptr; // requests invalidate borrowed catalog pointers
    // Loader settings are immutable from registration through the last asset lease.
    c.assets.limits.has_seed_override=options.generation_version!=0;
    c.assets.limits.seed_override=options.map_seed;
    c.assets.limits.generation_version_override=options.generation_version;
    if(!session_inventory_limits(options.inventory_profile,c.assets.limits))return false;
    assets::AssetHandle leases[SESSION_ROLE_COUNT]{};SessionPaths paths{};
    paths.paths[SESSION_SCENARIO]=options.scenario;paths.paths[SESSION_MATCH]=options.match;
    paths.paths[SESSION_ECONOMY]=options.economy;paths.paths[SESSION_ENVIRONMENT]=options.environment;
    const bool exact=options.selection_fingerprint!=0;
    if((!exact&&options.schema_count)||(exact&&!client_authority_sources(c.assets,paths,options.selection_fingerprint,leases,&c.authority_fingerprint,options.schema_keys,options.schema_count)))return false;
    const bool loaded=client_assets_preload(&c.assets,options.scenario,options.match,options.economy,options.visuals,options.environment,exact?leases:nullptr);
    client_authority_release(c.assets,leases);if(!loaded)return false;
    const auto *selected=client_content(c.assets);
    if(!selected||(options.generation_version&&(selected->generation_version!=options.generation_version||
        selected->generation_seed!=options.map_seed))){status(c,"Selected map generator identity mismatch");return false;}
    if(selected->generation_version)printf("Generated map: version=%u seed=%u objects=%u\n",selected->generation_version,selected->generation_seed,selected->object_count);
    if(!console_assets_preload(c.assets))return false;
    if (!client_audio_load(&c.audio,c.assets.server,options.audio)||!client_audio_master_percent(c.audio,c.settings.master_percent)||
        !client_impact_fx_load(&c.impact_fx,c.assets.server,c.assets.srgb_type,options.impact_fx,&c.error))return false;
    if(options.load_slot[0]){
        const auto *cfg=client_match_config(c.assets);const auto *raw=client_economy(c.assets);const auto *content=client_content(c.assets);
        const auto *weather=static_cast<const EnvironmentConfig *>(assets::asset_get(c.assets.server,c.assets.environment,c.assets.environment_type));
        char path[4096]{};const auto *client=client_config(c.assets);
        if(!cfg||!raw||!content||!weather||!client||!c.authority_fingerprint){c.save_load_rejected=true;return false;}
        const int pinned=save_slot_pin(c,options.load_slot,path,sizeof(path));if(pinned<0){c.save_load_rejected=true;status(c,"Save file inaccessible");return false;}
        const uint64_t observed=uint64_t(cfg->actors.max_actors)*sizeof(MatchActorFrame)+uint64_t(cfg->world.ecs.max_entities)*sizeof(uint32_t);
        const auto result=match_load_file(&c.match,path,c.authority_fingerprint,save_limits(*client),content,raw,weather,*cfg,{observed<=SIZE_MAX?size_t(observed):0});
        close(pinned);
        if(result!=MATCH_SAVE_OK){c.save_load_rejected=true;status(c,save_status_label(result));return false;}
    }
    if(!create_world(c))return false;
    // AssetServer is now read-only; publish retained argument descriptors only here.
    if(!console_overlay_create(c)||!inventory_popup_create(c))return false;
    if(!client_audio_attach(c.audio,&c.match->world,c.match->logistics,c.present.ecs,c.present.scene,c.camera,!c.smoke,&c.match->economy)||
       !client_impact_fx_attach(c.impact_fx,&c.match->world,c.match->logistics))return false;
    if(size_t(c.content->resource_count)>SIZE_MAX/sizeof(ResourceAmount))return false;
    c.hud_stock_rows=static_cast<ResourceAmount *>(calloc(c.content->resource_count,sizeof(ResourceAmount)));
    if(c.content->resource_count&&!c.hud_stock_rows)return false;
    // A native entity can contribute at most one actor and one building
    // marker; an observed deposit contributes at most its footprint+point.
    const uint64_t marker_limit=2*(uint64_t(c.match->world.max_entities)+c.match->economy.deposit_count);
    if(marker_limit>SIZE_MAX||!minimap_markers_init(&c.minimap_cache,size_t(marker_limit),c.assets.limits.max_host_bytes)||
       uint64_t(map_cell_count(c.match->world.map))*4>SIZE_MAX)return false;
    c.fog_pixels=static_cast<uint8_t *>(malloc(map_cell_count(c.match->world.map)));
    if(!c.fog_pixels||!fog_present(c)||
       !gfx::texture_create(&c.fog_texture,int(map_columns(c.match->world.map)),int(map_rows(c.match->world.map)),
          gfx::TextureFormat::mask8,gfx::TextureFilter::linear,c.fog_pixels,&c.error))return false;
    c.fog_uploaded=fog_revision(c.match->fog,c.local_player);
    const size_t marker_bytes=size_t(map_cell_count(c.match->world.map))*4;
    c.map_marks=static_cast<uint8_t *>(calloc(marker_bytes,1));
    c.map_marks_previous=static_cast<uint8_t *>(calloc(marker_bytes,1));
    if(!c.map_marks||!c.map_marks_previous||
        !gfx::texture_create(&c.minimap_marks,int(map_columns(c.match->world.map)),int(map_rows(c.match->world.map)),
          gfx::TextureFormat::rgba8,gfx::TextureFilter::nearest,c.map_marks,&c.error))return false;

    status(c, "Configure window, camera controls and HUD");
    for (unsigned i = 0; i < INPUT_CONTROL_COUNT; ++i) {
        c.keys[i] = SDL_GetScancodeFromName(c.config->input[i]);
        if (c.keys[i] == SDL_SCANCODE_UNKNOWN)
            return false;
        for(unsigned j=0;j<i;++j)if(c.keys[i]==c.keys[j])return false;
    }
    for(unsigned i=0;i<HUD_ACTION_COUNT;++i){
        const auto &meta=c.config->actions[i];
        if(!meta.keyboard)continue;
        c.action_keys[i]=SDL_GetScancodeFromName(meta.hint);
        if(c.action_keys[i]==SDL_SCANCODE_UNKNOWN||c.action_keys[i]==SDL_SCANCODE_ESCAPE)return false;
        for(const auto key:c.keys)if(key==c.action_keys[i])return false;
        for(unsigned j=0;j<i;++j)if(c.action_keys[i]==c.action_keys[j])return false;
    }
    c.snap_enabled=c.config->placement_snap_enabled;
    c.snap_toggle_key=SDL_GetScancodeFromName(c.config->snap_toggle_input);
    if(c.snap_toggle_key==SDL_SCANCODE_UNKNOWN||c.snap_toggle_key==SDL_SCANCODE_ESCAPE)return false;
    for(const auto key:c.keys)if(key==c.snap_toggle_key)return false;
    for(const auto key:c.action_keys)if(key==c.snap_toggle_key)return false;
    for(uint32_t i=0;i<c.config->group_count;++i){
        c.group_keys[i]=SDL_GetScancodeFromName(c.config->group_input[i]);
        if(c.group_keys[i]==SDL_SCANCODE_UNKNOWN||c.group_keys[i]==SDL_SCANCODE_ESCAPE||c.group_keys[i]==c.snap_toggle_key)return false;
        for(auto key:c.keys)if(key==c.group_keys[i])return false;
        for(auto key:c.action_keys)if(key==c.group_keys[i])return false;
        for(uint32_t j=0;j<i;++j)if(c.group_keys[i]==c.group_keys[j])return false;
    }
    if(!console_overlay_validate_key(c)||!inventory_popup_validate_key(c)){status(c,"Console key conflicts with game input");return false;}
    const uint32_t presentation_limit=ecs::ecs_config(c.present.ecs).max_entities;
    uint32_t skinned_limit{};
    if(!actor_visual_skinned_capacity(c.assets,c.match_config->actors,presentation_limit,&skinned_limit)){
        status(c,"Presentation skinned body budget exceeds entity capacity");return false;
    }
    printf("Presentation skinned scratch budget: %u meshes for %u retained/live bodies\n",
           skinned_limit,actor_body_limit(c.match_config->actors));
    c.render=r3::render_create(presentation_limit,c.assets.server,c.assets.mesh_type,c.assets.texture_type,c.assets.material_type,skinned_limit,c.assets.material_count);
    c.shadow=client_shadow_create(*c.config,c.assets,presentation_limit,skinned_limit,&c.error);
    c.post = r3::post_create(&c.error);
    const bool ready = c.render && c.shadow && c.post && r3::lit_program_create(&c.lit, &c.error) &&
                       client_portrait_create(&c.portrait,c.assets,c.config->portrait,&c.error)&&
                       client_weather_fx_create(&c.weather_fx,&c.error)&&selection_rings_create(&c.rings,&c.error)&&client_visuals(c.assets)&&
                       client_stain_overlay_create(&c.stain_overlay,c.assets,*c.match,*client_visuals(c.assets),c.present.ecs,c.local_player,&c.error);
    if (ready){
        if(!c.smoke||c.visible_smoke)SDL_HideCursor();
        status(c,options.load_slot[0]?"Saved match restored.":local_headquarters(c).generation?"":"Found HQ first. Choose green ground.");
    }
    return ready;
}
void cleanup(Client &c) {
    inventory_popup_destroy(c);console_overlay_destroy(c);
    SDL_free(c.settings_path);c.settings_path=nullptr;save_directory_close(c);
    SDL_ShowCursor();free(c.deposit_bounds);free(c.deposit_bounds_valid);free(c.deposit_seen);
    if (c.window.context) {
        client_stain_overlay_destroy(c.stain_overlay);c.stain_overlay=nullptr;
        client_impact_fx_destroy(c.impact_fx);
        c.impact_fx=nullptr;
        client_weather_fx_destroy(&c.weather_fx);selection_rings_destroy(&c.rings);
        client_portrait_destroy(&c.portrait);
        hud_canvas_close(c.font,c.font_texture,&c.hud,c.hud_gl);
        gfx::texture_destroy(&c.fog_texture);gfx::texture_destroy(&c.minimap_marks);
        r3::lit_program_destroy(&c.lit);
        profile_destroy(&c.profile);
        r3::post_destroy(c.post);
        gfx::target_destroy(&c.hdr);
    }
    else {ui::ui_destroy(c.hud);ui::ui_font_destroy(&c.font);}
    r3::shadow_destroy(c.shadow);
    r3::render_destroy(c.render);
    client_audio_detach(c.audio);
    ground_view_destroy(c.ground_view);
    presentation_destroy(&c.present);
    match_destroy(c.match);c.match=nullptr;
    minimap_markers_destroy(&c.minimap_cache);free(c.fog_pixels);free(c.map_marks);free(c.map_marks_previous);free(c.hud_stock_rows);
    selection_destroy(&c.selection);free(c.pending_sites);free(c.new_actors);free(c.command_members);free(c.gather_tools);
    client_assets_destroy(&c.assets);
    client_audio_destroy(c.audio);
    pl::window_close(&c.window);
}
} // namespace veingine::examples::veinbash::client
