#include <errno.h>
#include "veingine/assets/pack.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include "veingine/assets/binary.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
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
    a::asset_pack_close(p);p=nullptr;unlink(bad);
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
    char buf[5];check(a::asset_pack_read(p,"a",buf,5).status==a::ASSET_OK&&!memcmp(buf,"hello",5),"payload");
    check(a::asset_pack_read(p,"b",nullptr,0).status==a::ASSET_OK,"empty payload");
    check(a::asset_pack_read(p,"../a",buf,5).status!=a::ASSET_OK,"no alias pack lookup");
    a::asset_pack_close(p);p=nullptr;
    if(integration){
    // Ordinary requests retain the same loader and normalized key contract.
    a::AssetConfig cfg{nullptr,16,2,4,2,128,4096,65536,512};
    auto *s=a::asset_server_create_packed(cfg,one,l);check(s,"packed server");
    check(a::asset_server_pack(s)&&a::asset_pack_count(a::asset_server_pack(s))==2&&
        !strcmp(a::asset_pack_entry(a::asset_server_pack(s),0)->key,"a"),"same mounted TOC");
    a::AssetTypeId type{};a::AssetHandle handle{};
    check(a::asset_register(s,a::raw_bytes_asset_loader(),&type)==a::ASSET_OK,"register raw loader");
    check(a::asset_request(s,type,"./a",0,&handle)==a::ASSET_OK,"request alias");
    a::AssetInfo info{};
    for(unsigned i=0;i<2000;++i){a::asset_pump(s,4);check(a::asset_info(s,handle,&info)==a::ASSET_OK,"info");if(!info.pending)break;usleep(1000);}
    const auto *raw=static_cast<const a::RawBytes *>(a::asset_get(s,handle,type));
    check(raw&&raw->size==5&&!memcmp(raw->bytes,"hello",5),"same native decoder");
    a::asset_server_destroy(s);
    }
    // Alter payload in-place; lazy CRC rejects the bad source, header remains valid.
    int fd=open(one,O_WRONLY);check(fd>=0&&pwrite(fd,"x",1,40)==1&&close(fd)==0,"corrupt payload");
    check(a::asset_pack_open(one,l,&p).status==a::ASSET_OK,"mount intact toc");
    check(a::asset_pack_read(p,"a",buf,5).status==a::ASSET_DECODE,"corruption detected");
    a::asset_pack_close(p);p=nullptr;
    fd=open(one,O_WRONLY);check(fd>=0&&pwrite(fd,"x",1,45)==1&&close(fd)==0,"corrupt toc");
    check(a::asset_pack_open(one,l,&p).status!=a::ASSET_OK&&!p,"toc rejection");
    unlink(link_path);unlink(a_path);unlink(b_path);unlink(one);unlink(two);rmdir(root);
}
