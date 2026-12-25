#pragma once
#include "client/app/state.hpp"

namespace veingine::examples::veinbash { struct ClientAudioStats; }

namespace veingine::examples::veinbash::client {
struct RunOptions;
bool smoke_audio_contact_timing(Client &,const ClientAudioStats &);
bool smoke_tick(Client &,uint64_t step_ns);
bool smoke_click_action(Client &,HudAction);
bool smoke_choose_entry(Client &,HudAction,uint32_t index);
void smoke_left_click(Client &,float x,float y);
bool smoke_facility_commands(Client &);
bool smoke_fog(Client &);
bool smoke_command(Client &);
bool smoke_order_fifo(Client &,uint64_t,const char *capture_path);
bool smoke_environment(Client &,uint64_t,const char *prefix);
bool smoke_scarred_equipment(Client &,const char *capture_prefix);
bool smoke_stain_restored(Client &,const char *capture_prefix);
bool smoke_scarred_restored(Client &,const char *capture_prefix);
bool smoke_river(Client &,const char *capture_path);
bool smoke_gather(Client &,uint64_t,const char *cargo_capture);
bool smoke_combat(Client &,uint64_t);
bool smoke_crowd(Client &,uint64_t,const char *cargo_capture);
bool smoke_production(Client &,uint64_t,bool haul_outputs);
bool smoke_training(Client &,uint64_t);
bool smoke_clear_access(Client &,ecs::EcsEntity owner,ecs::EcsEntity worker,ecs::EcsEntity storage,uint64_t step_ns);
bool smoke_clear_traffic(Client &,ecs::EcsEntity owner,ecs::EcsEntity worker,uint64_t step_ns);
bool project_deposit(Client &,uint32_t,r3::ScreenPoint3D *);
bool smoke_frame(Client &,const RunOptions &,uint64_t fixed_ns,uint32_t *frames,bool *finished);
bool smoke_finish(Client &,const RunOptions &);
} // namespace veingine::examples::veinbash::client
