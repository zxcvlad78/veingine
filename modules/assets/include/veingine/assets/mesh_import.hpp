#pragma once
#include "veingine/assets/mesh.hpp"

namespace veingine::assets {
// CPU-only OBJ triangle parser. Produces MeshData directly in arena; temporary
// position/normal/UV arrays are released before return. No encoded intermediate.
// Supports v/vt/vn and positive/relative face indices; mixed UV coverage and
// non-triangulated faces are rejected. Material/group metadata is ignored.
AssetError decode_obj_mesh(const AssetInput &, AssetArena *, MeshData **out);
// Explicit export to native mesh bytes; tools only, not the runtime load path.
// Encoded bytes are arena-owned; path and variant remain borrowed from input.
AssetError import_obj_mesh(const AssetInput &, AssetArena *, AssetInput *native);
// Select the supported format by exact path suffix. Native .mesh input is
// passed through as borrowed bytes; .obj uses the arena importer. This does
// not validate native mesh contents: pass the result to mesh_decode_native.
AssetError prepare_mesh_input(const AssetInput &, AssetArena *, AssetInput *native);
} // namespace veingine::assets
