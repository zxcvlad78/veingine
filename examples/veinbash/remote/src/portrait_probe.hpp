#pragma once
#include "view.hpp"
namespace veingine::examples::veinbash::remote {
// Enabled by the actual SDL movement smoke only. Reuses two readback buffers;
// production rendering never reads back or allocates per frame.
struct PortraitProbe {
    uint8_t *pixels{};size_t bytes{};
    uint32_t texture{},refresh{},samples{},changes{},pose_changes{},submitted{};
    ActorVisualStats previous{};
    int original_width{},original_height{};
    bool resize_requested{},resize_observed{},selection_lifecycle{};
};
bool portrait_probe_open(PortraitProbe *,const View &);
void portrait_probe_close(PortraitProbe *);
bool portrait_probe_sample(PortraitProbe &,View &,const server::Projection &,uint64_t selection);
bool portrait_probe_resize(PortraitProbe &,View &,bool *);
bool portrait_probe_released(uint32_t texture,uint32_t framebuffer);
bool portrait_probe_selection(PortraitProbe &,View &,const server::Projection &,uint64_t selection,uint64_t now_ns,double seconds);
}
