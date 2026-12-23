#include "veingine/assets/server.hpp"
#include "veingine/assets/texture.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/graphics/shader.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/graphics/texture.hpp"
#include "veingine/platform/window.hpp"
#include <GL/glew.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            fprintf(stderr, "%s:%d: %s (%s)\n", __FILE__, __LINE__, #x, error.message);                      \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)
static int srgb_texture_test(veingine::graphics::RenderTarget &target, veingine::graphics::RenderError &error) {
    using namespace veingine::graphics;
    namespace assets = veingine::assets;

    // Legacy native bytes: little-endian width=2,height=1 + two RGBA texels.
    // The same bytes must remain valid for explicit linear and sRGB asset registrations.
    const uint8_t bytes[]{2, 0, 0, 0, 1, 0, 0, 0, 128, 128, 128, 64, 255, 255, 255, 192};
    TextureAssetSettings srgb_settings{TextureFormat::srgb8_alpha8, TextureFilter::trilinear};
    TextureAssetSettings linear_settings{TextureFormat::rgba8, TextureFilter::linear};
    TextureAssetSettings invalid_settings{TextureFormat::invalid, TextureFilter::linear};
    auto *server = assets::asset_server_create({nullptr, 3, 3, 3, 1, 128, 4096, 16384, 256});
    CHECK(server);
    assets::AssetTypeId srgb_type{}, linear_type{}, invalid_type{};
    CHECK(assets::asset_register(server, texture_asset_loader(&srgb_settings), &srgb_type) == assets::ASSET_OK);
    CHECK(assets::asset_register(server, texture_asset_loader(&linear_settings), &linear_type) == assets::ASSET_OK);
    CHECK(assets::asset_register(server, texture_asset_loader(&invalid_settings), &invalid_type) == assets::ASSET_OK);
    assets::AssetHandle srgb_handle{}, linear_handle{}, invalid_handle{};
    CHECK(assets::asset_request_memory(server, srgb_type, "colors", 0, bytes, sizeof(bytes), &srgb_handle) ==
          assets::ASSET_OK);
    CHECK(assets::asset_request_memory(server, linear_type, "colors", 0, bytes, sizeof(bytes), &linear_handle) ==
          assets::ASSET_OK);
    CHECK(assets::asset_request_memory(server, invalid_type, "colors", 0, bytes, sizeof(bytes), &invalid_handle) ==
          assets::ASSET_OK);
    assets::AssetInfo a{}, b{}, bad{};
    const auto deadline = SDL_GetTicks() + 2000;
    do {
        assets::asset_pump(server, 3);
        CHECK(assets::asset_info(server, srgb_handle, &a) == assets::ASSET_OK &&
              assets::asset_info(server, linear_handle, &b) == assets::ASSET_OK &&
              assets::asset_info(server, invalid_handle, &bad) == assets::ASSET_OK);
        if (!a.pending && !b.pending && !bad.pending)
            break;
        SDL_Delay(1);
    } while (SDL_GetTicks() < deadline);
    CHECK(!a.pending && !b.pending && !bad.pending &&
          a.state == assets::ASSET_READY && b.state == assets::ASSET_READY &&
          bad.state == assets::ASSET_FAILED && bad.error.status == assets::ASSET_DECODE);
    const auto *srgb = static_cast<const Texture *>(assets::asset_get(server, srgb_handle, srgb_type));
    const auto *linear = static_cast<const Texture *>(assets::asset_get(server, linear_handle, linear_type));
    CHECK(srgb && linear && srgb->id && linear->id && srgb->width == 2 && srgb->height == 1);
    CHECK(srgb->format == TextureFormat::srgb8_alpha8 && linear->format == TextureFormat::rgba8);
    CHECK(!assets::asset_get(server, invalid_handle, invalid_type));

    GLint internal = 0;
    glBindTexture(GL_TEXTURE_2D, srgb->id);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &internal);
    CHECK(internal == GL_SRGB8_ALPHA8);
    GLint param = 0;
    glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &param);
    CHECK(param == GL_LINEAR_MIPMAP_LINEAR);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 1, GL_TEXTURE_WIDTH, &param);
    CHECK(param == 1);
    glBindTexture(GL_TEXTURE_2D, linear->id);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &internal);
    CHECK(internal == GL_RGBA8);

    Texture invalid{};
    CHECK(!texture_create(&invalid, 2, 1, TextureFormat::invalid, TextureFilter::linear, bytes + 8, &error));
    CHECK(!invalid.id && invalid.format == TextureFormat::invalid);
    CHECK(texture_storage_channels(TextureFormat::mask8) == 1 &&
          texture_storage_channels(TextureFormat::srgb8_alpha8) == 4 &&
          !texture_storage_channels(TextureFormat::invalid));

    uint32_t program{};
    CHECK(shader_link_source(
        "#version 330 core\n"
        "void main(){ vec2 p[3]=vec2[](vec2(-1,-1),vec2(3,-1),vec2(-1,3));"
        "gl_Position=vec4(p[gl_VertexID],0,1); }",
        "#version 330 core\n"
        "uniform sampler2D tex; uniform float u; out vec4 color;"
        "void main(){ color=texture(tex,vec2(u,0.5)); }",
        &program, &error));
    GLuint vao = 0;
    glGenVertexArrays(1, &vao);
    CHECK(vao);
    target_bind(&target);
    glViewport(0, 0, target.width, target.height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_FRAMEBUFFER_SRGB); // output target is linear RGBA8
    glBindVertexArray(vao);
    glUseProgram(program);
    const GLint u = glGetUniformLocation(program, "u");
    const GLint tex = glGetUniformLocation(program, "tex");
    CHECK(u >= 0 && tex >= 0);
    glUniform1i(tex, 0);
    glActiveTexture(GL_TEXTURE0);
    unsigned char pixel[4]{};
    glBindTexture(GL_TEXTURE_2D, srgb->id);
    glUniform1f(u, .25f); // exact first texel center
    glDrawArrays(GL_TRIANGLES, 0, 3);
    CHECK(read_rgba({0, 0, 1, 1}, pixel, sizeof(pixel), &error));
    // sRGB 128/255 decodes to ~0.216 (55/255), alpha must stay 64.
    for (unsigned i = 0; i < 3; ++i) CHECK(pixel[i] >= 53 && pixel[i] <= 57);
    CHECK(pixel[3] == 64);

    glUniform1f(u, .5f); // half-way: decode BEFORE linear interpolation
    glDrawArrays(GL_TRIANGLES, 0, 3);
    CHECK(read_rgba({0, 0, 1, 1}, pixel, sizeof(pixel), &error));
    for (unsigned i = 0; i < 3; ++i) CHECK(pixel[i] >= 153 && pixel[i] <= 157);
    CHECK(pixel[3] >= 127 && pixel[3] <= 129);

    glBindTexture(GL_TEXTURE_2D, linear->id);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    CHECK(read_rgba({0, 0, 1, 1}, pixel, sizeof(pixel), &error));
    for (unsigned i = 0; i < 3; ++i) CHECK(pixel[i] >= 190 && pixel[i] <= 193);
    CHECK(pixel[3] >= 127 && pixel[3] <= 129);

    glUseProgram(0);
    glBindVertexArray(0);
    glDeleteVertexArrays(1, &vao);
    shader_destroy(&program);
    CHECK(assets::asset_release(server, srgb_handle) == assets::ASSET_OK &&
          assets::asset_release(server, linear_handle) == assets::ASSET_OK &&
          assets::asset_release(server, invalid_handle) == assets::ASSET_OK);
    assets::asset_server_destroy(server);
    CHECK(glGetError() == GL_NO_ERROR);
    puts("GPU sRGB asset metadata, linear alpha and decode-before-filter sampling passed");
    return 0;
}

