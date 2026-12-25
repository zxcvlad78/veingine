#pragma once
#include "client/ui/inventory_model.hpp"
namespace veingine::examples::veinbash::client {
enum class VicinityFilter:uint8_t {all,ground,bodies,storage,count};
inline constexpr uint32_t vicinity_filter_count=uint32_t(VicinityFilter::count);
// Presentation-only exact logical row bindings. No cargo data or authority
// is copied; stable identity/order is checked even when list count is equal.
struct VicinityBinding {InventoryRowKey key{};uint32_t index{};};
struct InventoryVicinityView {
    VicinityBinding *rows{};uint32_t count{},capacity{};
    uint64_t revision=1,source_revision{};
    VicinityFilter filter{};
};
bool inventory_vicinity_rebind(InventoryVicinityView &,const InventoryModel &,VicinityFilter);
const InventoryRow *inventory_vicinity_row(const InventoryVicinityView &,const InventoryModel &,uint32_t);
void inventory_vicinity_destroy(InventoryVicinityView &);
}
