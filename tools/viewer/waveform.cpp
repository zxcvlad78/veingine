#include "waveform.hpp"
#include <math.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
namespace veingine::tools::viewer {
namespace {
using namespace assets;
constexpr size_t rgba_bytes=size_t(waveform_width)*waveform_height*4;
struct WaveformStaging {WaveformMeta meta;uint8_t pixels[rgba_bytes];};
const char waveform_tag{};
struct Rgb {uint8_t r,g,b;};
void pixel(uint8_t *rgba,uint32_t x,uint32_t y,Rgb color){auto *p=rgba+(size_t(y)*waveform_width+x)*4;p[0]=color.r;p[1]=color.g;p[2]=color.b;p[3]=255;}
uint32_t amplitude_row(float value,uint32_t top,uint32_t height){
    return top+uint32_t(lroundf((1.f-value)*.5f*float(height-1)));
}
template<PcmEncoding encoding>
AssetError decode(const AssetInput &input,AssetArena *arena,void *,void **out){
    if(!out)return {ASSET_INVALID,0};
    void *payload{};const auto loader=pcm_source_loader(encoding);
    const auto status=loader.decode(input,arena,loader.user,&payload);
    if(status.status!=ASSET_OK)return status;
    // Stack envelope is fixed size, reused for all source lengths. Full decoded PCM
    // is in worker staging, never retained in the resident waveform asset.
    WaveformEnvelope envelope{};
    if(!payload||!waveform_reduce(*static_cast<const PcmData *>(payload),&envelope))return {ASSET_DECODE,0};
    auto *staging=static_cast<WaveformStaging *>(asset_allocate(arena,sizeof(WaveformStaging),alignof(WaveformStaging)));
    if(!staging)return {asset_allocation_status(arena),0};
    staging->meta=envelope.meta;
    if(!waveform_raster(envelope,staging->pixels,sizeof(staging->pixels)))return {ASSET_DECODE,0};
    *out=staging;return {ASSET_OK,0};
}
AssetError finalize(const void *payload,AssetArena *arena,void *,void **out){
    if(!payload||!out)return {ASSET_FINALIZE,0};
    auto *image=static_cast<WaveformTexture *>(asset_allocate(arena,sizeof(WaveformTexture),alignof(WaveformTexture)));
    if(!image)return {asset_allocation_status(arena),0};
    *image={};*out=image;const auto &staging=*static_cast<const WaveformStaging *>(payload);
    graphics::RenderError error{};
    if(!graphics::texture_create(&image->texture,int(waveform_width),int(waveform_height),graphics::TextureFormat::rgba8,
                                graphics::TextureFilter::nearest,staging.pixels,&error))return {ASSET_FINALIZE,0};
    image->meta=staging.meta;return {ASSET_OK,0};
}
void destroy(void *payload,void *){graphics::texture_destroy(&static_cast<WaveformTexture *>(payload)->texture);}
PreviewResult show(void *,AssetHandle,const void *payload,PreviewImage *result,assets::AssetError *){
    const auto *image=static_cast<const WaveformTexture *>(payload);
    if(!image||!image->texture.id||!image->meta.rate)return PreviewResult::failed;
    const auto &m=image->meta;
    *result={image->texture.id,image->texture.width,image->texture.height};
    snprintf(result->detail,sizeof(result->detail),"%.3f s · %u Hz · %u ch · peak %.4f",double(m.frames)/m.rate,m.rate,m.channels,double(m.peak));
    return PreviewResult::ready;
}
}
bool waveform_reduce(const assets::PcmData &pcm,WaveformEnvelope *out){
    if(!out||!pcm.samples||!pcm.frames||!pcm.rate||pcm.rate>INT_MAX||(pcm.channels!=1&&pcm.channels!=2)||
       !assets::pcm_asset_size(pcm.frames,pcm.channels))return false;
    WaveformEnvelope next{};next.meta={pcm.frames,pcm.rate,pcm.channels,0};
    for(uint32_t x=0;x<waveform_width;++x){
        const uint32_t begin=uint32_t(uint64_t(x)*pcm.frames/waveform_width);
        uint32_t end=uint32_t(uint64_t(x+1)*pcm.frames/waveform_width);
        if(end<=begin)end=begin+1;
        for(uint32_t ch=0;ch<pcm.channels;++ch){
            float lo=1,hi=-1;
            for(uint32_t i=begin;i<end;++i){const float v=pcm.samples[size_t(i)*pcm.channels+ch];
                if(!isfinite(v)||v<-1||v>1)return false;
                if(v<lo)lo=v;
                if(v>hi)hi=v;
            }
            next.bins[ch][x]={lo,hi};const float peak=fmaxf(fabsf(lo),fabsf(hi));
            if(peak>next.meta.peak)next.meta.peak=peak;
        }
    }
    *out=next;return true;
}
bool waveform_raster(const WaveformEnvelope &env,uint8_t *rgba,size_t bytes){
    if(!rgba||bytes<rgba_bytes||(env.meta.channels!=1&&env.meta.channels!=2)||!env.meta.frames||!env.meta.rate||
       !isfinite(env.meta.peak)||env.meta.peak<0||env.meta.peak>1)return false;
    const uint32_t lane_height=waveform_height/env.meta.channels;
    const Rgb background{17,26,36},grid{33,47,59},baseline{52,69,82};
    const Rgb colors[waveform_max_channels]{{70,203,219},{111,176,238}};
    // Validate all amplitudes before writing pixels.
    for(uint32_t ch=0;ch<env.meta.channels;++ch)for(const auto &b:env.bins[ch])
        if(!isfinite(b.min)||!isfinite(b.max)||b.min<-1||b.max>1||b.min>b.max)return false;
    for(uint32_t y=0;y<waveform_height;++y)for(uint32_t x=0;x<waveform_width;++x){
        const uint32_t local=y%lane_height;
        const bool horizontal=local==0||local==lane_height-1||local==lane_height/4||local==3*lane_height/4;
        const bool vertical=x%(waveform_width/8)==0;
        pixel(rgba,x,y,local==lane_height/2?baseline:horizontal||vertical?grid:background);
    }
    for(uint32_t ch=0;ch<env.meta.channels;++ch)for(uint32_t x=0;x<waveform_width;++x){
        const auto &b=env.bins[ch][x];const uint32_t top=ch*lane_height;
        const uint32_t first=amplitude_row(b.max,top,lane_height),last=amplitude_row(b.min,top,lane_height);
        for(uint32_t y=first;y<=last;++y)pixel(rgba,x,y,colors[ch]);
    }
    return true;
}
assets::AssetLoader waveform_asset_loader(assets::PcmEncoding encoding){
    switch(encoding){
    case assets::PcmEncoding::native:return {decode<assets::PcmEncoding::native>,finalize,destroy,nullptr,&waveform_tag};
    case assets::PcmEncoding::wav:return {decode<assets::PcmEncoding::wav>,finalize,destroy,nullptr,&waveform_tag};
    }
    return {};
}
bool waveform_register(assets::AssetServer *server,assets::PcmEncoding encoding,PreviewType *out){
    assets::AssetTypeId type{};
    if(!out||assets::asset_register(server,waveform_asset_loader(encoding),&type)!=assets::ASSET_OK)return false;
    *out={encoding==assets::PcmEncoding::wav?".wav":".pcm","Waveform",type,show};return true;
}
}
