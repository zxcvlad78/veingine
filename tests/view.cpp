#include "view.hpp"
#include "test_io.hpp"
int main(int argc, char **argv) {
    CHECK(argc == 2);
    FILE *file = rts::open_file(argv[1], "r");
    auto cfg = rts::client::read_client_config(file);
    fclose(file);
    using namespace rts;
    using namespace rts::client;
    const float zooms[] = {4.0f, 9.0f, 20.0f};
    struct Size {
        int first, second;
    };
    const Size sizes[] = {{1100, 760}, {1920, 1080}};
    for (float zoom : zooms)
        for (auto size : sizes) {
            Camera camera{{10, 0, 8}, zoom, cfg.camera};
            const auto matrix = camera_matrix(camera, size.first, size.second);
            const Cell cells[] = {{10, 8}, {9, 7}, {11, 9}};
            for (Cell cell : cells) {
                const auto p = project(ground(cfg.visual.terrain, cell.x + .5f, cell.z + .5f), matrix,
                                       size.first, size.second);
                CHECK(pick(cfg.visual.terrain, p.x, p.y, matrix, size.first, size.second) == cell);
            }
        }
    Unit u;
    u.previous = {1, 1};
    u.cell = {2, 1};
    const auto mid = position(cfg.visual.terrain, u, .5f);
    CHECK(mid.x == 2.0f && mid.z == 1.5f && mid.y == terrain_height(cfg.visual.terrain, mid.x, mid.z));
    CHECK((pick(cfg.visual.terrain, 1, 1, glm::mat4(0), 100, 100) == Cell{-1, -1}));
    puts("perspective projection, terrain picking and interpolation passed");
}
