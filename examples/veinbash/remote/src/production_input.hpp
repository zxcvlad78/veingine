#pragma once
#include "remote_client.hpp"
namespace veingine::examples::veinbash::remote {
struct ProductionInput {uint64_t building{};uint32_t recipe{UINT32_MAX},recruitment{UINT32_MAX};};
enum class ProductionAction:uint8_t {select_recipe,start_recipe,select_recruitment,start_recruitment,cancel_recruitment};
enum class ProductionStatus:uint8_t {unavailable,chosen,ready};
// Build only an authored capability of the selected current owned building.
// The authority, not this presentation helper, decides stock/work completion.
ProductionStatus production_input(ProductionInput &,const EconomyContent &,const server::Projection &,uint64_t,
                                  ProductionAction,PortableProductionRequest *,const char **choice);
}
