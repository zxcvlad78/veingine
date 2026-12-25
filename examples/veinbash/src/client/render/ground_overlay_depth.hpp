#pragma once
#include <GL/glew.h>
namespace veingine::examples::veinbash {
// Ground overlays share the actual opaque depth buffer. Polygon offset is
// specified in depth-buffer units, never an arbitrary world-height lift.
// No depth writes: underlying scene occlusion remains intact for post/fog.
struct GroundOverlayDepth {
    GLboolean enabled{},offset{},write{};
    GLint func{};
    GLfloat factor{},units{};
};
inline GroundOverlayDepth ground_overlay_begin(){
    GroundOverlayDepth s{};
    s.enabled=glIsEnabled(GL_DEPTH_TEST);s.offset=glIsEnabled(GL_POLYGON_OFFSET_FILL);
    glGetBooleanv(GL_DEPTH_WRITEMASK,&s.write);glGetIntegerv(GL_DEPTH_FUNC,&s.func);
    glGetFloatv(GL_POLYGON_OFFSET_FACTOR,&s.factor);glGetFloatv(GL_POLYGON_OFFSET_UNITS,&s.units);
    glEnable(GL_DEPTH_TEST);glDepthMask(GL_FALSE);glDepthFunc(GL_LEQUAL);glEnable(GL_POLYGON_OFFSET_FILL);glPolygonOffset(-1,-1);
    return s;
}
inline void ground_overlay_end(const GroundOverlayDepth &s){
    glDepthMask(s.write);glDepthFunc(GLenum(s.func));glPolygonOffset(s.factor,s.units);
    if(!s.offset)glDisable(GL_POLYGON_OFFSET_FILL);
    if(s.enabled)glEnable(GL_DEPTH_TEST);else glDisable(GL_DEPTH_TEST);
}
}
