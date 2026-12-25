#include "simulation/economy/logistics_detail.hpp"
#include "veingine/ecs/query.hpp"
#include "simulation/world/world_identity.hpp"
#include "veingine/algorithm/heap_sort.hpp"

namespace veingine::examples::veinbash {
using namespace logistics_detail;
namespace {
bool recipe_inputs(const Logistics *l, ecs::EcsEntity building, const EconomyRecipe &r) {
    for (uint32_t i = 0; i < r.input_count; ++i) {
        uint64_t q{};
        if (!inventory_quantity(l->stock, building, r.inputs[i].resource, &q) || q < r.inputs[i].quantity)
            return false;
    }
    return true;
}
const EconomyRecipe *running_recipe(Logistics *l,ecs::EcsEntity e,RecipeTask &t){
    BuildingView b_data{};const auto *b=building_owned(l,e,t.owner,&b_data);
    if(!b||t.recipe>=l->defs->recipe_count||l->defs->recipes[t.recipe].building!=b->definition){
        t.phase=RECIPE_PAUSED;t.status=LOGISTICS_STALE;t.elapsed_ns=0;return nullptr;
    }
    if(!b->finished){t.phase=RECIPE_PAUSED;t.status=LOGISTICS_BLOCKED;t.elapsed_ns=0;return nullptr;}
    const auto &r=l->defs->recipes[t.recipe];
    if(!recipe_inputs(l,e,r)){t.phase=RECIPE_PAUSED;t.status=LOGISTICS_INSUFFICIENT;t.elapsed_ns=0;return nullptr;}
    return &r;
}
bool complete_recipe(Logistics *l,ecs::EcsEntity e,ecs::EcsEntity owner,uint32_t recipe,const EconomyRecipe &r){
    const auto completed=status(inventory_convert(l->stock,owner,e,r.inputs,r.input_count,r.outputs,r.output_count));
    // Structural outputs may relocate ECS columns. Reacquire the task after
    // publication rather than retaining a pointer into the query batch.
    auto *t=mut<RecipeTask>(l,e,l->recipe);
    if(!t||t->owner!=owner||t->recipe!=recipe||t->phase!=RECIPE_RUNNING||t->elapsed_ns!=r.duration_ns)return false;
    t->status=completed;t->phase=completed==LOGISTICS_OK?RECIPE_COMPLETE:RECIPE_PAUSED;return true;
}
bool tick_recipe(Logistics *l,ecs::EcsEntity e,RecipeTask &t,uint64_t dt,uint32_t &count){
    if(t.phase!=RECIPE_RUNNING)return true;
    const auto *r=running_recipe(l,e,t);if(!r)return true;
    t.elapsed_ns=min(elapsed(t.elapsed_ns,dt),r->duration_ns);
    if(t.elapsed_ns!=r->duration_ns)return true;
    uint32_t unique{};if(!economy_recipe_unique_outputs(*l->world->content,*r,&unique))return false;
    if(!unique)return complete_recipe(l,e,t.owner,t.recipe,*r);
    const auto stable=world_identity(*l->world,e);
    if(!stable||count>=l->recipe_capacity)return false;
    l->recipe_completions[count++]={e,t.owner,stable,t.recipe};return true;
}
} // namespace
LogisticsStatus logistics_recipe_start_status(const Logistics *l,ecs::EcsEntity owner,ecs::EcsEntity e,uint32_t recipe){
    if (!l || !l->sealed || recipe >= l->defs->recipe_count)
        return LOGISTICS_INVALID;
    BuildingView b_data{};const auto *b=building_owned(l, e, owner,&b_data);
    if (!b)
        return LOGISTICS_OWNER;
    if (!b->finished)
        return LOGISTICS_BLOCKED;
    const auto &r = l->defs->recipes[recipe];
    if (r.building != b->definition || !r.duration_ns)
        return LOGISTICS_INVALID;
    if (!recipe_inputs(l, e, r))
        return LOGISTICS_INSUFFICIENT;
    const auto *old=get<RecipeTask>(l,e,l->recipe);
    return old&&old->phase==RECIPE_RUNNING?LOGISTICS_INVALID:LOGISTICS_OK;
}
LogisticsStatus logistics_recipe_start(Logistics *l,ecs::EcsEntity owner,ecs::EcsEntity e,uint32_t recipe){
    const auto checked=logistics_recipe_start_status(l,owner,e,recipe);if(checked!=LOGISTICS_OK)return checked;
    auto *old=mut<RecipeTask>(l,e,l->recipe);
    RecipeTask next{owner, recipe, 0, RECIPE_RUNNING, LOGISTICS_OK};
    if (old)
        *old = next;
    else if (ecs::ecs_add(l->world->ecs, e, l->recipe, &next) != ecs::ECS_OK)
        return LOGISTICS_LIMIT;
    return LOGISTICS_OK;
}
LogisticsStatus logistics_recipe_cancel(Logistics *l, ecs::EcsEntity owner, ecs::EcsEntity e) {
    if (!l)
        return LOGISTICS_INVALID;
    if (!building_owned(l, e, owner))
        return LOGISTICS_OWNER;
    if (!ecs::ecs_has(l->world->ecs, e, l->recipe))
        return LOGISTICS_OK;
    return ecs::ecs_remove(l->world->ecs, e, l->recipe) == ecs::ECS_OK ? LOGISTICS_OK : LOGISTICS_INVALID;
}
bool logistics_recipe_task(const Logistics *l, ecs::EcsEntity e, RecipeTask *out) {
    if (!l || !out)
        return false;
    const auto *t = get<RecipeTask>(l, e, l->recipe);
    if (!t)
        return false;
    *out = *t;
    return true;
}
namespace logistics_detail {
bool tick_recipes(Logistics *l,uint64_t dt){
    ecs::EcsQuery q{};ecs::EcsBatch batch{};ecs::EcsStatus s{};uint32_t count=0;
    if (ecs::ecs_query_begin(l->world->ecs, {&l->recipe, 1}, {}, &q) != ecs::ECS_OK)
        return false;
    while ((s = ecs::ecs_query_next(&q, &batch)) == ecs::ECS_OK) {
        size_t stride{};
        auto *rows = static_cast<RecipeTask *>(ecs::ecs_batch_column(&batch, l->recipe, &stride));
        if (!rows || stride != sizeof(RecipeTask))
            return false;
        for(uint32_t i=0;i<batch.count;++i)if(!tick_recipe(l,batch.entities[i],rows[i],dt,count))return false;
    }
    if(s!=ecs::ECS_END)return false;
    // Keep legacy nonstructural commodity conversions in their original
    // order. Physical due batches contend for shared instance/entity budget
    // in stable building order, outside the structural ECS query.
    if(count)algorithm::heap_sort(l->recipe_completions,count,[](const auto &a,const auto &b){return a.stable_key<b.stable_key;});
    for(uint32_t i=0;i<count;++i){
        const auto &due=l->recipe_completions[i];
        auto *t=mut<RecipeTask>(l,due.building,l->recipe);
        if(!t||t->owner!=due.owner||t->recipe!=due.recipe||t->phase!=RECIPE_RUNNING||
           world_identity(*l->world,due.building)!=due.stable_key)return false;
        const auto *r=running_recipe(l,due.building,*t);if(!r)continue;
        if(t->elapsed_ns!=r->duration_ns||!complete_recipe(l,due.building,due.owner,due.recipe,*r))return false;
    }
    return true;
}
} // namespace logistics_detail
} // namespace veingine::examples::veinbash
