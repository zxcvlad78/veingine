#include "package_job.hpp"
#include "veingine/threading/sync.hpp"
#include "operations.hpp"
#include "conversion.hpp"
#include <errno.h>
#include <string.h>
namespace veingine::tools::viewer {
namespace {
using namespace assets;
namespace p=veingine::tools::vngpck;
void *run_job(void *opaque){
    auto &j=*static_cast<PackageJob *>(opaque);
    switch(j.request.action){
    case PackageAction::pack:j.result=p::pack_manifest(j.request.root,j.request.manifest,j.request.path,j.limits);break;
    case PackageAction::unpack:j.result=p::unpack(j.pack,j.request.path);break;
    case PackageAction::verify:j.result=p::verify(j.pack);break;
    case PackageAction::import_obj:case PackageAction::export_obj:
        j.result=mesh_conversion::convert(j.request.action==PackageAction::import_obj?mesh_conversion::Direction::import_obj:mesh_conversion::Direction::export_obj,
            j.request.root,j.request.path,{j.limits.max_file_bytes,128u*1024u*1024u,j.limits.max_file_bytes,package_path_capacity});break;
    default:j.result={ASSET_INVALID,0};break;
    }
    threading::atomic_store_release(j.done,1);return nullptr;
}
bool path_ok(const char *p){const size_t n=strnlen(p,package_path_capacity);return n&&n<package_path_capacity;}
}
assets::PackLimits package_limits(){
    constexpr size_t mib=1024u*1024u;
    return {65536,64*mib,4096,256*mib,UINT64_C(64)*1024*mib};
}
assets::AssetError package_job_start(PackageJob &j,const PackageRequest &req,const assets::AssetPack *pack){
    using namespace assets;
    if(package_job_active(j))return {ASSET_BUSY,0};
    bool valid=false;
    switch(req.action){
    case PackageAction::pack:valid=path_ok(req.root)&&path_ok(req.manifest)&&path_ok(req.path);break;
    case PackageAction::unpack:valid=pack&&path_ok(req.path);break;
    case PackageAction::verify:valid=pack;break;
    case PackageAction::import_obj:case PackageAction::export_obj:valid=path_ok(req.root)&&path_ok(req.path);break;
    default:break;
    }
    if(!valid)return {ASSET_INVALID,0};
    j.request=req;j.pack=pack;j.limits=package_limits();j.result={};
    j.done=0;
    const int error=threading::thread_start(&j.thread,run_job,&j);
    if(error){j.pack=nullptr;return {ASSET_IO,error};}
    return {ASSET_OK,0};
}
void package_job_join(PackageJob &j){
    if(!package_job_active(j))return;
    threading::require_sync(threading::thread_join(&j.thread),"viewer package job");j.pack=nullptr;
}
bool package_job_poll(PackageJob &j,assets::AssetError *result){
    if(!package_job_active(j)||!result||!threading::atomic_load_acquire(j.done))return false;
    package_job_join(j);*result=j.result;return true;
}
const char *package_action_name(PackageAction a){
    switch(a){case PackageAction::pack:return "Pack";case PackageAction::unpack:return "Unpack";
    case PackageAction::import_obj:return "Import OBJ";case PackageAction::export_obj:return "Export OBJ";
    case PackageAction::verify:return "Verify";case PackageAction::open:return "Open";default:return "Package";}
}
}
