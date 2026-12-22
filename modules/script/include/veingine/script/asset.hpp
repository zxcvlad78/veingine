#pragma once
#include "veingine/assets/loader.hpp"
#include "veingine/script/reference.hpp"
namespace veingine::script {
// UTF-8 Lua text chunk returning a function. Worker copies source; owner
// compiles under configured LuaJIT policy and pins the function reference.
// VM must outlive the server; script callbacks must not mutate asset server.
assets::AssetLoader callback_asset_loader(ScriptVm *);
} // namespace veingine::script
