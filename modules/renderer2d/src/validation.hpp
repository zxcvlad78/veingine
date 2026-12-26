#pragma once
#include "veingine/renderer2d/components.hpp"
#include <math.h>

namespace veingine::renderer2d::detail {
inline bool finite_point(Point2 p){return isfinite(p.x)&&isfinite(p.y);}
inline bool sprite_state_valid(const Sprite2D &s){
    if(!finite_point(s.size)||s.size.x<0||s.size.y<0||!finite_point(s.anchor)||
       !finite_point(s.uv_min)||!finite_point(s.uv_max)||s.blend<BlendMode::alpha||s.blend>BlendMode::additive)
        return false;
    for(float v:s.tint)if(!isfinite(v)||v<0||v>1)return false;
    return true;
}
} // namespace veingine::renderer2d::detail
