#pragma once
#include "veingine/assets/loader.hpp"

namespace veingine::assets {
inline constexpr char chain2d_asset_kind[]="chain2d";
struct ChainPoint2D {float x{},y{};};
enum class ChainKind2D : uint32_t {open=1,loop=2};
struct ChainData2D {
    const ChainPoint2D *vertices{};uint32_t count{};ChainKind2D kind{};
    ChainPoint2D previous{},next{}; // actual ghost endpoints, zero for loop
    double min_edge_squared{},radius_squared{}; // derived bounds incl ghosts; min is conservative for float solver
};
// Explicit import work budget. Loader config must outlive its AssetServer.
// Strictly monotonic open strips need no pair scan. Other paths require
// an explicit upper bound on the quadratic topology-validation work.
struct ChainImportLimits2D {uint32_t max_vertices{};uint64_t max_segment_pairs{};};
// Native LE v1: version, kind, count, previous.xy, next.xy, vertex.xy[count].
// No repeated closing vertex for loops. Direction is preserved.
size_t chain2d_asset_size(uint32_t count);
bool chain2d_asset_encode(void *,size_t,const ChainData2D &,const ChainImportLimits2D &);
const void *chain2d_source_tag();
AssetLoader chain2d_source_loader(ChainImportLimits2D *);
} // namespace veingine::assets
