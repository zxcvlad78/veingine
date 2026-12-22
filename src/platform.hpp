#pragma once
#include "base.hpp"
#include "client_config.hpp"
#include <veingine/platform.hpp>
namespace rts::client {
using Platform = veingine::Window;
Platform create_platform(const ClientConfig &, bool hidden);
void destroy_platform(Platform &);
void save_bmp(const char *, unsigned char *, int width, int height);
} // namespace rts::client
