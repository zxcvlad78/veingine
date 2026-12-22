#include "veingine/platform/window.hpp"
#include <stdio.h>
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            fprintf(stderr, "%s:%d: %s (%s)\n", __FILE__, __LINE__, #x, error.message);                      \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)
int main() {
    using namespace veingine::platform;
    Window window{};
    WindowError error{};
    CHECK(!window_open(&window, {"test", 0, 96, 3, 3, 0, true, true}, &error));
    CHECK(!window_open(&window, {"test", 128, 96, 3, 2, 0, true, true}, &error));
    CHECK(!window_open(&window, {"test", 128, 96, 3, -1, 0, true, true}, &error));
    CHECK(!window_open(&window, {"test", 128, 96, 3, 3, 42, true, true}, &error));
    CHECK(!window.handle && !window.context);
    CHECK(window_open(&window, {"test", 128, 96, 3, 3, 0, true, true}, &error));
    int interval = -2;
    if (SDL_GL_GetSwapInterval(&interval))
        CHECK(interval == 0);
    int w{}, h{}, pw{}, ph{};
    CHECK(window_sizes(window, &w, &h, &pw, &ph));
    CHECK(w == 128 && h == 96 && pw > 0 && ph > 0);
    CHECK(!window_open(&window, {"test", 128, 96, 3, 3, 0, true, true}, &error));
    CHECK(window_present(window, &error));
    window_close(&window);
    CHECK(!window.handle && !window.context);
    CHECK(!window_present(window, &error));
    CHECK(window_open(&window, {"test", 64, 64, 3, 3, 0, true, false}, &error));
    window_close(&window);
    puts("Window/context creation, dimensions and reopen passed");
}
