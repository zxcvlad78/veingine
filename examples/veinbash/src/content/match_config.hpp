#pragma once
#include "simulation/match/match.hpp"
#include "veingine/assets/loader.hpp"
namespace veingine::examples::veinbash {
// Immutable CPU-only authored match settings. The arena owns all strings,
// player/deployment arrays and appearance layouts borrowed by the config.
assets::AssetLoader match_config_loader();
}
