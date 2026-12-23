#include "inventory.hpp"
#include "content.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include <math.h>
#include <stdlib.h>

namespace veingine::examples::veinbash {
namespace {
constexpr uint32_t none = UINT32_MAX;
struct Container {
    ecs::EcsEntity owner;
    InventoryCapacity capacity;
    uint32_t head;
};
struct Deposit {
    uint64_t remaining;
    uint32_t resource, required_tool;
};
struct EquippedTool {
    uint32_t resource;
};
struct Stack {
    uint64_t quantity; // zero = free
    ecs::EcsEntity container;
    uint32_t resource, next;
};
struct Change {
    uint64_t before, after;
    uint32_t resource;
};
struct Totals {
    uint64_t units;
    long double mass;
    uint32_t stacks;
};
struct Search {
    uint32_t found, previous;
};
bool same(ecs::EcsEntity a, ecs::EcsEntity b) { return a.index == b.index && a.generation == b.generation; }
InventoryStatus status(ecs::EcsStatus s) {
    switch (s) {
    case ecs::ECS_OK:
        return INVENTORY_OK;
    case ecs::ECS_LIMIT:
    case ecs::ECS_MEMORY:
        return INVENTORY_LIMIT;
    case ecs::ECS_STALE:
    case ecs::ECS_NOT_FOUND:
        return INVENTORY_STALE;
    default:
        return INVENTORY_INVALID;
    }
}
} // namespace
struct InventoryLedger {
    ecs::EcsWorld *world;
    const Content *content;
    ecs::EcsComponent stock, deposit, equipped;
    uint32_t max_stacks, max_terms, free_head, free_count;
    Stack *stacks;
    Change *changes;
    size_t allocated_bytes;
    bool sealed;
};

namespace {
bool resource_valid(const InventoryLedger *l, uint32_t resource) {
    return l && resource < l->content->resource_count;
}
const Container *container(const InventoryLedger *l, ecs::EcsEntity e) {
    if (!l)
        return nullptr;
    return static_cast<const Container *>(ecs::ecs_get_const(l->world, e, l->stock));
}
InventoryStatus authorized(InventoryLedger *l, ecs::EcsEntity entity, ecs::EcsEntity owner, Container **out) {
    if (!l || !owner.generation || !entity.generation)
        return INVENTORY_INVALID;
    if (!ecs::ecs_alive(l->world, owner) || !ecs::ecs_alive(l->world, entity))
        return INVENTORY_STALE;
    auto *c = static_cast<Container *>(ecs::ecs_get(l->world, entity, l->stock));
    if (!c)
        return INVENTORY_INVALID;
    if (!same(c->owner, owner))
        return INVENTORY_OWNER;
    *out = c;
    return INVENTORY_OK;
}
const EquippedTool *equipped(const InventoryLedger *l, ecs::EcsEntity entity) {
    return static_cast<const EquippedTool *>(ecs::ecs_get_const(l->world, entity, l->equipped));
}
bool valid_capacity(InventoryCapacity c) { return c.units && isfinite(c.mass_kg) && c.mass_kg > 0; }
bool add_totals(const InventoryLedger *l, Totals &t, uint32_t resource, uint64_t quantity) {
    if (!quantity || quantity > UINT64_MAX - t.units || !resource_valid(l, resource) ||
        t.stacks == UINT32_MAX)
        return false;
    t.units += quantity;
    // Quantity is exact and authoritative; mass is recomputed from actual
    // stack amounts and authored kg using wider arithmetic, not accumulated
    // into a mutable float balance that can drift over repeated transfers.
    t.mass += static_cast<long double>(quantity) * l->content->resources[resource].unit_mass;
    ++t.stacks;
    return true;
}
bool within(const Container &c, const Totals &t) {
    return t.units <= c.capacity.units && t.mass <= static_cast<long double>(c.capacity.mass_kg);
}
// Validates the actual linked contents and returns sorted insertion location.
// Stack ownership and bounded traversal prevent stale/corrupt indices being used.
bool scan(const InventoryLedger *l, ecs::EcsEntity entity, const Container &c, uint32_t sought, Totals *total,
          Search *search) {
    Totals t{};
    Search result{none, none};
    uint32_t previous = none, at = c.head;
    while (at != none) {
        if (at >= l->max_stacks || t.stacks >= l->max_stacks)
            return false;
        const auto &s = l->stacks[at];
        if (!same(s.container, entity) || (previous != none && l->stacks[previous].resource >= s.resource) ||
            !add_totals(l, t, s.resource, s.quantity))
            return false;
        if (s.resource == sought) {
            result.found = at;
            result.previous = previous;
        } else if (s.resource < sought)
            result.previous = at;
        previous = at;
        at = s.next;
    }
    if (!valid_capacity(c.capacity) || !within(c, t))
        return false;
    if (total)
        *total = t;
    if (search)
        *search = result;
    return true;
}
uint32_t take_stack(InventoryLedger *l, ecs::EcsEntity entity, uint32_t resource, uint64_t quantity,
                    uint32_t next) {
    const uint32_t at = l->free_head;
    l->free_head = l->stacks[at].next;
    --l->free_count;
    l->stacks[at] = {quantity, entity, resource, next};
    return at;
}
void release_stack(InventoryLedger *l, uint32_t at) {
    l->stacks[at] = {0, {}, 0, l->free_head};
    l->free_head = at;
    ++l->free_count;
}
uint32_t &link(InventoryLedger *l, Container &c, uint32_t previous) {
    return previous == none ? c.head : l->stacks[previous].next;
}
InventoryStatus incoming(const InventoryLedger *l, const Container &c, const Totals &total, uint32_t resource,
                         uint64_t quantity, Search s, bool freed_slot) {
    if (!quantity || !resource_valid(l, resource))
        return INVENTORY_INVALID;
    if (quantity > c.capacity.units - total.units)
        return INVENTORY_CAPACITY;
    if (s.found != none && quantity > UINT64_MAX - l->stacks[s.found].quantity)
        return INVENTORY_CAPACITY;
    // Evaluate the final mass in the same canonical resource order used by
    // inventory_totals/scan. Subtracting a rounded running balance could
    // otherwise accept a stock whose subsequent validation would fail.
    Totals final{};
    bool inserted = false;
    for (uint32_t at = c.head; at != none; at = l->stacks[at].next) {
        const auto &stack = l->stacks[at];
        if (!inserted && resource < stack.resource) {
            if (!add_totals(l, final, resource, quantity))
                return INVENTORY_CAPACITY;
            inserted = true;
        }
        const bool same_resource = stack.resource == resource;
        if (!add_totals(l, final, stack.resource, stack.quantity + (same_resource ? quantity : 0)))
            return INVENTORY_CAPACITY;
        inserted |= same_resource;
    }
    if (!inserted && !add_totals(l, final, resource, quantity))
        return INVENTORY_CAPACITY;
    if (!within(c, final))
        return INVENTORY_CAPACITY;
    if (s.found == none && !l->free_count && !freed_slot)
        return INVENTORY_LIMIT;
    return INVENTORY_OK;
}
void add(InventoryLedger *l, ecs::EcsEntity entity, Container &c, Search search, ResourceAmount amount) {
    if (search.found != none) {
        l->stacks[search.found].quantity += amount.quantity;
        return;
    }
    auto &head = link(l, c, search.previous);
    head = take_stack(l, entity, amount.resource, amount.quantity, head);
}
void subtract(InventoryLedger *l, Container &c, Search search, uint64_t quantity) {
    auto &s = l->stacks[search.found];
    if (s.quantity == quantity) {
        link(l, c, search.previous) = s.next;
        release_stack(l, search.found);
    } else
        s.quantity -= quantity;
}
InventoryStatus supply(InventoryLedger *l, ecs::EcsEntity owner, ecs::EcsEntity dst, ResourceAmount amount) {
    Container *c{};
    auto result = authorized(l, dst, owner, &c);
    if (result != INVENTORY_OK)
        return result;
    Totals t{};
    Search search{};
    if (!scan(l, dst, *c, amount.resource, &t, &search))
        return INVENTORY_INVALID;
    result = incoming(l, *c, t, amount.resource, amount.quantity, search, false);
    if (result == INVENTORY_OK)
        add(l, dst, *c, search, amount);
    return result;
}
bool valid_terms(const InventoryLedger *l, const ResourceAmount *terms, uint32_t count) {
    if (count && !terms)
        return false;
    for (uint32_t i = 0; i < count; ++i)
        if (!resource_valid(l, terms[i].resource) || !terms[i].quantity ||
            (i && terms[i - 1].resource >= terms[i].resource))
            return false;
    return true;
}
} // namespace

InventoryLedger *inventory_create(ecs::EcsWorld *world, const Content *content, InventoryConfig config) {
    if (!world || !content || (content->resource_count && !content->resources) || !config.max_stacks ||
        config.max_stacks == none || !config.max_recipe_terms || config.max_bytes < sizeof(InventoryLedger) ||
        size_t(config.max_stacks) > (config.max_bytes - sizeof(InventoryLedger)) / sizeof(Stack))
        return nullptr;
    const size_t pool_bytes = size_t(config.max_stacks) * sizeof(Stack);
    if (size_t(config.max_recipe_terms) >
        (config.max_bytes - sizeof(InventoryLedger) - pool_bytes) / sizeof(Change))
        return nullptr;
    for (uint32_t i = 0; i < content->resource_count; ++i)
        if (!isfinite(content->resources[i].unit_mass) || content->resources[i].unit_mass <= 0)
            return nullptr;
    const size_t bytes =
        sizeof(InventoryLedger) + pool_bytes + size_t(config.max_recipe_terms) * sizeof(Change);
    auto *l = static_cast<InventoryLedger *>(malloc(bytes));
    if (!l)
        return nullptr;
    *l = {};
    l->world = world;
    l->content = content;
    l->max_stacks = l->free_count = config.max_stacks;
    l->max_terms = config.max_recipe_terms;
    l->allocated_bytes = bytes;
    l->stacks = reinterpret_cast<Stack *>(l + 1);
    l->changes = reinterpret_cast<Change *>(l->stacks + config.max_stacks);
    for (uint32_t i = 0; i < config.max_stacks; ++i)
        l->stacks[i] = {0, {}, 0, i + 1 == config.max_stacks ? none : i + 1};
    if (ecs::ecs_register(world, {sizeof(Container), alignof(Container), ecs::ECS_SPARSE}, &l->stock) !=
            ecs::ECS_OK ||
        ecs::ecs_register(world, {sizeof(Deposit), alignof(Deposit), ecs::ECS_SPARSE}, &l->deposit) !=
            ecs::ECS_OK ||
        ecs::ecs_register(world, {sizeof(EquippedTool), alignof(EquippedTool), ecs::ECS_SPARSE},
                          &l->equipped) != ecs::ECS_OK) {
        free(l);
        return nullptr;
    }
    return l;
}
void inventory_destroy(InventoryLedger *l) { free(l); }
InventoryStatus inventory_attach(InventoryLedger *l, ecs::EcsEntity entity, ecs::EcsEntity owner,
                                 InventoryCapacity capacity) {
    if (!l || !entity.generation || !owner.generation || !valid_capacity(capacity))
        return INVENTORY_INVALID;
    if (!ecs::ecs_alive(l->world, entity) || !ecs::ecs_alive(l->world, owner))
        return INVENTORY_STALE;
    const Container c{owner, capacity, none};
    return status(ecs::ecs_add(l->world, entity, l->stock, &c));
}
InventoryStatus inventory_detach(InventoryLedger *l, ecs::EcsEntity entity, ecs::EcsEntity owner) {
    Container *c{};
    auto result = authorized(l, entity, owner, &c);
    if (result != INVENTORY_OK)
        return result;
    if (c->head != none)
        return INVENTORY_NOT_EMPTY;
    if (equipped(l, entity))
        return INVENTORY_TOOL;
    return status(ecs::ecs_remove(l->world, entity, l->stock));
}
InventoryStatus inventory_seed(InventoryLedger *l, ecs::EcsEntity owner, ecs::EcsEntity entity,
                               ResourceAmount amount) {
    if (!l)
        return INVENTORY_INVALID;
    if (l->sealed)
        return INVENTORY_SEALED;
    return supply(l, owner, entity, amount);
}
void inventory_finish_bootstrap(InventoryLedger *l) {
    if (l)
        l->sealed = true;
}
bool inventory_quantity(const InventoryLedger *l, ecs::EcsEntity entity, uint32_t resource, uint64_t *out) {
    const auto *c = container(l, entity);
    Search search{};
    if (!out || !resource_valid(l, resource) || !c || !ecs::ecs_alive(l->world, c->owner) ||
        !scan(l, entity, *c, resource, nullptr, &search))
        return false;
    *out = search.found == none ? 0 : l->stacks[search.found].quantity;
    return true;
}
bool inventory_available(const InventoryLedger *l, ecs::EcsEntity entity, uint32_t resource, uint64_t *out) {
    const auto *c=container(l,entity);
    Totals total{};
    Search search{};
    if(!out||!resource_valid(l,resource)||!c||!ecs::ecs_alive(l->world,c->owner)||
       !scan(l,entity,*c,resource,&total,&search))return false;
    const uint64_t limit=c->capacity.units-total.units;
    if(!limit){*out=0;return true;}
    // Capacity is authoritative here, not the rounded double displayed by
    // InventoryTotals. Verify the estimate using the same canonical ordered
    // mass sum as actual transfer/extract. Ignore pool-slot availability:
    // a transfer may free its source slot as part of the same transaction.
    auto fits=[&](uint64_t q){
        return !q||incoming(l,*c,total,resource,q,search,true)==INVENTORY_OK;
    };
    const long double by_mass=(static_cast<long double>(c->capacity.mass_kg)-total.mass)/
                               l->content->resources[resource].unit_mass;
    const uint64_t estimate=by_mass>=static_cast<long double>(limit)?limit:
                            by_mass>0?uint64_t(by_mass):0;
    const bool estimate_fits=fits(estimate);
    if(estimate_fits&&(estimate==limit||!fits(estimate+1))){*out=estimate;return true;}
    // Reordered positive sums can round differently near the capacity
    // boundary. Binary search only on that rare mismatch; monotonicity of
    // the canonical sum permits at most 64 checks without overflow.
    uint64_t lo=estimate_fits?estimate+1:0,hi=estimate_fits?limit:estimate-1;
    while(lo<hi){
        const uint64_t delta=hi-lo,mid=lo+delta/2+delta%2;
        if(fits(mid))lo=mid;
        else hi=mid-1;
    }
    *out=lo;return true;
}
bool inventory_totals(const InventoryLedger *l, ecs::EcsEntity entity, InventoryTotals *out) {
    const auto *c = container(l, entity);
    Totals t{};
    if (!out || !c || !ecs::ecs_alive(l->world, c->owner) || !scan(l, entity, *c, none, &t, nullptr))
        return false;
    const auto *tool = equipped(l, entity);
    *out = {t.units, double(t.mass), t.stacks, tool ? tool->resource : inventory_no_tool, c->capacity};
    return true;
}
InventoryStats inventory_stats(const InventoryLedger *l) {
    return l ? InventoryStats{l->max_stacks - l->free_count, l->max_stacks, l->allocated_bytes}
             : InventoryStats{};
}
bool inventory_integrity(const InventoryLedger *l) {
    if (!l || l->free_count > l->max_stacks)
        return false;
    uint32_t free_count = 0;
    for (uint32_t i = l->free_head; i != none; i = l->stacks[i].next) {
        if (i >= l->max_stacks || l->stacks[i].quantity || free_count == l->max_stacks)
            return false;
        ++free_count;
    }
    if (free_count != l->free_count)
        return false;
    ecs::EcsQuery q{};
    if (ecs::ecs_query_begin(l->world, {&l->stock, 1}, {}, &q) != ecs::ECS_OK)
        return false;
    uint64_t reachable = 0;
    ecs::EcsBatch b{};
    ecs::EcsStatus rc{};
    while ((rc = ecs::ecs_query_next(&q, &b)) == ecs::ECS_OK) {
        size_t stride = 0;
        const auto *c = static_cast<const Container *>(ecs::ecs_batch_column(&b, l->stock, &stride));
        if (!c || stride != sizeof(Container))
            return false;
        for (uint32_t j = 0; j < b.count; ++j) {
            Totals total{};
            if (!ecs::ecs_alive(l->world, c[j].owner) || !scan(l, b.entities[j], c[j], none, &total, nullptr))
                return false;
            reachable += total.stacks;
            if (reachable > l->max_stacks)
                return false;
            const auto *tool = equipped(l, b.entities[j]);
            uint64_t amount = 0;
            if (tool && (!inventory_quantity(l, b.entities[j], tool->resource, &amount) || !amount))
                return false;
        }
    }
    return rc == ecs::ECS_END && reachable == l->max_stacks - l->free_count;
}
namespace {
InventoryStatus transfer(InventoryLedger *l, ecs::EcsEntity owner, ecs::EcsEntity src,
                         ecs::EcsEntity dst, ResourceAmount amount, bool equip_target) {
    if (same(src, dst) || !amount.quantity || !resource_valid(l, amount.resource))
        return INVENTORY_INVALID;
    Container *a{}, *b{};
    auto result = authorized(l, src, owner, &a);
    if (result != INVENTORY_OK)
        return result;
    result = authorized(l, dst, owner, &b);
    if (result != INVENTORY_OK)
        return result;
    Totals bt{};
    Search as{}, bs{};
    if (!scan(l, src, *a, amount.resource, nullptr, &as) || !scan(l, dst, *b, amount.resource, &bt, &bs))
        return INVENTORY_INVALID;
    if (as.found == none || l->stacks[as.found].quantity < amount.quantity)
        return INVENTORY_INSUFFICIENT;
    const bool freed = l->stacks[as.found].quantity == amount.quantity;
    const auto *tool = equipped(l, src);
    if (freed && tool && tool->resource == amount.resource)
        return INVENTORY_TOOL;
    result = incoming(l, *b, bt, amount.resource, amount.quantity, bs, freed);
    if (result != INVENTORY_OK)
        return result;
    if(equip_target){
        // Both containers and pool capacity have been checked. The only
        // remaining fallible step is inserting/updating another sparse set;
        // does not mutate or relocate the container sparse set. Once it
        // succeeds the stock transition cannot fail.
        const EquippedTool next{amount.resource};
        result=status(equipped(l,dst)?ecs::ecs_set(l->world,dst,l->equipped,&next):
                      ecs::ecs_add(l->world,dst,l->equipped,&next));
        if(result!=INVENTORY_OK)return result;
    }
    // All checks complete: removal can provide the exact pool slot required
    // by the destination even if the bounded stack pool was full.
    subtract(l, *a, as, amount.quantity);
    add(l, dst, *b, bs, amount);
    return INVENTORY_OK;
}
} // namespace
InventoryStatus inventory_transfer(InventoryLedger *l, ecs::EcsEntity owner, ecs::EcsEntity src,
                                   ecs::EcsEntity dst, ResourceAmount amount) {
    return transfer(l,owner,src,dst,amount,false);
}
InventoryStatus inventory_transfer_and_equip(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity src,
                                              ecs::EcsEntity actor,uint32_t resource){
    return transfer(l,owner,src,actor,{resource,1},true);
}
InventoryStatus inventory_equip(InventoryLedger *l, ecs::EcsEntity owner, ecs::EcsEntity actor,
                                uint32_t resource) {
    if (!resource_valid(l, resource))
        return INVENTORY_INVALID;
    Container *c{};
    auto result = authorized(l, actor, owner, &c);
    if (result != INVENTORY_OK)
        return result;
    Search search{};
    if (!scan(l, actor, *c, resource, nullptr, &search))
        return INVENTORY_INVALID;
    if (search.found == none)
        return INVENTORY_INSUFFICIENT;
    const EquippedTool tool{resource};
    return status(equipped(l, actor) ? ecs::ecs_set(l->world, actor, l->equipped, &tool)
                                     : ecs::ecs_add(l->world, actor, l->equipped, &tool));
}
InventoryStatus inventory_unequip(InventoryLedger *l, ecs::EcsEntity owner, ecs::EcsEntity actor) {
    Container *c{};
    auto result = authorized(l, actor, owner, &c);
    if (result != INVENTORY_OK)
        return result;
    return equipped(l, actor) ? status(ecs::ecs_remove(l->world, actor, l->equipped)) : INVENTORY_OK;
}
InventoryStatus inventory_add_deposit(InventoryLedger *l, ecs::EcsEntity entity, uint32_t resource,
                                      uint64_t remaining, uint32_t required_tool) {
    if (!resource_valid(l, resource) ||
        (required_tool != inventory_no_tool && !resource_valid(l, required_tool)))
        return INVENTORY_INVALID;
    if (!ecs::ecs_alive(l->world, entity))
        return INVENTORY_STALE;
    const Deposit deposit{remaining, resource, required_tool};
    return status(ecs::ecs_add(l->world, entity, l->deposit, &deposit));
}
bool inventory_deposit_remaining(const InventoryLedger *l, ecs::EcsEntity entity, uint64_t *out) {
    if (!l || !out)
        return false;
    const auto *deposit = static_cast<const Deposit *>(ecs::ecs_get_const(l->world, entity, l->deposit));
    if (!deposit)
        return false;
    *out = deposit->remaining;
    return true;
}
InventoryStatus inventory_extract(InventoryLedger *l, ecs::EcsEntity owner, ecs::EcsEntity actor,
                                  ecs::EcsEntity source, uint64_t quantity) {
    if (!l || !quantity || same(actor, source))
        return INVENTORY_INVALID;
    Container *c{};
    auto result = authorized(l, actor, owner, &c);
    if (result != INVENTORY_OK)
        return result;
    if (!ecs::ecs_alive(l->world, source))
        return INVENTORY_STALE;
    auto *deposit = static_cast<Deposit *>(ecs::ecs_get(l->world, source, l->deposit));
    if (!deposit || !resource_valid(l, deposit->resource))
        return INVENTORY_INVALID;
    if (quantity > deposit->remaining)
        return INVENTORY_INSUFFICIENT;
    if (deposit->required_tool != inventory_no_tool) {
        uint64_t tools = 0;
        const auto *tool = equipped(l, actor);
        if (!tool || tool->resource != deposit->required_tool ||
            !inventory_quantity(l, actor, tool->resource, &tools) || !tools)
            return INVENTORY_TOOL;
    }
    result = supply(l, owner, actor, {deposit->resource, quantity});
    if (result == INVENTORY_OK)
        deposit->remaining -= quantity;
    return result;
}
InventoryStatus inventory_convert(InventoryLedger *l, ecs::EcsEntity owner, ecs::EcsEntity entity,
                                  const ResourceAmount *inputs, uint32_t ni, const ResourceAmount *outputs,
                                  uint32_t no) {
    if (!l || !ni || ni > l->max_terms || no > l->max_terms || !valid_terms(l, inputs, ni) ||
        !valid_terms(l, outputs, no))
        return INVENTORY_INVALID;
    Container *c{};
    auto result = authorized(l, entity, owner, &c);
    if (result != INVENTORY_OK)
        return result;
    if (!scan(l, entity, *c, none, nullptr, nullptr))
        return INVENTORY_INVALID;
    const auto *tool = equipped(l, entity);
    uint32_t i = 0, j = 0, n = 0, at = c->head, removed = 0, added = 0;
    Totals final{};
    // Merge sorted input/output lists with one walk of actual stock. Final
    // mass and quantities are summed without subtracting rounded float totals.
    while (i < ni || j < no) {
        const uint32_t resource = i == ni                                    ? outputs[j].resource
                                  : j == no                                  ? inputs[i].resource
                                  : inputs[i].resource < outputs[j].resource ? inputs[i].resource
                                                                             : outputs[j].resource;
        if (n == l->max_terms)
            return INVENTORY_LIMIT;
        const uint64_t consume = i < ni && inputs[i].resource == resource ? inputs[i++].quantity : 0;
        const uint64_t produce = j < no && outputs[j].resource == resource ? outputs[j++].quantity : 0;
        while (at != none && l->stacks[at].resource < resource) {
            const auto &s = l->stacks[at];
            if (!add_totals(l, final, s.resource, s.quantity))
                return INVENTORY_CAPACITY;
            at = s.next;
        }
        uint64_t before = 0;
        if (at != none && l->stacks[at].resource == resource) {
            before = l->stacks[at].quantity;
            at = l->stacks[at].next;
        }
        if (consume > before)
            return INVENTORY_INSUFFICIENT;
        if (produce > UINT64_MAX - (before - consume))
            return INVENTORY_CAPACITY;
        const uint64_t after = before - consume + produce;
        if (before && !after && tool && tool->resource == resource)
            return INVENTORY_TOOL;
        removed += before && !after;
        added += !before && after;
        if (after && !add_totals(l, final, resource, after))
            return INVENTORY_CAPACITY;
        l->changes[n++] = {before, after, resource};
    }
    while (at != none) {
        const auto &s = l->stacks[at];
        if (!add_totals(l, final, s.resource, s.quantity))
            return INVENTORY_CAPACITY;
        at = s.next;
    }
    if (!within(*c, final))
        return INVENTORY_CAPACITY;
    if (added > l->free_count + removed)
        return INVENTORY_LIMIT;
    // First remove exhausted stacks and update surviving ones. Then merge new
    // output stacks; consumed slots are already reusable. No fallible work left.
    uint32_t *head = &c->head;
    for (uint32_t k = 0; k < n; ++k) {
        const auto &change = l->changes[k];
        if (!change.before)
            continue;
        while (l->stacks[*head].resource < change.resource)
            head = &l->stacks[*head].next;
        const uint32_t index = *head;
        if (!change.after) {
            *head = l->stacks[index].next;
            release_stack(l, index);
        } else {
            l->stacks[index].quantity = change.after;
            head = &l->stacks[index].next;
        }
    }
    head = &c->head;
    for (uint32_t k = 0; k < n; ++k) {
        const auto &change = l->changes[k];
        if (change.before || !change.after)
            continue;
        while (*head != none && l->stacks[*head].resource < change.resource)
            head = &l->stacks[*head].next;
        const uint32_t index = take_stack(l, entity, change.resource, change.after, *head);
        *head = index;
        head = &l->stacks[index].next;
    }
    return INVENTORY_OK;
}
} // namespace veingine::examples::veinbash
