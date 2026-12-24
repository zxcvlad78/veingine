#include "veingine/assets/server.hpp"
#include "veingine/assets/skinned_mesh.hpp"
#include "veingine/graphics/shader.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/renderer3d/asset.hpp"
#include <GL/glew.h>
#include <stdio.h>
#include <stdlib.h>
namespace a = veingine::assets;
namespace r = veingine::renderer3d;
namespace g = veingine::graphics;
namespace p = veingine::platform;
static g::RenderError error{};
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "skinned GPU: %s (%s)\n", label, error.message);
        exit(1);
    }
}
static const a::SkinnedMeshVertex verts[]{
    {{{{-.5f, -.5f, 0}, {1, 1, 1}, {0, 0, 1}}, {0, 0}}, {0, 1, 0, 0}, {.25f, .75f, 0, 0}},
    {{{{.5f, -.5f, 0}, {1, 1, 1}, {0, 0, 1}}, {1, 0}}, {0, 1, 0, 0}, {.25f, .75f, 0, 0}},
    {{{{0, .5f, 0}, {1, 1, 1}, {0, 0, 1}}, {0, 1}}, {0, 1, 0, 0}, {.25f, .75f, 0, 0}}};
static a::AssetHandle request(a::AssetServer *s, a::AssetTypeId type, const char *key, const void *bytes,
                              size_t size) {
    a::AssetHandle h{};
    check(a::asset_request_memory(s, type, key, 0, bytes, size, &h) == a::ASSET_OK, "request");
    const auto start = SDL_GetTicks();
    while (SDL_GetTicks() - start < 3000) {
        a::asset_pump(s, 4);
        a::AssetInfo info{};
        check(a::asset_info(s, h, &info) == a::ASSET_OK, "asset_info");
        if (!info.pending) {
            check(info.state == a::ASSET_READY, "GPU mesh ready");
            return h;
        }
        SDL_Delay(1);
    }
    check(false, "asset timeout");
    return {};
}
static void verify_attributes(const r::Mesh3D &m) {
    glBindVertexArray(m.vao);
    GLint integer{}, enabled{}, stride{}, type{};
    glGetVertexAttribiv(10, GL_VERTEX_ATTRIB_ARRAY_INTEGER, &integer);
    glGetVertexAttribiv(10, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &enabled);
    glGetVertexAttribiv(10, GL_VERTEX_ATTRIB_ARRAY_STRIDE, &stride);
    glGetVertexAttribiv(10, GL_VERTEX_ATTRIB_ARRAY_TYPE, &type);
    check(integer && enabled && stride == sizeof(a::SkinnedMeshVertex) && type == GL_UNSIGNED_INT,
          "integer joint attributes");
    glGetVertexAttribiv(11, GL_VERTEX_ATTRIB_ARRAY_INTEGER, &integer);
    glGetVertexAttribiv(11, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &enabled);
    glGetVertexAttribiv(11, GL_VERTEX_ATTRIB_ARRAY_STRIDE, &stride);
    glGetVertexAttribiv(11, GL_VERTEX_ATTRIB_ARRAY_TYPE, &type);
    check(!integer && enabled && stride == sizeof(a::SkinnedMeshVertex) && type == GL_FLOAT,
          "float weight attributes");
}
int main() {
    p::Window window{};
    p::WindowError we{};
    check(p::window_open(&window, {"Skinned GPU layout", 64, 64, 3, 3, 0, true, false}, &we), we.message);
    auto *server = a::asset_server_create({nullptr, 8, 2, 4, 1, 128, 4096, 65536, 256});
    r::MeshAssetSettings settings{g::BufferUsage::immutable};
    a::AssetTypeId file{}, raw{};
    check(server && a::asset_register(server, r::mesh_file_asset_loader(&settings), &file) == a::ASSET_OK &&
              a::asset_register(server, r::skinned_mesh_asset_loader(&settings), &raw) == a::ASSET_OK,
          "register mixed and raw loaders");
    const uint32_t indices[]{0, 1, 2};
    uint8_t bytes[20 + sizeof(verts) + sizeof(indices)]{};
    check(a::skinned_mesh_asset_encode(bytes, sizeof(bytes), verts, 3, indices, 3, 2), "encode");
    auto h = request(server, file, "bind.skmesh", bytes, sizeof(bytes));
    auto *mesh = static_cast<const r::Mesh3D *>(a::asset_get(server, h, file));
    check(mesh && mesh->joint_count == 2 && mesh->frames == 1 && mesh->textured && mesh->layout_valid &&
              !mesh->has_bounds&&mesh->has_bind_bounds&&mesh->bounds.min[0]==-.5f&&mesh->bounds.max[0]==.5f,
          "resident skinned bind-only metadata, no unsafe culling");
    verify_attributes(*mesh);
    uint32_t program{};
    const char *vs = R"(#version 330 core
layout(location=0) in vec3 position;
layout(location=10) in uvec4 joints;
layout(location=11) in vec4 weights;
out vec3 value;
void main(){gl_Position=vec4(position,1.);value=vec3(float(joints.y),weights.x,weights.y);}
)";
    const char *fs = R"(#version 330 core
