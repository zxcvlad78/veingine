#pragma once
#include "veingine/assets/file_io.hpp"

namespace veingine::assets {
// Conservative portable single-component policy: 255 UTF-8 bytes at most,
// no reserved Windows file-name characters, device names, dot segments or
// trailing spaces/dots. This is a leaf policy, not a general path parser.
inline constexpr size_t file_leaf_name_max=255;
bool file_leaf_name_valid(const char *utf8,size_t bytes);
#if defined(__linux__) || defined(_WIN32)
// Open a single admitted leaf relative to the already-held directory object.
// This neither chooses nor resolves the root, and does not promise that its
// previous pathname remains unchanged. Reject nonregular and reparse/symlink
// objects before reopening for data; no path reconstruction/fallback.
// Caller retains the directory handle, with directory query/traversal rights.
// Output must be empty; unchanged on
// failure. Windows support is currently cross-compiled, not native-verified.
bool file_positioned_open_leaf(FileNativeHandle directory,const char *utf8,size_t bytes,FilePositionedHandle *out);
#endif
}
