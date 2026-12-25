#include "veingine/graphics/device.hpp"
#include "veingine/graphics/shader.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/graphics/texture.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/renderer2d/batch.hpp"
#include "veingine/renderer2d/instances.hpp"
#include "veingine/renderer2d/sprite.hpp"
#include "veingine/renderer3d/material.hpp"
#include "veingine/renderer3d/mesh.hpp"
#include <GL/glew.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
using namespace veingine::graphics;
using namespace veingine::platform;
using namespace veingine::renderer2d;
using namespace veingine::renderer3d;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            fprintf(stderr, "%s:%d: %s (%s)\n", __FILE__, __LINE__, #x, err.message);                        \
            exit(1);                                                                                         \
        }                                                                                                    \
    } while (0)
int main() {
    RenderError err{};
    Window w{};
    WindowError window_error{};
    if (!window_open(&w, {"Veingine GPU test", 128, 96, 3, 3, 0, true, false}, &window_error)) {
        fprintf(stderr, "%s\n", window_error.message);
        return 1;
    }
    RenderTarget target{};
    CHECK(target_create(&target, 64, 64, true, true, TextureFilter::nearest, &err));
    target_bind(&target);
    const char *vs3 = R"(#version 330 core
layout(location=0) in vec3 position;
layout(location=1) in vec3 color;
layout(location=3) in vec3 next_position;
layout(location=5) in mat4 instance_transform;
uniform bool instanced;
uniform float frame_mix;
out vec3 tint;
void main(){vec4 p=vec4(mix(position,next_position,frame_mix),1.0);gl_Position=instanced?instance_transform*p:p;tint=color;})";
    const char *fs3 = R"(#version 330 core
