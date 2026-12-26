#pragma once
#include "veingine/schema/schema.hpp"

namespace veingine::animation::detail {
template<class Player> inline constexpr schema::Property playback_fields[]{
    {"time","Time (seconds)",schema::PropertyType::f64,offsetof(Player,time),0},
    {"clip","Clip index",schema::PropertyType::u32,offsetof(Player,clip),0},
    {"rate","Playback rate",schema::PropertyType::f32,offsetof(Player,rate),0},
    {"loop","Loop",schema::PropertyType::boolean,offsetof(Player,loop),0},
    {"playing","Playing",schema::PropertyType::boolean,offsetof(Player,playing),0}};
template<class Player> inline constexpr uint32_t playback_field_count=sizeof(playback_fields<Player>)/sizeof(*playback_fields<Player>);
} // namespace veingine::animation::detail
