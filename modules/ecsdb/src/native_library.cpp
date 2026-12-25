#include "native_internal.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#include <errno.h>
#include <sys/stat.h>
#endif

namespace veingine::ecsdb {
namespace {
using detail::native_error_copy;
#if defined(_WIN32)
bool drive_absolute(const char *p){
    // Reject relative, drive-relative, UNC and device namespace paths; a
    // caller-selected absolute drive path is required. This is not a sandbox.
    return p&&((p[0]>='A'&&p[0]<='Z')||(p[0]>='a'&&p[0]<='z'))&&
        p[1]==':'&&(p[2]=='\\'||p[2]=='/');
}
void win_error(char *out,size_t cap,const char *action,DWORD code){
    if(out&&cap)snprintf(out,cap,"%s (Win32 error %lu)",action,static_cast<unsigned long>(code));
}
vng_status platform_open(const char *path,void **out,char *error,size_t capacity){
    detail::PlatformChar *wide=nullptr;
    const auto status=detail::regular_file_path(path,&wide);
    if(status!=VNG_OK){native_error_copy(error,capacity,"native library requires an available absolute regular file");return status;}
    // Do not search the current working directory for dependencies.
    HMODULE handle=LoadLibraryExW(wide,nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    const DWORD code=handle?ERROR_SUCCESS:GetLastError();free(wide);
    if(!handle){win_error(error,capacity,"native library load failed",code);return VNG_BACKEND_ERROR;}
    *out=handle;return VNG_OK;
}
void *platform_symbol(void *handle,const char *name,char *error,size_t capacity){
    const FARPROC raw=GetProcAddress(static_cast<HMODULE>(handle),name);
    if(!raw){win_error(error,capacity,"native plugin entry missing",GetLastError());return nullptr;}
    void *symbol{};static_assert(sizeof(symbol)==sizeof(raw));
    memcpy(&symbol,&raw,sizeof(symbol));return symbol;
}
bool library_close(void *handle){return !handle||FreeLibrary(static_cast<HMODULE>(handle));}
#else
vng_status platform_open(const char *path,void **out,char *error,size_t capacity){
    detail::PlatformChar *local=nullptr;const auto status=detail::regular_file_path(path,&local);
    if(status!=VNG_OK){native_error_copy(error,capacity,"native library requires an available absolute regular file");return status;}
    // Explicitly trusted file/dependencies, not TOCTOU confinement or sandbox.
    void *handle=dlopen(local,RTLD_NOW|RTLD_LOCAL);free(local);
    if(!handle){const char *why=dlerror();native_error_copy(error,capacity,why?why:"native library load failed");return VNG_BACKEND_ERROR;}
    *out=handle;return VNG_OK;
}
void *platform_symbol(void *handle,const char *name,char *error,size_t capacity){
    dlerror();void *raw=dlsym(handle,name);const char *why=dlerror();
    if(why||!raw){native_error_copy(error,capacity,why?why:"native plugin entry missing");return nullptr;}
    return raw;
}
bool library_close(void *handle){return !handle||dlclose(handle)==0;}
#endif
}
vng_status detail::platform_text(const char *text,PlatformChar **out){
    if(!text||!*text||!out)return VNG_INVALID;
#if defined(_WIN32)
    const int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text,-1,nullptr,0);
    if(count<=0||size_t(count)>SIZE_MAX/sizeof(PlatformChar))return VNG_INVALID;
    auto *p=static_cast<PlatformChar *>(malloc(size_t(count)*sizeof(PlatformChar)));
    if(!p)return VNG_MEMORY;
    if(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text,-1,p,count)!=count){free(p);return VNG_INVALID;}
#else
    auto *p=strdup(text);if(!p)return VNG_MEMORY;
#endif
    *out=p;return VNG_OK;
}
vng_status detail::regular_file_path(const char *path,PlatformChar **out){
    if(!out)return VNG_INVALID;
#if defined(_WIN32)
    if(!drive_absolute(path))return VNG_INVALID;
#else
    if(!path||path[0]!='/')return VNG_INVALID;
#endif
    PlatformChar *local=nullptr;const auto converted=platform_text(path,&local);
    if(converted!=VNG_OK)return converted;
    vng_status status=VNG_OK;
#if defined(_WIN32)
    const DWORD attributes=GetFileAttributesW(local);
    if(attributes==INVALID_FILE_ATTRIBUTES){
        const DWORD code=GetLastError();status=code==ERROR_FILE_NOT_FOUND||code==ERROR_PATH_NOT_FOUND?VNG_NOT_FOUND:VNG_BACKEND_ERROR;
    }else if(attributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_DEVICE))status=VNG_INVALID;
