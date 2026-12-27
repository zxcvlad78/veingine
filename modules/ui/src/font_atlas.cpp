#include "veingine/ui/font.hpp"
#include <ft2build.h>
#include FT_FREETYPE_H
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::ui {
static UiStatus build_kerning(FT_Face face,const FT_UInt *indices,const UiFontConfig &cfg,UiFont *font){
    const uint64_t queries=uint64_t(font->glyph_count)*font->glyph_count;
    if(queries>cfg.max_kerning_queries)return UI_LIMIT;
    UiKerningPair *pairs=nullptr;
    uint32_t count=0,capacity=0;
    UiStatus status=UI_OK;
    for(uint32_t l=0;l<font->glyph_count&&status==UI_OK;++l){
        for(uint32_t r=0;r<font->glyph_count;++r){
            FT_Vector delta{};
            if(FT_Get_Kerning(face,indices[l],indices[r],FT_KERNING_DEFAULT,&delta)){
                status=UI_FONT_ERROR;break;
            }
            if(!delta.x)continue;
            const float adjustment=float(delta.x)/64.0f;
            const float advance=font->glyphs[r].advance+adjustment;
            if(!isfinite(advance)||advance<0){status=UI_FONT_ERROR;break;}
            if(count==cfg.max_kerning_pairs){status=UI_LIMIT;break;}
            if(count==capacity){
                const uint64_t grown=capacity?uint64_t(capacity)*2:1;
                const uint32_t next=uint32_t(grown<cfg.max_kerning_pairs?grown:cfg.max_kerning_pairs);
                if(uint64_t(next)>SIZE_MAX/sizeof(UiKerningPair)){status=UI_LIMIT;break;}
                auto *replacement=static_cast<UiKerningPair *>(realloc(pairs,size_t(next)*sizeof(UiKerningPair)));
                if(!replacement){status=UI_MEMORY;break;}
                pairs=replacement;capacity=next;
            }
            pairs[count++]={font->glyphs[l].codepoint,font->glyphs[r].codepoint,adjustment};
        }
    }
    if(status==UI_OK&&count<capacity){
        auto *replacement=static_cast<UiKerningPair *>(realloc(pairs,size_t(count)*sizeof(UiKerningPair)));
        if(!replacement)status=UI_MEMORY;
        else pairs=replacement;
    }
    if(status!=UI_OK){free(pairs);return status;}
    font->kerning=pairs;font->kerning_count=count;
    return UI_OK;
}
static UiStatus build_font(UiFontAtlas *out, const UiFontConfig &cfg, const uint8_t *source,
                           size_t source_size) {
    if (!out || out->pixels || out->font.glyphs || out->font.kerning || (!source && !cfg.path) || !cfg.pixel_height ||
        cfg.pixel_height > INT_MAX || cfg.atlas_width < 3 || cfg.atlas_height < 3 || !cfg.ranges ||
        !cfg.range_count || !cfg.max_glyphs ||
        bool(cfg.max_kerning_queries)!=bool(cfg.max_kerning_pairs))
        return UI_INVALID;
    size_t count = 0;
    for (uint32_t i = 0; i < cfg.range_count; ++i) {
        auto r = cfg.ranges[i];
        if (r.first > r.last || r.last > 0x10ffff || (r.first <= 0xdfff && r.last >= 0xd800) ||
            (i && cfg.ranges[i - 1].last >= r.first))
            return UI_INVALID;
        size_t n = size_t(r.last) - r.first + 1;
        if (n > cfg.max_glyphs - count)
            return UI_LIMIT;
        count += n;
    }
    if (count > SIZE_MAX / sizeof(UiGlyph) || size_t(cfg.atlas_width) > SIZE_MAX / cfg.atlas_height)
        return UI_LIMIT;
    size_t bytes = size_t(cfg.atlas_width) * cfg.atlas_height;
    auto *pixels = static_cast<uint8_t *>(calloc(bytes, 1));
    auto *glyphs = static_cast<UiGlyph *>(malloc(count * sizeof(UiGlyph)));
    if (!pixels || !glyphs) {
        free(pixels);
        free(glyphs);
        return UI_MEMORY;
    }
    pixels[0] = 255; // reserved opaque mask texel; glyphs start at (1,1)
    FT_Library lib{};
    FT_Face face{};
    FT_UInt *indices=nullptr;
    UiStatus status = UI_FONT_ERROR;
    UiFont font{};
    if (FT_Init_FreeType(&lib) == 0 &&
        (source ? FT_New_Memory_Face(lib, source, static_cast<FT_Long>(source_size), 0, &face)
                : FT_New_Face(lib, cfg.path, 0, &face)) == 0 &&
        FT_Set_Pixel_Sizes(face, 0, cfg.pixel_height) == 0) {
        font = {glyphs,
                0,
                float(face->size->metrics.height) / 64.0f,
                float(face->size->metrics.ascender) / 64.0f,
                0,
                cfg.fallback,
                float(cfg.pixel_height)};
        status = font.line_height > 0 ? UI_OK : UI_FONT_ERROR;
        if(status==UI_OK&&cfg.max_kerning_queries&&FT_HAS_KERNING(face)){
            if(count>SIZE_MAX/sizeof(FT_UInt))status=UI_LIMIT;
            else{
                indices=static_cast<FT_UInt *>(malloc(count*sizeof(FT_UInt)));
                if(!indices)status=UI_MEMORY;
            }
        }
        uint32_t x = 1, y = 1, row_height = 0;
        for (uint32_t range = 0; range < cfg.range_count && status == UI_OK; ++range) {
            for (uint32_t cp = cfg.ranges[range].first; cp <= cfg.ranges[range].last; ++cp) {
                FT_UInt index = FT_Get_Char_Index(face, cp);
                if (!index)
                    continue;
                if (FT_Load_Glyph(face, index, FT_LOAD_RENDER) != 0) {
                    status = UI_FONT_ERROR;
                    break;
                }
                auto *slot = face->glyph;
                const auto &bm = slot->bitmap;
                uint32_t w = bm.width, h = bm.rows;
                UiRect uv{};
                if (w && h) {
                    if (w > cfg.atlas_width - 2 || h > cfg.atlas_height - 2) {
                        status = UI_LIMIT;
                        break;
                    }
                    if (x >= cfg.atlas_width - 1 || w > cfg.atlas_width - 1 - x) {
                        x = 1;
                        if (row_height >= cfg.atlas_height - y - 1) {
                            status = UI_LIMIT;
                            break;
                        }
                        y += row_height + 1;
                        row_height = 0;
                    }
                    if (h > cfg.atlas_height - 1 - y) {
                        status = UI_LIMIT;
                        break;
                    }
                    if (!bm.buffer || bm.pitch <= 0 ||
                        (bm.pixel_mode != FT_PIXEL_MODE_GRAY && bm.pixel_mode != FT_PIXEL_MODE_MONO) ||
                        (bm.pixel_mode == FT_PIXEL_MODE_GRAY &&
                         (uint32_t(bm.pitch) < w || bm.num_grays < 2)) ||
                        (bm.pixel_mode == FT_PIXEL_MODE_MONO && uint32_t(bm.pitch) < (size_t(w) + 7) / 8)) {
                        status = UI_FONT_ERROR;
                        break;
                    }
                    for (uint32_t j = 0; j < h; ++j) {
                        const auto *row = bm.buffer + size_t(j) * uint32_t(bm.pitch);
                        auto *dst = pixels + size_t(y + j) * cfg.atlas_width + x;
                        if (bm.pixel_mode == FT_PIXEL_MODE_GRAY && bm.num_grays == 256) {
                            memcpy(dst, row, w);
                        } else {
                            for (uint32_t i = 0; i < w; ++i)
                                dst[i] = bm.pixel_mode == FT_PIXEL_MODE_MONO
                                             ? ((row[i / 8] & (0x80u >> (i % 8))) ? 255 : 0)
                                             : uint8_t((uint32_t(row[i]) * 255) / (bm.num_grays - 1));
                        }
                    }
                    uv = {float(x) / cfg.atlas_width, float(y) / cfg.atlas_height, float(w) / cfg.atlas_width,
                          float(h) / cfg.atlas_height};
                    x += w + 1;
                    if (h > row_height)
                        row_height = h;
                }
                if(indices)indices[font.glyph_count]=index;
                glyphs[font.glyph_count++] = {cp,
                                              float(w),
                                              float(h),
                                              float(slot->bitmap_left),
                                              float(slot->bitmap_top),
                                              float(slot->advance.x) / 64.0f,
                                              uv};
            }
        }
        if (status == UI_OK && (!font.glyph_count || (cfg.fallback && !ui_font_glyph(font, cfg.fallback))))
            status = UI_FONT_ERROR;
        if(status==UI_OK&&indices)status=build_kerning(face,indices,cfg,&font);
    }
    free(indices);
    if (face)
        FT_Done_Face(face);
    if (lib)
        FT_Done_FreeType(lib);
    if (status != UI_OK) {
        free(pixels);
        free(glyphs);
        return status;
    }
    *out = {font, pixels, cfg.atlas_width, cfg.atlas_height};
    return UI_OK;
}
UiStatus ui_font_build(UiFontAtlas *out, const UiFontConfig &cfg) {
    return build_font(out, cfg, nullptr, 0);
}
UiStatus ui_font_build_memory(UiFontAtlas *out, const uint8_t *bytes, size_t size, const UiFontConfig &cfg) {
    if (!bytes || !size)
        return UI_INVALID;
    if (size > size_t(LONG_MAX))
        return UI_LIMIT;
    return build_font(out, cfg, bytes, size);
}
void ui_font_release_pixels(UiFontAtlas *atlas) {
    if (atlas) {
        free(atlas->pixels);
        atlas->pixels = nullptr;
    }
}
void ui_font_destroy(UiFontAtlas *atlas) {
    if (!atlas)
        return;
    free(const_cast<UiGlyph *>(atlas->font.glyphs));
    free(const_cast<UiKerningPair *>(atlas->font.kerning));
    ui_font_release_pixels(atlas);
    *atlas = {};
}
} // namespace veingine::ui