static int mip_texture_test(veingine::graphics::RenderError &error) {
    using namespace veingine::graphics;
    // NPOT image: rectangular mip levels are 7x3, 3x1, 1x1.
    constexpr int width = 7, height = 3;
    uint8_t bytes[width * height * 4];
    for (unsigned i = 0; i < sizeof(bytes); ++i) bytes[i] = 92;
    GLint original = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &original);
    Texture mip{}, legacy{}, rejected{};
    CHECK(!texture_create(&rejected, width, height, TextureFormat::rgba8,
                          TextureFilter::trilinear, nullptr, &error));
    CHECK(!rejected.id);
    RenderTarget target{};
    CHECK(!target_create(&target, width, height, TargetColorFormat::rgba16f, true,
                         TextureFilter::trilinear, &error));
    CHECK(!target_create(&target, width, height, true, true, TextureFilter::trilinear, &error));
    CHECK(!target.framebuffer && !target.color && !target.depth);
    CHECK(texture_create(&mip, width, height, TextureFormat::rgba8, TextureFilter::trilinear,
                         bytes, &error));
    GLint param = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &param);
    CHECK(param == original);
    glBindTexture(GL_TEXTURE_2D, mip.id);
    glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &param);
    CHECK(param == GL_LINEAR_MIPMAP_LINEAR);
    glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, &param);
    CHECK(param == GL_LINEAR);
    int w = width, h = height;
    for (int level = 0;; ++level) {
        GLint lw = 0, lh = 0;
        glGetTexLevelParameteriv(GL_TEXTURE_2D, level, GL_TEXTURE_WIDTH, &lw);
        glGetTexLevelParameteriv(GL_TEXTURE_2D, level, GL_TEXTURE_HEIGHT, &lh);
        CHECK(lw == w && lh == h);
        if (w == 1 && h == 1) {
            uint8_t pixel[4]{};
            glGetTexImage(GL_TEXTURE_2D, level, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
            for (unsigned i = 0; i < sizeof(pixel); ++i) CHECK(pixel[i] == 92);
            break;
        }
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
    }
    CHECK(texture_create(&legacy, width, height, TextureFormat::rgba8, TextureFilter::linear,
                         bytes, &error));
    glBindTexture(GL_TEXTURE_2D, legacy.id);
    glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &param);
    CHECK(param == GL_LINEAR);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 1, GL_TEXTURE_WIDTH, &param);
    CHECK(param == 0);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(original));
    texture_destroy(&mip);
    texture_destroy(&legacy);
    CHECK(glGetError() == GL_NO_ERROR);
    puts("GPU opt-in trilinear NPOT mip chain, asset loader and legacy filtering passed");
    return 0;
}

