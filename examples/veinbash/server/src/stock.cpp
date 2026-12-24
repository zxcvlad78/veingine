#include "stock.hpp"
#include "simulation/world/world_identity.hpp"
#include "simulation/economy/logistics.hpp"
#include <string.h>
namespace veingine::examples::veinbash::server {
namespace {
constexpr schema::Property fields[]{
    {"units","Actual stock units",schema::PropertyType::u64,offsetof(StockSummary,units),0},
    {"mass","Actual stock mass kg",schema::PropertyType::f64,offsetof(StockSummary,mass_kg),0},
    {"stacks","Actual nonempty stacks",schema::PropertyType::u32,offsetof(StockSummary,stacks),0}};
bool valid(const void *opaque){
    const auto &s=*static_cast<const StockSummary *>(opaque);
    return s.mass_kg>=0&&s.units>=s.stacks;
}
constexpr schema::Schema summary{"veinbash.view.stock","Owned stock summary",fields,nullptr,
    {sizeof(StockSummary),alignof(StockSummary),ecs::ECS_ARCHETYPE},3,false,valid};
const InventoryLedger *owned_stock(const MatchRuntime &m,ecs::EcsEntity owner,ecs::EcsEntity entity){
    uint32_t player{};BuildingView building{};
    if(!match_player_index(m,owner,&player)||!world_building_view(m.world,entity,&building)||
       building.owner!=owner||!world_alive(m.world,entity))return nullptr;
    auto *stock=logistics_inventory(m.logistics);
    return inventory_has_container(stock,entity)?stock:nullptr;
}
}
const schema::Schema &stock_summary_schema(){return summary;}
bool stock_summary(const MatchRuntime &m,ecs::EcsEntity owner,ecs::EcsEntity building,StockSummary *out){
    if(!out)return false;
    const auto *stock=owned_stock(m,owner,building);InventoryTotals total{};
    if(!stock||!inventory_totals(stock,building,&total))return false;
    const StockSummary value{total.units,total.mass_kg,total.stacks};
    if(!schema::schema_value_valid(summary,&value))return false;
    *out=value;return true;
}
bool stock_query(const MatchRuntime &m,ecs::EcsEntity owner,uint64_t authority,const StockRequest &request,StockReply *out){
    if(!out||!authority||request.authority_fingerprint!=authority||!request.building||!request.resource[0]||
       !memchr(request.resource,0,sizeof(request.resource)))return false;
    const auto entity=world_resolve_identity(m.world,request.building);
    const auto *stock=owned_stock(m,owner,entity);
    uint32_t resource{};uint64_t quantity{};
    // Resolve only after owner gate, so even resource validity cannot disclose foreign state.
    if(!stock||!content_find_resource(*m.world.content,request.resource,&resource)||
       !inventory_quantity(stock,entity,resource,&quantity))return false;
    *out={m.tick,quantity};return true;
}
}
