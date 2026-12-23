#include "simulation/economy/logistics_detail.hpp"
#include "veingine/ecs/query.hpp"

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
void tick_recipe(Logistics *l, ecs::EcsEntity e, RecipeTask &t, uint64_t dt) {
    if (t.phase != RECIPE_RUNNING)
        return;
    BuildingView b_data{};const auto *b=building_owned(l, e, t.owner,&b_data);
    if (!b || t.recipe >= l->defs->recipe_count || l->defs->recipes[t.recipe].building != b->definition) {
        t.phase = RECIPE_PAUSED;
        t.status = LOGISTICS_STALE;
        t.elapsed_ns = 0;
        return;
    }
    if (!b->finished) {
        t.phase = RECIPE_PAUSED;
        t.status = LOGISTICS_BLOCKED;
        t.elapsed_ns = 0;
        return;
    }
    const auto &r = l->defs->recipes[t.recipe];
    if (!recipe_inputs(l, e, r)) {
        t.phase = RECIPE_PAUSED;
        t.status = LOGISTICS_INSUFFICIENT;
        t.elapsed_ns = 0;
        return;
    }
    t.elapsed_ns = min(elapsed(t.elapsed_ns, dt), r.duration_ns);
    if (t.elapsed_ns == r.duration_ns) {
        t.status = status(
            inventory_convert(l->stock, t.owner, e, r.inputs, r.input_count, r.outputs, r.output_count));
        t.phase = t.status == LOGISTICS_OK ? RECIPE_COMPLETE : RECIPE_PAUSED;
    }
}
} // namespace
LogisticsStatus logistics_recipe_start(Logistics *l, ecs::EcsEntity owner, ecs::EcsEntity e,
                                       uint32_t recipe) {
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
    auto *old = mut<RecipeTask>(l, e, l->recipe);
    if (old && old->phase == RECIPE_RUNNING)
        return LOGISTICS_INVALID;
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
    ecs::EcsQuery q{};ecs::EcsBatch batch{};ecs::EcsStatus s{};
    if (ecs::ecs_query_begin(l->world->ecs, {&l->recipe, 1}, {}, &q) != ecs::ECS_OK)
        return false;
    while ((s = ecs::ecs_query_next(&q, &batch)) == ecs::ECS_OK) {
        size_t stride{};
        auto *rows = static_cast<RecipeTask *>(ecs::ecs_batch_column(&batch, l->recipe, &stride));
        if (!rows || stride != sizeof(RecipeTask))
            return false;
        for (uint32_t i = 0; i < batch.count; ++i)
            tick_recipe(l, batch.entities[i], rows[i], dt);
    }
    return s == ecs::ECS_END;
}
} // namespace logistics_detail
} // namespace veingine::examples::veinbash