in vec3 tint;out vec4 fragment;void main(){fragment=vec4(tint,1.0);})";
    uint32_t program = 0;
    CHECK(shader_link_source(vs3, fs3, &program, &err));
    uint32_t invalid = 0;
    CHECK(!shader_link_source("malformed", fs3, &invalid, &err));
    const Vertex3D vertices[] = {
        {{-.9f, -.9f, 0}, {.1f, .2f, .9f}, {0, 0, 1}}, {{.9f, -.9f, 0}, {.1f, .2f, .9f}, {0, 0, 1}},
        {{0, .9f, 0}, {.1f, .2f, .9f}, {0, 0, 1}},     {{-.9f, -.9f, 0}, {.1f, .2f, .9f}, {0, 0, 1}},
        {{-.4f, -.9f, 0}, {.1f, .2f, .9f}, {0, 0, 1}}, {{-.7f, -.4f, 0}, {.1f, .2f, .9f}, {0, 0, 1}}};
    const uint32_t indices[] = {0, 1, 2}, bad[] = {0, 1, 3};
    Mesh3D mesh{};
    glEnable(static_cast<GLenum>(~0u));
    CHECK(!mesh_create(&mesh, &err) && !mesh.vao && !mesh.vertices);
    CHECK(mesh_create(&mesh, &err));
    CHECK(!mesh_upload(&mesh, vertices, 3, 2, bad, 3, BufferUsage::immutable, &err));
    CHECK(mesh_upload(&mesh, vertices, 3, 2, indices, 3, BufferUsage::immutable, &err));
    CHECK(!mesh_upload(&mesh, vertices, 3, 1, nullptr, 0, static_cast<BufferUsage>(-1), &err) &&
          mesh.vertex_count == 3 && mesh.index_count == 3 && mesh.frames == 2 && mesh.layout_valid);
    glEnable(static_cast<GLenum>(~0u));
    CHECK(!mesh_upload(&mesh, vertices, 3, 1, nullptr, 0, BufferUsage::immutable, &err) &&
          mesh.vertex_count == 3 && mesh.index_count == 3 && mesh.frames == 2 && mesh.layout_valid);
    CHECK(!mesh_select_frames(&mesh, 2, 0, &err));
    CHECK(mesh_select_frames(&mesh, 0, 1, &err));
    glUseProgram(program);
    glUniform1f(glGetUniformLocation(program, "frame_mix"), 0);
    glEnable(GL_DEPTH_TEST);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    unsigned char pixel[4]{};
    mesh_draw(mesh, static_cast<Primitive>(-1));
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[0] == 0 && pixel[1] == 0 && pixel[2] == 0);
    mesh_draw(mesh, Primitive::triangles);
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[2] > 200 && pixel[0] < 40);
    glUniform1f(glGetUniformLocation(program, "frame_mix"), 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    mesh_draw(mesh, Primitive::triangles);
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[2] < 5);
    CHECK(mesh_select_frames(&mesh, 0, 0, &err));
    glUniform1f(glGetUniformLocation(program, "frame_mix"), 0);
    glUniform1i(glGetUniformLocation(program, "instanced"), 1);
    const Instance3D transforms[] = {{{.25f, 0, 0, 0, 0, .25f, 0, 0, 0, 0, 1, 0, -.5f, 0, 0, 1}},
                                     {{.25f, 0, 0, 0, 0, .25f, 0, 0, 0, 0, 1, 0, .5f, 0, 0, 1}}};
    CHECK(mesh_upload_instances(&mesh, transforms, 2, BufferUsage::immutable, &err));
    CHECK(!mesh_upload_instances(&mesh, transforms, 1, static_cast<BufferUsage>(-1), &err) &&
          mesh.instance_count == 2);
    CHECK(!mesh_upload_instances(&mesh, nullptr, 2, BufferUsage::stream, &err));
    InstanceAppearance3D appearances[2]{};
    CHECK(!mesh_upload_instance_appearance(&mesh,appearances,1,BufferUsage::stream,&err)&&!mesh.instance_appearance);
    appearances[1].team_color[0]=-1;
    CHECK(!mesh_upload_instance_appearance(&mesh,appearances,2,BufferUsage::stream,&err)&&!mesh.instance_appearance);
    appearances[1].team_color[0]=1;appearances[1].tint[0]=2;
    CHECK(mesh_upload_instance_appearance(&mesh,appearances,2,BufferUsage::stream,&err)&&mesh.instance_appearance&&
          !mesh.appearance_normalized);
    CHECK(mesh_upload_instances(&mesh,transforms,2,BufferUsage::stream,&err)&&!mesh.instance_appearance);
    glBindVertexArray(mesh.vao);
    GLint attr14{},attr15{};glGetVertexAttribiv(14,GL_VERTEX_ATTRIB_ARRAY_ENABLED,&attr14);glGetVertexAttribiv(15,GL_VERTEX_ATTRIB_ARRAY_ENABLED,&attr15);
    CHECK(!attr14&&!attr15);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    mesh_draw_instances(mesh, Primitive::triangles);
    CHECK(read_rgba({16, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[2] > 200);
    CHECK(read_rgba({48, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[2] > 200);
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[2] < 5);
    // Switch to non-indexed mesh without recreating instance geometry.
    CHECK(mesh_upload(&mesh, vertices, 3, 1, nullptr, 0, BufferUsage::stream, &err));
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    mesh_draw_instances(mesh, Primitive::triangles);
    CHECK(read_rgba({16, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[2] > 200);
    CHECK(read_rgba({48, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[2] > 200);
    CHECK(mesh_upload_instances(&mesh, nullptr, 0, BufferUsage::stream, &err));
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    mesh_draw_instances(mesh, Primitive::triangles);
    CHECK(read_rgba({16, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[2] < 5);
    // A real depth pass followed by textured directional lighting and shadows.
    RenderTarget depth{};
    CHECK(target_create(&depth, 64, 64, false, true, TextureFilter::nearest, &err));
    target_bind(&depth);
    glEnable(GL_DEPTH_TEST);
    glClear(GL_DEPTH_BUFFER_BIT);
    glUseProgram(program);
    glUniform1i(glGetUniformLocation(program, "instanced"), 0);
    mesh_draw(mesh, Primitive::triangles);
    target_bind(&target);
    const TexturedVertex3D surface[] = {{{{-.9f, -.9f, .2f}, {1, 1, 1}, {0, 0, 1}}, {0, 0}},
                                        {{{.9f, -.9f, .2f}, {1, 1, 1}, {0, 0, 1}}, {1, 0}},
                                        {{{0, .9f, .2f}, {1, 1, 1}, {0, 0, 1}}, {.5f, 1}}};
    CHECK(mesh_upload_textured(&mesh, surface, 3, 1, indices, 3, BufferUsage::immutable, &err));
    LitProgram lit{};
    CHECK(lit_program_create(&lit, &err));
    const unsigned char color_bytes[] = {128, 64, 32, 255};
    Texture surface_texture{};
    CHECK(texture_create(&surface_texture, 1, 1, TextureFormat::rgba8, TextureFilter::nearest, color_bytes,
                         &err));
    const float identity[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const Material3D mat{&surface_texture, {1, 1, 1, 1}};
    const DirectionalLightParams light{{0, 0, 1}, {.75f, .75f, .75f}, {.25f, .25f, .25f}};
    DirectionalShadow shadows{&depth, {}, .001f};
    for (unsigned i = 0; i < 16; ++i)
        shadows.view_projection[i] = identity[i];
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    CHECK(lit_draw(lit, mesh, mat, light, nullptr, identity, identity, 0, false, &err));
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[0] == 128 && pixel[1] == 64 && pixel[2] == 32);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    CHECK(lit_draw(lit, mesh, mat, light, &shadows, identity, identity, 0, false, &err));
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[0] == 32 && pixel[1] == 16 && pixel[2] == 8);
    // PBR color space, packed material maps, and physically based direct light.
    // The target is linear RGBA8; disable framebuffer conversion for explicit
    // LDR encoding tests. Texture sRGB decode is performed by GL before filtering.
    glDisable(GL_FRAMEBUFFER_SRGB);
    Texture base_srgb{}, emission_srgb{}, orm{}, team{}, normal_map{};
    const unsigned char orm_bytes[] = {128, 255, 0, 255};
    const unsigned char tangent_x[] = {238, 128, 191, 255};
    const unsigned char team_coverage = 255;
    CHECK(texture_create(&base_srgb, 1, 1, TextureFormat::srgb8_alpha8, TextureFilter::nearest, color_bytes,
                         &err));
    CHECK(texture_create(&emission_srgb, 1, 1, TextureFormat::srgb8_alpha8, TextureFilter::nearest,
                         color_bytes, &err));
    CHECK(texture_create(&orm, 1, 1, TextureFormat::rgba8, TextureFilter::nearest, orm_bytes, &err));
    CHECK(texture_create(&team, 1, 1, TextureFormat::mask8, TextureFilter::nearest, &team_coverage, &err));
    CHECK(texture_create(&normal_map, 1, 1, TextureFormat::rgba8, TextureFilter::nearest, tangent_x, &err));
    Material3D pbr{&base_srgb, {1, 1, 1, 1}};
    pbr.pbr.enabled = true;
    float eye[]{0, 0, 2};
    const DirectionalLightParams ambient_only{{0, 0, 1}, {0, 0, 0}, {1, 1, 1}};
    const DirectionalLightParams dark{{0, 0, 1}, {0, 0, 0}, {0, 0, 0}};
    auto draw_pbr = [&](const DirectionalLightParams &lighting) {
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        CHECK(lit_draw(lit, mesh, pbr, lighting, nullptr, identity, identity, 0, false, &err, eye));
        CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err));
    };
    CHECK(!lit_draw(lit, mesh, pbr, ambient_only, nullptr, identity, identity, 0, false, &err));
    pbr.albedo = &surface_texture; // Linear RGBA data is invalid in an sRGB color slot.
    CHECK(!lit_draw(lit, mesh, pbr, ambient_only, nullptr, identity, identity, 0, false, &err, eye));
    pbr.albedo = &base_srgb;
    draw_pbr(ambient_only);
    CHECK(abs(int(pixel[0]) - 55) <= 1 && abs(int(pixel[1]) - 13) <= 1 && abs(int(pixel[2]) - 4) <= 1);
    pbr.pbr.encode_srgb = true;
    draw_pbr(ambient_only);
    CHECK(abs(int(pixel[0]) - 128) <= 1 && abs(int(pixel[1]) - 64) <= 1 && abs(int(pixel[2]) - 32) <= 1);
    pbr.pbr.encode_srgb = false;
    pbr.albedo = nullptr;
    pbr.team_mask = &team;
    pbr.pbr.team_color[1] = pbr.pbr.team_color[2] = 0;
    draw_pbr(ambient_only);
    CHECK(pixel[0] == 255 && !pixel[1] && !pixel[2]);
    pbr.pbr.team_strength = 0;
    draw_pbr(ambient_only);
    CHECK(pixel[0] == 255 && pixel[1] == 255 && pixel[2] == 255);
    pbr.team_mask = nullptr;
    pbr.orm = &orm;
    pbr.pbr.metallic = 1; // ORM blue=0 yields dielectric; R=0.5 affects ambient only.
    draw_pbr(ambient_only);
    CHECK(abs(int(pixel[0]) - 128) <= 1 && abs(int(pixel[1]) - 128) <= 1 && abs(int(pixel[2]) - 128) <= 1);
    pbr.emissive_map = &emission_srgb;
    pbr.pbr.emissive[0] = pbr.pbr.emissive[1] = pbr.pbr.emissive[2] = 1;
    draw_pbr(dark);
    CHECK(abs(int(pixel[0]) - 55) <= 1 && abs(int(pixel[1]) - 13) <= 1 && abs(int(pixel[2]) - 4) <= 1);
    pbr.orm = nullptr;
    pbr.emissive_map = nullptr;
    pbr.pbr.emissive[0] = pbr.pbr.emissive[1] = pbr.pbr.emissive[2] = 0;
    const DirectionalLightParams direct_only{{0, 0, 1}, {.1f, .1f, .1f}, {0, 0, 0}};
    pbr.pbr.roughness = .3f;
    draw_pbr(direct_only);
    const auto smooth = pixel[0];
    pbr.pbr.roughness = .9f;
    draw_pbr(direct_only);
    CHECK(smooth > pixel[0] + 30);
    pbr.pbr.metallic = 0;
    const DirectionalLightParams side_light{{1, 0, 0}, {1, 1, 1}, {0, 0, 0}};
    draw_pbr(side_light);
    CHECK(pixel[0] <= 1);
    pbr.normal = &normal_map;
    draw_pbr(side_light);
    CHECK(pixel[0] > 10);
    pbr.normal = nullptr;
    DirectionalLightParams environment = dark;
    environment.environment.hemisphere = true;
    environment.environment.up[0] = environment.environment.up[1] = 0;
    environment.environment.up[2] = 1;
    environment.environment.sky[0] = 1;
    environment.environment.ground[2] = 1;
    draw_pbr(environment);
    CHECK(pixel[0] == 255 && !pixel[1] && !pixel[2]);
    environment.environment.up[2] = -1;
    draw_pbr(environment);
    CHECK(!pixel[0] && !pixel[1] && pixel[2] == 255);
    // Rim is authored, view-dependent, additive and disabled by zero strength.
    environment = dark;
    environment.environment.rim_color[1] = 1;
    environment.environment.rim_strength = .5f;
    environment.environment.rim_power = 2;
    eye[0] = 2;
    eye[2] = .2f;
    draw_pbr(environment);
    CHECK(!pixel[0] && abs(int(pixel[1]) - 128) <= 1 && !pixel[2]);
    eye[0] = 0;
    eye[2] = 2;
    environment = dark;
    environment.environment.fog_color[0] = 1;
    environment.environment.fog_density = .3850818f; // ln(2)/1.8 world units: ~50% transmittance.
    draw_pbr(environment);
    CHECK(abs(int(pixel[0]) - 128) <= 2 && !pixel[1] && !pixel[2]);
    environment.environment.fog_height_falloff = 1;
    environment.environment.fog_base_height = -10;
    draw_pbr(environment);
    CHECK(pixel[0] <= 1);
    environment.environment.fog_base_height = 10;
    draw_pbr(environment);
    CHECK(pixel[0] >= 254);
    environment.environment.fog_density = -1;
    CHECK(!lit_draw(lit, mesh, pbr, environment, nullptr, identity, identity, 0, false, &err, eye));
    // Controlled depth discontinuity: left half depth=.25, right half=1.
    // Compare binary visibility with 3x3 percentage-closer filtering at the edge.
    target_bind(&depth);
    glClearDepth(1);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_SCISSOR_TEST);
    glScissor(0, 0, 32, 64);
    glClearDepth(.25);
    glClear(GL_DEPTH_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
    glClearDepth(1);
    target_bind(&target);
    const DirectionalLightParams full_direct{{0, 0, 1}, {1, 1, 1}, {0, 0, 0}};
    shadows.pcf_radius = 0;
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    CHECK(lit_draw(lit, mesh, mat, full_direct, &shadows, identity, identity, 0, false, &err));
    CHECK(read_rgba({31, 32, 1, 1}, pixel, 4, &err) && !pixel[0]);
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err) && pixel[0] == 128);
    shadows.pcf_radius = 1;
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    CHECK(lit_draw(lit, mesh, mat, full_direct, &shadows, identity, identity, 0, false, &err));
    CHECK(read_rgba({31, 32, 1, 1}, pixel, 4, &err) && abs(int(pixel[0]) - 43) <= 1);
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err) && abs(int(pixel[0]) - 85) <= 1);
    shadows.pcf_radius = 5;
    CHECK(!lit_draw(lit, mesh, mat, full_direct, &shadows, identity, identity, 0, false, &err));
    pbr.pbr.roughness = 1.1f;
    CHECK(!lit_draw(lit, mesh, pbr, side_light, nullptr, identity, identity, 0, false, &err, eye));
    texture_destroy(&normal_map);
    texture_destroy(&team);
    texture_destroy(&orm);
    texture_destroy(&emission_srgb);
    texture_destroy(&base_srgb);
    // Four isolated array layers. Selection is driven by actual world
    // height/slope, not alpha/color atlas coordinates or material names.
    TextureArray layer_albedo{}, layer_orm{}, layer_normal{};
    const uint8_t layer_colors[]{255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255};
    const uint8_t layer_properties[]{255, 255, 0, 0, 255, 255, 0, 255, 255, 255, 0, 128, 255, 255, 0, 128};
    const uint8_t layer_normals[]{128, 128, 255, 255, 128, 128, 255, 255,
                                  128, 128, 255, 255, 128, 128, 255, 255};
    CHECK(texture_array_create(&layer_albedo, 1, 1, 4, TextureFormat::srgb8_alpha8, TextureFilter::nearest,
                               layer_colors, sizeof(layer_colors), &err));
    CHECK(texture_array_create(&layer_orm, 1, 1, 4, TextureFormat::rgba8, TextureFilter::nearest,
                               layer_properties, sizeof(layer_properties), &err));
    CHECK(texture_array_create(&layer_normal, 1, 1, 4, TextureFormat::rgba8, TextureFilter::nearest,
                               layer_normals, sizeof(layer_normals), &err));
    Material3D layered{nullptr, {1, 1, 1, 1}};
    layered.pbr.enabled = true;
    layered.layer_blend.enabled = true;
    layered.layer_blend.world_uv = false;
    layered.layer_blend.relief_width = 0;
    layered.layer_albedo = &layer_albedo;
    layered.layer_orm = &layer_orm;
    layered.layer_normal = &layer_normal;
    const float lower[]{-1, -.3f, 0, .3f}, upper[]{-.3f, 0, .3f, 1};
    for (unsigned i = 0; i < 4; ++i) {
        layered.layer_blend.layers[i].height_min = lower[i];
        layered.layer_blend.layers[i].height_max = upper[i];
    }
    auto draw_layer = [&]() {
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        CHECK(lit_draw(lit, mesh, layered, ambient_only, nullptr, identity, identity, 0, false, &err, eye));
    };
    draw_layer();
    CHECK(read_rgba({32, 8, 1, 1}, pixel, 4, &err) && pixel[0] == 255 && !pixel[1] && !pixel[2]);
    CHECK(read_rgba({32, 24, 1, 1}, pixel, 4, &err) && !pixel[0] && pixel[1] == 255 && !pixel[2]);
    CHECK(read_rgba({32, 36, 1, 1}, pixel, 4, &err) && !pixel[0] && !pixel[1] && pixel[2] == 255);
    CHECK(read_rgba({32, 48, 1, 1}, pixel, 4, &err) && pixel[0] == 255 && pixel[1] == 255 && pixel[2] == 255);
    layered.layer_blend.layers[0].height_max = 0;
    layered.layer_blend.layers[0].height_width = .2f;
    layered.layer_blend.layers[1].height_min = 0;
    layered.layer_blend.layers[1].height_max = 1;
    layered.layer_blend.layers[1].height_width = .2f;
    layered.layer_blend.layers[2].weight = layered.layer_blend.layers[3].weight = 0;
    draw_layer();
    CHECK(read_rgba({32, 31, 1, 1}, pixel, 4, &err) && pixel[0] > 100 && pixel[0] < 155 && pixel[1] > 100 &&
          pixel[1] < 155 && !pixel[2]);
    // Relief-alpha favors the higher layer within the overlapping region.
    layered.layer_blend.relief_width = .1f;
    layered.layer_blend.relief_strength = 1;
    draw_layer();
    CHECK(read_rgba({32, 31, 1, 1}, pixel, 4, &err) && !pixel[0] && pixel[1] == 255 && !pixel[2]);
    // Surface lies in XY, so slope is vertical relative to default +Y up.
    layered.layer_blend.relief_width = 0;
    for (unsigned i = 0; i < 2; ++i) {
        layered.layer_blend.layers[i].height_min = -1;
        layered.layer_blend.layers[i].height_max = 1;
    }
    layered.layer_blend.layers[0].slope_max = .2f;
    layered.layer_blend.layers[1].slope_min = .8f;
    draw_layer();
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err) && !pixel[0] && pixel[1] == 255 && !pixel[2]);
    // No authored coverage: explicit fallback layer, not a game-specific default.
    layered.layer_blend.layers[1].slope_max = .9f;
    layered.layer_blend.fallback_layer = 3;
    draw_layer();
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err) && pixel[0] == 255 && pixel[1] == 255 && pixel[2] == 255);
    layered.albedo = &surface_texture;
    CHECK(!lit_draw(lit, mesh, layered, ambient_only, nullptr, identity, identity, 0, false, &err, eye));
    layered.albedo = nullptr;
    layered.layer_normal = nullptr;
    CHECK(!lit_draw(lit, mesh, layered, ambient_only, nullptr, identity, identity, 0, false, &err, eye));
    // A control mask's RGBA sum denotes coverage. A half-weight fourth
    // channel selects white with 50% coverage over red procedural ground.
    Texture control{}, control_zero{};
    const uint8_t half_control[]{0, 0, 0, 128}, zero_control[]{0, 0, 0, 0};
    CHECK(texture_create(&control, 1, 1, TextureFormat::rgba8, TextureFilter::nearest, half_control, &err));
    CHECK(texture_create(&control_zero, 1, 1, TextureFormat::rgba8, TextureFilter::nearest, zero_control,
                         &err));
    layered.layer_normal = &layer_normal;
    layered.layer_blend.layers[0].slope_max = 1;
    layered.layer_blend.layers[1].weight = 0;
    layered.layer_blend.fallback_layer = 0;
    layered.layer_blend.control_origin[0] = layered.layer_blend.control_origin[1] = -1;
    layered.layer_blend.control_extent[0] = layered.layer_blend.control_extent[1] = 2;
    layered.layer_blend.control_strength = 1;
    layered.layer_control = &control;
    draw_layer();
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err) && pixel[0] == 255 && abs(int(pixel[1]) - 128) <= 1 &&
          abs(int(pixel[2]) - 128) <= 1);
    layered.layer_control = &control_zero;
    draw_layer();
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err) && pixel[0] == 255 && !pixel[1] && !pixel[2]);
    layered.layer_control = &control;
    layered.layer_blend.control_origin[0] = 10; // Outside world bounds: procedural.
    draw_layer();
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err) && pixel[0] == 255 && !pixel[1] && !pixel[2]);
    layered.pbr.alpha_cutoff = .5f;
    CHECK(!lit_draw(lit, mesh, layered, ambient_only, nullptr, identity, identity, 0, false, &err, eye));
    layered.pbr.alpha_cutoff = 0;
    layered.layer_control = nullptr;
    CHECK(!lit_draw(lit, mesh, layered, ambient_only, nullptr, identity, identity, 0, false, &err, eye));
    texture_destroy(&control);
    texture_destroy(&control_zero);
    texture_array_destroy(&layer_normal);
    texture_array_destroy(&layer_orm);
    texture_array_destroy(&layer_albedo);
    // Masked foliage uses coverage from the SRGB albedo's linear alpha.
    // The left half discards before depth writes; the right remains opaque.
    Texture cutout{};
    const uint8_t cutout_pixels[]{255, 0, 0, 0, 0, 255, 0, 255};
    CHECK(texture_create(&cutout, 2, 1, TextureFormat::srgb8_alpha8, TextureFilter::nearest, cutout_pixels,
                         &err));
    Material3D foliage{&cutout, {1, 1, 1, 1}};
    foliage.pbr.enabled = true;
    foliage.pbr.alpha_cutoff = .5f;
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glClearDepth(1);
    glDisable(GL_CULL_FACE);
    const auto draw_cutout = [&](const DirectionalLightParams &lighting) {
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        CHECK(lit_draw(lit, mesh, foliage, lighting, nullptr, identity, identity, 0, false, &err, eye));
    };
    draw_cutout(ambient_only);
    CHECK(read_rgba({24, 32, 1, 1}, pixel, 4, &err) && !pixel[0] && !pixel[1] && !pixel[2]);
    float discarded_depth{};
    glReadPixels(24, 32, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &discarded_depth);
    CHECK(discarded_depth == 1);
    CHECK(read_rgba({40, 32, 1, 1}, pixel, 4, &err) && !pixel[0] && pixel[1] == 255 && !pixel[2] &&
          pixel[3] == 255);
    float covered_depth{};
    glReadPixels(40, 32, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &covered_depth);
    CHECK(covered_depth < 1);
    foliage.tint[3] = .4f;
    draw_cutout(ambient_only);
    CHECK(read_rgba({40, 32, 1, 1}, pixel, 4, &err) && !pixel[1]);
    foliage.tint[3] = .75f;
    draw_cutout(ambient_only);
    CHECK(read_rgba({40, 32, 1, 1}, pixel, 4, &err) && pixel[1] == 255 && pixel[3] == 255);
    // Single-card geometry can render from behind without changing caller GL
    // cull state. A reversed normal also receives the opposite directional light.
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CW);
    draw_cutout(ambient_only);
    CHECK(read_rgba({40, 32, 1, 1}, pixel, 4, &err) && !pixel[1]);
    foliage.pbr.double_sided = true;
    eye[2] = -2;
    const DirectionalLightParams rear_light{{0, 0, -1}, {1, 1, 1}, {0, 0, 0}};
    draw_cutout(rear_light);
    CHECK(glIsEnabled(GL_CULL_FACE) && read_rgba({40, 32, 1, 1}, pixel, 4, &err) && pixel[1] > 40);
    glFrontFace(GL_CCW);
    glDisable(GL_CULL_FACE);
    eye[2] = 2;
    foliage.pbr.alpha_cutoff = 1.1f;
    CHECK(!lit_draw(lit, mesh, foliage, ambient_only, nullptr, identity, identity, 0, false, &err, eye));
    texture_destroy(&cutout);
    lit_program_destroy(&lit);
    texture_destroy(&surface_texture);
    target_destroy(&depth);
    // Generic 2D UV layout and alpha blending into the same actual framebuffer.
    const char *vs2 = R"(#version 330 core
