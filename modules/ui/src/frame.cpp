#include "internal.hpp"
#include <math.h>
namespace veingine::ui {
namespace {
bool uv_valid(UiRect r){
    return isfinite(r.x)&&isfinite(r.y)&&isfinite(r.width)&&isfinite(r.height)&&
           isfinite(r.x+r.width)&&isfinite(r.y+r.height);
}
// Visible rail tiles are chosen by index, not by incrementing a floating
// coordinate. Clip is applied by the ordinary draw stream; huge offscreen
// lengths do not cause unbounded loops.
bool rail(UiContext *ctx,const Frame &frame,UiRect rect,UiRect uv,bool horizontal,double span){
    const auto visible=detail::intersection(rect,ctx->clips[ctx->clip_count-1]);
    if(visible.width<=0||visible.height<=0)return true;
    const double origin=horizontal?rect.x:rect.y,length=horizontal?rect.width:rect.height;
    const double begin=horizontal?visible.x:visible.y,extent=horizontal?visible.width:visible.height;
    const double first=floor(fmax(0.,begin-origin)/span);
    const double end=ceil(fmin(length,begin-origin+extent)/span);
    // Values beyond the exact integer range cannot be addressed reliably.
    if(!isfinite(first)||!isfinite(end)||end>0x1p53||end-first>double((ctx->config.max_vertices-ctx->vertex_count)/6))
        return detail::fail(ctx,UI_LIMIT);
    for(double i=first;i<end;++i){
        const double offset=i*span;
        const double n=fmin(span,length-offset);
        if(n<=0)break;
        auto tile=rect;auto sample=uv;
        if(horizontal){tile.x=float(origin+offset);tile.width=float(n);sample.width*=float(n/span);}
        else{tile.y=float(origin+offset);tile.height=float(n);sample.height*=float(n/span);}
        if(!ui_image(ctx,tile,sample,frame.texture,frame.tint))return false;
    }
    return true;
}
}
bool ui_frame_valid(const Frame &f){
    return f.texture&&detail::color_valid(f.tint)&&isfinite(f.border)&&f.border>=0&&
           isfinite(f.corner_ratio)&&f.corner_ratio>=1&&isfinite(f.rail_ratio)&&f.rail_ratio>0&&
           uv_valid(f.center)&&uv_valid(f.horizontal)&&uv_valid(f.vertical)&&uv_valid(f.top_left)&&
           uv_valid(f.top_right)&&uv_valid(f.bottom_left)&&uv_valid(f.bottom_right);
}
bool ui_frame(UiContext *ctx,UiRect r,const Frame &f){
    if(!detail::active_frame(ctx))return false;
    if(!detail::rect_valid(r)||!ui_frame_valid(f))return detail::fail(ctx,UI_INVALID);
    const auto visible=detail::intersection(r,ctx->clips[ctx->clip_count-1]);
    if(visible.width<=0||visible.height<=0||f.tint.a==0)return true;
    if(!ui_image(ctx,r,f.center,f.texture,f.tint))return false;
    const double edge=fmin(f.border,fmin(r.width,r.height)*.5/double(f.corner_ratio));
    const float e=float(edge),corner=float(edge*f.corner_ratio);
    if(e<=0||corner<=0)return true;
    const double span=edge*f.rail_ratio;
    const float w=fmaxf(0,r.width-2*corner),h=fmaxf(0,r.height-2*corner);
    const float right=r.x+r.width,bottom=r.y+r.height;
    return rail(ctx,f,{r.x+corner,r.y,w,e},f.horizontal,true,span)&&
           rail(ctx,f,{r.x+corner,bottom-e,w,e},f.horizontal,true,span)&&
           rail(ctx,f,{r.x,r.y+corner,e,h},f.vertical,false,span)&&
           rail(ctx,f,{right-e,r.y+corner,e,h},f.vertical,false,span)&&
           ui_image(ctx,{r.x,r.y,corner,corner},f.top_left,f.texture,f.tint)&&
           ui_image(ctx,{right-corner,r.y,corner,corner},f.top_right,f.texture,f.tint)&&
           ui_image(ctx,{r.x,bottom-corner,corner,corner},f.bottom_left,f.texture,f.tint)&&
           ui_image(ctx,{right-corner,bottom-corner,corner,corner},f.bottom_right,f.texture,f.tint);
}
}