static int mip_coverage_test(veingine::graphics::RenderError &error) {
    using namespace veingine::graphics;
    namespace a = veingine::assets;
    constexpr int width = 8, height = 8, channels = 4;
    constexpr float cutoff = .75f;
    // 2 fully opaque blocks, 6 half covered, 6 quarter covered, 2 empty.
    // 26/64 base coverage -> 6.5/16 target coverage at mip 1. GPU ordinary
    // averaging yields 2 blocks passing the cutoff; reweight yields 8.
    uint8_t bytes[width * height * channels]{};
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const int block = (y / 2) * (width / 2) + x / 2;
            const int opaque = block < 2 ? 4 : block < 8 ? 2 : block < 14 ? 1 : 0;
            auto *p = bytes + (y * width + x) * channels;
            p[0] = uint8_t(21 * x + 17 * y); p[1] = uint8_t(13 * x + 31 * y); p[2] = uint8_t(8 * x + 19 * y);
            p[3] = ((y % 2) * 2 + x % 2) < opaque ? 255 : 0;
        }
    Texture rejected{};
    CHECK(!texture_create(&rejected, width, height, TextureFormat::rgba8, TextureFilter::linear,
                          bytes, &error, cutoff));
    CHECK(!texture_create(&rejected, width, height, TextureFormat::rgba8, TextureFilter::trilinear,
                          bytes, &error, 1.1f));
    CHECK(!rejected.id);

    auto *server = a::asset_server_create({nullptr, 8, 1, 8, 1, 128, 4096, 32768, 256});
    CHECK(server);
    TextureAssetSettings settings{TextureFormat::srgb8_alpha8, TextureFilter::trilinear, 0, true};
    a::AssetTypeId type{};
    CHECK(a::asset_register(server, texture_asset_loader(&settings), &type) == a::ASSET_OK);
    uint8_t native[8 + sizeof(bytes)]{width, 0, 0, 0, height, 0, 0, 0};
    memcpy(native + 8, bytes, sizeof(bytes));
    a::AssetHandle plain{}, corrected{}, duplicate{}, malformed{}, nonfinite{};
    const uint64_t variant = texture_alpha_cutoff_variant(cutoff);
    CHECK(variant && texture_alpha_cutoff_variant(0) == 0);
    CHECK(a::asset_request_memory(server, type, "masked", 0, native, sizeof(native), &plain) == a::ASSET_OK);
    CHECK(a::asset_request_memory(server, type, "masked", variant, native, sizeof(native), &corrected) == a::ASSET_OK);
    CHECK(a::asset_request_memory(server, type, "masked", variant, native, sizeof(native), &duplicate) == a::ASSET_OK);
    CHECK(corrected.slot != plain.slot && duplicate.slot == corrected.slot &&
          duplicate.generation == corrected.generation);
    CHECK(a::asset_request_memory(server, type, "masked", UINT64_C(1) << 32, native, sizeof(native),
                                  &malformed) == a::ASSET_OK);
    CHECK(a::asset_request_memory(server, type, "masked", UINT64_C(0x7fc00000), native, sizeof(native),
                                  &nonfinite) == a::ASSET_OK);

    // Pack/unpack/PBO state must survive the optional readback/upload path.
    GLuint buffers[2]{};
    glGenBuffers(2, buffers);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, buffers[0]);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, buffers[1]);
    glPixelStorei(GL_PACK_ALIGNMENT, 8); glPixelStorei(GL_PACK_ROW_LENGTH, 19);
    glPixelStorei(GL_PACK_SKIP_ROWS, 2); glPixelStorei(GL_PACK_SKIP_PIXELS, 1);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 8); glPixelStorei(GL_UNPACK_ROW_LENGTH, 17);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 3); glPixelStorei(GL_UNPACK_SKIP_PIXELS, 2);
    GLint original = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &original);
    const auto end = SDL_GetTicks() + 2000;
    while (a::asset_stats(server).pending && SDL_GetTicks() < end) {
        a::asset_pump(server, 4);
        SDL_Delay(1);
    }
    CHECK(!a::asset_stats(server).pending);
    a::AssetInfo info{};
    const a::AssetHandle failed_handles[]{malformed, nonfinite};
    for (auto bad : failed_handles) {
        CHECK(a::asset_info(server, bad, &info) == a::ASSET_OK && info.state == a::ASSET_FAILED &&
              info.error.status == a::ASSET_DECODE);
    }
    const auto *regular = static_cast<const Texture *>(a::asset_get(server, plain, type));
    const auto *masked = static_cast<const Texture *>(a::asset_get(server, corrected, type));
    CHECK(regular && masked && regular->id != masked->id);
    GLint param = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &param); CHECK(param == original);
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &param); CHECK(param == GLint(buffers[0]));
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &param); CHECK(param == GLint(buffers[1]));
    glGetIntegerv(GL_PACK_ALIGNMENT, &param); CHECK(param == 8);
    glGetIntegerv(GL_PACK_ROW_LENGTH, &param); CHECK(param == 19);
    glGetIntegerv(GL_PACK_SKIP_ROWS, &param); CHECK(param == 2);
    glGetIntegerv(GL_PACK_SKIP_PIXELS, &param); CHECK(param == 1);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &param); CHECK(param == 8);
    glGetIntegerv(GL_UNPACK_ROW_LENGTH, &param); CHECK(param == 17);
    glGetIntegerv(GL_UNPACK_SKIP_ROWS, &param); CHECK(param == 3);
    glGetIntegerv(GL_UNPACK_SKIP_PIXELS, &param); CHECK(param == 2);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0); glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    glDeleteBuffers(2, buffers);
    glPixelStorei(GL_PACK_ALIGNMENT, 4); glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    glPixelStorei(GL_PACK_SKIP_ROWS, 0); glPixelStorei(GL_PACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4); glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0); glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);

    uint8_t regular_pixels[sizeof(bytes)]{}, masked_pixels[sizeof(bytes)]{};
    for (int level = 0, w = width, h = height;; ++level, w /= 2, h /= 2) {
        glBindTexture(GL_TEXTURE_2D, regular->id);
        glGetTexImage(GL_TEXTURE_2D, level, GL_RGBA, GL_UNSIGNED_BYTE, regular_pixels);
        glBindTexture(GL_TEXTURE_2D, masked->id);
        glGetTexImage(GL_TEXTURE_2D, level, GL_RGBA, GL_UNSIGNED_BYTE, masked_pixels);
        unsigned regular_covered = 0, masked_covered = 0;
        for (int i = 0; i < w * h; ++i) {
            const uint8_t *r = regular_pixels + i * channels, *m = masked_pixels + i * channels;
            CHECK(memcmp(r, m, 3) == 0);
            if (r[3] == 0 || r[3] == 255) CHECK(r[3] == m[3]);
            regular_covered += r[3] >= cutoff * 255;
            masked_covered += m[3] >= cutoff * 255;
        }
        if (level == 0) CHECK(memcmp(masked_pixels, bytes, sizeof(bytes)) == 0 &&
                              regular_covered == 26 && masked_covered == 26);
        if (level == 1) CHECK(regular_covered == 2 && masked_covered == 8);
        if (w == 1 && h == 1) break;
    }

    // Same coverage policy for a texture array, with independent layer ratios.
    uint8_t layered[2 * sizeof(bytes)]{};
    memcpy(layered, bytes, sizeof(bytes));
    memcpy(layered + sizeof(bytes), bytes, sizeof(bytes));
    for (unsigned i = sizeof(bytes) + 3; i < sizeof(layered); i += channels) layered[i] = 128;
    TextureArray array{};
    glPixelStorei(GL_PACK_IMAGE_HEIGHT, 9); glPixelStorei(GL_PACK_SKIP_IMAGES, 2);
    CHECK(texture_array_create(&array, width, height, 2, TextureFormat::srgb8_alpha8, TextureFilter::trilinear,
                               layered, sizeof(layered), &error, cutoff));
    glGetIntegerv(GL_PACK_IMAGE_HEIGHT, &param); CHECK(param == 9);
    glGetIntegerv(GL_PACK_SKIP_IMAGES, &param); CHECK(param == 2);
    glPixelStorei(GL_PACK_IMAGE_HEIGHT, 0); glPixelStorei(GL_PACK_SKIP_IMAGES, 0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, array.id);
    glGetTexImage(GL_TEXTURE_2D_ARRAY, 1, GL_RGBA, GL_UNSIGNED_BYTE, layered);
    constexpr int mip_count = (width / 2) * (height / 2);
    glBindTexture(GL_TEXTURE_2D, masked->id);
    glGetTexImage(GL_TEXTURE_2D, 1, GL_RGBA, GL_UNSIGNED_BYTE, masked_pixels);
    CHECK(memcmp(layered, masked_pixels, mip_count * channels) == 0);
    for (int i = 0; i < mip_count; ++i) CHECK(layered[(mip_count + i) * channels + 3] == 128);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    texture_array_destroy(&array);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(original));
    a::asset_server_destroy(server);
    CHECK(glGetError() == GL_NO_ERROR);
    puts("GPU alpha mip coverage: 26/64 base, 2/16 ordinary vs 8/16 corrected; RGB unchanged, independent array layers");
    return 0;
}

