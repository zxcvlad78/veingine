#include "veingine/assets/file_leaf.hpp"
#include "file_open_linux.hpp"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>

namespace veingine::assets {
bool file_positioned_open_leaf(FileNativeHandle directory,const char *utf8,size_t bytes,FilePositionedHandle *out){
    if(!out||file_positioned_assigned(*out)||!file_leaf_name_valid(utf8,bytes)){errno=EINVAL;return false;}
    struct stat status{};
    if(fstat(directory,&status)<0)return false;
    if(!S_ISDIR(status.st_mode)){errno=ENOTDIR;return false;}
    char leaf[file_leaf_name_max+1];memcpy(leaf,utf8,bytes);leaf[bytes]=0;
    const int file=detail::reopen_regular(detail::open_confined_path(directory,leaf,O_PATH|O_CLOEXEC));
    if(file<0)return false;
    *out=file;return true;
}
}
