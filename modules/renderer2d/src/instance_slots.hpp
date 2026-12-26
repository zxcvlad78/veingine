#pragma once
#include "veingine/renderer2d/instances.hpp"
namespace veingine::renderer2d::detail {
bool sprite_slots_supported(uint32_t,graphics::RenderError *);
bool sprite_slots_create(SpriteInstanceBatch *,uint32_t,graphics::RenderError *);
void sprite_slots_destroy(SpriteTextureSlots *);
}
