#include "veingine/renderer3d/material.hpp"
#include "veingine/graphics/detail/gl.hpp"
#include "veingine/graphics/shader.hpp"
#include "veingine/scene/transform.hpp"
#include <math.h>
#include <string.h>
namespace veingine::renderer3d {
using graphics::RenderError;
using graphics::shader_destroy;
using graphics::shader_link_source;

using graphics::detail::gl_begin;
using graphics::detail::gl_ok;
using graphics::detail::render_fail;

bool lit_program_create(LitProgram *out, RenderError *error) {
    if (!out || out->id)
        return render_fail(error, "invalid lit program");
    const char *vs = R"(#version 330 core
layout(location=0) in vec3 position;
layout(location=1) in vec3 color;
layout(location=2) in vec3 normal;
layout(location=3) in vec3 next_position;
layout(location=4) in vec3 next_normal;
layout(location=5) in mat4 instance_transform;
layout(location=9) in vec2 uv_in;
uniform mat4 view_projection,model,light_matrix;
uniform float frame_mix;
uniform bool instanced;
out vec3 n,tint_vertex;
out vec2 uv;
out vec4 light_clip;
void main(){
    mat4 transform=instanced?instance_transform:model;
    vec4 world=transform*vec4(mix(position,next_position,frame_mix),1.0);
    gl_Position=view_projection*world;
    n=transpose(inverse(mat3(transform)))*mix(normal,next_normal,frame_mix);
    tint_vertex=color; uv=uv_in; light_clip=light_matrix*world;
})";
    const char *fs = R"(#version 330 core
in vec3 n,tint_vertex;
in vec2 uv;
in vec4 light_clip;
uniform sampler2D albedo,shadow_map;
uniform bool textured,has_shadow;
uniform vec4 tint;
uniform vec3 light_direction,light_color,ambient;
uniform float shadow_bias;
out vec4 fragment;
float visibility(){
    if(!has_shadow || light_clip.w<=0.0) return 1.0;
    vec3 p=light_clip.xyz/light_clip.w*0.5+0.5;
    if(any(lessThan(p,vec3(0.0)))||any(greaterThan(p,vec3(1.0)))) return 1.0;
    return p.z-shadow_bias<=texture(shadow_map,p.xy).r?1.0:0.0;
}
void main(){
    vec4 base=tint*vec4(tint_vertex,1.0)*(textured?texture(albedo,uv):vec4(1.0));
    float nn=length(n);
    float ndl=nn>0.0?max(0.0,dot(n/nn,light_direction)):0.0;
    fragment=vec4(base.rgb*(ambient+light_color*ndl*visibility()),base.a);
})";
    LitProgram p{};
    if (!shader_link_source(vs, fs, &p.id, error))
        return false;
    p.view = glGetUniformLocation(p.id, "view_projection");
    p.model = glGetUniformLocation(p.id, "model");
    p.frame_mix = glGetUniformLocation(p.id, "frame_mix");
    p.instanced = glGetUniformLocation(p.id, "instanced");
    p.texture = glGetUniformLocation(p.id, "albedo");
    p.textured = glGetUniformLocation(p.id, "textured");
    p.tint = glGetUniformLocation(p.id, "tint");
    p.light_direction = glGetUniformLocation(p.id, "light_direction");
    p.light_color = glGetUniformLocation(p.id, "light_color");
    p.ambient = glGetUniformLocation(p.id, "ambient");
    p.shadow_map = glGetUniformLocation(p.id, "shadow_map");
    p.has_shadow = glGetUniformLocation(p.id, "has_shadow");
    p.light_matrix = glGetUniformLocation(p.id, "light_matrix");
    p.shadow_bias = glGetUniformLocation(p.id, "shadow_bias");
    const bool uniforms_ok = gl_ok(error, "lit program uniforms");
    if (!uniforms_ok || p.view < 0 || p.model < 0 || p.frame_mix < 0 || p.instanced < 0 || p.texture < 0 ||
        p.textured < 0 || p.tint < 0 || p.light_direction < 0 || p.light_color < 0 || p.ambient < 0 ||
        p.shadow_map < 0 || p.has_shadow < 0 || p.light_matrix < 0 || p.shadow_bias < 0) {
        if (uniforms_ok)
            render_fail(error, "lit shader missing uniforms");
        lit_program_destroy(&p);
        return false;
    }
    *out = p;
    return true;
}
void lit_program_destroy(LitProgram *p) {
    if (p) {
        shader_destroy(&p->id);
        *p = {};
    }
}
static bool finite_array(const float *p, size_t count) {
    if (!p)
        return false;
    for (size_t i = 0; i < count; ++i)
        if (!isfinite(p[i]))
            return false;
    return true;
}
bool lit_draw(const LitProgram &p, const Mesh3D &mesh, const Material3D &material,
              const DirectionalLightParams &light, const DirectionalShadow *shadow, const float view[16],
              const float model[16], float frame_mix, bool instanced, RenderError *e) {
    if (!p.id || !mesh.vao || !mesh.layout_valid ||
        (material.albedo && (!material.albedo->id || !mesh.textured)) || !finite_array(view, 16) ||
        !finite_array(model, 16) || !finite_array(material.tint, 4) || !finite_array(light.direction, 3) ||
        !finite_array(light.color, 3) || !finite_array(light.ambient, 3) || !isfinite(frame_mix) ||
        frame_mix < 0 || frame_mix > 1)
        return render_fail(e, "invalid lit draw");
    if (!instanced) {
        scene::Matrix4 transform{};
        memcpy(transform.values, model, sizeof(transform.values));
        if (!scene::matrix_invertible(transform))
            return render_fail(e, "lit draw model must be nonsingular affine");
    }
    if (shadow && (!shadow->target || !shadow->target->depth || !finite_array(shadow->view_projection, 16) ||
                   !isfinite(shadow->bias) || shadow->bias < 0))
        return render_fail(e, "invalid shadow");
    const float length = hypotf(hypotf(light.direction[0], light.direction[1]), light.direction[2]);
    if (length <= 0 || !isfinite(length))
        return render_fail(e, "invalid direction");
    if (!gl_begin(e))
        return false;
    glUseProgram(p.id);
    glUniformMatrix4fv(p.view, 1, GL_FALSE, view);
    glUniformMatrix4fv(p.model, 1, GL_FALSE, model);
    glUniform1f(p.frame_mix, frame_mix);
    glUniform1i(p.instanced, instanced);
    glUniform4fv(p.tint, 1, material.tint);
    glUniform3f(p.light_direction, light.direction[0] / length, light.direction[1] / length,
                light.direction[2] / length);
    glUniform3fv(p.light_color, 1, light.color);
    glUniform3fv(p.ambient, 1, light.ambient);
    glUniform1i(p.textured, material.albedo != nullptr);
    glUniform1i(p.texture, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, material.albedo ? material.albedo->id : 0);
    glUniform1i(p.has_shadow, shadow != nullptr);
    glUniform1i(p.shadow_map, 1);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, shadow ? shadow->target->depth : 0);
    if (shadow) {
        glUniformMatrix4fv(p.light_matrix, 1, GL_FALSE, shadow->view_projection);
        glUniform1f(p.shadow_bias, shadow->bias);
    }
    glActiveTexture(GL_TEXTURE0);
    if (instanced)
        mesh_draw_instances(mesh, Primitive::triangles);
    else
        mesh_draw(mesh, Primitive::triangles);
    return gl_ok(e, "lit draw");
}
} // namespace veingine::renderer3d