static int array_texture_test(veingine::graphics::RenderTarget &target,
                              veingine::graphics::RenderError &error) {
    using namespace veingine::graphics;
    namespace a = veingine::assets;
    constexpr int width = 4, height = 2, layers = 2, channels = 4;
    uint8_t bytes[width * height * layers * channels];
    for (unsigned i = 0; i < sizeof(bytes); ++i) bytes[i] = i < sizeof(bytes) / 2 ? 128 : 255;
    TextureArray direct{}, rejected{};
    CHECK(!texture_array_create(&rejected, width, height, layers, TextureFormat::srgb8_alpha8,
                                TextureFilter::trilinear, bytes, sizeof(bytes) - 1, &error));
    CHECK(!rejected.id);
    glPixelStorei(GL_UNPACK_IMAGE_HEIGHT, 9);
    glPixelStorei(GL_UNPACK_SKIP_IMAGES, 2);
    CHECK(texture_array_create(&direct, width, height, layers, TextureFormat::srgb8_alpha8,
                               TextureFilter::trilinear, bytes, sizeof(bytes), &error));
    GLint param = 0;
    glGetIntegerv(GL_UNPACK_IMAGE_HEIGHT, &param);
    CHECK(param == 9);
    glGetIntegerv(GL_UNPACK_SKIP_IMAGES, &param);
    CHECK(param == 2);
    glPixelStorei(GL_UNPACK_IMAGE_HEIGHT, 0);
    glPixelStorei(GL_UNPACK_SKIP_IMAGES, 0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, direct.id);

    uint8_t encoded[sizeof(bytes) + 3 * sizeof(uint32_t)]{};
    const a::TextureArrayData decoded{width, height, layers, channels, bytes, sizeof(bytes)};
    CHECK(a::texture_array_native_size(width,height,layers,channels) == sizeof(encoded));
    CHECK(a::texture_array_encode_native(decoded, encoded, sizeof(encoded)));
    char dir[] = "/tmp/veingine-array-XXXXXX";
    CHECK(mkdtemp(dir));
    char path[sizeof(dir) + sizeof("/array.tex")];
    snprintf(path, sizeof(path), "%s/array.tex", dir);
    FILE *file = fopen(path, "wb");
    CHECK(file);
    CHECK(fwrite(encoded, 1, sizeof(encoded), file) == sizeof(encoded));
    CHECK(fclose(file) == 0);
    auto *server = a::asset_server_create({dir, 3, 1, 3, 1, 128, 4096, 32768, 256});
    CHECK(server);
    TextureAssetSettings settings{TextureFormat::srgb8_alpha8, TextureFilter::trilinear};
    a::AssetTypeId type{};
    CHECK(a::asset_register(server, texture_array_asset_loader(&settings), &type) == a::ASSET_OK);
    CHECK(a::asset_type_matches(server, type, texture_array_asset_type_tag()) &&
          !a::asset_type_matches(server, type, texture_asset_type_tag()));
    a::AssetHandle memory{}, disk{}, malformed{};
    CHECK(a::asset_request_memory(server, type, "array", 0, encoded, sizeof(encoded), &memory) == a::ASSET_OK);
    CHECK(a::asset_request(server, type, "array.tex", 0, &disk) == a::ASSET_OK);
    CHECK(a::asset_request_memory(server, type, "bad", 0, encoded, sizeof(encoded)-1, &malformed) == a::ASSET_OK);
    a::AssetInfo info{};
    auto end = SDL_GetTicks() + 2000;
    while (a::asset_stats(server).pending && SDL_GetTicks() < end) {
        a::asset_pump(server, 3);
        SDL_Delay(1);
    }
    CHECK(!a::asset_stats(server).pending);
    CHECK(a::asset_info(server, malformed, &info) == a::ASSET_OK && info.state == a::ASSET_FAILED &&
          info.error.status == a::ASSET_DECODE);
    const auto *from_memory = static_cast<const TextureArray *>(a::asset_get(server, memory, type));
    const auto *from_disk = static_cast<const TextureArray *>(a::asset_get(server, disk, type));
    CHECK(from_memory && from_disk && from_memory->id != from_disk->id);
    glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &param);
    CHECK(param == static_cast<GLint>(direct.id));

    uint32_t program{};
    CHECK(shader_link_source(
        "#version 330 core\n"
        "void main(){vec2 p[3]=vec2[](vec2(-1,-1),vec2(3,-1),vec2(-1,3));"
        "gl_Position=vec4(p[gl_VertexID],0,1);}",
        "#version 330 core\n"
        "uniform sampler2DArray tex;uniform float layer;out vec4 color;"
        "void main(){color=textureLod(tex,vec3(3.125,-2.5,layer),2.0);}",
        &program, &error));
    GLuint vao = 0;
    glGenVertexArrays(1, &vao);
    target_bind(&target);
    glViewport(0,0,target.width,target.height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_FRAMEBUFFER_SRGB);
    glBindVertexArray(vao);
    glUseProgram(program);
    const GLint layer_loc = glGetUniformLocation(program, "layer");
    CHECK(layer_loc >= 0);
    glUniform1i(glGetUniformLocation(program, "tex"), 0);
    glActiveTexture(GL_TEXTURE0);
    const TextureArray *textures[]{&direct, from_memory, from_disk};
    for (const auto *t : textures) {
        CHECK(t->id && t->width == width && t->height == height && t->layers == layers &&
              t->format == TextureFormat::srgb8_alpha8);
        glBindTexture(GL_TEXTURE_2D_ARRAY, t->id);
        glGetTexParameteriv(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, &param);
        CHECK(param == GL_LINEAR_MIPMAP_LINEAR);
        glGetTexParameteriv(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, &param);
        CHECK(param == GL_REPEAT);
        glGetTexLevelParameteriv(GL_TEXTURE_2D_ARRAY, 0, GL_TEXTURE_INTERNAL_FORMAT, &param);
        CHECK(param == GL_SRGB8_ALPHA8);
        glGetTexLevelParameteriv(GL_TEXTURE_2D_ARRAY, 2, GL_TEXTURE_WIDTH, &param);
        CHECK(param == 1);
        glGetTexLevelParameteriv(GL_TEXTURE_2D_ARRAY, 2, GL_TEXTURE_DEPTH, &param);
        CHECK(param == layers);
        uint8_t pixel[4]{};
        glUniform1f(layer_loc, 0);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        CHECK(read_rgba({0,0,1,1},pixel,sizeof(pixel),&error));
        for (unsigned i=0;i<3;++i) CHECK(pixel[i] >= 53 && pixel[i] <= 57);
        CHECK(pixel[3] == 128);
        glUniform1f(layer_loc, 1);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        CHECK(read_rgba({0,0,1,1},pixel,sizeof(pixel),&error));
        for (unsigned i=0;i<4;++i) CHECK(pixel[i] == 255);
    }
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    glUseProgram(0);
    glBindVertexArray(0);
    glDeleteVertexArrays(1,&vao);
    shader_destroy(&program);
    a::asset_server_destroy(server);
    texture_array_destroy(&direct);
    CHECK(!direct.id && !direct.layers && direct.format == TextureFormat::invalid);
    unlink(path);
    rmdir(dir);
    CHECK(glGetError() == GL_NO_ERROR);
    puts("GPU native texture array: memory/file, layers, sRGB, repeating trilinear mips");
    return 0;
}

