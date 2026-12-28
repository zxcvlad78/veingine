#pragma once
#include "veingine/assets/loader.hpp"

namespace veingine::assets {

// Backend-independent, immutable, nonempty NUL-free shader source bytes.
// No terminator is required or appended. Shader syntax belongs to the backend.
struct ShaderSource {
    const char *bytes;
    size_t size;
};
bool shader_source_valid(const ShaderSource &);
const void *shader_source_type_tag();
AssetLoader shader_source_loader();

// Compatibility utility for an explicitly caller-chosen file, not a
// root-confined AssetServer request. A successful read owns exactly one heap
// buffer. A distinct owning result prevents accidentally freeing the
// borrowed AssetServer payload. Initialize out to {}; do not copy it.
// Failure leaves out unchanged; max_bytes is an explicit caller budget.
struct ShaderSourceFile {
    char *bytes;
    size_t size;
};
AssetError shader_source_read_file(const char *path, size_t max_bytes, ShaderSourceFile *out);
void shader_source_free_file(ShaderSourceFile *);

} // namespace veingine::assets
