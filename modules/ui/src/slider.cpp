#include "tree_internal.hpp"
#include "veingine/ecs/component.hpp"
#include <math.h>

namespace veingine::ui::tree_detail {
bool slider_valid(const Slider &s){
    return isfinite(s.minimum)&&isfinite(s.maximum)&&s.maximum>=s.minimum&&isfinite(s.value)&&
        s.value>=s.minimum&&s.value<=s.maximum&&isfinite(s.step)&&s.step>=0&&
        isfinite(s.keyboard_step)&&s.keyboard_step>=0&&(s.maximum==s.minimum||s.step>0||s.keyboard_step>0);
}
bool slider_style_valid(const SliderStyle &s){
    const UiColor colors[]{s.track,s.fill,s.thumb,s.hover,s.active,s.disabled_track,s.disabled_fill,
                           s.disabled_thumb,s.border,s.focus_border};
    for(auto color:colors)if(!detail::color_valid(color))return false;
    return isfinite(s.track_height)&&s.track_height>=0&&isfinite(s.thumb_width)&&s.thumb_width>=0&&
           isfinite(s.border_width)&&s.border_width>=0;
}
namespace {
const SliderStyle *style(const UiTree *t,const Record &r){
    return static_cast<const SliderStyle *>(ecs::ecs_get_const(t->world,r.entity,t->ids.slider_style));
}
float quantize(const Slider &s,double value){
    const double lo=s.minimum,hi=s.maximum;
    if(value<=lo)return s.minimum;
    if(value>=hi)return s.maximum;
    if(s.step>0){
        const double snapped=fmin(hi,lo+round((value-lo)/s.step)*s.step);
        // An incomplete final step has a reachable upper endpoint, also
        // considered when selecting the nearest value.
        value=(hi-value<=fabs(snapped-value))?hi:snapped;
    }
    return float(value);
}
float move(const Slider &s,int direction){
    const double lo=s.minimum,hi=s.maximum;
    if(!s.step)return quantize(s,double(s.value)+direction*double(s.keyboard_step));
    if(s.value==s.maximum&&direction<0){
        double last=lo+(ceil((hi-lo)/s.step)-1)*s.step;
        if(float(last)>=s.maximum)last=lo+(ceil((hi-lo)/s.step)-2)*s.step;
        return float(fmax(lo,last));
    }
    const double index=round((double(s.value)-lo)/s.step);
    return quantize(s,lo+(index+direction)*s.step);
}
float thumb_width(UiRect r,const SliderStyle *s){return s?fminf(s->thumb_width,r.width):0;}
bool set_value(Slider &s,float value){
    if(s.value!=value){s.value=value;s.changed=true;}
    return true;
}
}
bool slider_input(UiTree *t,Record &r,const UiInput &in,bool pointer){
    auto &s=*r.slider;
    if(!slider_valid(s))return false;
    if(r.disabled||s.minimum==s.maximum)return true;
    if(pointer){
        const auto *skin=style(t,r);if(skin&&!slider_style_valid(*skin))return false;
        const UiRect content=r.computed.content;
        const double thumb=thumb_width(content,skin),travel=double(content.width)-thumb;
        if(travel<=0)return true;
        const double ratio=fmin(1,fmax(0,(double(in.mouse.x)-content.x-thumb*.5)/travel));
        return set_value(s,quantize(s,double(s.minimum)+(double(s.maximum)-s.minimum)*ratio));
    }
    if(in.keys_pressed&UI_HOME)return set_value(s,s.minimum);
    if(in.keys_pressed&UI_END)return set_value(s,s.maximum);
    if(in.keys_pressed&UI_LEFT)return set_value(s,move(s,-1));
    if(in.keys_pressed&UI_RIGHT)return set_value(s,move(s,1));
    return true;
}
bool slider_draw(const UiTree *t,const Record &r,UiContext *ctx){
    const Slider &s=*r.slider;
    if(!slider_valid(s))return false;
    const SliderStyle *skin=style(t,r);
    if(skin&&!slider_style_valid(*skin))return false;
    const auto &palette=ctx->config.style;
    const SliderStyle fallback{palette.normal,palette.accent,palette.accent,palette.hover,palette.active,
        palette.panel,palette.normal,palette.normal,palette.border,palette.accent,0,0,palette.border_width};
    const SliderStyle &v=skin?*skin:fallback;
    const UiRect c=r.computed.content;
    if(c.width<=0||c.height<=0)return true;
    const float thumb=thumb_width(c,&v),travel=c.width-thumb;
    const float height=v.track_height?fminf(v.track_height,c.height):c.height;
    const float fraction=s.minimum==s.maximum?0.f:float((double(s.value)-s.minimum)/(double(s.maximum)-s.minimum));
    const UiRect track{c.x+thumb*.5f,c.y+(c.height-height)*.5f,travel,height};
    const UiColor track_color=r.disabled?v.disabled_track:r.interaction->held?v.active:r.interaction->hovered?v.hover:v.track;
    const UiColor fill_color=r.disabled?v.disabled_fill:v.fill;
    const UiColor thumb_color=r.disabled?v.disabled_thumb:v.thumb;
    const UiColor border=same(r.entity,t->focused)&&!r.disabled?v.focus_border:v.border;
    if(!ui_push_clip(ctx,c))return false;
    bool ok=ui_fill(ctx,track,track_color)&&ui_fill(ctx,{track.x,track.y,track.width*fraction,track.height},fill_color);
    if(ok&&thumb>0)ok=ui_fill(ctx,{c.x+travel*fraction,c.y,thumb,c.height},thumb_color);
    if(ok&&v.border_width>0)ok=ui_border(ctx,c,v.border_width,border);
    const bool popped=ui_pop_clip(ctx);
    return ok&&popped;
}
} // namespace veingine::ui::tree_detail
