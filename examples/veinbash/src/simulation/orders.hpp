#pragma once
#include "simulation/combat.hpp"
#include "simulation/economy/construction.hpp"

namespace veingine::examples::veinbash {
struct Orders;
enum OrderKind : uint8_t { ORDER_MOVE,ORDER_STORAGE_MOVE,ORDER_GATHER,ORDER_HAUL,ORDER_ATTACK,ORDER_CONSTRUCT,ORDER_STOP };
struct OrderCommand {
    OrderKind kind{};
    ecs::EcsEntity source{},target{};
    ResourceAmount amount{};
    float x{},z{};
};
// Stable local command keys. OrderKind and OrderCommand are temporary native
// adapters for existing callers; neither is a portable wire schema.
const char *order_key(OrderKind);
bool order_kind(const char *key,OrderKind *out);
enum OrderStatus : uint8_t { ORDER_OK,ORDER_INVALID,ORDER_OWNER,ORDER_LIMIT,ORDER_REJECTED,ORDER_INTERRUPTED,ORDER_COMPLETED,ORDER_INTERNAL,ORDER_WAITING };
struct OrderResult { OrderStatus status{}; uint32_t accepted{},rejected{},native_status{}; };
struct OrderView {
    bool active{};
    OrderKind kind{};
    uint32_t pending{};
    OrderStatus last{};
    uint32_t native_status{};
    // Last terminal command is retained even when the next queued command starts.
    bool terminal_valid{};OrderKind terminal_kind{};OrderStatus terminal_status{};uint32_t terminal_native_status{};
};
// Capacity is authored pending orders per actor. Reserve ECS sparse pages
// and queue row storage up front; budget also bounds dispatch grouping scratch.
Orders *orders_create(World *,Actors *,Logistics *,Construction *,Combat *,
                      uint32_t actor_capacity,uint32_t pending_capacity,size_t budget,uint64_t blocked_retry_ns);
void orders_destroy(Orders *);
OrderResult orders_issue(Orders *,ecs::EcsEntity owner,const ecs::EcsEntity *,uint32_t count,
                         OrderCommand,bool append,CombatVisible=nullptr,void *context=nullptr);
// Key replaces the temporary local kind field; there is one native payload.
OrderResult orders_issue_key(Orders *,ecs::EcsEntity owner,const ecs::EcsEntity *,uint32_t count,
                             const char *key,OrderCommand,bool append,CombatVisible=nullptr,void *context=nullptr);
// Read-only acceptance predicate from the same registered handler used by dispatch.
bool orders_can_issue(const Orders *,ecs::EcsEntity owner,ecs::EcsEntity actor,const OrderCommand &,CombatVisible=nullptr,void *context=nullptr);
// Run after authoritative movement/work/combat. The queue only observes
// actual terminal state and dispatches; no duplicate movement or damage.
bool orders_tick(Orders *,uint64_t dt_ns,CombatVisible=nullptr,void *context=nullptr);
bool orders_retire_dead_actor(Orders *,ecs::EcsEntity);
bool orders_view(const Orders *,ecs::EcsEntity,OrderView *);
// Native read-only current command. No queue copy or portable authority.
bool orders_active_command(const Orders *,ecs::EcsEntity,OrderCommand *);
// The current FIFO command owns this exact authoritative logistics task.
bool orders_active_logistics(const Orders *,ecs::EcsEntity actor,ecs::EcsEntity owner);
bool orders_active_construction(const Orders *,ecs::EcsEntity actor,ecs::EcsEntity owner);
} // namespace veingine::examples::veinbash
