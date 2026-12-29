#pragma once
#include <stddef.h>

namespace veingine::assets::detail {
bool normalize_path(const char *,char *,size_t,size_t *);
bool valid_path_utf8(const char *,size_t);
}
