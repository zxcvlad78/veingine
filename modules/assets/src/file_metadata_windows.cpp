#include "veingine/assets/file_metadata.hpp"
#include "file_windows_internal.hpp"
#include <string.h>

namespace veingine::assets {

int file_observe(FileNativeHandle handle, FileMetadata &out) {
    if (!handle || handle == INVALID_HANDLE_VALUE)
        return detail::file_native_error(ERROR_INVALID_HANDLE);
    SetLastError(ERROR_SUCCESS);
    const DWORD type = GetFileType(handle);
    if (type != FILE_TYPE_DISK) {
        const DWORD error = GetLastError();
        return detail::file_native_error(type == FILE_TYPE_UNKNOWN && error ? error : ERROR_INVALID_PARAMETER);
    }
    // Require full identity, data modification and metadata change times.
    // These are separate native observations, not an atomic filesystem view.
    FILE_ID_INFO identity{};
    FILE_BASIC_INFO basic{};
    FILE_STANDARD_INFO standard{};
    if (!GetFileInformationByHandleEx(handle, FileIdInfo, &identity, sizeof(identity)) ||
        !GetFileInformationByHandleEx(handle, FileBasicInfo, &basic, sizeof(basic)) ||
        !GetFileInformationByHandleEx(handle, FileStandardInfo, &standard, sizeof(standard)))
        return detail::file_native_error(GetLastError());

    FileMetadata value{};
    value.identity.volume = uint64_t(identity.VolumeSerialNumber);
    static_assert(sizeof(identity.FileId.Identifier) == 2 * sizeof(uint64_t));
    memcpy(&value.identity.low, identity.FileId.Identifier, sizeof(value.identity.low));
    memcpy(&value.identity.high, identity.FileId.Identifier + sizeof(value.identity.low), sizeof(value.identity.high));
    value.data.size = int64_t(standard.EndOfFile.QuadPart);
    value.data.modified = int64_t(basic.LastWriteTime.QuadPart);
    value.data.changed = int64_t(basic.ChangeTime.QuadPart);
    value.regular = !standard.Directory &&
                    !(basic.FileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_DEVICE | FILE_ATTRIBUTE_REPARSE_POINT));
    out = value;
    return 0;
}

} // namespace veingine::assets
