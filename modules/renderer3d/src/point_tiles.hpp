#pragma once
#include "veingine/renderer3d/material.hpp"

namespace veingine::renderer3d::detail {
struct PointTileRange {uint32_t offset,count;};
static_assert(sizeof(PointTileRange)==2*sizeof(uint32_t));
struct PointTileFrame {
    int viewport[4]{};
    uint32_t columns{},rows{},tile_count{},index_count{},source_count{};
};
struct PointTileStorage {
    PointTileBudget budget{};
    PointTileRange *ranges{};
    uint32_t *indices{};
    PointTileFrame frame{};
};
bool point_tile_budget_valid(PointTileBudget);
PointTileStorage *point_tile_storage_create(PointTileBudget,size_t *allocated_bytes);
void point_tile_storage_destroy(PointTileStorage *);
bool point_tile_prepare(PointTileStorage *,PointTileBudget program_budget,const Matrix4 &vp,
                        const int viewport[4],PointLightSpan,graphics::RenderError *);
bool point_tile_gpu_create(LitProgram *,graphics::RenderError *);
void point_tile_gpu_destroy(LitProgram *);
bool point_tile_gpu_bind(const LitProgram &,PointLightSpan,const PointTileStorage *,graphics::RenderError *);
bool point_tile_world_prepare(const LitProgram &,PointTileStorage *,const Matrix4 &,PointLightSpan,graphics::RenderError *);
}
