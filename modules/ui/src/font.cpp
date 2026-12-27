#include "veingine/algorithm/utf8.hpp"
#include "internal.hpp"
#include <ft2build.h>
#include FT_FREETYPE_H
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::ui {
uint32_t ui_utf8_next(const char *text, size_t bytes, size_t *offset) {
    if (!text || !offset || *offset >= bytes)
        return 0;
    const auto scalar = algorithm::utf8_scalar(text + *offset, bytes - *offset);
    if (!scalar.width) {
        ++*offset;
        return 0xfffd;
    }
    *offset += scalar.width;
    return scalar.value;
}
// A probe is only accepted if it is the first matching glyph, preserving
// the sorted custom-font lower-bound behavior even for repeated codepoints.
static const UiGlyph *exact_glyph(const UiGlyph *glyphs, uint32_t index, uint32_t cp) {
    return glyphs[index].codepoint == cp && (!index || glyphs[index - 1].codepoint < cp)
               ? glyphs + index : nullptr;
}
static const UiGlyph *lower_bound_glyph(const UiGlyph *glyphs, uint32_t count,
                                        uint32_t cp, uint32_t lo, uint32_t hi) {
    while (lo < hi) {
        const uint32_t m = lo + (hi - lo) / 2;
        if (glyphs[m].codepoint < cp)
            lo = m + 1;
        else
            hi = m;
    }
    return lo < count && glyphs[lo].codepoint == cp ? glyphs + lo : nullptr;
}
static const UiGlyph *find_glyph(const UiFont &font, uint32_t cp) {
    const auto *glyphs = font.glyphs;
    const uint32_t count = font.glyph_count;
    if (!glyphs || !count || cp < glyphs[0].codepoint)
        return nullptr;
    if (cp == glyphs[0].codepoint)
        return glyphs;
    // The usual atlas starts with a contiguous run. Admit the extra index
    // probes only when this density is observable; sparse custom fonts
    // keep the original lower-bound. Every actual hit is checked.
    if (count < 2 || glyphs[1].codepoint - glyphs[0].codepoint != 1)
        return lower_bound_glyph(glyphs, count, cp, 0, count);
    const uint32_t first_delta = cp - glyphs[0].codepoint;
    if (first_delta < count)
        if (const auto *g = exact_glyph(glyphs, first_delta, cp))
            return g;
    const uint32_t last = glyphs[count - 1].codepoint;
    if (cp > last)
        return nullptr;
    const uint32_t mid = count / 2;
    const uint32_t center = glyphs[mid].codepoint;
    if (cp > center) {
        const uint32_t delta = cp - center;
        if (delta < count - mid) {
            if (const auto *g = exact_glyph(glyphs, mid + delta, cp))
                return g;
        } else {
            const uint32_t tail_delta = last - cp;
            if (tail_delta < count - mid)
                if (const auto *g = exact_glyph(glyphs, count - 1 - tail_delta, cp))
                    return g;
        }
        return lower_bound_glyph(glyphs, count, cp, mid + 1, count);
    }
    const uint32_t delta = center - cp;
    if (delta <= mid)
        if (const auto *g = exact_glyph(glyphs, mid - delta, cp))
            return g;
    return lower_bound_glyph(glyphs, count, cp, 0, mid);
}
const UiGlyph *ui_font_glyph(const UiFont &font, uint32_t cp) {
    auto *g = find_glyph(font, cp);
    return g ? g : font.fallback ? find_glyph(font, font.fallback) : nullptr;
}
namespace detail {
bool font_metrics_valid(const UiFont &font) {
    return (!font.glyph_count || font.glyphs) && isfinite(font.line_height) && font.line_height > 0 &&
           isfinite(font.ascent) && isfinite(font.nominal_size) && font.nominal_size >= 0;
}
bool glyph_metrics_valid(const UiGlyph &g) {
    return isfinite(g.width) && g.width >= 0 && isfinite(g.height) && g.height >= 0 &&
           isfinite(g.bearing_x) && isfinite(g.bearing_y) && isfinite(g.advance) && g.advance >= 0 &&
           isfinite(g.uv.x) && isfinite(g.uv.y) && isfinite(g.uv.width) && isfinite(g.uv.height) &&
           isfinite(g.uv.x + g.uv.width) && isfinite(g.uv.y + g.uv.height);
}
} // namespace detail
UiPoint ui_measure_text(const UiFont &font, const char *text, size_t bytes) {
    if ((bytes && !text) || !detail::font_metrics_valid(font))
        return {};
    float x = 0, width = 0, height = font.line_height;
    for (size_t offset = 0; offset < bytes;) {
        auto cp = ui_utf8_next(text, bytes, &offset);
        if (cp == '\n') {
            width = fmaxf(width, x);
            x = 0;
            height += font.line_height;
            if (!isfinite(height))
                return {};
            continue;
        }
        if (cp == '\r')
            continue;
        auto *g = ui_font_glyph(font, cp);
        if (g) {
            if (!detail::glyph_metrics_valid(*g))
                return {};
            x += g->advance;
            if (!isfinite(x))
                return {};
        }
    }
    return {fmaxf(width, x), height};
}
bool ui_fit_text_line(const UiFont &font,const char *text,size_t bytes,float available,UiTextFit *out){
    if(!out||(bytes&&!text)||!detail::font_metrics_valid(font)||!isfinite(available)||available<0)return false;
    const auto suffix=ui_measure_text(font,ui_ellipsis,sizeof(ui_ellipsis)-1);
    if(suffix.y<=0||!isfinite(suffix.x))return false;
    UiTextFit fit{};float advance=0;bool clipped=false;
    for(size_t offset=0;offset<bytes;){
        const auto cp=ui_utf8_next(text,bytes,&offset);
        if(cp=='\n'||cp=='\r'){clipped=true;break;}
        const auto *glyph=ui_font_glyph(font,cp);
        if(glyph&&!detail::glyph_metrics_valid(*glyph))return false;
        advance+=glyph?glyph->advance:0.f;
        if(!isfinite(advance))return false;
        if(advance>available){clipped=true;break;}
        if(advance<=available-suffix.x){fit.prefix_bytes=offset;fit.prefix_width=advance;}
    }
    if(!clipped)fit={bytes,advance,advance,false};
    else if(suffix.x<=available){fit.width=fit.prefix_width+suffix.x;fit.ellipsis=true;}
    else fit={};
    *out=fit;return true;
}
bool ui_wrap_text_line(const UiFont &font,const char *text,size_t bytes,float available,UiWrappedLine *out){
    if(!out||(bytes&&!text)||!detail::font_metrics_valid(font)||!isfinite(available)||available<=0)return false;
    UiWrappedLine line{},word{};float advance=0;bool breakable=false;
    for(size_t offset=0;offset<bytes;){
        const size_t start=offset;const auto cp=ui_utf8_next(text,bytes,&offset);
        if(cp=='\r'||cp=='\n'){
            line={start,offset,advance};
            if(cp=='\r'&&offset<bytes&&text[offset]=='\n')++line.consumed;
            *out=line;return true;
        }
        const auto *glyph=ui_font_glyph(font,cp);
        if(glyph&&!detail::glyph_metrics_valid(*glyph))return false;
        const float next=advance+(glyph?glyph->advance:0.f);
        if(!isfinite(next))return false;
        if(cp==' '||cp=='\t'){
            if(!breakable){word={start,offset,advance};breakable=true;}
            else if(word.consumed==start)word.consumed=offset;
            else word={start,offset,advance};
        }
        if(next>available){
            if(word.consumed&&word.bytes){*out=word;return true;}
            // Consume a leading run of spaces that could not fit. If one
            // non-space glyph alone exceeds the width, never loop forever.
            *out=start?UiWrappedLine{start,start,advance}:UiWrappedLine{offset,offset,next};
            return true;
        }
        advance=next;line={offset,offset,advance};
        if(cp!=' '&&cp!='\t')breakable=false;
    }
    *out=line;return true;
}
static UiStatus build_font(UiFontAtlas *out, const UiFontConfig &cfg, const uint8_t *source,
                           size_t source_size) {
    if (!out || out->pixels || out->font.glyphs || (!source && !cfg.path) || !cfg.pixel_height ||
        cfg.pixel_height > INT_MAX || cfg.atlas_width < 3 || cfg.atlas_height < 3 || !cfg.ranges ||
        !cfg.range_count || !cfg.max_glyphs)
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
                glyphs[font.glyph_count++] = {cp,
                                              float(w),
                                              float(h),
                                              float(slot->bitmap_left),
                                              float(slot->bitmap_top),
                                              float(slot->advance.x) / 64.0f,
                                              uv};
            }
        }
        if (status == UI_OK && (!font.glyph_count || (cfg.fallback && !find_glyph(font, cfg.fallback))))
            status = UI_FONT_ERROR;
    }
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
    ui_font_release_pixels(atlas);
    *atlas = {};
}
} // namespace veingine::ui
