#include "veingine/particles/schema.hpp"
namespace veingine::particles {
namespace {
#define FIELD(key,label,type,field) {key,label,schema::PropertyType::type,offsetof(Emitter,field),0}
#define VECTOR(key,label,field,axis) {key,label,schema::PropertyType::f32,offsetof(Emitter,field)+offsetof(scene::Vec3,axis),0}
#define VIS(key,label,field) {key,label,schema::PropertyType::f32,offsetof(Emitter,visual)+offsetof(Visual,field),0}
#define ARRAY(key,label,field,i) {key,label,schema::PropertyType::f32,offsetof(Emitter,visual)+offsetof(Visual,field)+i*sizeof(float),0}
constexpr schema::Property fields[]{
    FIELD("interval_ns","Interval (ns)",u64,interval_ns),FIELD("lifetime_ns","Lifetime (ns)",u64,lifetime_ns),
    FIELD("seed","Seed",u64,seed),FIELD("enabled","Enabled",boolean,enabled),
    VECTOR("velocity_min.x","Minimum velocity X",velocity_min,x),VECTOR("velocity_min.y","Minimum velocity Y",velocity_min,y),VECTOR("velocity_min.z","Minimum velocity Z",velocity_min,z),
    VECTOR("velocity_max.x","Maximum velocity X",velocity_max,x),VECTOR("velocity_max.y","Maximum velocity Y",velocity_max,y),VECTOR("velocity_max.z","Maximum velocity Z",velocity_max,z),
    VECTOR("acceleration.x","Acceleration X",acceleration,x),VECTOR("acceleration.y","Acceleration Y",acceleration,y),VECTOR("acceleration.z","Acceleration Z",acceleration,z),
    VIS("width","Width",width),VIS("height","Height",height),VIS("rotation","Rotation",rotation),VIS("spin","Angular velocity",spin),VIS("growth","Size growth",growth),
    ARRAY("uv.u0","Atlas U0",uv,0),ARRAY("uv.v0","Atlas V0",uv,1),ARRAY("uv.u1","Atlas U1",uv,2),ARRAY("uv.v1","Atlas V1",uv,3),
    ARRAY("color.r","Red",color,0),ARRAY("color.g","Green",color,1),ARRAY("color.b","Blue",color,2),ARRAY("color.a","Alpha",color,3),
    VIS("fade_in","Fade in",fade_in),VIS("fade_out","Fade out",fade_out)
};
#undef ARRAY
#undef VIS
#undef VECTOR
#undef FIELD
bool valid(const void *p){return p&&emitter_valid(*static_cast<const Emitter*>(p));}
// The default is disabled; authors supply a complete template before enabling.
constexpr Emitter disabled{};
constexpr schema::Schema descriptor{"particle_emitter","Particle emitter",fields,&disabled,
    {sizeof(Emitter),alignof(Emitter),ecs::ECS_ARCHETYPE},uint32_t(sizeof(fields)/sizeof(*fields)),false,valid};
}
const schema::Schema &emitter_schema(){return descriptor;}
}
