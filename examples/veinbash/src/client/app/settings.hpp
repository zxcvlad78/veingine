#pragma once
#include <stdint.h>
namespace veingine::examples::veinbash::client {
struct UserSettings {uint32_t foreground{},background{},master_percent{};bool fullscreen{};};
bool settings_valid(const UserSettings &,uint32_t max_catchup,uint64_t step_ns);
enum class SettingsRead:uint8_t {missing,ready,invalid};
SettingsRead settings_read(const char *path,uint32_t max_catchup,uint64_t step_ns,UserSettings *out);
bool settings_save(const char *path,const UserSettings &,uint32_t max_catchup,uint64_t step_ns);
}
