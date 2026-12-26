#include "veingine/assets/chain2d.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/assets/binary.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <unistd.h>
namespace a=veingine::assets;
namespace {
void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Chain asset: %s\n",label);exit(1);}}
struct Assets {a::AssetServer *server{};a::AssetTypeId type{};};
a::ChainImportLimits2D limits{1024,600000};
Assets make_assets(){
    Assets as{a::asset_server_create({nullptr,16,2,8,1,256,65536,262144,1024}),{}};
    check(as.server&&a::asset_register(as.server,a::chain2d_source_loader(&limits),&as.type)==a::ASSET_OK,"typed chain loader");return as;
}
void pump(Assets as){
    for(uint32_t i=0;i<5000&&a::asset_stats(as.server).pending;++i){a::asset_pump(as.server,8);usleep(1000);}
    check(!a::asset_stats(as.server).pending,"asset jobs complete");
}
a::AssetHandle request(Assets as,const char *path,const a::ChainData2D &data,uint64_t variant=0){
    uint8_t bytes[8192]{};const auto n=a::chain2d_asset_size(data.count);
    check(a::chain2d_asset_encode(bytes,sizeof(bytes),data,limits),"valid chain author encoded");
    a::AssetHandle h{};check(a::asset_request_memory(as.server,as.type,path,variant,bytes,n,&h)==a::ASSET_OK,"actual typed chain request");
    pump(as);check(a::asset_get(as.server,h,as.type),"actual ready geometry");return h;
}
const a::ChainPoint2D hill[]{{6,0},{2,0},{0,1},{-2,0},{-6,0}};
const a::ChainData2D terrain{hill,5,a::ChainKind2D::open,{8,0},{-8,0}};
void asset_validation(){
    uint8_t bytes[128];memset(bytes,0xa5,sizeof(bytes));uint8_t original[128];memcpy(original,bytes,sizeof(bytes));
    const a::ChainPoint2D crossing[]{{-2,-2},{2,2},{-2,2},{2,-2}};
    const a::ChainPoint2D square[]{{0,0},{2,0},{2,2},{0,2}};
    const a::ChainPoint2D reversed[]{{0,0},{2,0},{1,0}};
    const a::ChainPoint2D duplicate[]{{0,0},{1,1},{1,1}};
    const a::ChainPoint2D bad[]{{0,0},{NAN,0}};
    const a::ChainData2D invalid[]{
        {crossing,4,a::ChainKind2D::loop},{reversed,3,a::ChainKind2D::loop},{duplicate,3,a::ChainKind2D::loop},
        {bad,2,a::ChainKind2D::open,{-1,0},{2,0}},{hill,5,a::ChainKind2D::open,{6,0},{-8,0}},
        {hill,5,a::ChainKind2D::loop,{8,0},{}},{square,4,a::ChainKind2D::loop}};
    for(uint32_t i=0;i<sizeof(invalid)/sizeof(*invalid);++i){
        const auto cap=i==sizeof(invalid)/sizeof(*invalid)-1?a::ChainImportLimits2D{5,1}:limits;
        check(!a::chain2d_asset_encode(bytes,sizeof(bytes),invalid[i],cap)&&!memcmp(bytes,original,sizeof(bytes)),"self intersection, reversal, duplicate, NaN, ghost or work budget rejected atomically");
    }
    const auto as=make_assets();
    const auto n=a::chain2d_asset_size(terrain.count);check(a::chain2d_asset_encode(bytes,sizeof(bytes),terrain,limits),"open terrain bytes");
    for(uint32_t i=0;i<4;++i){
        uint8_t malformed[128]{};memcpy(malformed,bytes,n);size_t size=n;
        if(i==0)--size;
        if(i==1)a::write_u32_le(malformed,2);
        if(i==2)a::write_u32_le(malformed+8,UINT32_MAX);
        if(i==3)a::write_f32_le(malformed+28+8,NAN);
        a::AssetHandle h{};check(a::asset_request_memory(as.server,as.type,"malformed.chain",i,malformed,size,&h)==a::ASSET_OK,"real malformed worker input");pump(as);
        a::AssetInfo info{};check(a::asset_info(as.server,h,&info)==a::ASSET_OK&&info.state==a::ASSET_FAILED&&!a::asset_get(as.server,h,as.type),"malformed asset rejected by worker");
        check(a::asset_release(as.server,h)==a::ASSET_OK,"failed input release");
    }
    const auto h=request(as,"terrain.chain",terrain);
    const auto *ready=static_cast<const a::ChainData2D *>(a::asset_get(as.server,h,as.type));
    check(ready&&ready->count==5&&ready->vertices[2].y==1&&ready->min_edge_squared==4&&ready->radius_squared==64,"arena owns exact points and computed extrema");
    a::asset_release(as.server,h);a::asset_server_destroy(as.server);
}

void long_monotone_strip(){
    constexpr uint32_t count=100000;const a::ChainImportLimits2D budget{count,0};
    auto *points=static_cast<a::ChainPoint2D *>(calloc(count,sizeof(a::ChainPoint2D)));const size_t size=a::chain2d_asset_size(count);auto *bytes=malloc(size);
    check(points&&bytes,"large bounded author");
    for(uint32_t i=0;i<count;++i)points[i]={float(i),float(i%2)*.2f};
    const a::ChainData2D chain{points,count,a::ChainKind2D::open,{-1,0},{float(count),0}};
    check(a::chain2d_asset_encode(bytes,size,chain,budget),"100k strict monotonic points with zero quadratic pair budget");
    auto copy=budget;auto *server=a::asset_server_create({nullptr,1,1,1,1,128,size,3*size,1024});a::AssetTypeId type{};
    check(server&&a::asset_register(server,a::chain2d_source_loader(&copy),&type)==a::ASSET_OK,"large typed owner");
    a::AssetHandle h{};check(a::asset_request_memory(server,type,"large.chain",0,bytes,size,&h)==a::ASSET_OK,"100k actual bytes submitted");free(points);free(bytes);
    pump({server,type});const auto *ready=static_cast<const a::ChainData2D *>(a::asset_get(server,h,type));
    check(ready&&ready->count==count&&ready->vertices[count-1].x==float(count-1),"actual linear-path decode keeps every point");
    printf("Linear terrain import: %u authored points / %zu bytes, zero quadratic pair budget\n",count,size);
    check(a::asset_release(server,h)==a::ASSET_OK&&!a::asset_stats(server).payload_bytes,"large arena reclaimed");a::asset_server_destroy(server);
}
void large_shared_asset(){
    const auto as=make_assets();
    a::ChainPoint2D points[257]{};
    for(uint32_t i=0;i<257;++i)points[i]={float(i),float(i%2)*.2f};
    const a::ChainData2D chain{points,257,a::ChainKind2D::open,{-1,0},{257,0}};
    const auto h=request(as,"long.chain",chain,3);
    const auto h2=request(as,"long.chain",chain,3);
    a::AssetInfo info{};check(a::asset_info(as.server,h,&info)==a::ASSET_OK&&info.references==2&&h.slot==h2.slot&&h.generation==h2.generation,"one decoded variable-length asset shared");
    const auto *ready=static_cast<const a::ChainData2D *>(a::asset_get(as.server,h,as.type));
    check(ready&&ready->count==257&&ready->vertices[256].x==256&&ready->vertices[255].y==.2f&&ready->previous.x==-1&&ready->next.x==257,"all real ordered point/ghost data retained");
    check(a::asset_stats(as.server).publications==1,"one publication");
    const size_t payload=a::asset_stats(as.server).payload_bytes;
    check(a::asset_release(as.server,h)==a::ASSET_OK&&a::asset_release(as.server,h2)==a::ASSET_OK&&!a::asset_stats(as.server).payload_bytes,"last release frees arena");
    printf("Variable 257-point asset: one publication, %zu arena bytes, no residual payload\n",payload);
    a::asset_server_destroy(as.server);
}
}
int main(){asset_validation();large_shared_asset();long_monotone_strip();puts("AssetServer chain2d format PASS");}
