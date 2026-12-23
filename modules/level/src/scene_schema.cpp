#include "document_detail.hpp"
#include "veingine/scene/schema.hpp"
#include "veingine/assets/mesh.hpp"

namespace veingine::level::detail {
namespace {
template <size_t N> constexpr uint32_t property_count(const veingine::schema::Property (&)[N]) {
    return uint32_t(N);
}
constexpr veingine::schema::Property identity_fields[]{
    {"name", "Name", veingine::schema::PropertyType::text, offsetof(Metadata, name), sizeof(Metadata::name)}};
constexpr veingine::schema::Property parent_fields[]{
    {"id", "Parent ID", veingine::schema::PropertyType::u64, offsetof(ParentValue, id), 0}};
constexpr veingine::schema::Property mesh_fields[]{{"path", "Mesh path", veingine::schema::PropertyType::text,
                                                    offsetof(MeshPath, path), sizeof(MeshPath::path), assets::mesh_asset_kind}};
} // namespace
const veingine::schema::Schema builtins[builtin_count]{
    {"name",
     "Identity",
     identity_fields,
     nullptr,
     {sizeof(Metadata), alignof(Metadata), ecs::ECS_ARCHETYPE},
     property_count(identity_fields),
     true},
    {"parent",
     "Hierarchy",
     parent_fields,
     nullptr,
     {sizeof(ParentValue), alignof(ParentValue), ecs::ECS_ARCHETYPE},
     property_count(parent_fields),
     true},
    scene::transform_schema(),
    {"mesh",
     "Mesh",
     mesh_fields,
     nullptr,
     {sizeof(MeshPath), alignof(MeshPath), ecs::ECS_SPARSE},
     property_count(mesh_fields),
     false},
};
} // namespace veingine::level::detail