layout(location=0) in vec2 point;layout(location=1) in vec2 texcoord;layout(location=2) in vec4 color;
uniform vec2 viewport;out vec2 uv;out vec4 tint;
void main(){gl_Position=vec4(point.x/viewport.x*2-1,1-point.y/viewport.y*2,0,1);uv=texcoord;tint=color;})";
    const char *fs2 = R"(#version 330 core
in vec2 uv;in vec4 tint;uniform sampler2D atlas;out vec4 fragment;
void main(){fragment=texture(atlas,uv)*tint;})";
    uint32_t ui = 0;
    CHECK(shader_link_source(vs2, fs2, &ui, &err));
    Batch2D batch{};
    // 3D program does not declare 2D batch uniforms; output stays untouched.
    CHECK(!batch2d_create(&batch, program, &err) && !batch.vao && !batch.vbo && !batch.program);
    glEnable(static_cast<GLenum>(~0u));
    CHECK(!batch2d_create(&batch, ui, &err) && !batch.vao && !batch.vbo && !batch.program);
    CHECK(batch2d_create(&batch, ui, &err));
    unsigned char rgba[] = {255, 0, 0, 255};
    Texture texture{};
    CHECK(texture_create(&texture, 1, 1, TextureFormat::rgba8, TextureFilter::nearest, rgba, &err));
    const Vertex2D quad[] = {{{0, 0}, {0, 0}, {1, 1, 1, .5f}},   {{64, 0}, {1, 0}, {1, 1, 1, .5f}},
                             {{64, 64}, {1, 1}, {1, 1, 1, .5f}}, {{0, 0}, {0, 0}, {1, 1, 1, .5f}},
                             {{64, 64}, {1, 1}, {1, 1, 1, .5f}}, {{0, 64}, {0, 1}, {1, 1, 1, .5f}}};
    glClearColor(0, 0, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    CHECK(!batch2d_draw(&batch, texture.id, quad, 6, 64, 64, {0, 0, 0, 64}, &err));
    glEnable(static_cast<GLenum>(~0u));
    CHECK(!batch2d_draw(&batch, texture.id, quad, 6, 64, 64, {0, 0, 64, 64}, &err) && !batch.capacity);
    CHECK(batch2d_draw(&batch, texture.id, quad, 6, 64, 64, {0, 0, 64, 64}, &err));
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[0] >= 126 && pixel[0] <= 129 && pixel[2] >= 126 && pixel[2] <= 129 && pixel[3] == 255);
    CHECK(batch2d_draw(&batch, texture.id, quad, 6, 64, 64, {0, 0, 64, 64}, &err));
    CHECK(batch.capacity >= sizeof(quad));
    unsigned char expanded_pixels[64 * 64 * 4], instance_pixels[64 * 64 * 4];
    glClear(GL_COLOR_BUFFER_BIT);
    CHECK(batch2d_draw(&batch, texture.id, quad, 6, 64, 64, {0, 0, 64, 64}, &err));
    CHECK(read_rgba({0, 0, 64, 64}, expanded_pixels, sizeof(expanded_pixels), &err));
    SpriteInstanceBatch sprite_batch{};
    CHECK(sprite_instance_batch_create(&sprite_batch, &err));
    SpriteInstance instance{};
    const Sprite sprite{{0, 0}, {64, 64}, {0, 0}, 0, {0, 0}, {1, 1}, {1, 1, 1, .5f}};
    CHECK(sprite_instance_emit(sprite, nullptr, &instance));
    glClear(GL_COLOR_BUFFER_BIT);
    CHECK(sprite_instance_batch_draw(&sprite_batch, texture.id, &instance, 1, 64, 64, {0, 0, 64, 64},
                                     BlendMode::alpha, &err));
    CHECK(read_rgba({0, 0, 64, 64}, instance_pixels, sizeof(instance_pixels), &err));
    CHECK(!memcmp(expanded_pixels, instance_pixels, sizeof(expanded_pixels)));
    CHECK(!sprite_instance_batch_draw(&sprite_batch, texture.id, nullptr, 1, 64, 64, {0, 0, 64, 64},
                                      BlendMode::alpha, &err));
    // A one-byte alpha mask must act identically in both sprite paths; sampling
    // raw GL_R8 without swizzle would produce an opaque red-tinted pixel.
    Texture mask{};
    const unsigned char coverage = 128;
    CHECK(texture_create(&mask, 1, 1, TextureFormat::mask8, TextureFilter::nearest, &coverage, &err));
    glClear(GL_COLOR_BUFFER_BIT);
    CHECK(batch2d_draw(&batch, mask.id, quad, 6, 64, 64, {0, 0, 64, 64}, &err));
    CHECK(read_rgba({0, 0, 64, 64}, expanded_pixels, sizeof(expanded_pixels), &err));
    glClear(GL_COLOR_BUFFER_BIT);
    CHECK(sprite_instance_batch_draw(&sprite_batch, mask.id, &instance, 1, 64, 64, {0, 0, 64, 64},
                                     BlendMode::alpha, &err));
    CHECK(read_rgba({0, 0, 64, 64}, instance_pixels, sizeof(instance_pixels), &err));
    CHECK(!memcmp(expanded_pixels, instance_pixels, sizeof(expanded_pixels)));
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[0] >= 63 && pixel[0] <= 65 && pixel[1] >= 63 && pixel[1] <= 65 && pixel[2] == 255 &&
          pixel[3] == 255);
    texture_destroy(&mask);
    sprite_instance_batch_destroy(&sprite_batch);
    const Viewport clip{16, 16, 32, 32}, invalid_clip{0, 0, -1, 0};
    glClear(GL_COLOR_BUFFER_BIT);
    CHECK(!batch2d_draw(&batch, texture.id, quad, 6, 64, 64, {0, 0, 64, 64}, &err, BlendMode::opaque,
                        &invalid_clip));
    CHECK(batch2d_draw(&batch, texture.id, quad, 6, 64, 64, {0, 0, 64, 64}, &err, BlendMode::opaque, &clip));
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[0] == 255 && pixel[2] == 0);
    CHECK(read_rgba({8, 8, 1, 1}, pixel, 4, &err));
    CHECK(pixel[0] == 0 && pixel[2] == 255);
    glClear(GL_COLOR_BUFFER_BIT);
    CHECK(batch2d_draw(&batch, texture.id, quad, 6, 64, 64, {0, 0, 64, 64}, &err, BlendMode::additive));
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[0] >= 126 && pixel[0] <= 129 && pixel[2] == 255);
    // 10,000 sprites, same texture, exactly one GPU draw. Last sprite touches the pixel tested.
    const size_t count = 10000;
    auto *large = static_cast<Vertex2D *>(malloc(count * sizeof(quad)));
    CHECK(large);
    for (size_t i = 0; i < count; ++i)
        for (size_t j = 0; j < 6; ++j) {
            large[i * 6 + j] = quad[j];
            if (i + 1 != count)
                large[i * 6 + j].position[0] -= 128;
        }
    glClear(GL_COLOR_BUFFER_BIT);
    CHECK(batch2d_draw(&batch, texture.id, large, count * 6, 64, 64, {0, 0, 64, 64}, &err));
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[0] >= 126 && pixel[0] <= 129 && pixel[2] >= 126 && pixel[2] <= 129 && pixel[3] == 255);
    free(large);
    CHECK(!read_rgba({0, 0, 64, 64}, pixel, 4, &err));
    printf("Veingine GPU: %s; indexed 3D, interpolation, 2D texture alpha, offscreen and rejection checks "
           "passed\n",
           render_device_name());
    batch2d_destroy(&batch);
    texture_destroy(&texture);
    shader_destroy(&ui);
    mesh_destroy(&mesh);
    shader_destroy(&program);
    target_destroy(&target);
    window_close(&w);
}