#else
    struct stat info{};
    if(stat(local,&info)!=0)status=errno==ENOENT||errno==ENOTDIR?VNG_NOT_FOUND:VNG_BACKEND_ERROR;
    else if(!S_ISREG(info.st_mode))status=VNG_INVALID;
#endif
    if(status!=VNG_OK){free(local);return status;}
    *out=local;return VNG_OK;
}
vng_status detail::library_open(const char *path,void **out,char *error,size_t capacity){return platform_open(path,out,error,capacity);}
void *detail::library_symbol(void *handle,const char *name,char *error,size_t capacity){return platform_symbol(handle,name,error,capacity);}
vng_status detail::library_failure(detail::OwnedNativeCode &owned,vng_status status,char *error,size_t capacity){
    if(detail::release_native_code(&owned,nullptr)!=VNG_OK){
        if(error&&capacity){const size_t n=strlen(error);if(n<capacity)snprintf(error+n,capacity-n,"; native library cleanup failed");}
        return VNG_BACKEND_ERROR;
    }
    return status;
}
vng_status detail::release_native_code(OwnedNativeCode *owned,void *user){
    if(!owned)return VNG_INVALID;
    vng_status status=VNG_OK;
    if(owned->destroy){try{owned->destroy(user);}catch(...){status=VNG_BACKEND_ERROR;}}
    if(!library_close(owned->library))status=VNG_BACKEND_ERROR;
    *owned={};return status;
}
vng_status native_session_open_library(const Database *db,const char *path,uint32_t granted,
    const void *configuration,size_t bytes,NativeSession **out,char *error,size_t capacity){
    native_error_copy(error,capacity,"");
    if(!detail::native_request_valid(db,granted,out)||(bytes&&!configuration)){
        native_error_copy(error,capacity,"invalid native library request, capabilities or configuration");return VNG_INVALID;
    }
    detail::OwnedNativeCode owned{};
    const auto loaded=detail::library_open(path,&owned.library,error,capacity);
    if(loaded!=VNG_OK)return loaded;
    const auto raw=detail::library_symbol(owned.library,VNG_NATIVE_PLUGIN_ENTRY_V1,error,capacity);
    if(!raw)return detail::library_failure(owned,VNG_NOT_FOUND,error,capacity);
    vng_native_plugin_query_v1 query{};static_assert(sizeof(query)==sizeof(raw));
    memcpy(&query,&raw,sizeof(query));
    const vng_native_plugin_v1 *descriptor=nullptr;bool threw=false;
    try{descriptor=query();}catch(...){threw=true;}
    // Leave the catch before unloading: a native C++ exception destructor or
    // its type information may reside in the same shared object.
    if(threw){native_error_copy(error,capacity,"native plugin query threw an exception");
        return detail::library_failure(owned,VNG_BACKEND_ERROR,error,capacity);}
    return detail::plugin_start(db,descriptor,granted,configuration,bytes,owned,out,error,capacity);
}
vng_status detail::plugin_start(const Database *db,const vng_native_plugin_v1 *descriptor,uint32_t granted,
    const void *configuration,size_t bytes,OwnedNativeCode owned,NativeSession **out,char *error,size_t capacity){
    bool threw=false;
    if(!descriptor||descriptor->version!=VNG_NATIVE_PLUGIN_ABI_V1||descriptor->size!=sizeof(vng_native_plugin_v1)){
        native_error_copy(error,capacity,"invalid native plugin descriptor version or size");return library_failure(owned,VNG_INVALID,error,capacity);
    }
    // Copy before create: the descriptor may be borrowed from an external module.
    const auto plugin=*descriptor;
    if(!plugin.create||!plugin.destroy||!detail::native_module_valid(plugin.module,granted)){
        native_error_copy(error,capacity,"invalid native plugin callbacks, module or capabilities");return library_failure(owned,VNG_INVALID,error,capacity);
    }
    void *user=nullptr;vng_status status=VNG_BACKEND_ERROR;
    try{status=plugin.create(configuration,uint64_t(bytes),&user);}catch(...){threw=true;}
    if(threw){native_error_copy(error,capacity,"native plugin create threw an exception");
        return library_failure(owned,VNG_BACKEND_ERROR,error,capacity);}
    if(status!=VNG_OK){
        if(error&&capacity)snprintf(error,capacity,"native plugin create failed (status %u)",status);
        return library_failure(owned,VNG_BACKEND_ERROR,error,capacity);
    }
    owned.destroy=plugin.destroy;
    // The same NativeSession consumes ownership on every path from here,
    // including allocation/attach failure. Do not separately close the DSO.
    return detail::native_session_open_owned(db,plugin.module,granted,user,owned,out,error,capacity);
}
} // namespace veingine::ecsdb
