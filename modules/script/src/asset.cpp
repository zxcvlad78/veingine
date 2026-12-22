#include "veingine/script/asset.hpp"
#include <string.h>
namespace veingine::script {
namespace {
char payload_type_tag; // process-local type identity
struct Decoded {
    const char *source, *name;
    size_t size;
};
assets::AssetError decode(const assets::AssetInput &in, assets::AssetArena *arena, void *, void **out) {
    if (!in.bytes || !in.size || !in.path)
        return {assets::ASSET_DECODE, 0};
    auto *d = static_cast<Decoded *>(assets::asset_allocate(arena, sizeof(Decoded), alignof(Decoded)));
    if (!d)
        return {assets::asset_allocation_status(arena), 0};
    auto *source = static_cast<char *>(assets::asset_allocate(arena, in.size, 1));
    if (!source)
        return {assets::asset_allocation_status(arena), 0};
    const size_t len = strlen(in.path) + 1;
    auto *name = static_cast<char *>(assets::asset_allocate(arena, len, 1));
    if (!name)
        return {assets::asset_allocation_status(arena), 0};
    memcpy(source, in.bytes, in.size);
    memcpy(name, in.path, len);
    *d = {source, name, in.size};
    *out = d;
    return {assets::ASSET_OK, 0};
}
assets::AssetError finalize(const void *p, assets::AssetArena *arena, void *opaque, void **out) {
    auto *vm = static_cast<ScriptVm *>(opaque);
    if (!vm)
        return {assets::ASSET_FINALIZE, 0};
    const auto &d = *static_cast<const Decoded *>(p);
    auto *ref =
        static_cast<ScriptRef *>(assets::asset_allocate(arena, sizeof(ScriptRef), alignof(ScriptRef)));
    if (!ref)
        return {assets::asset_allocation_status(arena), 0};
    *ref = {};
    *out = ref;
    const auto status = script_load_ref(vm, d.name, d.source, d.size, ref, nullptr, 0);
    return {status == SCRIPT_OK ? assets::ASSET_OK : assets::ASSET_FINALIZE, int(status)};
}
void destroy(void *p, void *opaque) {
    auto ref = *static_cast<ScriptRef *>(p);
    if (ref.generation)
        script_release_ref(static_cast<ScriptVm *>(opaque), ref, nullptr, 0);
}
} // namespace
assets::AssetLoader callback_asset_loader(ScriptVm *vm) {
    return {decode, finalize, destroy, vm, &payload_type_tag};
}
} // namespace veingine::script
