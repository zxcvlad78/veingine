#include "portrait_probe.hpp"
#include <GL/glew.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash::remote {
bool portrait_probe_open(PortraitProbe *p,const View &view){
    if(!p||p->pixels)return false;
    const auto &target=view.portrait.head.display;
    if(target.width<=0||target.height<=0||!target.color||size_t(target.width)>SIZE_MAX/8/size_t(target.height))return false;
    p->bytes=size_t(target.width)*target.height*4;
    p->pixels=static_cast<uint8_t *>(malloc(p->bytes*2));
    p->texture=target.color;return p->pixels!=nullptr;
}
void portrait_probe_close(PortraitProbe *p){if(p){free(p->pixels);*p={};}}
bool portrait_probe_sample(PortraitProbe &p,View &v,const server::Projection &projection,uint64_t selection){
    if(!p.pixels||view_portrait_texture(v,projection,selection)!=p.texture)return false;
    if(v.portrait.head.refreshed==p.refresh)return true;
    ActorVisualStats visual{};
    if(!view_visual_stats(v,projection,selection,&visual)||v.portrait.head.submitted==0||
       v.portrait.head.submitted>1+visual.wearables+visual.cosmetics+uint32_t(visual.cargo))return false;
    auto *current=p.pixels+size_t(p.samples%2)*p.bytes;
    if(!view_portrait_readback(v,current,p.bytes))return false;
    // At least the body and one actual worn mesh must be submitted rather
    // than a type icon. The selected subject is the same generational ECS proxy.
    if(v.portrait.head.submitted>p.submitted)p.submitted=v.portrait.head.submitted;
    if(p.samples){
        const auto *prior=p.pixels+size_t((p.samples-1)%2)*p.bytes;
        const bool changed=memcmp(current,prior,p.bytes)!=0;
        p.changes+=changed;
        p.pose_changes+=changed&&(visual.frame_a!=p.previous.frame_a||visual.frame_b!=p.previous.frame_b||visual.mix!=p.previous.mix);
    }
    p.previous=visual;p.refresh=v.portrait.head.refreshed;++p.samples;return true;
}
bool portrait_probe_resize(PortraitProbe &p,View &v,bool *ready){
    if(!ready||!p.pixels||v.portrait.head.display.color!=p.texture)return false;
    if(!p.resize_requested){
        p.original_width=v.w;p.original_height=v.h;
        // Test an actual SDL resize within the same authored UI limits.
        const int width=v.w>client_min_window_width?v.w-(v.w-client_min_window_width+1)/2:v.w;
        const int height=v.h>client_min_window_height?v.h-(v.h-client_min_window_height+1)/2:v.h;
        if((width==v.w&&height==v.h)||!SDL_SetWindowSize(v.assets->window.handle,width,height))return false;
        p.resize_requested=true;
    }else if(v.w!=p.original_width||v.h!=p.original_height)p.resize_observed=true;
    *ready=p.resize_observed;return true;
}
bool portrait_probe_released(uint32_t texture,uint32_t framebuffer){
    return texture&&framebuffer&&!glIsTexture(texture)&&!glIsFramebuffer(framebuffer);
}
bool portrait_probe_selection(PortraitProbe &p,View &v,const server::Projection &projection,uint64_t selection,uint64_t now,double seconds){
    if(!p.pixels||!p.resize_observed)return false;
    uint64_t other{};
    for(uint32_t i=0;i<projection.count;++i){
        const auto &row=projection.current[i];
        if(row.owned&&row.movable&&row.id!=selection){other=row.id;break;}
    }
    // Clear instead of showing the old face; render another actual selected
    // actor; the old identity must be unavailable even though target is reused.
    p.selection_lifecycle=other&&view_portrait(v,projection,0,now,seconds)&&!v.portrait.head.ready&&!view_portrait_texture(v,projection,selection)&&
        view_portrait(v,projection,other,now,seconds)&&view_portrait_texture(v,projection,other)==p.texture&&
        !view_portrait_texture(v,projection,selection)&&view_portrait(v,projection,selection,now,seconds)&&
        view_portrait_texture(v,projection,selection)==p.texture&&!view_portrait_texture(v,projection,other);
    return p.selection_lifecycle;
}
}
