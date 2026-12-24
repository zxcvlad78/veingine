#include "hud.hpp"
#include "view.hpp"
#include "client/ui/minimap_data.hpp"
#include "presentation/surface/terrain.hpp"
#include "presentation/surface/water.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/entity.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash::remote {
namespace {
ui::UiColor color(const float rgb[3],float a=1){return {rgb[0],rgb[1],rgb[2],a};}
template<class T>bool add(HudState &h,ecs::EcsEntity e,ecs::EcsComponent id,const T &x){return ecs::ecs_add(h.world,e,id,&x)==ecs::ECS_OK;}
template<class T>bool set(HudState &h,ecs::EcsEntity e,ecs::EcsComponent id,const T &x){return ecs::ecs_set(h.world,e,id,&x)==ecs::ECS_OK;}
const graphics::Texture *atlas(const ClientAssets &a){return static_cast<const graphics::Texture *>(assets::asset_get(a.server,a.hud_atlas,a.hud_texture_type));}
bool layout_controls(HudState &h,const ClientConfig &cfg,const graphics::Texture &tex,int w,int height,uint64_t selection,HudActionMask mask,bool global){
    if(h.w==w&&h.h==height&&h.mask==mask&&h.global_build==global&&h.presented_selection==selection)return true;
    if(h.presented&&h.input.left_down){h.input={};h.input.pointer_available=false;if(ui::ui_tree_interact(h.tree,h.input)!=ui::TREE_OK)return false;h.captured=true;}
    h.presented=false;h.layout=hud_layout(float(w),float(height),cfg);hud_commands(&h.layout,cfg,mask,global);
    for(uint32_t i=0;i<HUD_ACTION_COUNT;++i){
        const auto box=i==HUD_BUILD?h.layout.global_build:h.layout.command_cells[i];
        ui::Node n{};n.position_type=ui::PositionType::Absolute;n.left=ui::px(box.x);n.top=ui::px(box.y);
        n.width=ui::px(box.width);n.height=ui::px(box.height);n.display=box.width>0&&box.height>0?ui::Display::Flex:ui::Display::None;
        const ui::ImageNode image{tex.id,hud_tile_uv(cfg.hud_art,cfg.actions[i].tile),{box.width,box.height},{1,1,1,1}};
        if(!set(h,h.actions[i],h.ids.node,n)||!set(h,h.actions[i],h.ids.image,image))return false;
    }
    if(ui::ui_tree_layout(h.tree,h.world,h.ids,{0,0,float(w),float(height)})!=ui::TREE_OK)return false;
    h.w=w;h.h=height;h.mask=mask;h.global_build=global;h.presented_selection=selection;return true;
}
bool mark_map(HudState &h,View &v,const server::Projection &p){
    if(h.marker_ordinal==p.ordinal)return true;
    const auto *c=client_content(v.assets->client);const auto *cfg=client_config(v.assets->client);
    const auto &t=c->terrain;
    if(!minimap_markers_begin(&h.marker_cache))return false;
    auto add_marker=[&](TerrainCellRect rect,const float rgb[3],uint8_t priority){
        // Current projection has already filtered foreign/resource visibility;
        // never reconstruct explored or hidden markers from authored content.
        return minimap_markers_add(&h.marker_cache,{rect,{rgb[0],rgb[1],rgb[2]},priority,false});
    };
    for(uint32_t i=0;i<p.deposit_count;++i){
        const auto &d=p.deposits[i];TerrainCellRect rect{};
        if(d.render.remaining&&minimap_cell_rect(t,d.render.access_cell,&rect)&&!add_marker(rect,cfg->colors.ui_accent,160))return false;
    }
    auto add_entity=[&](uint32_t i){
        const auto &row=p.current[i];TerrainCellRect rect{};
        if(row.render.player>=cfg->color_count)return false;
        if(!minimap_cell_rect(t,row.render.visibility_cell,&rect))return true;
        if(row.building){
            const auto &def=*c->buildings[v.proxies[i].definition];
            if(!terrain_footprint_cells(t,row.transform.translation.x,row.transform.translation.z,prefab_width(def),prefab_depth(def),&rect))return true;
        }
        return add_marker(rect,cfg->player_colors[row.render.player].tint,minimap_entity_priority(row.owned,row.building));
    };
    for(uint32_t i=0;i<p.count;++i)if(p.current[i].building&&!add_entity(i))return false;
    if(!minimap_markers_static_end(&h.marker_cache))return false;
    for(uint32_t i=0;i<p.count;++i)if(!p.current[i].building&&!add_entity(i))return false;
    if(!minimap_markers_end(&h.marker_cache,p.fog.revision,cfg->fog_memory_darkness))return false;
    if(h.marker_cache.dirty){
        if(!minimap_markers_compose(&h.marker_cache,t,h.marker_pixels,h.marker_bytes,nullptr))return false;
        if(memcmp(h.marker_pixels,h.marker_previous,h.marker_bytes)){
            if(!graphics::texture_update(h.marks,h.marker_pixels,h.marker_bytes,&v.error))return false;
            auto *previous=h.marker_previous;h.marker_previous=h.marker_pixels;h.marker_pixels=previous;
        }
        minimap_markers_accept(&h.marker_cache);
    }
    h.marker_ordinal=p.ordinal;return true;
}
bool inside(const HudState &h,float x,float y){return hud_contains(h.layout.top,x,y)||hud_contains({0,h.layout.map_frame.y,float(h.w),h.layout.map_frame.height},x,y);}
}
HudActionMask hud_capabilities(const server::Projection &p,const EconomyContent &economy,const HudModel &model,bool *global){
    if(global)*global=false;
    HudActionMask mask{};auto enable=[&](HudAction a){mask|=hud_action_bit(a);};
    if(model.placement&&model.placement->start&&!placement_pending(*model.placement)){
        const bool founded=placement_headquarters(*model.placement,p)!=nullptr;
        if(!founded)enable(HUD_FOUND);
        else if(global){auto copy=*model.placement;*global=placement_begin(copy,PlacementMode::site);}
    }
    const auto *selected=server::projection_find(p,model.selection);
    if(!selected||!selected->owned)return mask;
    if(selected->movable){
        enable(HUD_MOVE);enable(HUD_STOP);
        const auto *content=model.placement?model.placement->content:nullptr;uint32_t actor{};
        if(content&&content_find_actor(*content,selected->render.prefab,&actor)){
            const auto &def=*content->actors[actor];
            if(prefab_attack_damage(def)>0)enable(HUD_ATTACK);
            if(prefab_inventory_capacity(def)){
                for(uint32_t i=0;i<p.deposit_count;++i)if(p.deposits[i].render.remaining){enable(HUD_GATHER);break;}
                if(model.haul&&haul_resource(*model.haul)){
                    const auto *source=server::projection_find(p,model.haul->source);
                    if(source&&source->owned&&source->building&&source->has_stock)enable(HUD_HAUL);
                }
            }
        }
        for(uint32_t i=0;i<p.count;++i)if(p.current[i].owned&&p.current[i].building&&!p.current[i].finished){enable(HUD_CONSTRUCT);break;}
    }
    if(selected->building&&selected->finished&&model.production){
        auto copy=*model.production;PortableProductionRequest request{};const char *choice{};
        auto available=[&](ProductionAction a){return production_input(copy,economy,p,selected->id,a,&request,&choice)!=ProductionStatus::unavailable;};
        if(available(ProductionAction::start_recipe))enable(HUD_START_RECIPE);
        if(available(ProductionAction::start_recruitment))enable(HUD_START_TRAIN);
        if(available(ProductionAction::select_recipe))enable(HUD_RECIPE);
        if(available(ProductionAction::select_recruitment)){enable(HUD_TRAIN);enable(HUD_CANCEL_TRAIN);}
    }
    return mask;
}
bool hud_open(HudState *h,ClientAssets &a,graphics::RenderError *error){
    if(!h||!hud_canvas_open(a,h->font,h->font_texture,&h->canvas,h->gl,error))return false;
    const auto *c=client_content(a);if(!c)return false;
    const size_t count=size_t(c->terrain.columns)*c->terrain.rows;
    if(!count||count>SIZE_MAX/4)return false;
    h->marker_bytes=count*4;h->marker_pixels=static_cast<uint8_t *>(calloc(count,4));h->marker_previous=static_cast<uint8_t *>(calloc(count,4));
    constexpr size_t marker_limit=server::projection_limit+server::projection_deposit_limit;
    if(!h->marker_previous||!minimap_markers_init(&h->marker_cache,marker_limit,marker_limit*sizeof(MinimapMarker)))return false;
    if(!h->marker_pixels||!graphics::texture_create(&h->marks,int(c->terrain.columns),int(c->terrain.rows),graphics::TextureFormat::rgba8,graphics::TextureFilter::nearest,h->marker_pixels,error))return false;
    constexpr uint32_t capacity=HUD_ACTION_COUNT+1;
    h->world=ecs::ecs_create({capacity,ui::ui_component_count(),8});h->tree=ui::ui_tree_create({capacity,1,0});
    if(!h->world||!h->tree||ui::ui_register_components(h->world,&h->ids)!=ecs::ECS_OK)return false;
    ui::Node root{};root.width=root.height=ui::percent(100);
    if(ui::ui_node_spawn(h->world,h->ids,root,{},&h->root)!=ecs::ECS_OK)return false;
    for(uint32_t i=0;i<HUD_ACTION_COUNT;++i){
        ui::Node n{};n.display=ui::Display::None;
        if(ui::ui_node_spawn(h->world,h->ids,n,{h->root,int32_t(i)},h->actions+i)!=ecs::ECS_OK||
           !add(*h,h->actions[i],h->ids.interaction,ui::Interaction{})||
           !add(*h,h->actions[i],h->ids.image,ui::ImageNode{}))return false;
    }
    return true;
}
void hud_close(HudState *h){
    if(!h)return;
    ui::ui_tree_destroy(h->tree);ecs::ecs_destroy(h->world);graphics::texture_destroy(&h->marks);minimap_markers_destroy(&h->marker_cache);free(h->marker_pixels);free(h->marker_previous);
    hud_canvas_close(h->font,h->font_texture,&h->canvas,h->gl);*h={};
}
bool hud_draw(HudState &h,View &v,const server::RemoteClient *remote,const HudModel &model){
    const auto *p=server::remote_projection(remote);const auto &a=v.assets->client;
    const auto *cfg=client_config(a);const auto *c=client_content(a);const auto *economy=client_economy(a);
    const auto *tex=atlas(a);const auto *base=static_cast<const graphics::Texture *>(assets::asset_get(a.server,a.minimap,a.texture_type));
    if(!p||!cfg||!c||!economy||!tex||!base||p->count!=v.count||p->ordinal!=v.ordinal||!mark_map(h,v,*p))return false;
    bool global{};const auto mask=hud_capabilities(*p,*economy,model,&global);
    if(!layout_controls(h,*cfg,*tex,v.w,v.h,model.selection,mask,global))return false;
    auto &l=h.layout;if(l.top.width<=0||l.map_frame.height<=0){h.presented=false;return true;}
    const auto &art=cfg->hud_art;const auto &palette=cfg->colors;
    const auto ink=color(palette.ui_text),accent=color(palette.ui_accent),muted=color(palette.ui_muted),valid=color(palette.ui_valid);
    const ui::UiColor white{1,1,1,1};char line[320]{};
    auto label=[&](ui::UiRect box,const char *s,ui::UiColor tint,float scale=.8f){return hud_label(h.canvas,h.font.font,box,s,tint,scale);};
    if(ui::ui_begin(h.canvas,{0,0,float(v.w),float(v.h)},{})!=ui::UI_OK)return false;
    // Selection ring follows the same rendered pose used by hit testing;
    // ground/deck height is sampled from authored world surface, not guessed.
    if(const auto *selected=server::projection_find(*p,model.selection);selected&&selected->owned&&selected->movable){
        const uint32_t index=uint32_t(selected-p->current);const auto *pose=view_presented_pose(v,*p,index);
        if(pose){
            struct Ground {View *view;const Content *content;float above;};
            Ground g{&v,c,pose->translation.y+cfg->max_height};
            const float radius=prefab_radius(*c->actors[v.proxies[index].definition])+cfg->selection_ring_padding;
            hud_selection_ring(h.canvas,pose->translation.x,pose->translation.z,radius,cfg->selection_ring_width,valid,hud_ring_samples,
                [](void *user,float x,float z,ui::UiPoint *out){
                    const auto &g=*static_cast<Ground *>(user);const float origin[]{x,g.above,z},ray[]{0,-1,0};double distance{};
                    r3::ScreenPoint3D point{};
                    if(!world_surface_raycast(g.content->terrain,origin,ray,&distance)||
                       !r3::project3d(&point,g.view->vp,{x,float(double(g.above)-distance+.08),z},float(g.view->w),float(g.view->h)))return false;
                    *out={point.x,point.y};return true;
                },&g);
        }
    }
    hud_frame(h.canvas,tex->id,art,l.top);hud_lower_frame(h.canvas,tex->id,art,l,float(v.w));
    auto title=l.top_title;if(l.global_build.width>0)title.width=fmaxf(0,l.global_build.x-title.x-4);
    bool ok=label(title,cfg->scenario_title,accent);
    const auto *hq=model.placement?placement_headquarters(*model.placement,*p):nullptr;
    if(hq&&hq->has_stock)snprintf(line,sizeof(line),"%s | HQ stock: %llu units / %u stacks",server::remote_player(remote),(unsigned long long)hq->stock.units,hq->stock.stacks);
    else snprintf(line,sizeof(line),"%s | HQ stock unavailable",server::remote_player(remote));
    ok=label(l.top_resources,line,ink)&&ok;
    uint32_t people{};for(uint32_t i=0;i<p->count;++i)people+=p->current[i].owned&&p->current[i].movable;
    snprintf(line,sizeof(line),"%u people",people);ok=label(l.top_population,line,ink)&&ok;
    const auto map=hud_map_fit(l.map,c->map_width,c->map_depth);
    ok=ui::ui_image(h.canvas,map,{0,0,1,1},base->id,white)&&ui::ui_image(h.canvas,map,{0,0,1,1},v.fog_texture.id,{0,0,0,1})&&
       ui::ui_image(h.canvas,map,{0,0,1,1},h.marks.id,white)&&ui::ui_border(h.canvas,map,2,accent)&&ok;
    // Camera anchor is actual presentation camera, not an inferred viewport.
    const float mx=map.x+(v.x/c->map_width+.5f)*map.width,my=map.y+(v.z/c->map_depth+.5f)*map.height;
    if(hud_contains(map,mx,my)){
        ok=ui::ui_push_clip(h.canvas,map)&&ok;
        ok=ui::ui_border(h.canvas,{mx-3,my-3,6,6},1,accent)&&ui::ui_pop_clip(h.canvas)&&ok;
    }
    const auto *selected=server::projection_find(*p,model.selection);
    ui::UiRect details=l.details;const float row=details.height/5;
    auto detail=[&](uint32_t i,const char *text,ui::UiColor tint){return label({details.x,details.y+i*row,details.width,row},text,tint);};
    if(selected&&selected->owned){
        const uint32_t index=uint32_t(selected-p->current),def=v.proxies[index].definition;
        const auto &prefab=*(selected->building?c->buildings[def]:c->actors[def]);
        hud_frame(h.canvas,tex->id,art,l.portrait);
        const auto live=view_portrait_texture(v,*p,model.selection);
        // Same live rendered proxy as the map, never a misleading pre-baked
        // armor icon. A genuinely unavailable model is explicitly labeled.
        if(live&&l.portrait.width>8&&l.portrait.height>8){
            const auto box=l.portrait;
            ok=ui::ui_image(h.canvas,{box.x+4,box.y+4,box.width-8,box.height-8},{0,1,1,-1},live,white)&&ok;
        }else ok=label(l.portrait,"No live model",muted)&&ok;
        ok=detail(0,prefab_name(prefab),accent)&&ok;
        if(selected->has_health){
            const float hp=selected->health.hp,max=prefab_hp(prefab);snprintf(line,sizeof(line),"HP %.0f / %.0f",double(hp),double(max));
            ok=detail(1,line,ink)&&ok;
            if(max>0&&row>3){const ui::UiRect bar{details.x,details.y+2*row,details.width,row*.45f};
                ok=ui::ui_fill(h.canvas,bar,color(palette.ui_panel))&&ui::ui_fill(h.canvas,{bar.x,bar.y,bar.width*fminf(1,fmaxf(0,hp/max)),bar.height},valid)&&ui::ui_border(h.canvas,bar,1,accent)&&ok;}
        }
        if(selected->has_stock){snprintf(line,sizeof(line),"%llu units | %u stacks",(unsigned long long)selected->stock.units,selected->stock.stacks);ok=detail(3,line,ink)&&ok;}
        if(selected->building)ok=detail(4,selected->finished?"Finished":"Construction site",muted)&&ok;
        else {snprintf(line,sizeof(line),"%.1f m/s (authored)",double(prefab_speed(prefab)));ok=detail(4,line,muted)&&ok;}
    }else if(const auto *d=server::projection_find_deposit(*p,model.deposit)){
        if(d->render.resource<c->resource_count){
            const auto &resource=*c->resources[d->render.resource];
            hud_sprite(h.canvas,tex->id,art,hud_icon(art.resource_icons,art.resource_count,resource.id,art.fallback),l.portrait,white);
            snprintf(line,sizeof(line),"%s: %llu remaining",prefab_name(resource),(unsigned long long)d->render.remaining);ok=detail(0,line,ink)&&ok;
        }
    }else ok=detail(0,"Select a unit or building",muted)&&ok;
    ok=label(l.inventory_heading,"Stock / production",accent)&&ok;
    const auto inv=l.inventory;const float ir=inv.height/5;
    auto inventory=[&](uint32_t i,const char *s,ui::UiColor tint){return label({inv.x,inv.y+ir*i,inv.width,ir},s,tint,.7f);};
    if(model.haul&&haul_resource(*model.haul)){
        const auto *source=server::projection_find(*p,model.haul->source);
        if(source&&source->owned&&source->has_stock){
            snprintf(line,sizeof(line),"%s: %llu",haul_resource(*model.haul),(unsigned long long)model.haul->quantity);
            ok=inventory(0,line,ink)&&ok;snprintf(line,sizeof(line),"Sample tick %llu",(unsigned long long)model.haul->tick);ok=inventory(1,line,muted)&&ok;
        }
    }else ok=inventory(0,"No sampled stock",muted)&&ok;
    if(model.production&&selected&&model.production->building==selected->id){
        const auto &q=*model.production;
        if(q.recipe<economy->recipe_count)ok=inventory(2,economy->recipes[q.recipe].id,accent)&&ok;
        if(q.recruitment<economy->recruitment_count)ok=inventory(3,economy->recruitments[q.recruitment].id,accent)&&ok;
    }
    if(model.placement&&placement_prefab(*model.placement))ok=inventory(4,placement_prefab(*model.placement),accent)&&ok;
    const char *heading="Commands",*help=model.status?model.status:"Right click for contextual orders";
    for(uint32_t i=0;i<HUD_ACTION_COUNT;++i){
        const auto box=i==HUD_BUILD?l.global_build:l.command_cells[i];
        if(box.width<=0)continue;
        const auto *state=static_cast<const ui::Interaction *>(ecs::ecs_get_const(h.world,h.actions[i],h.ids.interaction));
        if(state&&state->hovered){heading=cfg->actions[i].label;help=cfg->actions[i].help;break;}
        if(model.mode==HudAction(i))heading=cfg->actions[i].label;
    }
    ok=label(l.commands_heading,heading,accent)&&label(l.status,help,ink,.7f)&&ok;
    if(ui::ui_tree_draw(h.tree,h.canvas)!=ui::TREE_OK)ok=false;
    for(uint32_t i=0;i<HUD_ACTION_COUNT;++i){
        const auto box=i==HUD_BUILD?l.global_build:l.command_cells[i];if(box.width<=0)continue;
        const auto *interaction=static_cast<const ui::Interaction *>(ecs::ecs_get_const(h.world,h.actions[i],h.ids.interaction));
        if((interaction&&interaction->hovered)||model.mode==HudAction(i))ok=ui::ui_border(h.canvas,box,2,accent)&&ok;
        if(cfg->actions[i].keyboard)ok=label({box.x+2,box.y+1,box.width*.42f,box.height*.35f},cfg->actions[i].hint,accent,.54f)&&ok;
    }
    if(ui::ui_end(h.canvas)!=ui::UI_OK||!ok)return false;
    ui::UiDrawData draw{};if(ui::ui_draw_data(h.canvas,&draw)!=ui::UI_OK)return false;
    h.presented=ui_gl::ui_gl_draw(&h.gl,draw,v.w,v.h,{0,0,v.pw,v.ph},&v.error);return h.presented;
}
bool hud_pointer(HudState &h,const SDL_Event &ev,uint64_t selection,HudAction *action,bool *consumed){
    if(!action||!consumed)return false;
    *action=HUD_ACTION_COUNT;*consumed=false;
    if(!h.presented)return true;
    auto &in=h.input;in.left_pressed=in.left_released=false;in.time_ns=SDL_GetTicksNS();
    if(ev.type==SDL_EVENT_WINDOW_FOCUS_LOST||ev.type==SDL_EVENT_WINDOW_MOUSE_LEAVE){in={};in.pointer_available=false;h.captured=false;return ui::ui_tree_interact(h.tree,in)==ui::TREE_OK;}
    if(ev.type==SDL_EVENT_MOUSE_MOTION){in.mouse={ev.motion.x,ev.motion.y};in.pointer_available=true;}
    else if(ev.type==SDL_EVENT_MOUSE_BUTTON_DOWN||ev.type==SDL_EVENT_MOUSE_BUTTON_UP){
        const bool down=ev.type==SDL_EVENT_MOUSE_BUTTON_DOWN;in.mouse={ev.button.x,ev.button.y};in.pointer_available=true;
        const bool blocked=inside(h,in.mouse.x,in.mouse.y);
        if(ev.button.button!=SDL_BUTTON_LEFT){*consumed=blocked||h.captured;return true;}
        if(down)h.captured=blocked;
        *consumed=h.captured||blocked;in.left_down=down;in.left_pressed=down;in.left_released=!down;
        if(!down)h.captured=false;
    }else if(ev.type==SDL_EVENT_MOUSE_WHEEL){*consumed=h.captured||inside(h,ev.wheel.mouse_x,ev.wheel.mouse_y);return true;}
    else return true;
    ui::UiTreeRoute route{};if(ui::ui_tree_interact(h.tree,in,&route)!=ui::TREE_OK)return false;
    *consumed=*consumed||route.pointer_consumed;
    if(selection!=h.presented_selection)return true;
    for(uint32_t i=0;i<HUD_ACTION_COUNT;++i){
        const auto *state=static_cast<const ui::Interaction *>(ecs::ecs_get_const(h.world,h.actions[i],h.ids.interaction));
        if(state&&state->clicked){if(*action!=HUD_ACTION_COUNT)return false;*action=HudAction(i);}
    }
    return true;
}
}
