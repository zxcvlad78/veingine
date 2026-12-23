#pragma once
#include <math.h>

namespace veingine::examples::veinbash::client {
struct CameraScroll { float x,z; };
// Camera keys have precedence on each axis. Mouse scroll is independent of
// keyboard orders; the caller disables edge scrolling during drags or when
// the window does not own the pointer. Screen coordinates are logical pixels.
inline CameraScroll camera_scroll(bool left,bool right,bool up,bool down,
                                  bool allow_edge,float x,float y,float width,float height,float edge) {
    CameraScroll direction{float(int(right)-int(left)),float(int(down)-int(up))};
    if(allow_edge&&edge>0&&width>0&&height>0&&x>=0&&y>=0&&x<width&&y<height){
        const float span=fminf(edge,fminf(width,height)*.5f);
        if(!direction.x){if(x<span)direction.x=-1;else if(x>=width-span)direction.x=1;}
        if(!direction.z){if(y<span)direction.z=-1;else if(y>=height-span)direction.z=1;}
    }
    const float length=hypotf(direction.x,direction.z);
    if(length>1){direction.x/=length;direction.z/=length;}
    return direction;
}
} // namespace veingine::examples::veinbash::client
