#include "mesh_fixtures.hpp"
#include <stdlib.h>
#include <unistd.h>
#include <math.h>

namespace veingine::examples {
namespace a=veingine::assets;
namespace {
bool create_fixture(MeshFixture &f,uint32_t count,uint32_t limit,size_t source_bytes,size_t payload_bytes){
    f.server=a::asset_server_create({nullptr,count,1,limit,1,128,source_bytes,payload_bytes,512});
    f.handles=static_cast<a::AssetHandle *>(calloc(count,sizeof(a::AssetHandle)));
    return f.server&&f.handles&&a::asset_register(f.server,a::mesh_source_loader(false),&f.type)==a::ASSET_OK;
}
bool ready(MeshFixture &f,uint32_t first,uint32_t end,uint32_t limit){
    for(uint32_t attempt=0;attempt<5000&&a::asset_stats(f.server).pending;++attempt){a::asset_pump(f.server,limit);usleep(1000);}
    if(a::asset_stats(f.server).pending)return false;
    for(uint32_t i=first;i<end;++i)if(!a::asset_get(f.server,f.handles[i],f.type))return false;
    return true;
}
}
void mesh_fixture_destroy(MeshFixture *f){
    if(!f)return;
    a::asset_server_destroy(f->server);free(f->handles);*f={};
}
bool diamond_meshes(MeshFixture *f,uint32_t count){
    if(!f)return false;
    if(!count)return true;
    const uint32_t limit=count<64?count:64;
    if(!create_fixture(*f,count,limit,4096,size_t(count)*4096+limit*4096))return false;
    const a::MeshVertex vertices[]{
        {{-.65f,-.4f,0},{1,1,1},{0,-1,0}},{{0,-.4f,-.65f},{1,1,1},{0,-1,0}},
        {{.65f,-.4f,0},{1,1,1},{0,-1,0}},{{0,-.4f,.65f},{1,1,1},{0,-1,0}},
        {{-.65f,.4f,0},{1,1,1},{0,1,0}},{{0,.4f,-.65f},{1,1,1},{0,1,0}},
        {{.65f,.4f,0},{1,1,1},{0,1,0}},{{0,.4f,.65f},{1,1,1},{0,1,0}}
    };
    uint8_t bytes[16+sizeof(vertices)]{};
    if(!a::mesh_asset_encode(bytes,sizeof(bytes),vertices,sizeof(vertices)/sizeof(*vertices),1,nullptr,0,false))return false;
    for(uint32_t first=0;first<count;){
        const uint32_t end=count-first<limit?count:first+limit;
        for(uint32_t i=first;i<end;++i)if(a::asset_request_memory(f->server,f->type,diamond_key,i,bytes,sizeof(bytes),&f->handles[i])!=a::ASSET_OK)return false;
        if(!ready(*f,first,end,limit))return false;
        first=end;
    }
    return true;
}
bool grid_mesh(MeshFixture *f,uint32_t divisions,float extent){
    if(!f||!divisions||divisions>256||!isfinite(extent)||extent<=0)return false; // fixture-specific workload limit
    const uint32_t width=divisions+1,vertices=width*width,indices=divisions*divisions*6;
    const size_t size=a::mesh_asset_size(vertices,1,indices,false);
    if(!size||size>(SIZE_MAX-65536)/4||!create_fixture(*f,1,1,size,size*4+65536))return false;
    auto *v=static_cast<a::MeshVertex *>(calloc(vertices,sizeof(a::MeshVertex)));
    auto *idx=static_cast<uint32_t *>(calloc(indices,sizeof(uint32_t)));
    auto *bytes=static_cast<uint8_t *>(malloc(size));
    bool ok=false;
    if(v&&idx&&bytes){
        for(uint32_t z=0;z<width;++z)for(uint32_t x=0;x<width;++x)
            v[z*width+x]={{float(x)*2*extent/divisions-extent,0,float(z)*2*extent/divisions-extent},{1,1,1},{0,1,0}};
        uint32_t next=0;
        for(uint32_t z=0;z<divisions;++z)for(uint32_t x=0;x<divisions;++x){
            const uint32_t a=z*width+x,b=a+1,c=a+width,d=c+1;
            idx[next++]=a;idx[next++]=c;idx[next++]=b;idx[next++]=b;idx[next++]=c;idx[next++]=d;
        }
        ok=next==indices&&a::mesh_asset_encode(bytes,size,v,vertices,1,idx,indices,false)&&
            a::asset_request_memory(f->server,f->type,grid_key,0,bytes,size,&f->handles[0])==a::ASSET_OK;
    }
    free(bytes);free(idx);free(v);
    return ok&&ready(*f,0,1,1);
}
} // namespace veingine::examples
