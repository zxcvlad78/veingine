#pragma once

namespace veingine::assets {
// Linux direct caller-chosen path (ordinary symlinks are followed). Pin the
// resolved inode without opening for data, reject nonregular files, then
// reopen the exact inode read-only and close-on-exec. Requires procfs; no
// fallback that opens a device or FIFO before checking its type. Returns
// an owned descriptor (caller closes) or -1 with errno. Unlike AssetServer,
// does not confine the caller's choice of path to an asset root.
int open_regular_readonly(const char *path);
} // namespace veingine::assets
