#pragma once
#include "client/app/state.hpp"
#include "client/app/options.hpp"
#include "client/ui/session_selection.hpp"
namespace veingine::examples::veinbash::client {
enum class MenuResult:uint8_t {pending,start,connect,exit,error};
MenuResult main_menu(Client &,RunOptions &,SessionLaunchPaths &);
}
