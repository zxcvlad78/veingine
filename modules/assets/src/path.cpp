#include "path_internal.hpp"
#include "veingine/algorithm/utf8.hpp"
#include <string.h>

namespace veingine::assets::detail {
bool normalize_path(const char *path,char *scratch,size_t cap,size_t *length) {
    if (!path || !*path || *path == '/')
        return false;
    // Bounded input scan prevents long untrusted aliases and scratch overflow.
    if (strnlen(path, cap) == cap)
        return false;
    size_t written = 0;
    while (*path) {
        const char *start = path;
        while (*path && *path != '/') {
            if (*path == '\\')
                return false;
            ++path;
        }
        const size_t n = size_t(path - start);
        if (n == 2 && start[0] == '.' && start[1] == '.') {
            if (!written)
                return false;
            while (written && scratch[written - 1] != '/')
                --written;
            if (written)
                --written;
        } else if (n && !(n == 1 && start[0] == '.')) {
            if (written)
                scratch[written++] = '/';
            memcpy(scratch + written, start, n);
            written += n;
        }
        if (*path)
            ++path;
    }
    if (!written)
        return false;
    scratch[written] = 0;
    *length = written;
    return true;
}

bool valid_path_utf8(const char *name, size_t bytes) {
    if (!name)
        return false;
    for (size_t i = 0; i < bytes;) {
        const auto first = static_cast<uint8_t>(name[i]);
        if (first < 0x80) {
            if (first == 0 || first == '\\')
                return false;
            ++i;
            continue;
        }
        const auto scalar = algorithm::utf8_scalar(name + i, bytes - i);
        if (!scalar.width)
            return false;
        i += scalar.width;
    }
    return true;
}
}
