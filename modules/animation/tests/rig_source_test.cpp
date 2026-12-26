#include "veingine/animation/rig_source.hpp"
#include "../../../tests/skeleton_fixture.hpp"
#include "veingine/animation/asset.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/assets/pack.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace a=veingine::assets;
namespace an=veingine::animation;
namespace s=veingine::schema;
namespace {
using Status=s::AssetReferenceStatus;
void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"Rig source: %s\n",label);exit(1);}
}
bool same(a::AssetHandle x,a::AssetHandle y){return x.owner==y.owner&&x.slot==y.slot&&x.generation==y.generation;}
void write_file(const char *path,const void *bytes,size_t size){
    FILE *f=fopen(path,"wb");check(f&&fwrite(bytes,1,size,f)==size&&!fclose(f),"write fixture");
}
void pump(a::AssetServer *server){
    for(unsigned n=0;n<5000&&a::asset_stats(server).pending;++n){a::asset_pump(server,4);usleep(1000);}
    check(!a::asset_stats(server).pending,"publish real file");
}
struct Foreign {
    const a::AssetKindCatalog *catalog;
    a::AssetTypeId type;
    an::RigSource source;
    s::AssetReferenceResult result;
};
void *foreign_request(void *user){
    auto &data=*static_cast<Foreign *>(user);
    s::AssetReferenceLease lease{};
    data.result=an::rig_source_request(data.catalog,data.source,data.type,&lease);
    return nullptr;
}
void run(){
    const auto &source_schema=an::rig_source_schema(),&player_schema=an::animation_player_schema();
    check(s::schema_valid(source_schema)&&s::schema_default_valid(source_schema)&&
          s::schema_valid(player_schema)&&s::schema_default_valid(player_schema),"native schemas and authored defaults");
    size_t source_bytes{},player_bytes{};
    check(s::schema_wire_size(source_schema,&source_bytes)&&s::schema_wire_size(player_schema,&player_bytes)&&
          source_bytes==sizeof(an::RigSource::path)+sizeof(uint64_t)&&player_bytes==18,
          "portable fields, no native handles and derived sample/revision");
    char root[]="/tmp/vng-rig-source-XXXXXX";check(mkdtemp(root),"fixture root");
    constexpr const char *names[]{"frames.rig","bad.rig","archive.vngpck"};
    char files[3][256]{};
    for(size_t i=0;i<3;++i)snprintf(files[i],sizeof(files[i]),"%s/%s",root,names[i]);
    uint8_t bytes[skeleton_fixture::two_frame_bytes]{};
    skeleton_fixture::two_frame_rig(bytes,.8f,-.8f);
    write_file(files[0],bytes,sizeof(bytes));write_file(files[1],bytes,3);
    const a::PackLimits limits{8,4096,192,4096,65536};
    check(a::asset_pack_write(root,files[2],names,2,limits).status==a::ASSET_OK,"real immutable pack");
    auto *disk=a::asset_server_create({root,16,2,8,1,192,4096,65536,1024});
    auto *pack=a::asset_server_create_packed({nullptr,16,2,8,1,192,4096,65536,1024},files[2],limits);
    a::AssetTypeId da{},dr{},pa{},pr{};
    check(disk&&pack&&a::asset_register(disk,an::rig_asset_loader(),&da)==a::ASSET_OK&&
          a::asset_register(disk,a::raw_bytes_asset_loader(),&dr)==a::ASSET_OK&&
          a::asset_register(pack,a::raw_bytes_asset_loader(),&pr)==a::ASSET_OK&&
          a::asset_register(pack,an::rig_asset_loader(),&pa)==a::ASSET_OK&&da.index!=pa.index,
          "actual independent typed registries");
    const a::AssetKindBinding db{an::rig_asset_kind,da,an::rig_asset_type_tag(),nullptr},
                              pb{an::rig_asset_kind,pa,an::rig_asset_type_tag(),nullptr};
    a::AssetKindCatalog *dc{},*pc{};
    check(a::asset_kind_catalog_create(disk,&db,1,sizeof(an::rig_asset_kind),&dc)==a::ASSET_OK&&
          a::asset_kind_catalog_create(pack,&pb,1,sizeof(an::rig_asset_kind),&pc)==a::ASSET_OK,"portable kind catalogs");
    an::RigSource source{};strcpy(source.path,names[0]);source.variant=7;
    uint8_t source_wire[256]{};an::RigSource decoded{};
    check(s::schema_wire_encode(source_schema,&source,source_wire,source_bytes)&&
          s::schema_wire_decode(source_schema,source_wire,source_bytes,&decoded)&&
          !strcmp(decoded.path,source.path)&&decoded.variant==source.variant,"source wire roundtrip");
    s::AssetReferenceLease lease{},remote{},candidate{};
    an::RigSource unset{};
    check(an::rig_source_request(dc,unset,da,&lease).status==Status::unassigned&&
          an::rig_source_request(dc,source,dr,&lease).status==Status::type_mismatch&&
          an::rig_source_request(dc,source,pa,&lease).status==Status::type_mismatch,"unassigned and CPU type/owner rejection");
    Foreign foreign{dc,da,source,{}};pthread_t worker{};
    check(!pthread_create(&worker,nullptr,foreign_request,&foreign)&&!pthread_join(worker,nullptr)&&
          foreign.result.status==Status::request_failed&&foreign.result.asset.status==a::ASSET_BUSY,
          "foreign request refused before live source read");
    an::AnimationPlayer player{};player.time=.25;player.playing=false;
    const auto previous=player;
    check(an::rig_source_request(dc,source,da,&lease).status==Status::ok&&
          an::rig_source_bind(dc,source,da,lease,&player).status==Status::waiting&&
          !player.rig.generation&&player.time==previous.time&&player.rate==previous.rate,"pending leaves caller unchanged");
    pump(disk);
    check(an::rig_source_bind(dc,source,da,lease,&player).status==Status::ok&&
          same(player.rig,lease.handle)&&player.revision&&player.ready&&player.sample.frame0==0&&player.sample.frame1==1&&player.sample.fraction==.5f&&player.time==.25&&!player.playing,"exact native sample on publication");
    an::PaletteView pose{};check(an::animation_player_palette(player,disk,da,&pose)&&pose.first[1].values[3]==.8f&&
          pose.second[1].values[3]==-.8f&&pose.fraction==.5f,"authored timeline and actual CPU matrices");
    uint8_t player_wire[64]{};an::AnimationPlayer remote_player{};
    check(s::schema_wire_encode(player_schema,&player,player_wire,player_bytes)&&
          s::schema_wire_decode(player_schema,player_wire,player_bytes,&remote_player)&&
          !remote_player.rig.owner&&!remote_player.revision&&!remote_player.ready&&!remote_player.sample.frame0&&!remote_player.sample.frame1&&remote_player.time==player.time&&
          remote_player.clip==player.clip&&remote_player.rate==player.rate&&remote_player.loop==player.loop&&
          remote_player.playing==player.playing,"only authored controls on wire");
    check(an::rig_source_request(pc,decoded,pa,&remote).status==Status::ok,"independent actual mounted rig");
    pump(pack);
    check(an::rig_source_bind(pc,decoded,pa,remote,&remote_player).status==Status::ok&&
          an::animation_player_palette(remote_player,pack,pa,&pose)&&pose.first[1].values[3]==.8f&&pose.fraction==.5f&&remote_player.rig.owner!=player.rig.owner,
          "independent native player resolves same portable source");
    auto wrong=source;wrong.variant++;
    check(an::rig_source_bind(dc,wrong,da,lease,&player).status==Status::key_mismatch&&same(player.rig,lease.handle),"wrong variant refused");
    auto bad_player=player;bad_player.clip=9;
    check(an::rig_source_bind(dc,source,da,lease,&bad_player).status==Status::incompatible_payload&&
          bad_player.clip==9&&same(bad_player.rig,player.rig)&&bad_player.revision==player.revision,
          "invalid clip leaves complete prior state unchanged");
    bad_player=player;bad_player.rate=NAN;
    check(an::rig_source_bind(dc,source,da,lease,&bad_player).status==Status::incompatible_payload&&
          isnan(bad_player.rate)&&bad_player.revision==player.revision,"invalid controls never published");
    strcpy(wrong.path,names[1]);wrong.variant=source.variant;
    check(an::rig_source_request(dc,wrong,da,&candidate).status==Status::ok,"bad candidate admitted");
    pump(disk);
    check(an::rig_source_bind(dc,wrong,da,candidate,&player).status==Status::load_failed&&same(player.rig,lease.handle)&&
          s::asset_reference_release(dc,&candidate)==a::ASSET_OK,"bad decode preserves prior native player");
    check(s::asset_reference_release(dc,&lease)==a::ASSET_OK&&s::asset_reference_release(pc,&remote)==a::ASSET_OK&&
          !a::asset_stats(disk).payload_bytes&&!a::asset_stats(pack).payload_bytes,"native leases reclaimed");
    printf("Rig source: %zu source / %zu player wire bytes, disk/pack and native matrix sampling and clip refusal verified\n",source_bytes,player_bytes);
    a::asset_kind_catalog_destroy(dc);a::asset_kind_catalog_destroy(pc);a::asset_server_destroy(disk);a::asset_server_destroy(pack);
    for(const auto &file:files)unlink(file);
    check(!rmdir(root),"remove fixture root");
}
}
int main(){run();}
