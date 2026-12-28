#include "veingine/renderer3d/point_light_schema.hpp"

namespace veingine::renderer3d {
namespace {
constexpr schema::Property fields[]{
    {"intensity.r","Intensity R",schema::PropertyType::f32,offsetof(PointLight,intensity),0},
    {"intensity.g","Intensity G",schema::PropertyType::f32,offsetof(PointLight,intensity)+sizeof(float),0},
    {"intensity.b","Intensity B",schema::PropertyType::f32,offsetof(PointLight,intensity)+2*sizeof(float),0},
    {"range","Range",schema::PropertyType::f32,offsetof(PointLight,range),0},
    {"source_radius","Source radius",schema::PropertyType::f32,offsetof(PointLight,source_radius),0}
};
bool validate(const void *p){return p&&point_light_valid(*static_cast<const PointLight *>(p));}
constexpr schema::Schema descriptor{"point_light","Point light",fields,nullptr,
    {sizeof(PointLight),alignof(PointLight),ecs::ECS_SPARSE},uint32_t(sizeof(fields)/sizeof(*fields)),false,validate};
}
const schema::Schema &point_light_schema(){return descriptor;}
}
