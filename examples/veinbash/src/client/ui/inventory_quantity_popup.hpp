#pragma once
#include "client/ui/inventory_grid_view.hpp"
namespace veingine::examples::veinbash::client {
struct InventoryQuantityPopup {
    InventoryGridQuantity request{};
    ecs::EcsEntity root{},heading{},field{},error{},confirm{},cancel{};
    char digits[21]{},title[160]{};
    bool held{},active{};
};
inline constexpr uint32_t inventory_quantity_nodes=7;
bool inventory_quantity_create(InventoryQuantityPopup &,Client &,ecs::EcsWorld *,const ui::UiComponents &,ecs::EcsEntity);
bool inventory_quantity_layout(InventoryQuantityPopup &,const Client &,ecs::EcsWorld *,const ui::UiComponents &,float,float);
bool inventory_quantity_open(InventoryQuantityPopup &,Client &,ecs::EcsWorld *,const ui::UiComponents &,ui::UiTree *,const InventoryGridQuantity &);
bool inventory_quantity_close(InventoryQuantityPopup &,Client &,ui::UiTree *,bool already_closed=false);
bool inventory_quantity_result(InventoryQuantityPopup &,Client &,const InventoryModel &,ecs::EcsWorld *,const ui::UiComponents &,ui::UiTree *,const ui::UiTreeRoute &,InventoryStatus *,bool *);
}