in vec3 value;out vec4 color;void main(){color=vec4(value,1.);}
)";
    check(g::shader_link_source(vs, fs, &program, &error), "integer attribute shader");
    glUseProgram(program);
    glViewport(0, 0, 64, 64);
    glDisable(GL_DEPTH_TEST);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    r::mesh_draw(*mesh, r::Primitive::triangles);
    uint8_t pixel[4]{};
    glReadPixels(32, 32, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    check(pixel[0] == 255 && abs(int(pixel[1]) - 64) <= 2 && abs(int(pixel[2]) - 191) <= 2 &&
              glGetError() == GL_NO_ERROR,
          "actual GPU joint and weight values");
    const auto raw_h = request(server, raw, "raw", bytes, sizeof(bytes));
    const auto *raw_mesh = static_cast<const r::Mesh3D *>(a::asset_get(server, raw_h, raw));
    check(raw_mesh && raw_mesh->joint_count == 2, "raw native loader");
    const a::MeshVertex rigid[]{verts[0].vertex.vertex, verts[1].vertex.vertex, verts[2].vertex.vertex};
    uint8_t rigid_bytes[16 + sizeof(rigid)]{};
    check(a::mesh_asset_encode(rigid_bytes, sizeof(rigid_bytes), rigid, 3, 1, nullptr, 0, false),
          "rigid encoder");
    const auto rigid_h = request(server, file, "rigid.mesh", rigid_bytes, sizeof(rigid_bytes));
    const auto *rigid_mesh = static_cast<const r::Mesh3D *>(a::asset_get(server, rigid_h, file));
    check(rigid_mesh && !rigid_mesh->joint_count && rigid_mesh->has_bounds&&!rigid_mesh->has_bind_bounds,
          "same file type loads legacy geometry");
    r::Mesh3D stream{};
    check(r::mesh_create(&stream, &error) &&
              r::mesh_upload_skinned(&stream, verts, 3, indices, 3, 2, g::BufferUsage::stream, &error),
          "direct skin upload");
    a::SkinnedMeshVertex invalid = verts[0];
    invalid.joints[0] = 2;
    check(!r::mesh_upload_skinned(&stream, &invalid, 1, nullptr, 0, 2, g::BufferUsage::stream, &error) &&
              stream.joint_count == 2 && stream.vertex_count == 3 && stream.layout_valid,
          "bad direct upload does not alter prior layout");
    r::SkinInstance3D pose{{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}}, 0, 6, .5f};
    check(r::mesh_upload_skin_instances(&stream, &pose, 1, g::BufferUsage::stream, &error) &&
              stream.instance_skin_layout && stream.instance_count == 1,
          "skin instance upload");
    glBindVertexArray(stream.vao);
    GLint integer{}, divisor{};
    glGetVertexAttribiv(12, GL_VERTEX_ATTRIB_ARRAY_INTEGER, &integer);
    glGetVertexAttribiv(12, GL_VERTEX_ATTRIB_ARRAY_DIVISOR, &divisor);
    check(integer && divisor == 1, "integer per-instance palette offsets");
    glGetVertexAttribiv(13, GL_VERTEX_ATTRIB_ARRAY_INTEGER, &integer);
    glGetVertexAttribiv(13, GL_VERTEX_ATTRIB_ARRAY_DIVISOR, &divisor);
    check(!integer && divisor == 1, "float per-instance blend");
    pose.frame_b = 1;
    check(!r::mesh_upload_skin_instances(&stream, &pose, 1, g::BufferUsage::stream, &error) &&
              stream.instance_count == 1,
          "unaligned frame offset rejected transactionally");
    check(r::mesh_upload(&stream, rigid, 3, 1, nullptr, 0, g::BufferUsage::stream, &error) &&
              !stream.joint_count,
          "switch to rigid");
    glBindVertexArray(stream.vao);
    GLint enabled{};
    glGetVertexAttribiv(10, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &enabled);
    check(!enabled, "joint attribute disabled");
    glGetVertexAttribiv(11, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &enabled);
    check(!enabled, "weight attribute disabled");
    glGetVertexAttribiv(12, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &enabled);
    check(!enabled, "skin offsets disabled after rigid upload");
    glGetVertexAttribiv(13, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &enabled);
    check(!enabled, "skin blend disabled after rigid upload");
    check(!stream.instance_count &&
              r::mesh_upload_instances(&stream, &pose.instance, 1, g::BufferUsage::stream, &error) &&
              !stream.instance_skin_layout,
          "reuse instance buffer with rigid layout");
    r::mesh_destroy(&stream);
    g::shader_destroy(&program);
    a::asset_server_destroy(server);
    p::window_close(&window);
    puts("Skinned GPU: validated AssetServer payload and actual integer/weight pixel, rigid layout switch");
}