static int hdr_target_test(veingine::graphics::RenderTarget &legacy,
                           veingine::graphics::RenderTarget &depth_only,
                           veingine::graphics::RenderError &error) {
    using namespace veingine::graphics;
    CHECK(legacy.color_format == TargetColorFormat::rgba8 && legacy.color && legacy.depth);
    CHECK(depth_only.color_format == TargetColorFormat::none && !depth_only.color && depth_only.depth);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, legacy.framebuffer);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, depth_only.framebuffer);
    glBindTexture(GL_TEXTURE_2D, legacy.color);

    RenderTarget hdr{}, rejected{};
    CHECK(!target_create(&rejected, 16, 16, static_cast<TargetColorFormat>(255), true,
                         TextureFilter::linear, &error));
    CHECK(!rejected.framebuffer && !rejected.color && !rejected.depth &&
          rejected.color_format == TargetColorFormat::none);
    CHECK(!target_create(&rejected, 16, 16, TargetColorFormat::none, false,
                         TextureFilter::linear, &error));
    CHECK(target_create(&hdr, 16, 16, TargetColorFormat::rgba16f, true, TextureFilter::linear, &error));
    CHECK(hdr.color_format == TargetColorFormat::rgba16f && hdr.color && hdr.depth &&
          hdr.width == 16 && hdr.height == 16);
    GLint draw = 0, read = 0, bound = 0, internal = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
    CHECK(draw == static_cast<GLint>(legacy.framebuffer) &&
          read == static_cast<GLint>(depth_only.framebuffer) &&
          bound == static_cast<GLint>(legacy.color));
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &internal);
    CHECK(internal == GL_RGBA8);
    glBindTexture(GL_TEXTURE_2D, hdr.color);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &internal);
    CHECK(internal == GL_RGBA16F);
    glBindTexture(GL_TEXTURE_2D, hdr.depth);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &internal);
    CHECK(internal == GL_DEPTH_COMPONENT24);

    uint32_t program{};
    CHECK(shader_link_source(
        "#version 330 core\n"
        "void main(){ vec2 p[3]=vec2[](vec2(-1,-1),vec2(3,-1),vec2(-1,3));"
        "gl_Position=vec4(p[gl_VertexID],0,1); }",
        "#version 330 core\n"
        "out vec4 color; void main(){color=vec4(4.0,2.0,0.625,1.0);gl_FragDepth=0.25;}",
        &program, &error));
    GLuint vao = 0;
    glGenVertexArrays(1, &vao);
    CHECK(vao);
    glBindVertexArray(vao);
    glUseProgram(program);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_FRAMEBUFFER_SRGB);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glClearDepth(1);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    for (unsigned pass = 0; pass < 2; ++pass) {
        const auto &active = pass ? legacy : hdr;
        target_bind(&active);
        CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
        glViewport(0, 0, active.width, active.height);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        float rgba[4]{}, depth = 0;
        glReadPixels(0, 0, 1, 1, GL_RGBA, GL_FLOAT, rgba);
        glReadPixels(0, 0, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &depth);
        if (!pass) {
            CHECK(rgba[0] > 3.99f && rgba[0] < 4.01f && rgba[1] > 1.99f && rgba[1] < 2.01f);
        } else {
            CHECK(rgba[0] == 1 && rgba[1] == 1);
        }
        CHECK(rgba[2] > .62f && rgba[2] < .63f && rgba[3] == 1);
        CHECK(depth > .249f && depth < .251f && glGetError() == GL_NO_ERROR);
    }
    glUseProgram(0);
    glBindVertexArray(0);
    glDeleteVertexArrays(1, &vao);
    shader_destroy(&program);
    target_destroy(&hdr);
    CHECK(!hdr.framebuffer && !hdr.color && !hdr.depth && hdr.color_format == TargetColorFormat::none);
    puts("GPU HDR RGBA16F color preserves values above 1; depth and legacy RGBA8 passed");
    return 0;
}

