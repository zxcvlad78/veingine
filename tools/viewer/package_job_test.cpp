#include "package_job.hpp"
#include "../path_picker/worker_fault_fixture.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
namespace v=veingine::tools::viewer;
namespace a=veingine::assets;
namespace p=veingine::tools::path_picker;
static void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"package job: %s\n",label);exit(1);}
}
static a::AssetError finish(v::PackageJob &job){
    a::AssetError result{};for(unsigned i=0;i<5000;++i){
        if(v::package_job_poll(job,&result))return result;
        usleep(1000);
    }
    check(false,"bounded completion");return {};
}
static void write(const char *path,const char *data){
    FILE *f=fopen(path,"wb");check(f&&fwrite(data,1,strlen(data),f)==strlen(data)&&!fclose(f),"fixture file");
}
int main(){
    char root[]="/tmp/vein-package-job-XXXXXX";check(mkdtemp(root),"fixture directory");
    char source[p::path_capacity],manifest[p::path_capacity],archive[p::path_capacity],dest[p::path_capacity],item[p::path_capacity];
    check(p::join_path(root,"raw.bin",source)&&p::join_path(root,"manifest.txt",manifest)&&
          p::join_path(root,"package.vngpck",archive)&&p::join_path(root,"unpacked",dest),"fixture paths");
    write(source,"worker-payload");write(manifest,"raw.bin\n");
    v::PackageJob job{};v::PackageRequest request{};
    check(v::package_job_start(job,request,nullptr).status==a::ASSET_INVALID&&!v::package_job_active(job),"invalid request");
    request.action=v::PackageAction::pack;strcpy(request.root,root);strcpy(request.manifest,manifest);strcpy(request.path,archive);
#if defined(VEINGINE_TEST_WORKER_FAULTS)
    worker_fault::fail_start=true;
    auto failure=v::package_job_start(job,request,nullptr);
    check(failure.status==a::ASSET_IO&&failure.detail==EAGAIN&&!v::package_job_active(job),"retryable native start failure");
    worker_fault::fail_start=false;
#endif
    check(v::package_job_start(job,request,nullptr).status==a::ASSET_OK&&v::package_job_active(job),"start pack");
    check(v::package_job_start(job,request,nullptr).status==a::ASSET_BUSY,"duplicate start refused");
    check(finish(job).status==a::ASSET_OK&&!v::package_job_active(job),"complete real pack");
    a::AssetPack *pack{};check(a::asset_pack_open(archive,v::package_limits(),&pack).status==a::ASSET_OK&&pack,"open real package");
    request={};request.action=v::PackageAction::verify;
    check(v::package_job_start(job,request,pack).status==a::ASSET_OK,"start verify");
    v::package_job_join(job);check(!v::package_job_active(job)&&!job.pack&&job.result.status==a::ASSET_OK,"explicit join consumes handle and borrow");
    request.action=v::PackageAction::unpack;strcpy(request.path,dest);
    check(v::package_job_start(job,request,pack).status==a::ASSET_OK&&finish(job).status==a::ASSET_OK,"real unpack");
    check(p::join_path(dest,"raw.bin",item),"item path");FILE *f=fopen(item,"rb");char read[32]{};
    check(f&&fread(read,1,sizeof(read),f)==14&&!fclose(f)&&!strcmp(read,"worker-payload"),"exact unpacked bytes");
#if defined(VEINGINE_TEST_WORKER_FAULTS)
    request.action=v::PackageAction::verify;
    check(worker_fault::aborts([&](){
        v::PackageJob child{};if(v::package_job_start(child,request,pack).status!=a::ASSET_OK)_exit(92);
        worker_fault::fail_join=true;v::package_job_join(child);
    }),"join failure fail-stop before borrowed package release");
#endif
    a::asset_pack_close(pack);unlink(item);rmdir(dest);unlink(archive);unlink(manifest);unlink(source);rmdir(root);
    puts("Viewer package job: real pack/verify/unpack, exact bytes, handle ownership and join/start failure controls PASS");
}
