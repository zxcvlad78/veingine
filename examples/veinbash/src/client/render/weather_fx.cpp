#include "client/render/weather_fx.hpp"
#include "veingine/graphics/shader.hpp"
#include <GL/glew.h>
#include <math.h>
#include <limits.h>
#include <stdio.h>
namespace veingine::examples::veinbash {
namespace gfx=graphics;
namespace {
// Each instance owns a world-space hashed cell/drop index; cells stay aligned
// across camera pan. Only the finite vertical cycle is calculated on CPU.
// Four verts per streak, no per-drop uploads. Ribbons face the camera and
// have a tapered translucent edge, but the center always follows velocity.
const char *vertex=R"GLSL(#version 330 core
uniform mat4 vp;
uniform vec3 eye,focus;
uniform ivec2 origin,grid;
uniform vec4 volume; // metres/cell, vertical volume, base offset, fall speed
uniform vec4 motion; // wind metres/s X/Z, length, width
uniform float phase,intensity;
out vec2 stroke;
out float coverage;
uint hash(uint x){x^=x>>16u;x*=0x7feb352du;x^=x>>15u;x*=0x846ca68bu;return x^(x>>16u);}
float unit_hash(uint x){return float(hash(x)&0x00ffffffu)*(1./16777216.);}
void main(){
    int drop=gl_InstanceID%grid.y;
    int n=gl_InstanceID/grid.y;
    ivec2 cell=origin+ivec2(n%grid.x,n/grid.x);
    uint seed=hash(uint(cell.x)*0x9e3779b9u ^ uint(cell.y)*0x85ebca6bu ^ uint(drop)*0xc2b2ae35u);
    vec2 shift=vec2(unit_hash(seed+1u),unit_hash(seed+2u));
    float cycle=fract(phase+unit_hash(seed+3u));
    float age=cycle*volume.y/volume.w;
    vec2 xz=(vec2(cell)+shift)*volume.x+motion.xy*age;
    vec3 tip=vec3(xz.x,focus.y+volume.z+volume.y*(1.-cycle),xz.y);
    vec3 velocity=vec3(motion.x,-volume.w,motion.y);
    vec3 axis=normalize(velocity);
    vec3 side=cross(axis,eye-tip);
    if(dot(side,side)<1e-10)side=cross(axis,vec3(1.,0.,0.));
    side=normalize(side);
    float along=float(gl_VertexID/2),across=float(gl_VertexID%2)*2.-1.;
    vec3 p=tip-axis*motion.z*along+side*motion.w*.5*across;
    gl_Position=vp*vec4(p,1.);
    stroke=vec2(across,along);
    // Fade as the world-anchored cell window scrolls. A stable random density
    // threshold plus a soft transition avoids synchronised drops appearing.
    vec2 q=abs((vec2(cell)+shift)*volume.x-focus.xz)/(float(grid.x)*volume.x*.5);
    float v=max(q.x,q.y);
    float edge=1.-smoothstep(.74,.97,v);
    float respawn=smoothstep(0.,.04,cycle)*(1.-smoothstep(.96,1.,cycle));
    float density=smoothstep(0.,.125,intensity-unit_hash(seed+4u));
    coverage=edge*respawn*density;
}
)GLSL";
const char *fragment=R"GLSL(#version 330 core
in vec2 stroke;
in float coverage;
uniform vec4 colour;
out vec4 color;
void main(){
    float crossfade=1.-smoothstep(.20,1.,abs(stroke.x));
    float tail=smoothstep(0.,.12,stroke.y)*(1.-smoothstep(.65,1.,stroke.y));
    float a=coverage*crossfade*tail*colour.a;
    if(a<=0.)discard;
    color=vec4(colour.rgb,a);
}
)GLSL";
bool fail(gfx::RenderError *e,const char *what){if(e)snprintf(e->message,sizeof(e->message),"weather FX: %s",what);return false;}
bool gl_ok(gfx::RenderError *e,const char *what){
    GLenum code=glGetError();if(code==GL_NO_ERROR)return true;
    if(e)snprintf(e->message,sizeof(e->message),"weather FX %s: GL 0x%x",what,unsigned(code));
    while(code!=GL_CONTEXT_LOST&&(code=glGetError())!=GL_NO_ERROR){}
    return false;
}
struct State{
    GLint program{},vao{},depth_func{},src_rgb{},dst_rgb{},src_a{},dst_a{},equation_rgb{},equation_a{};
    GLboolean blend{},depth{},cull{},write{};
};
void capture(State *s){
    glGetIntegerv(GL_CURRENT_PROGRAM,&s->program);glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&s->vao);
    glGetIntegerv(GL_DEPTH_FUNC,&s->depth_func);glGetBooleanv(GL_DEPTH_WRITEMASK,&s->write);
    glGetIntegerv(GL_BLEND_SRC_RGB,&s->src_rgb);glGetIntegerv(GL_BLEND_DST_RGB,&s->dst_rgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA,&s->src_a);glGetIntegerv(GL_BLEND_DST_ALPHA,&s->dst_a);
    glGetIntegerv(GL_BLEND_EQUATION_RGB,&s->equation_rgb);glGetIntegerv(GL_BLEND_EQUATION_ALPHA,&s->equation_a);
    s->blend=glIsEnabled(GL_BLEND);s->depth=glIsEnabled(GL_DEPTH_TEST);s->cull=glIsEnabled(GL_CULL_FACE);
}
void enable(GLenum c,GLboolean v){if(v)glEnable(c);else glDisable(c);}
void restore(const State &s){
    glUseProgram(GLuint(s.program));glBindVertexArray(GLuint(s.vao));glDepthFunc(GLenum(s.depth_func));glDepthMask(s.write);
    glBlendEquationSeparate(GLenum(s.equation_rgb),GLenum(s.equation_a));
    glBlendFuncSeparate(GLenum(s.src_rgb),GLenum(s.dst_rgb),GLenum(s.src_a),GLenum(s.dst_a));
    enable(GL_BLEND,s.blend);enable(GL_DEPTH_TEST,s.depth);enable(GL_CULL_FACE,s.cull);
}
}
bool client_weather_fx_create(ClientWeatherFx *out,gfx::RenderError *e){
    if(!out||out->program||out->vao)return fail(e,"invalid output");
    ClientWeatherFx fx{};
    if(!gfx::shader_link_source(vertex,fragment,&fx.program,e))return false;
    const char *names[]{"vp","eye","focus","origin","grid","volume","motion","phase","colour","intensity"};
    int *slots[]{&fx.vp,&fx.eye,&fx.focus,&fx.origin,&fx.grid,&fx.volume,&fx.motion,&fx.phase,&fx.colour,&fx.intensity};
    for(unsigned i=0;i<sizeof(names)/sizeof(*names);++i){*slots[i]=glGetUniformLocation(fx.program,names[i]);if(*slots[i]<0){client_weather_fx_destroy(&fx);return fail(e,"missing shader uniform");}}
    glGenVertexArrays(1,&fx.vao);
    if(!fx.vao||!gl_ok(e,"create")){client_weather_fx_destroy(&fx);return false;}
    *out=fx;return true;
}
void client_weather_fx_destroy(ClientWeatherFx *fx){
    if(!fx)return;
    if(fx->vao)glDeleteVertexArrays(1,&fx->vao);
    gfx::shader_destroy(&fx->program);*fx={};
}
bool client_weather_fx_draw(ClientWeatherFx *fx,const RainSettings &s,const renderer3d::Matrix4 &vp,
                            const renderer3d::View3D &view,float rain,float wind,const float wind_direction[2],
                            double visual_seconds,gfx::RenderError *e){
    if(!fx||!fx->program||!fx->vao||!isfinite(rain)||rain<0||rain>1)return fail(e,"invalid draw");
    fx->submitted=0;
    if(rain==0)return true; // absolutely no GL calls in clear weather
    if(!rain_settings_valid(s)||!wind_direction||!isfinite(wind)||wind<0||wind>16||
       !isfinite(visual_seconds)||visual_seconds<0||!isfinite(wind_direction[0])||!isfinite(wind_direction[1]))
        return fail(e,"invalid precipitation state");
    const float wind_norm=hypotf(wind_direction[0],wind_direction[1]);
    if(!isfinite(wind_norm)||(wind>0&&fabsf(wind_norm-1)>1e-3f))return fail(e,"wind direction must be normalized");
    const float values[]{view.eye.x,view.eye.y,view.eye.z,view.target.x,view.target.y,view.target.z};
    for(float v:values)if(!isfinite(v))return fail(e,"invalid view location");
    for(float v:vp.values)if(!isfinite(v))return fail(e,"invalid VP");
    const double cellx=floor(double(view.target.x)/s.cell_metres),cellz=floor(double(view.target.z)/s.cell_metres);
    const double margin=s.cells_per_axis;
    if(cellx<INT_MIN+margin||cellx>INT_MAX-margin||cellz<INT_MIN+margin||cellz>INT_MAX-margin)return fail(e,"rain cell origin overflow");
    const int origin_x=int(cellx)-int(s.cells_per_axis/2),origin_z=int(cellz)-int(s.cells_per_axis/2);
    const double period=double(s.height_metres)/s.fall_speed;
    const float phase=float(fmod(visual_seconds,period)/period);
    const float speed=s.wind_speed*wind;
    const float opacity=s.opacity*rain;
    if(opacity==0)return true;
    if(!gl_ok(e,"pending state"))return false;
    State old{};capture(&old);
    glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LESS);glDepthMask(GL_FALSE);glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);glBlendEquationSeparate(GL_FUNC_ADD,GL_FUNC_ADD);
    // Preserve the existing scene alpha; blend translucent rain in linear HDR.
    glBlendFuncSeparate(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_ZERO,GL_ONE);
    glUseProgram(fx->program);glBindVertexArray(fx->vao);
    glUniformMatrix4fv(fx->vp,1,GL_FALSE,vp.values);glUniform3f(fx->eye,view.eye.x,view.eye.y,view.eye.z);
    glUniform3f(fx->focus,view.target.x,view.target.y,view.target.z);glUniform2i(fx->origin,origin_x,origin_z);
    glUniform2i(fx->grid,int(s.cells_per_axis),int(s.drops_per_cell));
    glUniform4f(fx->volume,s.cell_metres,s.height_metres,s.base_y_offset,s.fall_speed);
    glUniform4f(fx->motion,speed*wind_direction[0],speed*wind_direction[1],s.length,s.width);
    glUniform1f(fx->phase,phase);glUniform4f(fx->colour,s.colour[0],s.colour[1],s.colour[2],opacity);
    glUniform1f(fx->intensity,rain);
    const uint32_t count=s.cells_per_axis*s.cells_per_axis*s.drops_per_cell;
    glDrawArraysInstanced(GL_TRIANGLE_STRIP,0,4,GLsizei(count));
    const bool ok=gl_ok(e,"draw");restore(old);
    const bool restored=gl_ok(e,"restore");if(ok&&restored)fx->submitted=count;
    return ok&&restored;
}
} // namespace veingine::examples::veinbash
