#pragma once
#include "veingine/assets/types.hpp"
namespace veingine::tools::mesh_conversion {
enum class Direction {import_obj,export_obj};
// Explicit regular source file under its selected directory, confined by AssetServer.
// Single-frame triangle geometry only; importer expands corner indices, no colors/materials.
struct Limits {size_t source_bytes,payload_bytes,output_bytes,path_bytes;};
assets::AssetError convert(Direction,const char *source,const char *destination,const Limits &);
}
