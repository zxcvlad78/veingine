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
vng_status library_open(const char *path,void **out,char *error,size_t capacity){
    if(!drive_absolute(path)){native_error_copy(error,capacity,"native library requires an absolute drive path");return VNG_INVALID;}
    const int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path,-1,nullptr,0);
    if(count<=0||size_t(count)>SIZE_MAX/sizeof(wchar_t)){
        native_error_copy(error,capacity,"invalid UTF-8 native library path");return VNG_INVALID;
    }
    auto *wide=static_cast<wchar_t *>(malloc(size_t(count)*sizeof(wchar_t)));
    if(!wide){native_error_copy(error,capacity,"native library path allocation failed");return VNG_MEMORY;}
    if(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path,-1,wide,count)!=count){
        free(wide);native_error_copy(error,capacity,"invalid UTF-8 native library path");return VNG_INVALID;
    }
    const DWORD attributes=GetFileAttributesW(wide);
    if(attributes==INVALID_FILE_ATTRIBUTES){
        const DWORD code=GetLastError();free(wide);win_error(error,capacity,"native library file unavailable",code);
        return code==ERROR_FILE_NOT_FOUND||code==ERROR_PATH_NOT_FOUND?VNG_NOT_FOUND:VNG_BACKEND_ERROR;
    }
    if(attributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_DEVICE)){
        free(wide);native_error_copy(error,capacity,"native library is not a regular file");return VNG_INVALID;
    }
    // Do not search the current working directory for dependencies. The
    // selected DLL directory and standard safe loader directories are used.
    HMODULE handle=LoadLibraryExW(wide,nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    const DWORD code=handle?ERROR_SUCCESS:GetLastError();free(wide);
    if(!handle){win_error(error,capacity,"native library load failed",code);return VNG_BACKEND_ERROR;}
    *out=handle;return VNG_OK;
}
vng_native_plugin_query_v1 query_symbol(void *handle,char *error,size_t capacity){
    const FARPROC raw=GetProcAddress(static_cast<HMODULE>(handle),VNG_NATIVE_PLUGIN_ENTRY_V1);
    if(!raw){win_error(error,capacity,"native plugin entry missing",GetLastError());return nullptr;}
    vng_native_plugin_query_v1 query{};static_assert(sizeof(query)==sizeof(raw));
    memcpy(&query,&raw,sizeof(query));return query;
}
bool library_close(void *handle){return !handle||FreeLibrary(static_cast<HMODULE>(handle));}
#else
vng_status library_open(const char *path,void **out,char *error,size_t capacity){
    if(!path||path[0]!='/'){native_error_copy(error,capacity,"native library requires an absolute path");return VNG_INVALID;}
    struct stat info{};
    if(stat(path,&info)!=0){
        const int code=errno;
        if(error&&capacity)snprintf(error,capacity,"native library file unavailable (errno %d)",code);
        return code==ENOENT||code==ENOTDIR?VNG_NOT_FOUND:VNG_BACKEND_ERROR;
    }
    if(!S_ISREG(info.st_mode)){native_error_copy(error,capacity,"native library is not a regular file");return VNG_INVALID;}
    // The path and dependencies are explicitly trusted by the host. This
    // regular-file check prevents accidental FIFO/directory loads, not TOCTOU
    // confinement. RTLD_LOCAL does not let arbitrary plugins form a sandbox.
    void *handle=dlopen(path,RTLD_NOW|RTLD_LOCAL);
    if(!handle){const char *why=dlerror();native_error_copy(error,capacity,why?why:"native library load failed");return VNG_BACKEND_ERROR;}
    *out=handle;return VNG_OK;
}
vng_native_plugin_query_v1 query_symbol(void *handle,char *error,size_t capacity){
    dlerror();void *raw=dlsym(handle,VNG_NATIVE_PLUGIN_ENTRY_V1);const char *why=dlerror();
    if(why||!raw){native_error_copy(error,capacity,why?why:"native plugin entry missing");return nullptr;}
    // POSIX dlsym supports function pointers. Copy representation without
    // invoking an incompatible function type or relying on C++ aliasing.
    vng_native_plugin_query_v1 query{};static_assert(sizeof(query)==sizeof(raw));
    memcpy(&query,&raw,sizeof(query));return query;
}
bool library_close(void *handle){return !handle||dlclose(handle)==0;}
#endif
vng_status library_failure(detail::OwnedNativeCode &owned,vng_status status,char *error,size_t capacity){
    if(detail::release_native_code(&owned,nullptr)!=VNG_OK){
        if(error&&capacity){const size_t n=strlen(error);if(n<capacity)snprintf(error+n,capacity-n,"; native library cleanup failed");}
        return VNG_BACKEND_ERROR;
    }
    return status;
}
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
    const auto loaded=library_open(path,&owned.library,error,capacity);
    if(loaded!=VNG_OK)return loaded;
    const auto query=query_symbol(owned.library,error,capacity);
    if(!query)return library_failure(owned,VNG_NOT_FOUND,error,capacity);
    const vng_native_plugin_v1 *descriptor=nullptr;bool threw=false;
    try{descriptor=query();}catch(...){threw=true;}
    // Leave the catch before unloading: a native C++ exception destructor or
    // its type information may reside in the same shared object.
    if(threw){native_error_copy(error,capacity,"native plugin query threw an exception");
        return library_failure(owned,VNG_BACKEND_ERROR,error,capacity);}
    if(!descriptor||descriptor->version!=VNG_NATIVE_PLUGIN_ABI_V1||descriptor->size!=sizeof(vng_native_plugin_v1)){
        native_error_copy(error,capacity,"invalid native plugin descriptor version or size");return library_failure(owned,VNG_INVALID,error,capacity);
    }
    // Copy before create: the descriptor is immutable and borrowed from DSO.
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
