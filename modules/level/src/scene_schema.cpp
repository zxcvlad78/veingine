#include "document_detail.hpp"

namespace veingine::level::detail {
namespace {
template <size_t N> constexpr uint32_t property_count(const veingine::schema::Property (&)[N]) {
    return uint32_t(N);
}
constexpr veingine::schema::Property identity_fields[]{
    {"name", "Name", veingine::schema::PropertyType::text, offsetof(Metadata, name), sizeof(Metadata::name)}};
constexpr veingine::schema::Property parent_fields[]{
    {"id", "Parent ID", veingine::schema::PropertyType::u64, offsetof(ParentValue, id), 0}};
#define FIELD(key, label, vector, axis)                                                                      \
    {key, label, veingine::schema::PropertyType::f32,                                                        \
     offsetof(scene::Transform, vector) + offsetof(decltype(scene::Transform::vector), axis), 0}
constexpr veingine::schema::Property transform_properties[]{FIELD("position.x", "Position X", translation, x),
                                                            FIELD("position.y", "Position Y", translation, y),
                                                            FIELD("position.z", "Position Z", translation, z),
                                                            FIELD("rotation.x", "Rotation X", rotation, x),
                                                            FIELD("rotation.y", "Rotation Y", rotation, y),
                                                            FIELD("rotation.z", "Rotation Z", rotation, z),
                                                            FIELD("rotation.w", "Rotation W", rotation, w),
                                                            FIELD("scale.x", "Scale X", scale, x),
                                                            FIELD("scale.y", "Scale Y", scale, y),
                                                            FIELD("scale.z", "Scale Z", scale, z)};
#undef FIELD
constexpr veingine::schema::Property mesh_fields[]{{"path", "Mesh path", veingine::schema::PropertyType::text,
                                                    offsetof(MeshPath, path), sizeof(MeshPath::path)}};
} // namespace
const scene::Transform identity_transform{};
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
    {"transform",
     "Transform",
     transform_properties,
     &identity_transform,
     {sizeof(scene::Transform), alignof(scene::Transform), ecs::ECS_ARCHETYPE},
     property_count(transform_properties),
     true},
    {"mesh",
     "Mesh",
     mesh_fields,
     nullptr,
     {sizeof(MeshPath), alignof(MeshPath), ecs::ECS_SPARSE},
     property_count(mesh_fields),
     false},
};
} // namespace veingine::level::detail
