#pragma once
#include "client_weather_fx_settings.hpp"
#include "veingine/renderer3d/camera.hpp"
#include "veingine/graphics/types.hpp"
namespace veingine::examples::veinbash {
// One GL program and empty VAO; procedural instancing, zero particle arrays.
// GL owner creates/destroys once. Draw uses the caller's existing HDR target,
// viewport and scene depth, after opaque color and before post-processing.
struct ClientWeatherFx {
    uint32_t program{},vao{};
    int vp{},eye{},focus{},origin{},grid{},volume{},motion{},phase{},colour{},intensity{};
    uint32_t submitted{};
};
bool client_weather_fx_create(ClientWeatherFx *,graphics::RenderError *);
void client_weather_fx_destroy(ClientWeatherFx *);
// Read-only authoritative weather rain [0,1], wind >=0 relative intensity and
// world XZ unit wind direction, monotonic visual seconds. Zero rain performs
// no GL submission, and invalid input cannot poison the shader. Restores
// raster state, program and VAO; never modifies depth or the render target.
bool client_weather_fx_draw(ClientWeatherFx *,const RainSettings &,const renderer3d::Matrix4 &vp,
                            const renderer3d::View3D &,float rain,float wind,const float wind_direction[2],
                            double visual_seconds,graphics::RenderError *);
} // namespace veingine::examples::veinbash
