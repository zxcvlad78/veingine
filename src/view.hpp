#pragma once
#include "simulation.hpp"
#include <glm/glm.hpp>

namespace rts::client {
float terrain_height(float x,float z);
glm::vec3 ground(float x,float z);
struct Camera {
    glm::vec3 center{};
    float zoom{10.0f};
    glm::vec3 viewpoint() const;
    glm::mat4 matrix(int w,int h) const;
};
glm::vec2 project(glm::vec3 p,const glm::mat4& matrix,int w,int h);
Cell pick(float x,float y,const glm::mat4& matrix,int w,int h);
glm::vec3 position(const Unit& unit,float alpha);
}
