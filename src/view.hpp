#pragma once
#include "client_config.hpp"
#include "simulation.hpp"
#include <glm/glm.hpp>
namespace rts::client {
float terrain_height(const TerrainSettings &, float x, float z);
glm::vec3 ground(const TerrainSettings &, float x, float z);
struct Camera {
    glm::vec3 center{};
    float zoom{};
    CameraSettings settings{};
};
glm::vec3 camera_viewpoint(const Camera &);
glm::mat4 camera_matrix(const Camera &, int w, int h);
glm::vec2 project(glm::vec3 p, const glm::mat4 &, int w, int h);
Cell pick(const TerrainSettings &, float x, float y, const glm::mat4 &, int w, int h);
glm::vec3 position(const TerrainSettings &, const Unit &, float alpha);
} // namespace rts::client
