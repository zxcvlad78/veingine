#pragma once
#include <stdint.h>
namespace veingine::assets::detail {
// Linux native descriptor-relative confinement; no weaker fallback.
int open_confined_path(int root,const char *path,uint64_t flags);
// Consumes the Linux O_PATH pin; reject nonregular before reopen for data.
int reopen_regular(int pinned);
}
