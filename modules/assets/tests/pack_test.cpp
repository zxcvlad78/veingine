#include <errno.h>
#include "veingine/assets/pack.hpp"
#include "veingine/assets/file.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include "veingine/assets/binary.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>
namespace a=veingine::assets;
void check(bool pass,const char *label){if(!pass){fprintf(stderr,"pack: %s\n",label);exit(1);}}
void make(const char *path,const char *str){FILE *f=fopen(path,"wb");check(f&&fwrite(str,1,strlen(str),f)==strlen(str)&&fclose(f)==0,"write source");}
uint32_t reference_crc(const uint8_t *bytes,size_t n){
    uint32_t c=UINT32_MAX;
    for(size_t i=0;i<n;++i){c^=bytes[i];for(unsigned j=0;j<8;++j)c=(c>>1)^((c&1)?UINT32_C(0x82f63b78):0);}
    return ~c;
}
void write_fixture(const char *path,const uint8_t *data,size_t size){
    FILE *f=fopen(path,"wb");check(f&&fwrite(data,1,size,f)==size&&fclose(f)==0,"write malformed fixture");
}
struct ReadJob {const a::AssetPack *pack;const a::PackEntry *entry;bool ok;};
void *read_job(void *opaque){
    auto &j=*static_cast<ReadJob *>(opaque);j.ok=true;
    for(unsigned i=0;i<1000&&j.ok;++i){char bytes[5]{};
        j.ok=a::asset_pack_read_entry(j.pack,j.entry,bytes,sizeof(bytes)).status==a::ASSET_OK&&!memcmp(bytes,"hello",sizeof(bytes));}
    return nullptr;
}
bool wait_ready(a::AssetServer *s,a::AssetHandle h,a::AssetInfo *info){
    for(unsigned i=0;i<2000;++i){a::asset_pump(s,16);if(a::asset_info(s,h,info)!=a::ASSET_OK)return false;if(!info->pending)return true;usleep(1000);}return false;
}
void tight_packed_budget(const char *pack,const a::PackLimits &limits){
    a::AssetConfig config{nullptr,2,1,1,1,128,4096,4096,512};
    auto *memory=a::asset_server_create(config);a::AssetTypeId type{};a::AssetHandle h{};a::AssetInfo info{};
    check(memory&&a::asset_register(memory,a::raw_bytes_asset_loader(),&type)==a::ASSET_OK,"memory budget reference");
    check(a::asset_request_memory(memory,type,"a",0,"hello",5,&h)==a::ASSET_OK&&wait_ready(memory,h,&info)&&info.state==a::ASSET_READY,"measure exact native resident");
    const size_t resident=a::asset_stats(memory).payload_bytes-sizeof("a");
    check(a::asset_server_destroy(memory)==a::ASSET_OK,"destroy budget reference");
    config.max_payload_bytes=resident+5;auto *s=a::asset_server_create_packed(config,pack,limits);
    check(s&&a::asset_register(s,a::raw_bytes_asset_loader(),&type)==a::ASSET_OK,"exact packed budget mount");
    check(a::asset_request(s,type,"a",0,&h)==a::ASSET_OK&&wait_ready(s,h,&info)&&info.state==a::ASSET_READY,"known packed resource fits exact resident+source budget");
    check(a::asset_stats(s).payload_bytes==resident&&a::asset_server_destroy(s)==a::ASSET_OK,"no duplicate packed key allocation");
}
int main(int argc,char **argv){
    const bool integration=argc==2&&!strcmp(argv[1],"--server");if(argc>1&&!integration)return 2;
    char root[]="/tmp/vngpck-test-XXXXXX";check(mkdtemp(root)!=nullptr,"temp root");
    char a_path[256],b_path[256],one[256],two[256],bad[256],link_path[256];
    snprintf(a_path,sizeof(a_path),"%s/a",root);snprintf(b_path,sizeof(b_path),"%s/b",root);
    snprintf(one,sizeof(one),"%s/one.vngpck",root);snprintf(two,sizeof(two),"%s/two.vngpck",root);
    snprintf(bad,sizeof(bad),"%s/bad.vngpck",root);snprintf(link_path,sizeof(link_path),"%s/link",root);
    make(a_path,"hello");make(b_path,"");
    const a::PackLimits l{16,4096,128,4096,65536};
    const char *keys[]{"b","a"},*reverse[]{"a","b"},*duplicate[]{"a","a"},*invalid[]{"../a"};
    check(a::asset_pack_write(root,one,keys,2,l).status==a::ASSET_OK,"build");
    check(a::asset_pack_write(root,two,reverse,2,l).status==a::ASSET_OK,"deterministic order");
    FILE *f=fopen(one,"rb"),*g=fopen(two,"rb");check(f&&g,"open packages");
    int c;do{c=fgetc(f);check(c==fgetc(g),"exact deterministic bytes");}while(c!=EOF);
    fclose(f);fclose(g);
    // Generated and disk input use one native format, sort and CRC writer.
    const a::PackMemoryEntry memory_rows[]{{"b",nullptr,0},{"a","hello",5}};
    uint64_t planned=123;
    check(a::asset_pack_memory_size(memory_rows,2,l,&planned).status==a::ASSET_OK&&planned==97,"exact memory plan wire size");
    check(a::asset_pack_write_memory(bad,memory_rows,2,l).status==a::ASSET_OK,"generated pack publication");
    f=fopen(one,"rb");g=fopen(bad,"rb");check(f&&g,"open disk and memory packages");
    do{c=fgetc(f);check(c==fgetc(g),"disk and memory exact wire");}while(c!=EOF);
    fclose(f);fclose(g);unlink(bad);
    const auto memory_exists=a::asset_pack_write_memory(one,memory_rows,2,l);
    check(memory_exists.status==a::ASSET_IO&&memory_exists.detail==EEXIST,"memory no clobber");
    const a::PackMemoryEntry missing_bytes[]{{"a",nullptr,5}};
    check(a::asset_pack_memory_size(missing_bytes,1,l,&planned).status==a::ASSET_OK&&planned==71,"plan does not read payload");
    check(a::asset_pack_write_memory(bad,missing_bytes,1,l).status==a::ASSET_INVALID&&access(bad,F_OK)!=0,"nonempty null memory rejected");
    const a::PackMemoryEntry duplicate_rows[]{{"a","x",1},{"a","y",1}};
    planned=123;
    check(a::asset_pack_memory_size(duplicate_rows,2,l,&planned).status==a::ASSET_INVALID&&planned==123&&
          a::asset_pack_write_memory(bad,duplicate_rows,2,l).status==a::ASSET_INVALID&&access(bad,F_OK)!=0,"duplicate memory key rejected");
    const a::PackMemoryEntry invalid_rows[]{{"../a","x",1}};
    check(a::asset_pack_memory_size(invalid_rows,1,l,&planned).status==a::ASSET_INVALID&&planned==123&&
          a::asset_pack_write_memory(bad,invalid_rows,1,l).status==a::ASSET_INVALID&&access(bad,F_OK)!=0,"invalid memory key rejected");
    auto memory_limit=l;memory_limit.max_package_bytes=96;
    check(a::asset_pack_memory_size(memory_rows,2,memory_limit,&planned).status==a::ASSET_LIMIT&&planned==123&&
          a::asset_pack_write_memory(bad,memory_rows,2,memory_limit).status==a::ASSET_LIMIT&&access(bad,F_OK)!=0,"exact package budget preflight");
    memory_limit.max_package_bytes=97;
    check(a::asset_pack_write_memory(bad,memory_rows,2,memory_limit).status==a::ASSET_OK,"exact memory budget accepted");unlink(bad);
    check(a::asset_pack_memory_size(nullptr,0,l,&planned).status==a::ASSET_OK&&planned==40&&
          a::asset_pack_write_memory(bad,nullptr,0,l).status==a::ASSET_OK,"empty memory package");unlink(bad);
    // Cross the disk writer's bounded chunk size: direct memory publication
    // must use identical CRC and offsets without a temporary source copy.
    constexpr size_t large_size=1024u*1024u;
    auto *large=static_cast<uint8_t *>(malloc(large_size));check(large!=nullptr,"large memory fixture");
    for(size_t i=0;i<large_size;++i)large[i]=uint8_t(i*17u+(i>>10));
    char large_path[256],large_pack[256];
    snprintf(large_path,sizeof(large_path),"%s/large",root);snprintf(large_pack,sizeof(large_pack),"%s/large.vngpck",root);
    write_fixture(large_path,large,large_size);
    const a::PackLimits large_limits{1,4096,128,large_size,large_size+4096};
    const char *large_key[]{"large"};const a::PackMemoryEntry large_row[]{{"large",large,large_size}};
    check(a::asset_pack_memory_size(large_row,1,large_limits,&planned).status==a::ASSET_OK&&planned==large_size+70&&
          a::asset_pack_write(root,bad,large_key,1,large_limits).status==a::ASSET_OK&&
          a::asset_pack_write_memory(large_pack,large_row,1,large_limits).status==a::ASSET_OK,"large disk and memory packages");
    f=fopen(bad,"rb");g=fopen(large_pack,"rb");check(f&&g,"large package streams");
    uint8_t large_a[4096],large_b[4096];size_t total=0;
    for(;;){
        const size_t n=fread(large_a,1,sizeof(large_a),f),m=fread(large_b,1,sizeof(large_b),g);
        check(n==m&&!memcmp(large_a,large_b,n),"large byte-for-byte package parity");
        total+=n;if(n<sizeof(large_a))break;
    }
    check(!ferror(f)&&!ferror(g)&&total==planned,"large exact native bytes");
    fclose(f);fclose(g);free(large);unlink(bad);unlink(large_pack);unlink(large_path);
    const auto exists=a::asset_pack_write(root,one,keys,2,l);
    check(exists.status==a::ASSET_IO&&exists.detail==EEXIST,"no clobber diagnostic");
    check(a::asset_pack_write(root,two,duplicate,2,l).status==a::ASSET_INVALID,"duplicate manifest");
    check(a::asset_pack_write(root,two,invalid,1,l).status==a::ASSET_INVALID,"escaping manifest");
    check(symlink(a_path,link_path)==0,"link fixture");
    const auto link_exists=a::asset_pack_write(root,link_path,keys,2,l);
    check(link_exists.status==a::ASSET_IO&&link_exists.detail==EEXIST,"no clobber symlink diagnostic");
    const char *symlink_key[]{"link"};
    check(a::asset_pack_write(root,bad,symlink_key,1,l).status!=a::ASSET_OK&&access(bad,F_OK)!=0,"no symlinks or partial output");
    const char *missing[]{"missing"};
    check(a::asset_pack_write(root,bad,missing,1,l).status!=a::ASSET_OK&&access(bad,F_OK)!=0,"missing source no output");
    auto small=l;small.max_file_bytes=1;
    check(a::asset_pack_write(root,bad,keys,2,small).status==a::ASSET_LIMIT&&access(bad,F_OK)!=0,"payload limit no output");
    check(a::asset_pack_write(root,bad,nullptr,0,l).status==a::ASSET_OK,"empty package");
    a::AssetPack *p{};
    check(a::asset_pack_open(bad,l,&p).status==a::ASSET_OK&&a::asset_pack_count(p)==0,"empty TOC");
    const size_t empty_metadata=a::asset_pack_metadata_bytes(p);
    a::asset_pack_close(p);p=nullptr;unlink(bad);
    // Key lengths on either side of the wire record size, including UTF-8.
    const char *long_key="long-key-with-more-than-a-record-of-bytes.dat";
    const char *unicode_key="é.dat";
    char long_path[256],unicode_path[256];
    snprintf(long_path,sizeof(long_path),"%s/%s",root,long_key);
    snprintf(unicode_path,sizeof(unicode_path),"%s/%s",root,unicode_key);
    make(long_path,"long");make(unicode_path,"utf8");
    const char *varied[]{unicode_key,long_key,"a","b"};
    check(a::asset_pack_write(root,bad,varied,4,l).status==a::ASSET_OK,"variable-length TOC");
    check(a::asset_pack_open(bad,l,&p).status==a::ASSET_OK&&a::asset_pack_count(p)==4,"mount compact variable keys");
    const char *ordered[]{"a","b",long_key,unicode_key};
    size_t names=0;
    for(uint32_t i=0;i<4;++i){
        const auto *e=a::asset_pack_entry(p,i);
        check(e&&e==a::asset_pack_find(p,ordered[i])&&!strcmp(e->key,ordered[i]),"exact variable key");
        if(i)check(e->key==a::asset_pack_entry(p,i-1)->key+strlen(ordered[i-1])+1,"compact variable key adjacency");
        names+=strlen(ordered[i])+1;
    }
    check(a::asset_pack_metadata_bytes(p)==empty_metadata+4*sizeof(a::PackEntry)+names,"variable metadata exact");
    char variable_payload[4]{};
    check(a::asset_pack_read(p,long_key,variable_payload,4).status==a::ASSET_OK&&!memcmp(variable_payload,"long",4),"long key payload");
    check(a::asset_pack_read(p,unicode_key,variable_payload,4).status==a::ASSET_OK&&!memcmp(variable_payload,"utf8",4),"UTF-8 key payload");
    a::asset_pack_close(p);p=nullptr;unlink(bad);unlink(long_path);unlink(unicode_path);
    // Verify every truncation and malformed TOC even with a recomputed valid CRC.
    uint8_t fixture[97]{},mutated[97]{};
    f=fopen(two,"rb");check(f&&fread(fixture,1,sizeof(fixture),f)==sizeof(fixture)&&fgetc(f)==EOF&&fclose(f)==0,"fixed wire fixture");
    // 40-byte header, 5-byte payload, 26 bytes each for two one-byte keys.
    check(a::read_u32_le(fixture+32)==reference_crc(fixture+45,52),"TOC known CRC");
    check(a::read_u32_le(fixture+49)==reference_crc(reinterpret_cast<const uint8_t *>("hello"),5),"payload known CRC");
    for(size_t n=0;n<sizeof(fixture);++n){
        write_fixture(bad,fixture,n);
        check(a::asset_pack_open(bad,l,&p).status!=a::ASSET_OK&&!p,"all truncations rejected");
    }
    const size_t mutations[]{8,36,45,53,61,69,70,95,96};
    // version/flags, reserved field, excessive length, invalid offset, size,
    // path control, embedded terminator/truncation, duplicate name, terminator.
    const uint8_t values[]{1,1,255,41,255,31,1,'a',1};
    for(size_t i=0;i<sizeof(mutations)/sizeof(*mutations);++i){
        memcpy(mutated,fixture,sizeof(fixture));mutated[mutations[i]]=values[i];
        a::write_u32_le(mutated+32,reference_crc(mutated+45,52));
        write_fixture(bad,mutated,sizeof(mutated));
        check(a::asset_pack_open(bad,l,&p).status!=a::ASSET_OK&&!p,"malformed header/TOC rejected");
    }
    memcpy(mutated,fixture,sizeof(fixture));mutated[69]=0xc2;
    a::write_u32_le(mutated+32,reference_crc(mutated+45,52));
    write_fixture(bad,mutated,sizeof(mutated));
    check(a::asset_pack_open(bad,l,&p).status!=a::ASSET_OK&&!p,"truncated UTF-8 rejected");
    small=l;small.max_entries=1;
    check(a::asset_pack_open(two,small,&p).status==a::ASSET_LIMIT&&!p,"entry count limit");
    small=l;small.max_table_bytes=49;
    check(a::asset_pack_open(two,small,&p).status==a::ASSET_LIMIT&&!p,"table byte limit");
    small=l;small.max_package_bytes=96;
    check(a::asset_pack_open(two,small,&p).status==a::ASSET_LIMIT&&!p,"package byte limit");
    unlink(bad);
    check(a::asset_pack_open(one,l,&p).status==a::ASSET_OK,"mount");
    check(a::asset_pack_count(p)==2&&!strcmp(a::asset_pack_entry(p,0)->key,"a"),"sorted TOC");
    check(a::asset_pack_metadata_bytes(p)==empty_metadata+2*sizeof(a::PackEntry)+sizeof("a")+sizeof("b"),"only compact keys and parsed entries retained");
    check(a::asset_pack_entry(p,1)->key==a::asset_pack_entry(p,0)->key+sizeof("a"),"canonical keys compact and ordered");
    char buf[5];check(a::asset_pack_read(p,"a",buf,5).status==a::ASSET_OK&&!memcmp(buf,"hello",5),"payload");
    check(a::asset_pack_read(p,"b",nullptr,0).status==a::ASSET_OK,"empty payload");
    check(a::asset_pack_read(p,"../a",buf,5).status!=a::ASSET_OK,"no alias pack lookup");
    const auto *entry=a::asset_pack_find(p,"a");const auto *empty=a::asset_pack_entry(p,1);
    check(entry&&entry==a::asset_pack_entry(p,0)&&a::asset_pack_read_entry(p,entry,buf,5).status==a::ASSET_OK&&!memcmp(buf,"hello",5)&&
          a::asset_pack_read_entry(p,empty,nullptr,0).status==a::ASSET_OK,"same direct and key payloads including empty");
    const auto copied=*entry;memset(buf,'!',5);
    a::AssetPack *foreign{};check(a::asset_pack_open(two,l,&foreign).status==a::ASSET_OK,"foreign identical pack");
    check(a::asset_pack_read_entry(p,&copied,buf,5).status==a::ASSET_INVALID&&
          a::asset_pack_read_entry(p,a::asset_pack_entry(foreign,0),buf,5).status==a::ASSET_INVALID&&
          a::asset_pack_read_entry(p,nullptr,buf,5).status==a::ASSET_INVALID&&
          a::asset_pack_read_entry(p,entry+2,buf,5).status==a::ASSET_INVALID&&
          a::asset_pack_read_entry(p,reinterpret_cast<const a::PackEntry *>(reinterpret_cast<uintptr_t>(entry)+1),buf,5).status==a::ASSET_INVALID&&
          a::asset_pack_read_entry(p,entry,buf,4).status==a::ASSET_INVALID&&
          a::asset_pack_read_entry(p,entry,nullptr,5).status==a::ASSET_INVALID&&!memcmp(buf,"!!!!!",5),"reject invalid TOC identity and size before write");
    a::asset_pack_close(foreign);
    ReadJob jobs[]{{p,entry,false},{p,entry,false}};pthread_t threads[2]{};
    for(unsigned i=0;i<2;++i)check(pthread_create(&threads[i],nullptr,read_job,&jobs[i])==0,"read thread start");
    for(unsigned i=0;i<2;++i)check(pthread_join(threads[i],nullptr)==0&&jobs[i].ok,"concurrent exact borrowed entry reads");
    a::asset_pack_close(p);p=nullptr;
    if(integration){
    // Ordinary requests retain the same loader and normalized key contract.
    a::AssetConfig cfg{nullptr,16,2,4,2,128,4096,65536,512};
    auto positioned=a::open_regular_readonly(one);
    a::AssetPack *preopened{};
    check(positioned>=0&&a::asset_pack_open_positioned(&positioned,l,&preopened).status==a::ASSET_OK&&positioned<0,"pathless parsed owner");
    const auto *same_pack=preopened;
    auto restricted=cfg;restricted.max_source_bytes=4;a::AssetError admission{};
    check(!a::asset_server_create_from_pack(restricted,&preopened,&admission)&&
          admission.status==a::ASSET_LIMIT&&preopened==same_pack,"mount actual source limit preserves owner");
    restricted=cfg;restricted.max_assets=0;
    check(!a::asset_server_create_from_pack(restricted,&preopened,&admission)&&
          admission.status==a::ASSET_MEMORY&&preopened==same_pack,"failed server creation preserves owner");
    auto *from_owner=a::asset_server_create_from_pack(cfg,&preopened,&admission);
    check(from_owner&&!preopened&&admission.status==a::ASSET_OK&&a::asset_server_pack(from_owner)==same_pack,"consume exact TOC, no reopen");
    const size_t owner_metadata=a::asset_stats(from_owner).metadata_bytes;
    a::AssetTypeId owner_type{};a::AssetHandle owner_handle{};a::AssetInfo owner_info{};
    check(a::asset_register(from_owner,a::raw_bytes_asset_loader(),&owner_type)==a::ASSET_OK&&
          a::asset_request(from_owner,owner_type,"./a",0,&owner_handle)==a::ASSET_OK&&wait_ready(from_owner,owner_handle,&owner_info),"actual owner mount worker");
    const auto *owner_raw=static_cast<const a::RawBytes *>(a::asset_get(from_owner,owner_handle,owner_type));
    check(owner_raw&&owner_raw->size==5&&!memcmp(owner_raw->bytes,"hello",5)&&
          a::asset_server_destroy(from_owner)==a::ASSET_OK,"decoded owner mount and teardown");
    const a::PackMemoryEntry long_key[]{{"abc","x",1}};
    check(a::asset_pack_write_memory(bad,long_key,1,l).status==a::ASSET_OK,"long key fixture");
    check(a::asset_pack_open(bad,l,&preopened).status==a::ASSET_OK,"long key owner");
    same_pack=preopened;restricted=cfg;restricted.max_path_bytes=3;
    check(!a::asset_server_create_from_pack(restricted,&preopened,&admission)&&
          admission.status==a::ASSET_LIMIT&&preopened==same_pack,"actual key extent includes terminator");
    a::asset_pack_close(preopened);preopened=nullptr;check(unlink(bad)==0,"remove long key fixture");
    auto *s=a::asset_server_create_packed(cfg,one,l);check(s,"packed server");
    check(a::asset_stats(s).metadata_bytes==owner_metadata,"path and positioned mount native metadata equal");
    check(a::asset_server_pack(s)&&a::asset_pack_count(a::asset_server_pack(s))==2&&
        !strcmp(a::asset_pack_entry(a::asset_server_pack(s),0)->key,"a"),"same mounted TOC");
    a::AssetTypeId type{};a::AssetHandle handle{};
    check(a::asset_register(s,a::raw_bytes_asset_loader(),&type)==a::ASSET_OK,"register raw loader");
    check(a::asset_request(s,type,"./a",0,&handle)==a::ASSET_OK,"request alias");
    a::AssetInfo info{};
    for(unsigned i=0;i<2000;++i){a::asset_pump(s,4);check(a::asset_info(s,handle,&info)==a::ASSET_OK,"info");if(!info.pending)break;usleep(1000);}
    const auto *raw=static_cast<const a::RawBytes *>(a::asset_get(s,handle,type));
    check(raw&&raw->size==5&&!memcmp(raw->bytes,"hello",5),"same native decoder");
    const size_t packed_bytes=a::asset_stats(s).payload_bytes;const auto revision=info.revision;
    a::AssetHandle alias{},memory{},variant{},missing{};
    check(a::asset_request(s,type,"a",0,&alias)==a::ASSET_OK&&alias.owner==handle.owner&&alias.slot==handle.slot&&alias.generation==handle.generation&&
          a::asset_stats(s).payload_bytes==packed_bytes&&a::asset_release(s,alias)==a::ASSET_OK,"dedup normalized borrowed key");
    check(a::asset_request_memory(s,type,"a",0,"hello",5,&memory)==a::ASSET_OK&&memory.slot!=handle.slot&&wait_ready(s,memory,&info)&&info.state==a::ASSET_READY&&
          a::asset_stats(s).payload_bytes==2*packed_bytes+sizeof("a")&&a::asset_matches_key(s,memory,type,"a",1,0)&&
          !a::asset_matches_file_key(s,memory,type,"a",1,0)&&a::asset_matches_file_key(s,handle,type,"a",1,0),"memory source owns separate exact key");
    check(a::asset_release(s,memory)==a::ASSET_OK&&a::asset_stats(s).payload_bytes==packed_bytes,"memory key cleanup preserves borrowed resource");
    check(a::asset_request(s,type,"a",7,&variant)==a::ASSET_OK&&variant.slot!=handle.slot&&wait_ready(s,variant,&info)&&info.state==a::ASSET_READY&&
          a::asset_stats(s).payload_bytes==2*packed_bytes&&a::asset_matches_file_key(s,variant,type,"a",1,7),"variants share immutable TOC name, own resident");
    check(a::asset_release(s,variant)==a::ASSET_OK&&a::asset_reload(s,handle)==a::ASSET_OK&&wait_ready(s,handle,&info)&&info.state==a::ASSET_READY&&
          info.revision==revision+1&&a::asset_stats(s).payload_bytes==packed_bytes,"reload keeps borrowed key and exact budget");
    check(a::asset_request(s,type,"missing",0,&missing)==a::ASSET_OK&&wait_ready(s,missing,&info)&&info.state==a::ASSET_FAILED&&info.error.status==a::ASSET_IO&&info.error.detail==ENOENT&&
          a::asset_release(s,missing)==a::ASSET_OK&&a::asset_stats(s).payload_bytes==packed_bytes,"missing key preserves async IO failure and cleanup");
    check(a::asset_release(s,handle)==a::ASSET_OK&&a::asset_stats(s).payload_bytes==0,"release borrowed payload not TOC");
    a::AssetHandle canceled{};
    check(a::asset_request(s,type,"a",0,&canceled)==a::ASSET_OK&&a::asset_release(s,canceled)==a::ASSET_OK&&
          a::asset_request(s,type,"./a",0,&handle)==a::ASSET_OK&&handle.slot==canceled.slot&&handle.generation!=canceled.generation&&
          a::asset_info(s,canceled,&info)==a::ASSET_STALE&&wait_ready(s,handle,&info)&&info.state==a::ASSET_READY&&
          a::asset_stats(s).payload_bytes==packed_bytes,"revive pending borrowed identity without resurrecting stale handle");
    a::AssetHandle abandoned{};
    check(a::asset_request(s,type,"b",0,&abandoned)==a::ASSET_OK&&a::asset_release(s,abandoned)==a::ASSET_OK,"cancel empty borrowed resource");
    for(unsigned i=0;i<2000&&a::asset_stats(s).pending;++i){a::asset_pump(s,4);usleep(1000);}
    check(!a::asset_stats(s).pending&&a::asset_stats(s).payload_bytes==packed_bytes&&a::asset_info(s,abandoned,&info)==a::ASSET_STALE,"canceled borrowed resource reclaimed");
    check(a::asset_server_destroy(s)==a::ASSET_OK,"destroy live borrowed resident before pack");
    tight_packed_budget(one,l);
    }
    // Existing mounted entries retain exactly the same pinned-file snapshot checks.
    check(a::asset_pack_open(one,l,&p).status==a::ASSET_OK,"mount before mutation");
    int fd=open(one,O_WRONLY);check(fd>=0&&pwrite(fd,"x",1,40)==1&&close(fd)==0,"corrupt payload");
    check(a::asset_pack_read_entry(p,a::asset_pack_entry(p,0),buf,5).status==a::ASSET_IO,"changed mounted snapshot rejected for direct read");
    a::asset_pack_close(p);p=nullptr;
    // Lazy CRC rejects the bad source, header remains valid.
    check(a::asset_pack_open(one,l,&p).status==a::ASSET_OK,"mount intact toc");
    check(a::asset_pack_read(p,"a",buf,5).status==a::ASSET_DECODE&&a::asset_pack_read_entry(p,a::asset_pack_entry(p,0),buf,5).status==a::ASSET_DECODE,"corruption detected through both reads");
    a::asset_pack_close(p);p=nullptr;
    fd=open(one,O_WRONLY);check(fd>=0&&pwrite(fd,"x",1,45)==1&&close(fd)==0,"corrupt toc");
    check(a::asset_pack_open(one,l,&p).status!=a::ASSET_OK&&!p,"toc rejection");
    unlink(link_path);unlink(a_path);unlink(b_path);unlink(one);unlink(two);rmdir(root);
}
