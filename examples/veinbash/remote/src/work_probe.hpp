#pragma once
#include "view.hpp"
#include "placement_input.hpp"
namespace veingine::examples::veinbash::remote {
// Actual remote diagnostic only: resolve immutable authored terms, send one
// real typed gather order, observe the authoritative phase and real meshes.
struct WorkProbe {
    EconomyDefinitions economy{};
    uint64_t actor{},source{},home{},sequence{},initial_stock{},initial_remaining{},last_progress{};
    uint32_t resource{inventory_no_item},tool{inventory_no_tool};
    bool stock_requested{},issued{},extract{},cargo{},drop{},unloaded{},final_requested{},complete{};
    bool mobility{},zero_verified{};uint64_t zero_actor{};float initial_speed{},loaded_speed{},unloaded_speed{};
};
bool work_probe_open(WorkProbe *,const ClientAssets &);
void work_probe_close(WorkProbe *);
bool work_probe_tick(WorkProbe &,View &,server::RemoteService *,const server::Projection &,const PlacementInput &,uint64_t *selection);
bool work_probe_observe(WorkProbe &,View &,server::RemoteService *,const server::Projection &,const char *capture);
}
