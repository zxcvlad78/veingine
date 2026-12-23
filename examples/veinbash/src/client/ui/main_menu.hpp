#pragma once
#include "client/app/state.hpp"
#include "client/app/options.hpp"
namespace veingine::examples::veinbash::client {
enum class MenuResult:uint8_t {pending,start,exit,error};
MenuResult main_menu(Client &,const RunOptions &);
}
