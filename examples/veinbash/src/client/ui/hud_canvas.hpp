#pragma once
#include "client/assets/assets.hpp"
#include "veingine/ui/context.hpp"
#include "veingine/ui/font.hpp"
#include "veingine/ui_gl/renderer.hpp"
namespace veingine::examples::veinbash {
// Shared local/remote font raster, confined source lease and bounded draw canvas.
bool hud_canvas_open(ClientAssets &,ui::UiFontAtlas &,graphics::Texture &,ui::UiContext **,ui_gl::UiGlRenderer &,graphics::RenderError *);
void hud_canvas_close(ui::UiFontAtlas &,graphics::Texture &,ui::UiContext **,ui_gl::UiGlRenderer &);
}
