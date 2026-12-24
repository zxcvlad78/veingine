#include "conversion.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/assets/server.hpp"
#include <errno.h>
#include <sys/stat.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
namespace {
using namespace veingine::assets;
bool load(AssetServer *server,AssetTypeId type,const char *key,AssetHandle *handle){
    if(asset_request(server,type,key,0,handle)!=ASSET_OK)return false;
    AssetInfo info{};
    for(unsigned i=0;i<10000;++i){
        asset_pump(server,4);
        if(asset_info(server,*handle,&info)!=ASSET_OK)return false;
        if(!info.pending)return info.state==ASSET_READY;
        const timespec delay{0,1000000};nanosleep(&delay,nullptr);
    }
    return false;
}
bool compare(const MeshData &original,const MeshData &copy){
    if(original.frames!=1||copy.frames!=1||!original.textured||!copy.textured||copy.index_count||!original.index_count||copy.count!=original.index_count)return false;
    const auto *a=static_cast<const TexturedMeshVertex *>(original.vertices),*b=static_cast<const TexturedMeshVertex *>(copy.vertices);
    float normal_error=0;
    for(uint32_t corner=0;corner<original.index_count;++corner){
        const auto &v=a[original.indices[corner]],&w=b[corner];
        for(unsigned j=0;j<3;++j){
            if(v.vertex.position[j]!=w.vertex.position[j])return false;
            const float n=fabsf(v.vertex.normal[j]-w.vertex.normal[j]);if(n>normal_error)normal_error=n;
        }
        for(unsigned j=0;j<2;++j)if(v.uv[j]!=w.uv[j])return false;
    }
    printf("OBJ parity: %u authored indexed vertices -> %u expanded corners, %u triangles, exact position/UV/winding, max normalized normal error %.9g\n",original.count,copy.count,copy.count/3,double(normal_error));
    return normal_error<2e-6f;
}
bool refuses(const char *root){
    using namespace veingine::tools::mesh_conversion;
    constexpr size_t mib=1024u*1024u;
    char source[4096],dest[4096],link[4096],multi[4096],fifo[4096];
    auto path=[&](char *out,const char *name){const int n=snprintf(out,4096,"%s/%s",root,name);return n>0&&n<4096;};
    if(!path(source,"source.mesh")||!path(dest,"limited.obj")||!path(link,"source-link.mesh")||!path(multi,"multi.mesh")||!path(fifo,"pipe.mesh"))return false;
    const Limits normal{256*mib,128*mib,256*mib,4096},tiny_output{256*mib,128*mib,32,4096},tiny_source{16,128*mib,256*mib,4096};
    if(convert(Direction::export_obj,source,dest,tiny_output).status!=ASSET_LIMIT||access(dest,F_OK)==0||
       convert(Direction::export_obj,source,dest,tiny_source).status!=ASSET_LIMIT||access(dest,F_OK)==0||
       convert(Direction::import_obj,source,dest,normal).status!=ASSET_INVALID||access(dest,F_OK)==0||
       symlink(source,link)!=0||mkfifo(fifo,S_IRUSR|S_IWUSR)!=0)return false;
    const auto linked=convert(Direction::export_obj,link,dest,normal),pipe=convert(Direction::export_obj,fifo,dest,normal);
    if(linked.status!=ASSET_IO||pipe.status!=ASSET_IO||access(dest,F_OK)==0)return false;
    // Valid native two-frame mesh; exporter must refuse silently dropping animation.
    const MeshVertex vertices[]{
        {{0,0,0},{1,1,1},{0,0,1}},{{1,0,0},{1,1,1},{0,0,1}},{{0,1,0},{1,1,1},{0,0,1}},
        {{0,0,1},{1,1,1},{0,0,1}},{{1,0,1},{1,1,1},{0,0,1}},{{0,1,1},{1,1,1},{0,0,1}}
    };
    unsigned char bytes[16+sizeof(vertices)];
    if(!mesh_asset_encode(bytes,sizeof(bytes),vertices,3,2,nullptr,0,false))return false;
    FILE *f=fopen(multi,"wbx");if(!f)return false;const bool written=fwrite(bytes,1,sizeof(bytes),f)==sizeof(bytes);const int closed=fclose(f);
    if(!written||closed||convert(Direction::export_obj,multi,dest,normal).status!=ASSET_DECODE||access(dest,F_OK)==0)return false;
    printf("OBJ conversion limits: output and source caps, wrong suffix, source symlink/FIFO and multi-frame refused; no destination published.\n");
    return true;
}
bool verify(const char *root){
    constexpr size_t mib=1024u*1024u;
    AssetServer *server=asset_server_create({root,2,1,2,1,4096,256*mib,128*mib,64*1024});
    if(!server)return false;
    AssetTypeId type{};AssetHandle a{},b{};
    bool ok=asset_register(server,mesh_source_loader(true),&type)==ASSET_OK&&load(server,type,"source.mesh",&a)&&load(server,type,"roundtrip.mesh",&b);
    if(ok){const auto *first=asset_get<MeshData>(server,{a,type}),*second=asset_get<MeshData>(server,{b,type});ok=first&&second&&compare(*first,*second);}
    asset_server_destroy(server);return ok;
}
}
int main(int argc,char **argv){
    if(argc!=2)return 2;
    return verify(argv[1])&&refuses(argv[1])?0:1;
}