int main() {
    using namespace veingine::graphics;
    using namespace veingine::platform;
    RenderError error{};
    TextureAssetSettings settings{TextureFormat::rgba8, TextureFilter::nearest};
    const auto loader = texture_asset_loader(&settings);
    CHECK(loader.type_tag == texture_asset_type_tag() && loader.type_tag);
    auto *assets = veingine::assets::asset_server_create({nullptr, 2, 2, 2, 1, 128, 4096, 4096, 256});
    CHECK(assets);
    veingine::assets::AssetTypeId texture_type{}, untagged{};
    auto untagged_loader = loader;
    untagged_loader.type_tag = nullptr;
    CHECK(veingine::assets::asset_register(assets, loader, &texture_type) == veingine::assets::ASSET_OK &&
          veingine::assets::asset_register(assets, untagged_loader, &untagged) == veingine::assets::ASSET_OK);
    CHECK(veingine::assets::asset_type_matches(assets, texture_type, texture_asset_type_tag()) &&
          !veingine::assets::asset_type_matches(assets, untagged, texture_asset_type_tag()));
    veingine::assets::asset_server_destroy(assets);
    Window window{};
    WindowError window_error{};
    if (!window_open(&window, {"test", 64, 64, 3, 3, 0, true, false}, &window_error)) {
        fprintf(stderr, "%s\n", window_error.message);
        return 1;
    }
    RenderTarget target{};
    CHECK(!target_create(&target, 0, 64, true, true, TextureFilter::nearest, &error));
    CHECK(target_create(&target, 64, 64, true, true, TextureFilter::nearest, &error));
    target_bind(&target);
    RenderTarget other{}, third{};
    CHECK(target_create(&other, 16, 16, true, false, TextureFilter::nearest, &error));
    GLint draw = 0, read = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
    CHECK(draw == static_cast<GLint>(target.framebuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, other.framebuffer);
    glBindTexture(GL_TEXTURE_2D, other.color);
    CHECK(target_create(&third, 16, 16, false, true, TextureFilter::nearest, &error));
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
    CHECK(draw == static_cast<GLint>(target.framebuffer) && read == static_cast<GLint>(other.framebuffer));
    RenderTarget rejected{};
    glEnable(static_cast<GLenum>(-1));
    CHECK(!target_create(&rejected, 16, 16, true, false, TextureFilter::nearest, &error));
    CHECK(strstr(error.message, "pending OpenGL error") && !rejected.framebuffer);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
    CHECK(draw == static_cast<GLint>(target.framebuffer) && read == static_cast<GLint>(other.framebuffer));
    GLint texture_binding = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture_binding);
    CHECK(texture_binding == static_cast<GLint>(other.color));
    CHECK(glGetError() == GL_NO_ERROR);
    target_bind(&target);
    glClearColor(.25f, .5f, .75f, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    unsigned char pixel[4]{};
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &error));
    CHECK(pixel[0] >= 63 && pixel[0] <= 64 && pixel[1] >= 127 && pixel[1] <= 128 && pixel[2] >= 191 &&
          pixel[2] <= 192 && pixel[3] == 255);
    CHECK(!read_rgba({0, 0, 2, 2}, pixel, 4, &error));
    CHECK(!read_rgba({INT32_MAX, 0, 1, 1}, pixel, sizeof(pixel), &error));
    GLuint pbo = 0;
    glGenBuffers(1, &pbo);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo);
    glBufferData(GL_PIXEL_PACK_BUFFER, 4096, nullptr, GL_STREAM_READ);
    glPixelStorei(GL_PACK_ROW_LENGTH, 32);
    glPixelStorei(GL_PACK_SKIP_ROWS, 2);
    glPixelStorei(GL_PACK_SKIP_PIXELS, 3);
    const unsigned char marker = 0xcd;
    unsigned char guarded[12];
    for (auto &b : guarded)
        b = marker;
    CHECK(read_rgba({32, 32, 1, 1}, guarded + 4, 4, &error));
    CHECK(guarded[0] == marker && guarded[3] == marker && guarded[8] == marker && guarded[11] == marker);
    CHECK(guarded[4] == pixel[0] && guarded[5] == pixel[1] && guarded[6] == pixel[2]);
    GLint state = 0;
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &state);
    CHECK(state == static_cast<GLint>(pbo));
    glGetIntegerv(GL_PACK_ROW_LENGTH, &state);
    CHECK(state == 32);
    glGetIntegerv(GL_PACK_SKIP_ROWS, &state);
    CHECK(state == 2);
    glGetIntegerv(GL_PACK_SKIP_PIXELS, &state);
    CHECK(state == 3);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, pbo);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 32);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 2);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 3);
    Texture t{};
    glEnable(static_cast<GLenum>(-1));
    CHECK(!texture_create(&t, 1, 1, TextureFormat::rgba8, TextureFilter::nearest, pixel, &error));
    CHECK(strstr(error.message, "pending OpenGL error") && !t.id && glGetError() == GL_NO_ERROR);
    CHECK(texture_create(&t, 1, 1, TextureFormat::rgba8, TextureFilter::nearest, pixel, &error));
    CHECK(t.format == TextureFormat::rgba8);
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &state);
    CHECK(state == static_cast<GLint>(pbo));
    glGetIntegerv(GL_UNPACK_ROW_LENGTH, &state);
    CHECK(state == 32);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &state);
    CHECK(state == static_cast<GLint>(other.color));
    glBindTexture(GL_TEXTURE_2D, t.id);
    unsigned char downloaded[4]{};
    glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    glPixelStorei(GL_PACK_SKIP_ROWS, 0);
    glPixelStorei(GL_PACK_SKIP_PIXELS, 0);
    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, downloaded);
    CHECK(downloaded[0] == pixel[0] && downloaded[1] == pixel[1] && downloaded[2] == pixel[2] &&
          downloaded[3] == pixel[3]);
    texture_destroy(&t);
    CHECK(t.format == TextureFormat::invalid && !t.id);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    glDeleteBuffers(1, &pbo);
    uint32_t program = 0;
    CHECK(!shader_link_source("malformed", "malformed", &program, &error));
    CHECK(!program);
    CHECK(shader_link_source("#version 330 core\nvoid main(){gl_Position=vec4(0.0);}",
                             "#version 330 core\nout vec4 color;void main(){color=vec4(1.0);}", &program,
                             &error));
    GLint attached=-1;glGetProgramiv(program,GL_ATTACHED_SHADERS,&attached);CHECK(attached==0);
    shader_destroy(&program);
    CHECK(!program);
    char vertex_file[] = "/tmp/veingine-vertex-XXXXXX", fragment_file[] = "/tmp/veingine-fragment-XXXXXX";
    int vfd = mkstemp(vertex_file), ffd = mkstemp(fragment_file);
    CHECK(vfd >= 0 && ffd >= 0);
    constexpr char vertex_source[] = "#version 330 core\nvoid main(){gl_Position=vec4(0.0);}\n";
    constexpr char fragment_source[] = "#version 330 core\nout vec4 color;void main(){color=vec4(1.0);}";
    constexpr char suffix[] = "malformed";
    CHECK(write(vfd, vertex_source, sizeof(vertex_source)) == static_cast<ssize_t>(sizeof(vertex_source)));
    CHECK(write(vfd, suffix, sizeof(suffix) - 1) == static_cast<ssize_t>(sizeof(suffix) - 1));
    CHECK(write(ffd, fragment_source, sizeof(fragment_source) - 1) ==
          static_cast<ssize_t>(sizeof(fragment_source) - 1));
    close(vfd);
    close(ffd);
    const bool malformed_rejected = !shader_link_files(vertex_file, fragment_file, &program, &error) &&
                                    !program && strstr(error.message, "embedded NUL");
    CHECK(truncate(vertex_file, sizeof(vertex_source) - 1) == 0);
    const bool valid_linked = shader_link_files(vertex_file, fragment_file, &program, &error);
    unlink(vertex_file);
    unlink(fragment_file);
    CHECK(malformed_rejected && valid_linked && program);
    glGetProgramiv(program,GL_ATTACHED_SHADERS,&attached);CHECK(attached==0);
    shader_destroy(&program);
    char fifo_dir[] = "/tmp/veingine-shader-fifo-XXXXXX";
    CHECK(mkdtemp(fifo_dir));
    char fifo[sizeof(fifo_dir) + sizeof("/shader")];
    snprintf(fifo, sizeof(fifo), "%s/shader", fifo_dir);
    CHECK(mkfifo(fifo, 0600) == 0);
    const bool fifo_rejected = !shader_link_files(fifo, fifo, &program, &error) && !program &&
                               strstr(error.message, "invalid shader file or size");
    unlink(fifo);
    rmdir(fifo_dir);
    CHECK(fifo_rejected);
    CHECK(srgb_texture_test(target, error) == 0);
    CHECK(mip_texture_test(error) == 0);
    CHECK(mip_coverage_test(error) == 0);
    CHECK(array_texture_test(target,error) == 0);
    CHECK(hdr_target_test(target, third, error) == 0);
    target_destroy(&other);
    target_destroy(&third);
    target_destroy(&target);
    CHECK(!target.framebuffer && !target.color && !target.depth);
    window_close(&window);
    puts("GPU textures, target, clear/readback and shaders passed");
}
