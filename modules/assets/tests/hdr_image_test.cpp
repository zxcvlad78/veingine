#include "veingine/assets/hdr_image.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/assets/pack.hpp"
#include "veingine/assets/server.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace a=veingine::assets;
namespace {
void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"HDR image: %s\n",label);exit(1);}
}
constexpr a::HdrImageShape shape{4,4,3,6,3};
constexpr size_t count=(16+4+1)*6*3,wire_size=28+count*2;
void fill(uint16_t (&samples)[count]){
    const uint16_t values[]{0,0x8000,1,0x3c00,0x4000,0x7bff,0x3800,0x0400};
    for(size_t i=0;i<count;++i)samples[i]=values[i%(sizeof(values)/sizeof(*values))];
}
a::AssetInfo await(a::AssetServer *server,a::AssetHandle h){
    a::AssetInfo info{};
    for(uint32_t i=0;i<3000;++i){
        a::asset_pump(server,4);check(a::asset_info(server,h,&info)==a::ASSET_OK,"asset info");
        if(!info.pending)return info;
        usleep(1000);
    }
    check(false,"asset completion");return {};
}
void exact(a::AssetServer *server,a::AssetTypeId type,a::AssetHandle h,const uint16_t *samples){
    const auto *image=static_cast<const a::HdrImageData *>(a::asset_get(server,h,type));
    check(image&&image->shape.width==shape.width&&image->shape.height==shape.height&&image->shape.levels==shape.levels&&
          image->shape.faces==shape.faces&&image->shape.channels==shape.channels&&image->sample_count==count&&
          !memcmp(image->samples,samples,count*sizeof(uint16_t))&&a::hdr_image_data_valid(*image),"exact native half image");
}
void file(const char *path,const void *bytes,size_t size){
    FILE *f=fopen(path,"wb");check(f&&fwrite(bytes,1,size,f)==size&&!fclose(f),"write authored file");
}
void release(a::AssetServer *server,a::AssetHandle h){
    check(a::asset_release(server,h)==a::ASSET_OK&&!a::asset_stats(server).payload_bytes&&!a::asset_stats(server).entries&&
          a::asset_server_destroy(server)==a::ASSET_OK,"exact resident retirement");
}
void layout_control(){
    a::HdrImageLevel levels[3]{};size_t total{};
    check(a::hdr_image_layout(shape,levels,3,&total)&&total==count&&
          levels[0].width==4&&levels[0].height==4&&levels[0].face_samples==48&&levels[0].offset==0&&
          levels[1].width==2&&levels[1].height==2&&levels[1].face_samples==12&&levels[1].offset==288&&
          levels[2].width==1&&levels[2].height==1&&levels[2].face_samples==3&&levels[2].offset==360,
          "exact cube level offsets");
    const a::HdrImageShape rectangle{3,5,3,1,2};
    check(a::hdr_image_layout(rectangle,levels,3,&total)&&total==36&&levels[1].width==1&&levels[1].height==2&&
          levels[2].width==1&&levels[2].height==1&&levels[2].offset==34,"non-power-of-two 2D legal prefix");
    const a::HdrImageShape invalid[]{{0,4,1,6,3},{4,3,1,6,3},{4,4,0,6,3},{4,4,4,6,3},
        {4,4,1,2,3},{4,4,1,6,0},{4,4,1,6,5},{UINT32_MAX,UINT32_MAX,1,6,4},{1,1,33,1,1}};
    const auto before=levels[0];total=91;
    for(const auto &s:invalid)
        check(!a::hdr_image_layout(s,levels,3,&total)&&total==91&&levels[0].width==before.width&&levels[0].height==before.height&&
              levels[0].face_samples==before.face_samples&&levels[0].offset==before.offset&&
              !a::hdr_image_native_size(s),"invalid layout leaves output unchanged");
    check(!a::hdr_image_layout(shape,levels,2,&total)&&total==91&&!a::hdr_image_layout(shape,nullptr,0,nullptr),
          "short layout output and missing total rejected");
}
}
int main(){
    layout_control();
    uint16_t samples[count]{};fill(samples);
    const a::HdrImageData data{shape,samples,count};
    uint8_t wire[wire_size]{},bad[wire_size+1]{};
    check(a::hdr_image_native_size(shape)==wire_size&&a::hdr_image_encode_native(data,wire,sizeof(wire))&&
          !memcmp(wire,"VH16",4)&&a::read_u32_le(wire+4)==1&&a::read_u32_le(wire+8)==4&&
          a::read_u32_le(wire+12)==4&&a::read_u32_le(wire+16)==3&&a::read_u32_le(wire+20)==6&&
          a::read_u32_le(wire+24)==3,"canonical native header");
    for(size_t i=0;i<count;++i)check(a::read_u16_le(wire+28+i*2)==samples[i],"all exact LE half samples");
    uint16_t overlap[wire_size/2+4]{};
    memcpy(overlap,samples,sizeof(samples));
    const a::HdrImageData aliased{shape,overlap,count};
    check(a::hdr_image_encode_native(aliased,overlap,sizeof(overlap))&&!memcmp(overlap,wire,wire_size),"in-place native export");
    memset(bad,0x9b,sizeof(bad));
    const uint16_t prohibited[]{0x7c00,0xfc00,0x7e01,0x8001,0xbc00};
    const uint16_t old=samples[0];
    for(uint16_t v:prohibited){
        samples[0]=v;
        check(!a::hdr_image_encode_native(data,bad,sizeof(bad)),"reject nonfinite or negative native sample");
        for(uint8_t b:bad)check(b==0x9b,"failed encode atomic output");
    }
    samples[0]=old;
    check(!a::hdr_image_encode_native(data,bad,wire_size-1),"short encoder destination");

    // Real AssetServer memory, file and immutable vngpck paths.
    char root[]="/tmp/vng-hdr-image-XXXXXX";check(mkdtemp(root),"confined test directory");
    char source[256]{},archive[256]{};
    snprintf(source,sizeof(source),"%s/light.hdr16",root);snprintf(archive,sizeof(archive),"%s/light.vngpck",root);
    file(source,wire,wire_size);
    const char *keys[]{"light.hdr16"};const a::PackLimits pack_limits{4,4096,128,4096,32768};
    check(a::asset_pack_write(root,archive,keys,1,pack_limits).status==a::ASSET_OK,"pack real HDR data");
    const a::AssetConfig config{root,8,2,4,1,128,4096,32768,256};
    auto *disk=a::asset_server_create(config);
    a::AssetTypeId type{};
    check(disk&&a::asset_register(disk,a::hdr_image_asset_loader(),&type)==a::ASSET_OK&&
          a::asset_type_matches(disk,type,a::hdr_image_asset_type_tag()),"native CPU type tag");
    a::AssetHandle h{};
    check(a::asset_request(disk,type,"light.hdr16",0,&h)==a::ASSET_OK&&await(disk,h).state==a::ASSET_READY,"disk HDR");
    exact(disk,type,h,samples);
    memcpy(bad,wire,wire_size);
    // Each malformed candidate is independently admitted as a worker job;
    // decode must fail without a resident sample copy or stale publication.
    const uint32_t offsets[]{0,4,8,16,20,24,28};
    const uint32_t values[]{0,2,0,4,2,5,0x7c00};
    a::AssetHandle invalid_variant{};
    check(a::asset_request_memory(disk,type,"variant",1,wire,wire_size,&invalid_variant)==a::ASSET_OK&&
          await(disk,invalid_variant).error.status==a::ASSET_DECODE&&a::asset_release(disk,invalid_variant)==a::ASSET_OK,
          "unsupported variant rejected");
    // Zero-variant malformed inputs test the parser itself rather than
    // just the intentionally unsupported variant.
    for(uint32_t i=0;i<sizeof(offsets)/sizeof(*offsets);++i){
        memcpy(bad,wire,wire_size);
        if(offsets[i]==28)a::write_u16_le(bad+28,uint16_t(values[i]));
        else a::write_u32_le(bad+offsets[i],values[i]);
        a::AssetHandle invalid{};
        check(a::asset_request_memory(disk,type,"bad",0,bad,wire_size,&invalid)==a::ASSET_OK&&
              await(disk,invalid).error.status==a::ASSET_DECODE&&a::asset_release(disk,invalid)==a::ASSET_OK,
              "invalid wire parser control");
    }
    const size_t lengths[]{wire_size-1,wire_size+1};
    for(size_t size:lengths){
        memcpy(bad,wire,wire_size);a::AssetHandle invalid{};
        check(a::asset_request_memory(disk,type,"length",0,bad,size,&invalid)==a::ASSET_OK&&
              await(disk,invalid).error.status==a::ASSET_DECODE&&a::asset_release(disk,invalid)==a::ASSET_OK,"exact wire length");
    }
    a::AssetHandle memory{};
    check(a::asset_request_memory(disk,type,"memory",0,wire,wire_size,&memory)==a::ASSET_OK&&
          await(disk,memory).state==a::ASSET_READY,"native memory decode");
    exact(disk,type,memory,samples);check(a::asset_release(disk,memory)==a::ASSET_OK,"memory release");
    release(disk,h);
    auto packed_config=config;packed_config.root=nullptr;
    auto *packed=a::asset_server_create_packed(packed_config,archive,pack_limits);
    check(packed&&a::asset_register(packed,a::hdr_image_asset_loader(),&type)==a::ASSET_OK&&
          a::asset_request(packed,type,"light.hdr16",0,&h)==a::ASSET_OK&&await(packed,h).state==a::ASSET_READY,"packed HDR decode");
    exact(packed,type,h,samples);release(packed,h);
    check(!unlink(source)&&!unlink(archive)&&!rmdir(root),"fixture cleanup");
    printf("HDR16: %zu exact native samples, %zu canonical bytes; cube and 2D mip layout, disk/memory/pack, invalid versions/shapes/samples/variants.\n",count,wire_size);
}
