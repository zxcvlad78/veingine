#pragma once
#include "veingine/assets/pack.hpp"

namespace veingine::assets::detail {
struct PreparedWrite {
    const void **sorted{};
    size_t table_size{};
    uint64_t package_size{}; // exact for immutable memory entries
    uint32_t count{};
    bool memory{};
};
AssetError prepare_write(const char *const *keys,const PackMemoryEntry *entries,uint32_t count,
                         const PackLimits &,bool memory,bool require_data,PreparedWrite *);
using DiskPackPayload = AssetError (*)(FilePositionedHandle,void *,const char *,
                                      uint64_t,uint64_t,const PackLimits &,uint64_t *,uint32_t *);
// Caller owns the validated immutable input and table buffer of table_size bytes.
AssetError emit_prepared_pack(FilePositionedHandle,const PreparedWrite &,const PackLimits &,
                              uint8_t *table,DiskPackPayload,void *context);
}
