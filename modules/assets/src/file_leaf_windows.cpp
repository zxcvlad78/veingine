#include "veingine/assets/file_leaf.hpp"
#include "file_windows_internal.hpp"
#include "file_io_internal.hpp"
#include <winternl.h>

namespace veingine::assets {
namespace {
bool directory_object(FileNativeHandle directory){
    if(!directory||directory==INVALID_HANDLE_VALUE){detail::file_native_error(ERROR_INVALID_HANDLE);return false;}
    FILE_STANDARD_INFO standard{};FILE_BASIC_INFO basic{};
    if(GetFileType(directory)!=FILE_TYPE_DISK){detail::file_native_error(ERROR_INVALID_PARAMETER);return false;}
    if(!GetFileInformationByHandleEx(directory,FileStandardInfo,&standard,sizeof(standard))||
       !GetFileInformationByHandleEx(directory,FileBasicInfo,&basic,sizeof(basic))){detail::file_native_error(GetLastError());return false;}
    if(!standard.Directory||(basic.FileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DEVICE))){detail::file_native_error(ERROR_INVALID_PARAMETER);return false;}
    return true;
}
}
bool file_positioned_open_leaf(FileNativeHandle directory,const char *utf8,size_t bytes,FilePositionedHandle *out){
    if(!out||file_positioned_assigned(*out)||!file_leaf_name_valid(utf8,bytes)){detail::file_native_error(ERROR_INVALID_PARAMETER);return false;}
    if(!directory_object(directory))return false;
    wchar_t leaf[file_leaf_name_max+1]{};
    const int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,utf8,int(bytes),leaf,int(file_leaf_name_max));
    if(!count){detail::file_native_error(GetLastError());return false;}
    const USHORT length=USHORT(size_t(count)*sizeof(wchar_t));
    UNICODE_STRING name{length,USHORT(length+sizeof(wchar_t)),leaf};
    OBJECT_ATTRIBUTES attributes{};
    attributes.Length=sizeof(attributes);attributes.RootDirectory=directory;
    attributes.ObjectName=&name;attributes.Attributes=OBJ_CASE_INSENSITIVE;
    IO_STATUS_BLOCK io{};HANDLE pinned=nullptr;
    constexpr ULONG sharing=FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE;
    // One relative component, metadata access only. Open the final reparse
    // object itself; the existing native reopen rejects it as nonregular.
    // No ambiguous multi-component or path-string fallback is performed.
    const NTSTATUS status=NtCreateFile(&pinned,FILE_READ_ATTRIBUTES|SYNCHRONIZE,&attributes,&io,nullptr,0,sharing,FILE_OPEN,
        FILE_NON_DIRECTORY_FILE|FILE_OPEN_REPARSE_POINT|FILE_SYNCHRONOUS_IO_NONALERT,nullptr,0);
    if(status<0){detail::file_native_error(RtlNtStatusToDosError(status));return false;}
    if(!pinned||pinned==INVALID_HANDLE_VALUE){detail::file_native_error(ERROR_INVALID_HANDLE);return false;}
    FilePositionedHandle file=file_positioned_empty();
    const bool opened=detail::file_native_noninheritable(pinned)&&file_positioned_reopen(pinned,false,&file);
    const int error=errno;const DWORD native_error=GetLastError();
    const int close_error=detail::file_native_close_checked(pinned);const DWORD native_close=GetLastError();
    if(!opened||close_error){
        file_positioned_close(&file);
        errno=opened?close_error:error;SetLastError(opened?native_close:native_error);return false;
    }
    *out=file;return true;
}
}
