#pragma once
#include <stddef.h>
#include <stdint.h>
namespace veingine {
struct RenderError {
    char message[512];
};
enum class TextureFormat { mask8, rgba8 };
enum class TextureFilter { nearest, linear };
enum class MeshUsage { immutable, stream };
enum class Primitive { triangles, lines, points };
enum class BlendMode { alpha, opaque, additive };
struct Texture {
    uint32_t id{};
    int width{}, height{};
};
struct RenderTarget {
    uint32_t framebuffer{}, color{}, depth{};
    int width{}, height{};
};
struct Mesh3D {
    uint32_t vao{}, vertices{}, indices{}, instances{};
    int vertex_count{}, index_count{}, instance_count{};
    unsigned frames{1}, frame_a{}, frame_b{};
    bool layout_valid{};
    size_t capacity{}, index_capacity{}, instance_capacity{};
};
struct Batch2D {
    uint32_t vao{}, vbo{}, program{};
    int viewport_uniform{}, texture_uniform{};
    size_t capacity{};
};
// Layout of the GPU input streams (no dependency on a math or game library).
struct Vertex2D {
    float position[2], uv[2], color[4];
};
struct Vertex3D {
    float position[3], color[3], normal[3];
};
struct Instance3D {
    float transform[16]; // column-major affine matrix, shader locations 5..8
};
struct Viewport {
    int x, y, width, height;
};

bool shader_link_files(const char *vertex, const char *fragment, uint32_t *program, RenderError *);
bool shader_link_source(const char *vertex, const char *fragment, uint32_t *program, RenderError *);
void shader_destroy(uint32_t *);
bool texture_create(Texture *, int width, int height, TextureFormat, TextureFilter, const void *bytes,
                    RenderError *);
void texture_destroy(Texture *);
bool target_create(RenderTarget *, int width, int height, bool color, bool depth, TextureFilter,
                   RenderError *);
void target_destroy(RenderTarget *);
void target_bind(const RenderTarget *);
bool mesh_create(Mesh3D *, RenderError *);
void mesh_destroy(Mesh3D *);
bool mesh_upload(Mesh3D *, const void *packed_vertices, size_t vertex_count_per_frame, unsigned frames,
                 const uint32_t *indices, size_t index_count, MeshUsage, RenderError *);
bool mesh_select_frames(Mesh3D *, unsigned first, unsigned next, RenderError *);
void mesh_draw(const Mesh3D &, Primitive);
bool mesh_upload_instances(Mesh3D *, const Instance3D *, size_t count, MeshUsage, RenderError *);
void mesh_draw_instances(const Mesh3D &, Primitive);
bool batch2d_create(Batch2D *, uint32_t program, RenderError *);
void batch2d_destroy(Batch2D *); // program belongs to caller
bool batch2d_draw(Batch2D *, uint32_t texture, const void *packed_vertices, size_t count, int logical_width,
                  int logical_height, Viewport, RenderError *, BlendMode = BlendMode::alpha,
                  const Viewport *clip = nullptr);
bool read_rgba(Viewport, void *pixels, size_t capacity, RenderError *);
const char *render_device_name();
void render_finish();
} // namespace veingine
