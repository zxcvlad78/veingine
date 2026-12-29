#pragma once

namespace veingine::assets {

// Borrowed native file reference. Ownership and the mode used to open the
// handle remain with the caller; this is not a wire or serialized value.
#if defined(_WIN32)
using FileNativeHandle = void *; // Win32 HANDLE, never a CRT descriptor
#else
using FileNativeHandle = int;
#endif

} // namespace veingine::assets
