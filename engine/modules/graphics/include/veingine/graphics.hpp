#pragma once
#include <stddef.h>
#include <stdint.h>
namespace veingine {
struct RenderError {
    char message[512];
};
enum class BufferUsage { immutable, stream };
enum class TextureFormat { mask8, rgba8 };
enum class TextureFilter { nearest, linear };
struct Texture {
    uint32_t id{};
    int width{}, height{};
};
struct RenderTarget {
    uint32_t framebuffer{}, color{}, depth{};
    int width{}, height{};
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
bool read_rgba(Viewport, void *pixels, size_t capacity, RenderError *);
const char *render_device_name();
void render_finish();
} // namespace veingine
