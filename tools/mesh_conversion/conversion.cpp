#include "conversion.hpp"
#include "veingine/assets/file.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/assets/server.hpp"
#include <errno.h>
#include <float.h>
#include <locale.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
namespace veingine::tools::mesh_conversion {
namespace {
using namespace assets;
bool suffix(const char *p,const char *expected){const char *ext=strrchr(p,'.');return ext&&!strcmp(ext,expected);}
AssetError load(AssetServer *server,const char *key,AssetTypeId *type,AssetHandle *handle){
    auto status=asset_register(server,mesh_source_loader(true),type);
    if(status==ASSET_OK)status=asset_request(server,*type,key,0,handle);
    if(status!=ASSET_OK)return {status,0};
    AssetInfo info{};
    for(;;){
        asset_pump(server,1);status=asset_info(server,*handle,&info);
        if(status!=ASSET_OK)return {status,0};
        if(!info.pending)return info.state==ASSET_READY?AssetError{ASSET_OK,0}:info.error;
        const timespec delay{0,1000000};nanosleep(&delay,nullptr);
    }
}
const MeshVertex &vertex(const MeshData &m,uint32_t i){
    return m.textured?static_cast<const TexturedMeshVertex *>(m.vertices)[i].vertex:static_cast<const MeshVertex *>(m.vertices)[i];
}
struct Output {const MeshData *mesh;size_t budget;AssetError result;};
bool write_native(FILE *file,void *opaque){
    auto &o=*static_cast<Output *>(opaque);const auto &m=*o.mesh;
    const size_t size=mesh_asset_size(m.count,m.frames,m.index_count,m.textured);
    if(!size||size>o.budget){o.result={ASSET_LIMIT,0};return false;}
    auto *bytes=malloc(size);
    if(!bytes){o.result={ASSET_MEMORY,0};return false;}
    const bool encoded=mesh_asset_encode(bytes,size,m.vertices,m.count,m.frames,m.indices,m.index_count,m.textured);
    const bool ok=encoded&&fwrite(bytes,1,size,file)==size;
    if(!encoded)o.result={ASSET_DECODE,0};else if(!ok)o.result={ASSET_IO,errno};
    free(bytes);return ok;
}
template <typename... Args> bool line(FILE *file,Output &o,const char *format,Args... args){
    // All supported line formats have fixed small token counts and bounded numbers.
    char text[256];const int n=snprintf(text,sizeof(text),format,args...);
    if(n<0||size_t(n)>=sizeof(text)||size_t(n)>o.budget){o.result={ASSET_LIMIT,0};return false;}
    if(fwrite(text,1,size_t(n),file)!=size_t(n)){o.result={ASSET_IO,errno};return false;}
    o.budget-=size_t(n);return true;
}
bool write_obj(FILE *file,void *opaque){
    auto &o=*static_cast<Output *>(opaque);const auto &m=*o.mesh;
    // The calling worker has installed the C numeric locale (OBJ decimal dot).
    if(!line(file,o,"# Veingine static triangle geometry; vertex colors and materials omitted.\n"))return false;
    for(uint32_t i=0;i<m.count;++i){
        const auto &v=vertex(m,i);
        if(!line(file,o,"v %.*g %.*g %.*g\n",FLT_DECIMAL_DIG,double(v.position[0]),FLT_DECIMAL_DIG,double(v.position[1]),FLT_DECIMAL_DIG,double(v.position[2])))return false;
    }
    if(m.textured)for(uint32_t i=0;i<m.count;++i){
        const auto &v=static_cast<const TexturedMeshVertex *>(m.vertices)[i];
        if(!line(file,o,"vt %.*g %.*g\n",FLT_DECIMAL_DIG,double(v.uv[0]),FLT_DECIMAL_DIG,double(v.uv[1])))return false;
    }
    for(uint32_t i=0;i<m.count;++i){
        const auto &v=vertex(m,i);
        if(!line(file,o,"vn %.*g %.*g %.*g\n",FLT_DECIMAL_DIG,double(v.normal[0]),FLT_DECIMAL_DIG,double(v.normal[1]),FLT_DECIMAL_DIG,double(v.normal[2])))return false;
    }
    const uint32_t corners=m.index_count?m.index_count:m.count;
    for(uint32_t i=0;i<corners;i+=3){
        uint32_t c[3];for(uint32_t j=0;j<3;++j)c[j]=(m.indices?m.indices[i+j]:i+j)+1;
        if(m.textured){
            if(!line(file,o,"f %u/%u/%u %u/%u/%u %u/%u/%u\n",c[0],c[0],c[0],c[1],c[1],c[1],c[2],c[2],c[2]))return false;
        }else if(!line(file,o,"f %u//%u %u//%u %u//%u\n",c[0],c[0],c[1],c[1],c[2],c[2]))return false;
    }
    return true;
}
}
assets::AssetError convert(Direction direction,const char *source,const char *destination,const Limits &limits){
    using namespace assets;
    if((direction!=Direction::import_obj&&direction!=Direction::export_obj)||!source||!destination||
       !limits.path_bytes||!limits.source_bytes||!limits.payload_bytes||!limits.output_bytes||
       strnlen(source,limits.path_bytes)==limits.path_bytes||strnlen(destination,limits.path_bytes)==limits.path_bytes)return {ASSET_INVALID,0};
    const bool importing=direction==Direction::import_obj;
    if(!suffix(source,importing?".obj":".mesh")||!suffix(destination,importing?".mesh":".obj"))return {ASSET_INVALID,0};
    const char *separator=strrchr(source,'/');const char *key=separator?separator+1:source;
    const size_t parent_length=separator?size_t(separator-source):0;
    auto *parent=static_cast<char *>(malloc(parent_length+2));
    if(!parent)return {ASSET_MEMORY,0};
    if(parent_length){memcpy(parent,source,parent_length);parent[parent_length]=0;}
    else strcpy(parent,separator?"/":".");
    AssetServer *server=asset_server_create({parent,1,1,1,1,limits.path_bytes,limits.source_bytes,limits.payload_bytes,64*1024});
    free(parent);
    if(!server)return {ASSET_IO,errno};
    AssetTypeId type{};AssetHandle handle{};
    auto result=load(server,key,&type,&handle);
    if(result.status==ASSET_OK){
        const auto *mesh=asset_get<MeshData>(server,{handle,type});
        if(!mesh||mesh->frames!=1||!(mesh->index_count?mesh->index_count:mesh->count)||((mesh->index_count?mesh->index_count:mesh->count)%3))result={ASSET_DECODE,0};
        else {
            Output out{mesh,limits.output_bytes,{}};
            locale_t numeric=importing?nullptr:newlocale(LC_NUMERIC_MASK,"C",nullptr);
            if(!importing&&!numeric)result={ASSET_MEMORY,errno};
            else {
                const locale_t previous=numeric?uselocale(numeric):nullptr;
                if(numeric&&!previous)result={ASSET_IO,errno};
                else {
                    if(!write_file_atomic(destination,true,importing?write_native:write_obj,&out))result=out.result.status==ASSET_OK?AssetError{ASSET_IO,errno}:out.result;
                    if(numeric)uselocale(previous);
                }
                if(numeric)freelocale(numeric);
            }
        }
    }
    asset_server_destroy(server);return result;
}
}
