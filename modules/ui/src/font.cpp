#include "veingine/algorithm/utf8.hpp"
#include "internal.hpp"
#include <math.h>
#include <float.h>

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
float ui_font_kerning(const UiFont &font, uint32_t left, uint32_t right) {
    if (!font.kerning)
        return 0;
    uint32_t lo = 0, hi = font.kerning_count;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        const auto &pair = font.kerning[mid];
        if (pair.left < left || (pair.left == left && pair.right < right))
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo == font.kerning_count)
        return 0;
    const auto &pair = font.kerning[lo];
    return pair.left == left && pair.right == right ? pair.adjustment : 0;
}
namespace detail {
bool font_metrics_valid(const UiFont &font) {
    return (!font.glyph_count || font.glyphs) && (!font.kerning_count || font.kerning) && isfinite(font.line_height) && font.line_height > 0 &&
           isfinite(font.ascent) && isfinite(font.nominal_size) && font.nominal_size >= 0;
}
} // namespace detail
template<bool Kerned>
static UiPoint measure_text(const UiFont &font,const char *text,size_t bytes){
    float x = 0, width = 0, height = font.line_height;
    const UiGlyph *previous=nullptr;
    for (size_t offset = 0; offset < bytes;) {
        auto cp = ui_utf8_next(text, bytes, &offset);
        if (cp == '\n') {
            width = fmaxf(width, x);
            x = 0;
            previous=nullptr;
            height += font.line_height;
            if (!isfinite(height))
                return {};
            continue;
        }
        if (cp == '\r')
            continue;
        detail::GlyphPlacement placement{};
        if(!detail::glyph_placement<Kerned>(font,cp,&previous,&placement))return {};
        if(placement.glyph){
            x+=placement.advance;
            if(!isfinite(x))return {};
        }
    }
    return {fmaxf(width, x), height};
}
UiPoint ui_measure_text(const UiFont &font,const char *text,size_t bytes){
    if((bytes&&!text)||!detail::font_metrics_valid(font))return {};
    return font.kerning_count?measure_text<true>(font,text,bytes):measure_text<false>(font,text,bytes);
}
bool ui_fit_text_line(const UiFont &font,const char *text,size_t bytes,float available,UiTextFit *out){
    if(!out||(bytes&&!text)||!detail::font_metrics_valid(font)||!isfinite(available)||available<0)return false;
    const auto suffix=ui_measure_text(font,ui_ellipsis,sizeof(ui_ellipsis)-1);
    if(suffix.y<=0||!isfinite(suffix.x))return false;
    UiTextFit fit{};float advance=0;bool clipped=false;
    const UiGlyph *previous=nullptr;
    for(size_t offset=0;offset<bytes;){
        const auto cp=ui_utf8_next(text,bytes,&offset);
        if(cp=='\n'||cp=='\r'){clipped=true;break;}
        detail::GlyphPlacement placement{};
        if(!detail::glyph_placement(font,cp,&previous,&placement))return false;
        advance+=placement.advance;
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
    const UiGlyph *previous=nullptr;
    for(size_t offset=0;offset<bytes;){
        const size_t start=offset;const auto cp=ui_utf8_next(text,bytes,&offset);
        if(cp=='\r'||cp=='\n'){
            line={start,offset,advance};
            if(cp=='\r'&&offset<bytes&&text[offset]=='\n')++line.consumed;
            *out=line;return true;
        }
        detail::GlyphPlacement placement{};
        if(!detail::glyph_placement(font,cp,&previous,&placement))return false;
        const float next=advance+placement.advance;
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
bool detail::wrap_budget(const UiFont &font,float scale,float width,float height,WrapBudget *out){
    if(!out||!font_metrics_valid(font)||!isfinite(scale)||scale<=0||
       !isfinite(width)||width<0||!isfinite(height)||height<0)return false;
    const float line=font.line_height*scale;
    // A nonrepresentable scaled line is invalid, not a silently empty box.
    if(!isfinite(line)||line<=0)return false;
    const double n=floor(double(height)/line);
    const float native_width=float(fmin(double(FLT_MAX),double(width)/scale));
    *out={native_width,line,native_width<=0?0:n>=double(SIZE_MAX)?SIZE_MAX:size_t(n)};
    return true;
}
bool detail::wrapped_lines(const UiFont &font,const char *text,size_t bytes,float width,size_t max_lines,
                           WrappedMetrics *out,WrappedLineSink sink,void *user){
    if((!out&&!sink)||(bytes&&!text)||!font_metrics_valid(font)||!isfinite(width)||width<=0)return false;
    WrappedMetrics metrics{};size_t consumed=0;bool blank=bytes==0;
    while(metrics.lines<max_lines&&(consumed<bytes||blank)){
        UiWrappedLine line{};
        const size_t offset=consumed;
        if(offset<bytes){
            if(!ui_wrap_text_line(font,text+offset,bytes-offset,width,&line)||
               !line.consumed||line.consumed>bytes-offset||line.bytes>line.consumed)return false;
            consumed+=line.consumed;
            // A final explicit newline retains the final blank line.
            blank=consumed==bytes&&line.consumed>line.bytes&&
                (text[bytes-1]=='\n'||text[bytes-1]=='\r');
        }else blank=false;
        if(out){
            metrics.width=fmaxf(metrics.width,line.width);
            if(!metrics.lines)metrics.first_bytes=line.bytes;
        }
        if(sink&&!sink(user,offset,line,metrics.lines))return false;
        ++metrics.lines;
    }
    if(out)*out=metrics;
    return true;
}
} // namespace veingine::ui
