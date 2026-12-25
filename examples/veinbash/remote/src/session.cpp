#include "view.hpp"
#include "session.hpp"
#include "portrait_probe.hpp"
#include "work_probe.hpp"
#include "security_config.hpp"
#include "placement_input.hpp"
#include "haul_input.hpp"
#include "production_input.hpp"
#include "order_input.hpp"
#include "command_input.hpp"
#include "presentation/surface/terrain.hpp"
#include <stdio.h>
#include <string.h>
#include <math.h>
namespace v=veingine::examples::veinbash;
namespace s=v::server;
namespace r=v::remote;
namespace {
bool run(r::Assets &assets,r::View &view,const r::Options &options,veingine::net::NetSecurity security){
    const auto *cfg=v::client_config(assets.client);
    if(!cfg||!cfg->frame_hz||!cfg->background_frame_hz)return false;
    // Technical local wire cadence, not simulation step or gameplay speed.
    constexpr s::RemoteConfig policy{0,50,100,s::calls_per_peer};
    auto remote_cfg=policy;remote_cfg.authority_fingerprint=assets.authority_signature;remote_cfg.security=security;remote_cfg.admission={options.principal,options.ticket_file};remote_cfg.address=options.address;
    // Five millisecond bounded client-only poll cadence; the existing
    // snapshot interval and strict RPC deadline remain independent.
    constexpr uint32_t service_poll_ms=5;
    auto *client=s::remote_service_open(options.port,remote_cfg,service_poll_ms);
    if(!client){if(options.ticket_file)fprintf(stderr,"Private seat credential or connection rejected\n");return false;}
    const bool movement_smoke=options.smoke&&!options.environment_smoke&&!options.work_smoke;
    r::PortraitProbe portrait_probe{};
    if(movement_smoke&&!r::portrait_probe_open(&portrait_probe,view)){s::remote_service_close(client);return false;}
    r::WorkProbe work_probe{};
    if(options.work_smoke&&!r::work_probe_open(&work_probe,assets.client)){s::remote_service_close(client);return false;}
    work_probe.mobility=options.mobility_smoke;
    bool portrait_complete=false;
    bool ok=true,running=true,captured=false,captured_night=false;char night_path[4096]{};
    if(options.environment_smoke){
        const int length=snprintf(night_path,sizeof(night_path),"%s.night.bmp",options.capture);
        if(length<=0||size_t(length)>=sizeof(night_path)){s::remote_service_close(client);return false;}
    }
    uint64_t selection{},deposit_selection{},delivery{},sequence{},smoke_actor{},smoke_stop_sequence{};
    float start_x{},start_z{};uint32_t attempt{};bool moved=false,smoke_founded=false,notice=false,smoke_stop_event=false,smoke_stopped=false,smoke_converged=false;
    bool smoke_select_event{},smoke_move_event{},smoke_target_event{};
    uint32_t smoke_motion_samples{},smoke_intermediate_samples{},smoke_wearables{},smoke_cosmetics{};bool smoke_walk_pose{};
    r::CommandInput commands{};auto &placement=commands.placement;auto &haul=commands.haul;auto &production=commands.production;auto &latest_order=commands.latest_order;
    const auto start=SDL_GetTicks();
    // Work diagnostic observes real multi-second harvesting, walking and
    // physical unload. Its generous test-only deadline never changes pacing.
    constexpr uint64_t work_smoke_timeout_ms=90000;
    // Only the movement smoke may need a longer wall-clock budget on software
    // OpenGL; all movement/Stop/portrait assertions and RPC deadlines remain.
    constexpr uint64_t movement_smoke_timeout_ms=45000;
    const uint64_t deadline=start+(options.work_smoke?work_smoke_timeout_ms:movement_smoke?movement_smoke_timeout_ms:15000);
    uint64_t previous_ns=SDL_GetTicksNS();bool stalled=false;char title[320]{},status_text[320]{};
    auto notify=[&](const char *message){snprintf(status_text,sizeof(status_text),"%s",message);};
    while(ok&&running){
        const auto frame=SDL_GetTicksNS();const auto now=SDL_GetTicks();
        uint64_t network_now{};
        if(!s::remote_service_clock(&network_now)||!s::remote_service_begin_frame(client)){ok=false;break;}
        // No socket polling or wait for replies on the graphics thread.
        // The acquired publication stays immutable until the next frame.
        const auto *p=s::remote_projection(client);
        if(!p){
            if(now>=deadline){ok=false;break;}
            SDL_Delay(1);continue;
        }
        const bool changed=view.ordinal!=p->ordinal;
        if(!view.ordinal){
            if(!r::placement_bind(&placement,assets.client,s::remote_player(client))){ok=false;break;}
            uint32_t movers=0,buildings=0;
            for(uint32_t i=0;i<p->count;++i){movers+=p->current[i].movable;buildings+=p->current[i].building;}
            printf("REMOTE_READY seat=%s signature=%llu tick=%llu entities=%u actors=%u buildings=%u deposits=%u fog=%ux%u\n",s::remote_player(client),(unsigned long long)p->content_signature,(unsigned long long)p->tick,p->count,movers,buildings,p->deposit_count,p->fog.columns,p->fog.rows);
            fflush(stdout);
            snprintf(title,sizeof(title),"Veinbash | %s",s::remote_player(client));SDL_SetWindowTitle(assets.window.handle,title);
            notify("Select units; right click for contextual orders");

        }
        if(!r::view_sync(view,*p)){ok=false;break;}
        if(selection&&changed&&!notice&&placement.mode==r::PlacementMode::none&&!r::placement_pending(placement)){
            const auto *selected=s::projection_find(*p,selection);
            if(!selected||!selected->owned){selection=0;commands.mode=v::HUD_ACTION_COUNT;snprintf(title,sizeof(title),"Veinbash Remote diagnostic - %s | left select, right move",s::remote_player(client));notify(title);}
            else if(selected->building&&selected->has_stock){
                snprintf(title,sizeof(title),"Veinbash Remote diagnostic - %s | stock %llu units / %u stacks (tick %llu)",s::remote_player(client),(unsigned long long)selected->stock.units,selected->stock.stacks,(unsigned long long)p->tick);
                notify(title);
            }
        }
        if(const auto *status=r::placement_poll(placement,client)){notice=true;notify(status);}
        if(r::haul_poll(haul,client)){
            if(const auto *key=r::haul_resource(haul)){
                snprintf(title,sizeof(title),"Source %s: %llu units (tick %llu) | worker, Ctrl+right delivery",key,
                         (unsigned long long)haul.quantity,(unsigned long long)haul.tick);
                notice=true;notify(title);
            }else if(haul.state==r::HaulState::empty||haul.state==r::HaulState::denied){
                notice=true;notify(haul.state==r::HaulState::empty?"Source has no sampled stock":"Authority stock query denied");
            }
        }
        if(latest_order){
            const auto state=s::remote_order_result(client,latest_order).state;
            if(state==s::RemoteOrderState::rejected||state==s::RemoteOrderState::reconciled){
                notify(state==s::RemoteOrderState::rejected?"Order rejected by authority":"Order accepted by authority (not task completion)");
                latest_order=0;notice=true;
            }
        }
        if(selection){const auto *selected=s::projection_find(*p,selection);if(!selected||!selected->owned){selection=0;commands.mode=v::HUD_ACTION_COUNT;}}
        if(deposit_selection&&!s::projection_find_deposit(*p,deposit_selection))deposit_selection=0;
        auto activate=[&](v::HudAction action){
            const bool accepted=r::command_action(commands,*v::client_economy(assets.client),*p,client,selection,action,title,sizeof(title));
            notify(title);notice=true;
            if(accepted&&movement_smoke&&action==v::HUD_STOP&&smoke_stop_event)smoke_stop_sequence=latest_order;
        };
        SDL_Event event{};
        while(SDL_PollEvent(&event)){
            if(event.type==SDL_EVENT_QUIT)running=false;
            v::HudAction clicked{};bool consumed{};
            if(!r::hud_pointer(view.hud,event,selection,&clicked,&consumed)){ok=false;break;}
            if(clicked!=v::HUD_ACTION_COUNT){activate(clicked);continue;}
            if(consumed){
                if(event.type==SDL_EVENT_MOUSE_BUTTON_DOWN&&event.button.button==SDL_BUTTON_LEFT){
                    const auto *c=v::client_content(assets.client);const auto map=v::hud_map_fit(view.hud.layout.map,c->map_width,c->map_depth);
                    if(v::hud_contains(map,event.button.x,event.button.y)){
                        view.x=((event.button.x-map.x)/map.width-.5f)*c->map_width;
                        view.z=((event.button.y-map.y)/map.height-.5f)*c->map_depth;
                    }
                }
                continue; // panel gestures never issue world orders
            }
            if(event.type==SDL_EVENT_KEY_DOWN&&!event.key.repeat){
                if(event.key.scancode==SDL_SCANCODE_ESCAPE){
                    if(placement.mode!=r::PlacementMode::none||commands.mode!=v::HUD_ACTION_COUNT){
                        placement.mode=r::PlacementMode::none;commands.mode=v::HUD_ACTION_COUNT;notify("Command canceled");notice=true;
                    }else running=false;
                    continue;
                }
                const auto action=r::keyboard_action(*cfg,event.key.scancode);
                if(action!=v::HUD_ACTION_COUNT)activate(action);
            }
            if(event.type==SDL_EVENT_MOUSE_BUTTON_DOWN){
                const bool left=event.button.button==SDL_BUTTON_LEFT,right=event.button.button==SDL_BUTTON_RIGHT;
                if(placement.mode!=r::PlacementMode::none){
                    if(right){placement.mode=r::PlacementMode::none;notice=true;notify("Placement canceled");}
                    else if(left){
                        float x{},z{};
                        if(!r::view_ground(view,event.button.x,event.button.y,&x,&z)||!r::placement_queue(placement,client,x,z))
                            notify("Placement not queued; select ground");
                    }
                    continue;
                }
                if(left&&commands.mode==v::HUD_ACTION_COUNT){
                    notice=false;selection=r::view_pick(view,*p,event.button.x,event.button.y);
                    deposit_selection=selection?0:r::view_pick_deposit(view,*p,event.button.x,event.button.y);
                    const auto *selected=s::projection_find(*p,selection);
                    if(selected&&selected->building&&selected->has_stock){
                        if(selected->finished){delivery=selected->id;if(r::haul_select(haul,*v::client_content(assets.client),*p,selected->id,(SDL_GetModState()&SDL_KMOD_CTRL)!=0))notice=true;}
                        notify("Selected building | Ctrl+click cycles actual source stock");
                    }else if(selection&&r::haul_resource(haul))notify("Selected worker | Haul button or Ctrl+right click");
                    else if(deposit_selection)notify("Visible finite resource selected");
                    else notify(selection?"Selected unit | click a command or right click":"Select a unit or building");
                    continue;
                }
                if(selection&&(right||(left&&commands.mode!=v::HUD_ACTION_COUNT))){
                    const auto modifiers=SDL_GetModState();r::ContextOrderPick pick{};
                    pick.haul=(modifiers&SDL_KMOD_CTRL)!=0;pick.append=(modifiers&SDL_KMOD_SHIFT)!=0;
                    pick.own=r::view_pick(view,*p,event.button.x,event.button.y);
                    if(!pick.haul){pick.hostile=r::view_pick(view,*p,event.button.x,event.button.y,true);pick.deposit=r::view_pick_deposit(view,*p,event.button.x,event.button.y);}
                    pick.ground=r::view_ground(view,event.button.x,event.button.y,&pick.x,&pick.z);
                    const bool queued=r::command_target(commands,*p,client,selection,&delivery,pick,title,sizeof(title));
                    notify(title);notice=true;
                    if(queued&&movement_smoke&&smoke_target_event&&!smoke_stop_event){sequence=latest_order;smoke_target_event=false;}
                    else if(movement_smoke&&smoke_target_event&&!queued){smoke_target_event=false;commands.mode=v::HUD_ACTION_COUNT;smoke_move_event=false;}
                }
            }
            if(event.type==SDL_EVENT_MOUSE_WHEEL)view.height=fmaxf(cfg->min_height,fminf(cfg->max_height,view.height-event.wheel.y*cfg->zoom_step));
        }
        const float delta=float(double(frame-previous_ns)*1e-9);previous_ns=frame;
        const auto *keys=SDL_GetKeyboardState(nullptr);const auto *content=v::client_content(assets.client);
        view.x+=float(keys[SDL_SCANCODE_RIGHT]-keys[SDL_SCANCODE_LEFT])*cfg->camera_speed*delta;
        view.z+=float(keys[SDL_SCANCODE_DOWN]-keys[SDL_SCANCODE_UP])*cfg->camera_speed*delta;
        const float half_x=content->map_width*.5f,half_z=content->map_depth*.5f;
        view.x=fmaxf(-half_x,fminf(nextafterf(half_x,-INFINITY),view.x));view.z=fmaxf(-half_z,fminf(nextafterf(half_z,-INFINITY),view.z));
        if((movement_smoke||options.work_smoke)&&!smoke_founded){
            if(const auto *hq=r::placement_headquarters(placement,*p)){
                if(placement.reported==s::RemoteOrderState::reconciled)
                    printf("REMOTE_PLACED seat=%s building=%llu tick=%llu ordinal=%llu\n",s::remote_player(client),(unsigned long long)hq->id,(unsigned long long)p->tick,(unsigned long long)p->ordinal);
                smoke_founded=true;
            }else if(placement.reported==s::RemoteOrderState::rejected||placement.reported==s::RemoteOrderState::abandoned||now>=deadline){ok=false;break;}
            else if(!r::placement_pending(placement)){
                if(!r::placement_begin(placement,r::PlacementMode::headquarters)||!r::placement_queue(placement,client,placement.start->x,placement.start->z)){ok=false;break;}
                if(options.service_stall_smoke&&!stalled){
                    const auto before=s::remote_service_stats(client);
                    const auto begun=SDL_GetTicks();
                    SDL_Delay(uint32_t(s::call_timeout_ms+1000)); // test-only graphics-thread pause
                    const auto after=s::remote_service_stats(client);
                    stalled=after.polls>before.polls&&SDL_GetTicks()-begun>s::call_timeout_ms;
                    printf("REMOTE_STALL elapsed_ms=%llu network_polls=%llu pinned_ordinal=%llu PASS=%u\n",
                        (unsigned long long)(SDL_GetTicks()-begun),(unsigned long long)(after.polls-before.polls),
                        (unsigned long long)p->ordinal,unsigned(stalled));
                    if(!stalled){ok=false;break;}
                }
            }
        }
        if(options.work_smoke&&smoke_founded){
            if(now>=deadline||!r::work_probe_tick(work_probe,view,client,*p,placement,&selection)){ok=false;break;}
        }
        if(movement_smoke&&smoke_founded){
            if(!smoke_actor){
                for(uint32_t i=0;i<p->count;++i)if(p->current[i].owned&&p->current[i].movable){
                    smoke_actor=p->current[i].id;start_x=p->current[i].transform.translation.x;start_z=p->current[i].transform.translation.z;break;
                }
            }
            if(!smoke_actor){ok=false;break;}
            const auto *row=s::projection_find(*p,smoke_actor);
            if(!row||!row->owned){ok=false;break;}
            const auto status=s::remote_order_result(client,sequence).state;
            const float dx=row->transform.translation.x-start_x,dz=row->transform.translation.z-start_z;
            moved=status==s::RemoteOrderState::reconciled&&dx*dx+dz*dz>.04f;
            auto click_at=[&](float x,float y){
                SDL_Event down{};down.type=SDL_EVENT_MOUSE_BUTTON_DOWN;down.button.button=SDL_BUTTON_LEFT;down.button.x=x;down.button.y=y;
                SDL_Event up=down;up.type=SDL_EVENT_MOUSE_BUTTON_UP;return SDL_PushEvent(&down)&&SDL_PushEvent(&up);
            };
            if(view.hud.presented&&selection!=smoke_actor&&!smoke_select_event){
                const auto *rendered=r::view_presented_pose(view,*p,uint32_t(row-p->current));r::r3::ScreenPoint3D hit{};
                if(!rendered){ok=false;break;}const auto &pos=rendered->translation;
                if(!r::r3::project3d(&hit,view.vp,{pos.x,pos.y,pos.z},float(view.w),float(view.h))||
                   r::view_pick(view,*p,hit.x,hit.y)!=smoke_actor||!click_at(hit.x,hit.y)){ok=false;break;}
                smoke_select_event=true;
            }
            if(selection==smoke_actor&&view.hud.presented&&view.hud.presented_selection==smoke_actor&&(!sequence||status==s::RemoteOrderState::rejected)){
                if(status==s::RemoteOrderState::rejected){sequence=0;smoke_move_event=false;smoke_target_event=false;}
                if(commands.mode!=v::HUD_MOVE&&!smoke_move_event){
                    const auto &move=cfg->actions[v::HUD_MOVE];const auto scancode=SDL_GetScancodeFromName(move.hint);
                    SDL_Event key{};key.type=SDL_EVENT_KEY_DOWN;key.key.scancode=scancode;
                    if(!move.present||!move.keyboard||scancode==SDL_SCANCODE_UNKNOWN||!SDL_PushEvent(&key)){ok=false;break;}
                    smoke_move_event=true;
                }else if(commands.mode==v::HUD_MOVE&&!smoke_target_event){
                    constexpr float directions[][2]={{2,0},{-2,0},{0,2},{0,-2},{2,2},{-2,-2}};
                    bool queued=false;
                    while(attempt<sizeof(directions)/sizeof(*directions)&&!queued){
                        const auto &d=directions[attempt++];const float x=start_x+d[0],z=start_z+d[1];float y{};r::r3::ScreenPoint3D hit{};
                        if(!v::terrain_sample(content->terrain,x,z,&y)||!r::r3::project3d(&hit,view.vp,{x,y,z},float(view.w),float(view.h))||
                           v::hud_contains(view.hud.layout.top,hit.x,hit.y)||hit.y>=view.hud.layout.map_frame.y)continue;
                        queued=click_at(hit.x,hit.y);
                    }
                    if(!queued){ok=false;break;}smoke_target_event=true;
                }
            }
            if(moved&&!smoke_stop_event&&selection==smoke_actor&&view.hud.presented&&view.hud.presented_selection==smoke_actor){
                const auto box=view.hud.layout.command_cells[v::HUD_STOP];
                if(box.width<=0||!click_at(box.x+box.width*.5f,box.y+box.height*.5f)){ok=false;break;}
                smoke_stop_event=true;
            }
            if(smoke_stop_sequence){
                const auto stopped=s::remote_order_result(client,smoke_stop_sequence).state;
                if(stopped==s::RemoteOrderState::rejected||stopped==s::RemoteOrderState::abandoned||selection!=smoke_actor){ok=false;break;}
                smoke_stopped=stopped==s::RemoteOrderState::reconciled;
            }
            if(now>=deadline&&(!moved||!smoke_stopped||!smoke_converged)){ok=false;break;}
        }
        const auto flags=SDL_GetWindowFlags(assets.window.handle);
        if(!(flags&SDL_WINDOW_MINIMIZED)||options.smoke){
            const r::HudModel model{selection,deposit_selection,&placement,&haul,&production,commands.mode,status_text};
            if(!s::remote_service_clock(&network_now)||!r::view_draw(view,client,network_now,double(now-start)*.001,selection,deposit_selection,movement_smoke)||!r::view_portrait(view,*p,selection,frame,double(now-start)*.001)||!r::hud_draw(view.hud,view,client,model)){ok=false;break;}
            if(movement_smoke&&smoke_actor){
                const auto *actual=s::projection_find(*p,smoke_actor);
                const auto *rendered=actual?r::view_presented_pose(view,*p,uint32_t(actual-p->current)):nullptr;
                if(!rendered){ok=false;break;}
                const auto &a=actual->transform.translation,&b=rendered->translation;
                const bool exact=a.x==b.x&&a.y==b.y&&a.z==b.z;
                v::ActorVisualStats visual{};
                if(!r::view_visual_stats(view,*p,smoke_actor,&visual)){ok=false;break;}
                if(visual.wearables>smoke_wearables)smoke_wearables=visual.wearables;
                if(visual.cosmetics>smoke_cosmetics)smoke_cosmetics=visual.cosmetics;
                smoke_walk_pose|=visual.walking;
                if(selection==smoke_actor&&!r::portrait_probe_sample(portrait_probe,view,*p,selection)){ok=false;break;}
                ++smoke_motion_samples;if(!exact)++smoke_intermediate_samples;
                smoke_converged=smoke_stopped&&exact;
                if(smoke_converged&&!portrait_complete){
                    bool resized{};
                    if(!r::portrait_probe_resize(portrait_probe,view,&resized)){ok=false;break;}
                    if(resized){
                        if(!r::portrait_probe_selection(portrait_probe,view,*p,selection,frame,double(now-start)*.001)){ok=false;break;}
                        portrait_complete=true;
                    }else if(now>=deadline){ok=false;break;}
                }
            }
            if(options.work_smoke){
                if(!r::work_probe_observe(work_probe,view,client,*p,options.capture)){ok=false;break;}
                captured=work_probe.cargo;
            }else if(options.environment_smoke){
                // Capture actual authority-driven day/night with the existing
                // rain shader, never a local clock or synthetic weather state.
                const auto &weather=p->environment;
                const bool day=!captured&&weather.night<=.1f,night=!captured_night&&weather.night>=.9f;
                if((day||night)&&weather.rain>0&&view.rain_fx.submitted){
                    const char *path=day?options.capture:night_path;
                    if(!r::view_capture(view,path)){ok=false;break;}
                    if(day)captured=true;else captured_night=true;
                    printf("REMOTE_ENVIRONMENT_CAPTURE mode=%s tick=%llu phase=%.4f night=%.3f rain=%.3f submitted=%u\n",
                        day?"day":"night",(unsigned long long)p->tick,weather.phase,weather.night,weather.rain,view.rain_fx.submitted);
                }
            }else if(options.capture&&!captured&&(!options.smoke||(moved&&smoke_stopped&&smoke_converged&&portrait_complete))){
                captured=r::view_capture(view,options.capture);if(!captured){ok=false;break;}
            }
            if(!veingine::platform::window_present(assets.window,&assets.error)){ok=false;break;}
        }
        if(options.work_smoke&&work_probe.complete)break;
        if(options.environment_smoke){
            if(captured&&captured_night)break;
            if(now>=deadline){ok=false;break;}
        }
        if(movement_smoke&&moved&&smoke_stopped&&smoke_converged&&portrait_complete){
            printf("REMOTE_MOTION seat=%s samples=%u intermediate=%u exact_stop=1\n",s::remote_player(client),smoke_motion_samples,smoke_intermediate_samples);
            printf("REMOTE_VISUAL seat=%s wearables=%u cosmetics=%u walk=%u\n",s::remote_player(client),smoke_wearables,smoke_cosmetics,unsigned(smoke_walk_pose));
            printf("REMOTE_PORTRAIT seat=%s samples=%u changed=%u pose_changes=%u submitted=%u resized=%d,%d selection=%u\n",
                s::remote_player(client),portrait_probe.samples,portrait_probe.changes,portrait_probe.pose_changes,portrait_probe.submitted,
                view.w,view.h,unsigned(portrait_probe.selection_lifecycle));
            if(!smoke_intermediate_samples||!smoke_wearables||!smoke_walk_pose||!portrait_probe.pose_changes||portrait_probe.submitted<2){ok=false;break;}
            printf("REMOTE_HUD seat=%s keyboard_move=1 ecs_click_stop=1 selected=%llu actions=%u\n",s::remote_player(client),(unsigned long long)selection,unsigned(view.hud.mask));
            printf("REMOTE_STOPPED seat=%s actor=%llu sequence=%llu tick=%llu\n",s::remote_player(client),(unsigned long long)smoke_actor,(unsigned long long)smoke_stop_sequence,(unsigned long long)p->tick);
            printf("REMOTE_MOVED seat=%s actor=%llu tick=%llu ordinal=%llu submitted=%u drawcalls=%u\n",
                s::remote_player(client),(unsigned long long)smoke_actor,(unsigned long long)p->tick,(unsigned long long)p->ordinal,
                r::r3::render_stats(view.render).submitted,r::r3::render_stats(view.render).draw_calls);
            break;
        }
        const bool foreground=options.smoke||flags&SDL_WINDOW_INPUT_FOCUS;
        const uint32_t configured=foreground?cfg->frame_hz:cfg->background_frame_hz;
        const uint32_t requested=foreground?options.foreground:options.background;
        const uint32_t hz=requested&&requested<configured?requested:configured;
        const uint64_t period=(UINT64_C(1000000000)+hz-1)/hz,elapsed=SDL_GetTicksNS()-frame;
        if(elapsed<period)SDL_DelayNS(period-elapsed);
    }
    if(options.smoke){const auto stats=s::remote_service_stats(client);
        printf("REMOTE_POLL_SERVICE polls=%llu frames=%llu bytes=%llu reserved=%zu max_gap_ms=%llu\n",
            (unsigned long long)stats.polls,(unsigned long long)stats.frames,(unsigned long long)stats.copied_bytes,
            stats.reserved_bytes,(unsigned long long)stats.max_poll_gap_ms);
    }
    if(!ok){
        if(movement_smoke)fprintf(stderr,"Movement smoke elapsed_ms=%llu founded=%u moved=%u stopped=%u converged=%u portrait=%u samples=%u intermediate=%u\n",
            (unsigned long long)(SDL_GetTicks()-start),unsigned(smoke_founded),unsigned(moved),unsigned(smoke_stopped),unsigned(smoke_converged),unsigned(portrait_complete),smoke_motion_samples,smoke_intermediate_samples);
        if(s::remote_failure(client)==s::RemoteFailure::certificate_verification)fprintf(stderr,"TLS server certificate verification failed\n");
        if(s::remote_failure(client)==s::RemoteFailure::admission_denied)fprintf(stderr,"Seat authentication denied\n");
        fprintf(stderr,"Remote fault state=%u reason=%u GL=%s window=%s\n",unsigned(s::remote_state(client)),unsigned(s::remote_failure(client)),view.error.message,assets.error.message);
        const auto detail=s::remote_fault_detail(client);
        fprintf(stderr,"Remote transport detail stage=%u event=%u rpc_status=%u session=%u net=%u event_call=%llu last_call=%llu age_ms=%llu poll_gap_ms=%llu\n",
            unsigned(detail.stage),unsigned(detail.event),unsigned(detail.status),unsigned(detail.session),unsigned(detail.network),
            (unsigned long long)detail.event_call,(unsigned long long)detail.last_call,(unsigned long long)detail.call_age_ms,(unsigned long long)detail.poll_gap_ms);
    }
    const bool work_complete=work_probe.complete;r::work_probe_close(&work_probe);
    r::portrait_probe_close(&portrait_probe);s::remote_service_close(client);
    return ok&&(!options.service_stall_smoke||stalled||smoke_founded)&&(!movement_smoke||(moved&&smoke_stopped&&smoke_converged&&smoke_intermediate_samples&&portrait_complete))&&(!options.capture||captured)&&(!options.environment_smoke||captured_night)&&(!options.work_smoke||work_complete);
}
}
bool r::launch(const Options &options){
    if(!connection_options_valid(options))return false;
    auto *tls=options.tls_trust?s::local_tls_client_context(options.tls_trust,options.tls_name):nullptr;
    if(options.tls_trust&&!tls){fprintf(stderr,"TLS unavailable or trust/name rejected; plaintext fallback disabled\n");return false;}
    const veingine::net::NetSecurity security{tls?veingine::net::NetSecurityMode::tls:veingine::net::NetSecurityMode::plaintext,tls};
    Assets assets{};View view{};
    const bool ready=assets_open(&assets,options)&&view_open(&view,&assets);
    if(!ready)fprintf(stderr,"Remote view asset initialization failed: %s %s\n",view.error.message,assets.error.message);
    bool ok=ready&&run(assets,view,options,security);
    veingine::net::net_tls_context_release(tls);
    const auto portrait_texture=view.portrait.head.display.color,portrait_framebuffer=view.portrait.head.display.framebuffer;
    view_close(&view);
    if(ready&&options.smoke){
        const bool released=portrait_probe_released(portrait_texture,portrait_framebuffer);
        printf("REMOTE_PORTRAIT_RELEASED %u\n",unsigned(released));ok=ok&&released;
    }
    assets_close(&assets);return ok;
}
