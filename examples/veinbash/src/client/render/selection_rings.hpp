#pragma once
#include "presentation/surface/ground_ring.hpp"
#include "veingine/renderer3d/material.hpp"
#include "veingine/renderer3d/camera.hpp"
namespace veingine::examples::veinbash {
// A request is the exact current visible selected object's ground shape.
// This technical cap is derived from one triangle per band/sector; normal
// closed rings consume at least twice as many vertices and hit geometry
// capacity earlier. Clipped rings still have bounded request collection.
inline constexpr uint32_t selection_ring_vertices=65536,selection_ring_samples=32;
inline constexpr uint32_t selection_ring_requests=selection_ring_vertices/(selection_ring_samples*3*3);
struct SelectionRingRequest {float x,z,radius,pixel_width,color[3];};
struct SelectionRingKey {
    const TerrainDefinition *terrain{};
    renderer3d::Matrix4 vp{};
    float width{},height{};
    uint32_t count{};
    SelectionRingRequest requests[selection_ring_requests]{};
};
struct SelectionRings {
    renderer3d::Mesh3D mesh{};
    assets::MeshVertex *vertices{};
    SelectionRingKey pending{},cached{};
    uint32_t count{},budget{},cached_vertices{};
    uint64_t builds{},uploads{},cache_hits{};
    bool probed{},cache_valid{};
};
bool selection_ring_key_equal(const SelectionRingKey &,const SelectionRingKey &);
bool selection_rings_create(SelectionRings *,graphics::RenderError *);
void selection_rings_destroy(SelectionRings *);
void selection_rings_begin(SelectionRings *);
bool selection_rings_add(SelectionRings *,const TerrainDefinition &,const renderer3d::Matrix4 &,float width,float height,
                         float x,float z,float radius,float pixel_width,const float color[3]);
bool selection_rings_draw(SelectionRings *,const renderer3d::LitProgram &,const renderer3d::Matrix4 &,graphics::RenderError *,bool probe=false);
}
