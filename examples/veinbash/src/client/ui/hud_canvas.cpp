#include "client/ui/hud_canvas.hpp"
#include "client/ui/hud.hpp"
#include "veingine/assets/raw_bytes.hpp"
namespace veingine::examples::veinbash {
bool hud_canvas_open(ClientAssets &a,ui::UiFontAtlas &font,graphics::Texture &texture,ui::UiContext **ctx,ui_gl::UiGlRenderer &gl,graphics::RenderError *error){
    if(!ctx||*ctx)return false;
    const auto *source=static_cast<const assets::RawBytes *>(assets::asset_get(a.server,a.font,a.raw_type));
    constexpr ui::UiCodepointRange glyphs[]={{32,126},{0x00a0,0x00ff},{0x0400,0x045f}};
    if(!source||ui::ui_font_build_memory(&font,source->bytes,source->size,{nullptr,22,1024,1024,384,glyphs,uint32_t(sizeof(glyphs)/sizeof(*glyphs)),'?'})!=ui::UI_OK)return false;
    if(assets::asset_release(a.server,a.font)!=assets::ASSET_OK)return false;
    a.font={};
    if(!graphics::texture_create(&texture,int(font.width),int(font.height),graphics::TextureFormat::mask8,graphics::TextureFilter::linear,font.pixels,error))return false;
    font.font.texture=texture.id;ui::ui_font_release_pixels(&font);
    // Shared technical HUD draw capacities; no gameplay-dependent allocation.
    *ctx=ui::ui_create({hud_vertex_budget,4096,8,texture.id,{},{.5f/font.width,.5f/font.height}});
    return *ctx&&ui_gl::ui_gl_create(&gl,error);
}
void hud_canvas_close(ui::UiFontAtlas &font,graphics::Texture &texture,ui::UiContext **ctx,ui_gl::UiGlRenderer &gl){
    ui_gl::ui_gl_destroy(&gl);if(ctx){ui::ui_destroy(*ctx);*ctx=nullptr;}
    graphics::texture_destroy(&texture);ui::ui_font_destroy(&font);
}
}
