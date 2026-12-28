#pragma once
#include <stddef.h>
#include <stdint.h>

namespace veingine::assets {

enum AssetStatus : uint8_t {
    ASSET_OK,
    ASSET_INVALID,
    ASSET_LIMIT,
    ASSET_MEMORY,
    ASSET_IO,
    ASSET_DECODE,
    ASSET_FINALIZE,
    ASSET_STALE,
    ASSET_BUSY,
    ASSET_CALLBACK_EXCEPTION,
    ASSET_CANCELLED // terminal quiesce abandoned a pending load/reload
};
// AssetError.detail for ASSET_CALLBACK_EXCEPTION only.
enum AssetCallbackPhase : uint8_t { ASSET_CALLBACK_DECODE=1, ASSET_CALLBACK_FINALIZE, ASSET_CALLBACK_DESTROY };
enum AssetState : uint8_t { ASSET_LOADING, ASSET_READY, ASSET_FAILED };
struct AssetError {
    AssetStatus status;
    int detail; // errno, loader-defined diagnostic, or AssetCallbackPhase for callback exceptions
};
struct AssetTypeId {
    uint64_t owner;
    uint32_t index; // zero is invalid
};
struct AssetHandle {
    uint64_t owner;
    uint32_t slot, generation; // generation zero is invalid
};
struct AssetInfo {
    AssetState state;
    bool pending; // also true during reload while old data stays ready
    uint32_t references;
    AssetTypeId type;
    uint64_t revision;
    AssetError error;
};
struct AssetStats {
    uint32_t entries, pending, ready, failed;
    uint64_t requests, hits, publications, failures;
    size_t payload_bytes, payload_peak, metadata_bytes;
    uint64_t destroy_exceptions; // cleanup callbacks that threw; external resources cannot be recovered generically
};

} // namespace veingine::assets
