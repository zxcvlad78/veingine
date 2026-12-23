#include "veingine/scene/schema.hpp"
namespace veingine::scene {
namespace {
constexpr Transform identity{};
#define FIELD(key,label,vector,axis) {key,label,schema::PropertyType::f32,offsetof(Transform,vector)+offsetof(decltype(Transform::vector),axis),0}
constexpr schema::Property fields[]{
    FIELD("position.x","Position X",translation,x),FIELD("position.y","Position Y",translation,y),FIELD("position.z","Position Z",translation,z),
    FIELD("rotation.x","Rotation X",rotation,x),FIELD("rotation.y","Rotation Y",rotation,y),FIELD("rotation.z","Rotation Z",rotation,z),FIELD("rotation.w","Rotation W",rotation,w),
    FIELD("scale.x","Scale X",scale,x),FIELD("scale.y","Scale Y",scale,y),FIELD("scale.z","Scale Z",scale,z)};
#undef FIELD
bool valid(const void *p){Matrix4 ignored{};return p&&transform_matrix(*static_cast<const Transform *>(p),&ignored);}
constexpr schema::Schema desc{"transform","Transform",fields,&identity,{sizeof(Transform),alignof(Transform),ecs::ECS_ARCHETYPE},uint32_t(sizeof(fields)/sizeof(fields[0])),true,valid};
}
const schema::Schema &transform_schema(){return desc;}
} // namespace veingine::scene
