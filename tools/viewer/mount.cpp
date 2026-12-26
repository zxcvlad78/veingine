#include "mount.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::tools::viewer {
Mount *mount_create(const char *path,assets::AssetError *error){
    using namespace assets;
    if(error)*error={ASSET_INVALID,0};
    if(!path||!*path||strnlen(path,package_path_capacity)==package_path_capacity)return nullptr;
    auto *m=static_cast<Mount *>(malloc(sizeof(Mount)));
    if(!m){if(error)*error={ASSET_MEMORY,0};return nullptr;}
    *m={};strcpy(m->path,path);
    const auto limits=package_limits();constexpr size_t mib=1024u*1024u;
    const AssetConfig config{nullptr,16,sizeof(m->types)/sizeof(*m->types)+1,4,1,limits.max_path_bytes,limits.max_file_bytes,128*mib,64*1024};
    m->server=asset_server_create_packed(config,path,limits,error);
    if(!m->server){free(m);return nullptr;}
    if(!browser_create(&m->browser,asset_server_pack(m->server))){if(error)*error={ASSET_MEMORY,0};mount_destroy(m);return nullptr;}
    if(error)*error={ASSET_OK,0};
    return m;
}
bool mount_enable_preview(Mount *m,graphics::RenderError *error){
    if(!m||!m->server)return false;
    if(!preview_register_texture(m->server,&m->texture_settings,&m->types[0])||
       !mesh_preview_create(&m->mesh,m->server,m->types[0].asset_type,&m->types[1],&m->types[4],error)||
       !waveform_register(m->server,assets::PcmEncoding::wav,&m->types[2])||
       !waveform_register(m->server,assets::PcmEncoding::native,&m->types[3])||
       !atlas_preview_register(&m->atlas,m->server,m->types[0],&m->types[6]))return false;
    // OBJ uses the same typed renderer3d file loader, not a second parser or registration.
    m->types[5]=m->types[1];m->types[5].suffix=".obj";m->types[5].label="OBJ geometry only";
    m->preview={m->server,m->types,sizeof(m->types)/sizeof(*m->types)};return true;
}
void mount_destroy(Mount *m){
    if(!m)return;
    preview_clear(m->preview);mesh_preview_destroy(&m->mesh);browser_destroy(&m->browser);assets::asset_server_destroy(m->server);free(m);
}
}
