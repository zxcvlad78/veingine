#include "view.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include <cmath>
namespace rts::client {
using glm::vec2; using glm::vec3; using glm::vec4; using glm::mat4;
float terrain_height(float x,float z) {
    return .13f*std::sin(x*.48f)*std::cos(z*.34f)+.065f*std::sin((x+z)*1.08f);
}
vec3 ground(float x,float z){return {x,terrain_height(x,z),z};}
vec3 Camera::viewpoint()const{return center+vec3{0,zoom*1.72f,zoom*1.95f};}
mat4 Camera::matrix(int w,int h) const {
        const float aspect=static_cast<float>(w)/static_cast<float>(h);
        return glm::perspective(glm::radians(41.0f),aspect,.1f,150.0f) *
            glm::lookAt(viewpoint(),center,vec3{0,1,0});
}
vec2 project(vec3 p,const mat4& m,int w,int h) {
    vec4 clip=m*vec4(p,1);clip/=clip.w;
    return {(clip.x+1)*w*.5f,(1-clip.y)*h*.5f};
}
Cell pick(float x,float y,const mat4& m,int w,int h) {
    const vec2 ndc{2*x/w-1,1-2*y/h};
    const auto inv=glm::inverse(m);
    vec4 a=inv*vec4(ndc,-1,1),b=inv*vec4(ndc,1,1);a/=a.w;b/=b.w;
    const auto d=b-a;if(std::abs(d.y)<1e-6f)return {-1,-1};float t=-a.y/d.y;
    for(int i=0;i<8;++i){const auto p=a+d*t;t=(terrain_height(p.x,p.z)-a.y)/d.y;}
    const vec3 p=vec3(a+d*t);
    if(!std::isfinite(p.x)||!std::isfinite(p.z)||t<0||std::abs(p.x)>1000000||std::abs(p.z)>1000000)return {-1,-1};
    return {static_cast<int>(std::floor(p.x)),static_cast<int>(std::floor(p.z))};
}
vec3 position(const rts::Unit& u,float alpha) {
    auto p=glm::mix(vec3{u.previous.x+.5f,0,u.previous.z+.5f},vec3{u.cell.x+.5f,0,u.cell.z+.5f},alpha);
    p.y=terrain_height(p.x,p.z);return p;
}
}
