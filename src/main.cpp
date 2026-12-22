#include "simulation.hpp"
#include <GL/glew.h>
#include <SDL3/SDL.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <map>
#include <cstring>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {
using glm::vec2; using glm::vec3; using glm::vec4; using glm::mat4;
using rts::Cell;
constexpr float pi=3.14159265358979323846f;
struct Vertex {vec3 p; vec3 c; vec3 n;};
static_assert(sizeof(Vertex)==9*sizeof(float));
using Vertices=std::vector<Vertex>;
void tri(Vertices& v,vec3 a,vec3 b,vec3 c,vec3 color) {
    const auto cross=glm::cross(b-a,c-a);
    const auto n=glm::length(cross)>0?glm::normalize(cross):vec3{0,1,0};
    v.push_back({a,color,n});v.push_back({b,color,n});v.push_back({c,color,n});
}
void quad(Vertices& v,vec3 a,vec3 b,vec3 c,vec3 d,vec3 color) {tri(v,a,b,c,color);tri(v,a,c,d,color);}
float terrain_height(float x,float z) {
    return .13f*std::sin(x*.48f)*std::cos(z*.34f)+.065f*std::sin((x+z)*1.08f);
}
vec3 ground(float x,float z){return {x,terrain_height(x,z),z};}
void ring(Vertices& v,vec3 pos,vec3 tint,float inner,float outer) {
    constexpr int segments=32;
    for(int i=0;i<segments;++i) {
        const float a=2*pi*static_cast<float>(i)/segments,b=2*pi*static_cast<float>(i+1)/segments;
        vec3 u{std::cos(a),0,std::sin(a)},w{std::cos(b),0,std::sin(b)};
        auto a0=pos+u*inner,a1=pos+u*outer,b1=pos+w*outer,b0=pos+w*inner;
        float offset=pos.y-terrain_height(pos.x,pos.z);
        for(auto* q:{&a0,&a1,&b1,&b0})q->y=terrain_height(q->x,q->z)+offset;
        quad(v,a0,a1,b1,b0,tint);
    }
}
std::string read(const std::filesystem::path& path) {
    std::ifstream f(path);if(!f) throw std::runtime_error("cannot open "+path.string());
    std::ostringstream s;s<<f.rdbuf();return s.str();
}
GLuint compile(GLenum type,const std::string& code) {
    GLuint shader=glCreateShader(type);
    const char* text=code.c_str();glShaderSource(shader,1,&text,nullptr);glCompileShader(shader);
    GLint ok=0;glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
    if(!ok){char log[2048]{};glGetShaderInfoLog(shader,sizeof(log),nullptr,log);glDeleteShader(shader);throw std::runtime_error(log);}
    return shader;
}
struct Program {
    GLuint id{};
    GLint projection{},model{},mix{},lit{},light{},shadow_pass{},shadow_map{},eye{};
    explicit Program(const std::filesystem::path& root) {
        auto vs=compile(GL_VERTEX_SHADER,read(root/"shaders/debug.vert"));
        auto fs=compile(GL_FRAGMENT_SHADER,read(root/"shaders/debug.frag"));
        id=glCreateProgram();glAttachShader(id,vs);glAttachShader(id,fs);glLinkProgram(id);
        glDeleteShader(vs);glDeleteShader(fs);
        GLint ok=0;glGetProgramiv(id,GL_LINK_STATUS,&ok);
        if(!ok){char log[2048]{};glGetProgramInfoLog(id,sizeof(log),nullptr,log);glDeleteProgram(id);throw std::runtime_error(log);}
        projection=glGetUniformLocation(id,"view_projection");model=glGetUniformLocation(id,"model");mix=glGetUniformLocation(id,"frame_mix");lit=glGetUniformLocation(id,"lit");light=glGetUniformLocation(id,"light_view_projection");shadow_pass=glGetUniformLocation(id,"shadow_pass");shadow_map=glGetUniformLocation(id,"shadow_map");eye=glGetUniformLocation(id,"eye");
    }
    ~Program(){glDeleteProgram(id);}
    void use(const mat4& matrix) const {glUseProgram(id);glUniformMatrix4fv(projection,1,GL_FALSE,glm::value_ptr(matrix));object(mat4(1),0,true);}
    void object(const mat4& transform,float blend,int lighting)const{
        glUniformMatrix4fv(model,1,GL_FALSE,glm::value_ptr(transform));glUniform1f(mix,blend);glUniform1i(lit,lighting);
    }
    void viewpoint(vec3 point)const{glUniform3fv(eye,1,glm::value_ptr(point));}
    void shadow(const mat4& matrix,bool depth)const{
        glUniformMatrix4fv(light,1,GL_FALSE,glm::value_ptr(matrix));glUniform1i(shadow_pass,depth?1:0);glUniform1i(shadow_map,0);
    }
};
struct ShadowMap {
    static constexpr int resolution=2048;
    GLuint fbo{},texture{};
    ShadowMap(){
        glGenFramebuffers(1,&fbo);glGenTextures(1,&texture);glBindTexture(GL_TEXTURE_2D,texture);
        glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT24,resolution,resolution,0,GL_DEPTH_COMPONENT,GL_FLOAT,nullptr);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_BORDER);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_BORDER);
        const float border[]={1,1,1,1};glTexParameterfv(GL_TEXTURE_2D,GL_TEXTURE_BORDER_COLOR,border);
        glBindFramebuffer(GL_FRAMEBUFFER,fbo);glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,texture,0);
        glDrawBuffer(GL_NONE);glReadBuffer(GL_NONE);
        if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)throw std::runtime_error("shadow map incomplete");
        glBindFramebuffer(GL_FRAMEBUFFER,0);
    }
    ~ShadowMap(){glDeleteTextures(1,&texture);glDeleteFramebuffers(1,&fbo);}
};
struct Mesh {
    GLuint vao{},vbo{};
    GLsizei count{};
    unsigned frames{1};
    float duration{1};
    Mesh(){glGenVertexArrays(1,&vao);glGenBuffers(1,&vbo);}
    Mesh(const Mesh&)=delete;Mesh& operator=(const Mesh&)=delete;
    ~Mesh(){glDeleteBuffers(1,&vbo);glDeleteVertexArrays(1,&vao);}
    void layout(unsigned a,unsigned b){
        glBindVertexArray(vao);glBindBuffer(GL_ARRAY_BUFFER,vbo);
        const auto attr=[&](unsigned location,std::size_t offset){
            glVertexAttribPointer(location,3,GL_FLOAT,GL_FALSE,sizeof(Vertex),reinterpret_cast<void*>(offset));
            glEnableVertexAttribArray(location);
        };
        const auto base=static_cast<std::size_t>(a)*count*sizeof(Vertex),next=static_cast<std::size_t>(b)*count*sizeof(Vertex);
        attr(0,base+offsetof(Vertex,p));attr(1,base+offsetof(Vertex,c));attr(2,base+offsetof(Vertex,n));
        attr(3,next+offsetof(Vertex,p));attr(4,next+offsetof(Vertex,n));
    }
    void load(const Vertices& v,GLenum mode,unsigned nframes=1) {
        frames=nframes;count=static_cast<GLsizei>(v.size()/frames);
        glBindBuffer(GL_ARRAY_BUFFER,vbo);glBufferData(GL_ARRAY_BUFFER,static_cast<GLsizeiptr>(v.size()*sizeof(Vertex)),v.data(),mode);
        layout(0,0);
    }
    void file(const std::filesystem::path& path) {
        std::ifstream in(path,std::ios::binary);
        char magic[4]{};std::uint32_t vertices{},nframes{};float seconds{};
        in.read(magic,4);in.read(reinterpret_cast<char*>(&vertices),4);in.read(reinterpret_cast<char*>(&nframes),4);in.read(reinterpret_cast<char*>(&seconds),4);
        if(!in||std::memcmp(magic,"RTM1",4)||vertices==0||vertices%3||vertices>1000000||!nframes||nframes>120||!std::isfinite(seconds)||seconds<=0)
            throw std::runtime_error("invalid mesh "+path.string());
        const auto size=static_cast<std::size_t>(vertices)*nframes;
        if(size>15000000)throw std::runtime_error("mesh exceeds vertex limit");
        Vertices data(size);in.read(reinterpret_cast<char*>(data.data()),static_cast<std::streamsize>(size*sizeof(Vertex)));
        if(!in||in.peek()!=std::char_traits<char>::eof())throw std::runtime_error("invalid mesh size "+path.string());
        for(const auto& v:data)for(int j=0;j<3;++j)if(!std::isfinite(v.p[j])||!std::isfinite(v.c[j])||!std::isfinite(v.n[j]))throw std::runtime_error("invalid mesh vertex");
        duration=seconds;load(data,GL_STATIC_DRAW,nframes);
    }
    void draw(){glBindVertexArray(vao);glDrawArrays(GL_TRIANGLES,0,count);}
    void animated(const Program& program,const mat4& model,float time){
        const float phase=std::fmod(std::max(0.0f,time),duration)/duration*frames;
        const auto a=static_cast<unsigned>(phase)%frames;
        layout(a,(a+1)%frames);program.object(model,phase-std::floor(phase),true);draw();
    }
};
struct Platform {
    SDL_Window* window{};
    SDL_GLContext context{};
    explicit Platform(bool smoke) {
        if(!SDL_Init(SDL_INIT_VIDEO)) throw std::runtime_error(SDL_GetError());
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,3);SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER,1);SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE,24);
        window=SDL_CreateWindow("RTS Engine | development view",1100,760,SDL_WINDOW_OPENGL|SDL_WINDOW_RESIZABLE|(smoke?SDL_WINDOW_HIDDEN:0));
        if(!window) { SDL_Quit();throw std::runtime_error(SDL_GetError()); }
        context=SDL_GL_CreateContext(window);
        if(!context){SDL_DestroyWindow(window);SDL_Quit();throw std::runtime_error(SDL_GetError());}
        glewExperimental=GL_TRUE;const GLenum result=glewInit();
        if(result!=GLEW_OK && !GLEW_VERSION_3_3){SDL_GL_DestroyContext(context);SDL_DestroyWindow(window);SDL_Quit();throw std::runtime_error(reinterpret_cast<const char*>(glewGetErrorString(result)));}
        while(glGetError()!=GL_NO_ERROR){}
        SDL_GL_SetSwapInterval(smoke?0:1);
    }
    ~Platform(){SDL_GL_DestroyContext(context);SDL_DestroyWindow(window);SDL_Quit();}
};
struct Camera {
    vec3 center{};
    float zoom{10.0f};
    vec3 viewpoint()const{return center+vec3{0,zoom*1.72f,zoom*1.95f};}
    mat4 matrix(int w,int h) const {
        const float aspect=static_cast<float>(w)/static_cast<float>(h);
        return glm::perspective(glm::radians(41.0f),aspect,.1f,150.0f) *
            glm::lookAt(viewpoint(),center,vec3{0,1,0});
    }
};
vec2 project(vec3 p,const mat4& m,int w,int h) {
    vec4 clip=m*vec4(p,1);clip/=clip.w;
    return {(clip.x+1)*w*.5f,(1-clip.y)*h*.5f};
}
Cell pick(float x,float y,const mat4& m,int w,int h) {
    const vec2 ndc{2*x/w-1,1-2*y/h};
    const auto inv=glm::inverse(m);
    vec4 a=inv*vec4(ndc,-1,1),b=inv*vec4(ndc,1,1);a/=a.w;b/=b.w;
    const auto d=b-a;float t=-a.y/d.y;
    for(int i=0;i<8;++i){const auto p=a+d*t;t=(terrain_height(p.x,p.z)-a.y)/d.y;}
    const vec3 p=vec3(a+d*t);
    return {static_cast<int>(std::floor(p.x)),static_cast<int>(std::floor(p.z))};
}
vec3 position(const rts::Unit& u,float alpha) {
    auto p=glm::mix(vec3{u.previous.x+.5f,0,u.previous.z+.5f},vec3{u.cell.x+.5f,0,u.cell.z+.5f},alpha);
    p.y=terrain_height(p.x,p.z);return p;
}
bool selection_contains(const std::vector<std::uint32_t>& ids,std::uint32_t id) {
    return std::find(ids.begin(),ids.end(),id)!=ids.end();
}
int run(const std::filesystem::path& root,bool smoke,const std::filesystem::path& capture) {
    std::ifstream input(root/"maps/diagnostic.rts");
    if(!input) throw std::runtime_error("cannot open diagnostic map");
    std::ifstream rules_input(root/"rules/combat.rts");
    if(!rules_input)throw std::runtime_error("cannot open combat rules");
    rts::Simulation world(rts::read_scenario(input),rts::read_combat_rules(rules_input));
    Platform platform(smoke);
    Program program(root);
    Mesh terrain,actors,overlay;ShadowMap shadows;
    Vertices tiles;
    auto& grid=world.grid();
    constexpr float spacing=.5f;
    struct Road {vec2 a,b;float width;};
    std::vector<Road> roads;
    std::ifstream path_data(root/"maps/diagnostic.paths");Road road;
    while(path_data>>road.a.x>>road.a.y>>road.b.x>>road.b.y>>road.width){
        if(road.width<=0||glm::length(road.b-road.a)<.001f)throw std::runtime_error("invalid terrain path");
        roads.push_back(road);
    }
    const auto tint=[&](float x,float z){
        const float variation=.5f+.28f*std::sin(x*.77f+z*.31f)+.15f*std::cos(z*2.7f-x*1.6f);
        auto color=glm::mix(vec3{.19f,.23f,.16f},vec3{.32f,.37f,.25f},variation);
        const vec2 p{x,z};
        float road_weight=0;
        for(const auto& r:roads){
            const auto v=r.b-r.a;const float t=std::clamp(glm::dot(p-r.a,v)/glm::dot(v,v),0.0f,1.0f);
            float d=glm::length(p-r.a-t*v);
            road_weight=std::max(road_weight,1.0f-glm::smoothstep(r.width*.42f,r.width*1.35f,d));
        }
        return glm::mix(color,vec3{.32f,.27f,.20f},road_weight*.85f);
    };
    for(float z=-14;z<grid.height+14;z+=spacing)for(float x=-14;x<grid.width+14;x+=spacing){
        const auto a=ground(x,z),b=ground(x,z+spacing),c=ground(x+spacing,z+spacing),d=ground(x+spacing,z);
        const auto add=[&](vec3 p){const auto n=glm::normalize(glm::cross(ground(p.x,p.z+.05f)-ground(p.x,p.z-.05f),ground(p.x+.05f,p.z)-ground(p.x-.05f,p.z)));
            tiles.push_back({p,tint(p.x,p.z),n});};
        add(a);add(b);add(c);add(a);add(c);add(d);
    }
    terrain.load(tiles,GL_STATIC_DRAW);
    std::map<std::string,std::unique_ptr<Mesh>> models;
    const auto mesh=[&](const std::string& name)->Mesh&{
        auto& m=models[name];if(!m){m=std::make_unique<Mesh>();m->file(root/"meshes"/(name+".rtm"));}return *m;
    };
    struct Prop{Mesh* mesh;mat4 transform;};
    std::vector<Prop> props;
    const auto place=[&](const std::string& name,float x,float z,float scale,float angle){
        const auto model=glm::scale(glm::rotate(glm::translate(mat4(1),ground(x,z)),angle,vec3{0,1,0}),vec3(scale));
        props.push_back({&mesh(name),model});
    };
    std::vector<bool> covered(grid.solid.size());
    std::ifstream art(root/"maps/diagnostic.art");std::string name;int x,z,w0,h0;float scale;
    while(art>>name>>x>>z>>w0>>h0>>scale){
        if(w0<1||h0<1||!std::isfinite(scale)||scale<=0||!grid.contains({x,z})||!grid.contains({x+w0-1,z+h0-1}))throw std::runtime_error("invalid prop footprint");
        for(int dz=0;dz<h0;++dz)for(int dx=0;dx<w0;++dx){
            Cell cell{x+dx,z+dz};if(grid.passable(cell))throw std::runtime_error("prop on traversable cell");
            covered[grid.index(cell)]=true;
        }
        place(name,x+w0*.5f,z+h0*.5f,scale,0);
    }
    for(int z=0;z<grid.height;++z)for(int x=0;x<grid.width;++x)if(!grid.passable({x,z})&&!covered[grid.index({x,z})]){
        unsigned hash=static_cast<unsigned>(x*73856093u)^static_cast<unsigned>(z*19349663u);
        place(hash%4==0?"rock_single_C":"tree_single_B",x+.5f,z+.5f,.65f+float(hash%9)*.025f,float(hash%360)*pi/180);
    }
    for(int z=-7;z<=grid.height+7;++z)for(int x=-7;x<=grid.width+7;++x){
        if(grid.contains({x,z})||grid.contains({x+1,z})||grid.contains({x-1,z})||grid.contains({x,z+1})||grid.contains({x,z-1}))continue;
        unsigned hash=static_cast<unsigned>(x)*73856093u^static_cast<unsigned>(z)*19349663u;
        if(hash%5==0)place(hash%3==0?"tree_single_A":"tree_single_B",x+.5f,z+.5f,.75f+float(hash%13)*.045f,float(hash%360)*pi/180);
    }
    auto& knight_idle=mesh("knight_idle");auto& knight_walk=mesh("knight_walking_a");
    auto& barbarian_idle=mesh("barbarian_idle");auto& barbarian_walk=mesh("barbarian_walking_a");
    std::map<std::uint32_t,float> heading;
    float anim_time=0;
    Camera camera{{grid.width*.5f,0,grid.height*.5f},grid.height*.5f+.8f};
    std::vector<std::uint32_t> selected;
    bool running=true,drag=false; vec2 start{},mouse{};
    SDL_GetMouseState(&mouse.x,&mouse.y);
    float accumulator=0;const float step=world.tick_ms()/1000.0f;
    Uint64 last=SDL_GetTicksNS();
    int frames=0,w=1,h=1;
    if(smoke && world.units().empty())throw std::runtime_error("smoke test requires at least one unit");
    const auto smoke_id=smoke?world.units().front().id:0u;
    const Cell smoke_destination{grid.width-2,grid.height-2};
    std::uint32_t smoke_enemy=0;
    bool smoke_cast=false;
    const auto push_mouse=[](Uint32 type,Uint8 button,vec2 pos) {
        SDL_Event event{};event.type=type;event.button.button=button;event.button.x=pos.x;event.button.y=pos.y;
        if(!SDL_PushEvent(&event))throw std::runtime_error(SDL_GetError());
    };
    while(running) {
        const Uint64 now=SDL_GetTicksNS();
        const float elapsed=smoke?step:std::min(.2f,static_cast<float>(now-last)*1e-9f);last=now;
        SDL_GetWindowSize(platform.window,&w,&h);w=std::max(w,1);h=std::max(h,1);
        auto view=camera.matrix(w,h);
        if(smoke && frames==0){
            const auto click=project(position(world.units().front(),0)+vec3{0,.7f,0},view,w,h);
            const auto target=project(ground(smoke_destination.x+.5f,smoke_destination.z+.5f),view,w,h);
            push_mouse(SDL_EVENT_MOUSE_BUTTON_DOWN,SDL_BUTTON_LEFT,click);
            push_mouse(SDL_EVENT_MOUSE_BUTTON_UP,SDL_BUTTON_LEFT,click);
            push_mouse(SDL_EVENT_MOUSE_BUTTON_DOWN,SDL_BUTTON_RIGHT,target);
        }
        if(smoke && !smoke_cast && world.units().front().cell==smoke_destination){
            const auto enemy=std::find_if(world.units().begin(),world.units().end(),[&](const auto& u){
                return u.owner!=world.units().front().owner&&world.alive(u)&&
                    std::abs(u.cell.x-smoke_destination.x)+std::abs(u.cell.z-smoke_destination.z)<=world.combat_rules().skills.front().range;
            });
            if(enemy==world.units().end())throw std::runtime_error("smoke requires enemy within skill range");
            smoke_enemy=enemy->id;
            const auto target=project(ground(enemy->cell.x+.5f,enemy->cell.z+.5f),view,w,h);
            SDL_Event motion{};motion.type=SDL_EVENT_MOUSE_MOTION;motion.motion.x=target.x;motion.motion.y=target.y;
            if(!SDL_PushEvent(&motion))throw std::runtime_error(SDL_GetError());
            SDL_Event key{};key.type=SDL_EVENT_KEY_DOWN;key.key.scancode=SDL_SCANCODE_1;key.key.mod=SDL_KMOD_SHIFT;
            if(!SDL_PushEvent(&key))throw std::runtime_error(SDL_GetError());
            key.key.mod=SDL_KMOD_NONE;if(!SDL_PushEvent(&key))throw std::runtime_error(SDL_GetError());
            smoke_cast=true;
        }
        SDL_Event e;
        while(SDL_PollEvent(&e)) {
            if(e.type==SDL_EVENT_QUIT || (e.type==SDL_EVENT_KEY_DOWN&&e.key.scancode==SDL_SCANCODE_ESCAPE)) running=false;
            if(e.type==SDL_EVENT_KEY_DOWN&&!e.key.repeat&&!selected.empty()&&e.key.scancode>=SDL_SCANCODE_1&&e.key.scancode<=SDL_SCANCODE_9){
                const auto index=static_cast<std::size_t>(e.key.scancode-SDL_SCANCODE_1);
                if(index<world.combat_rules().skills.size()){
                    if(e.key.mod&SDL_KMOD_SHIFT)world.learn(1,selected.front(),index);
                    else world.cast(1,selected.front(),index,pick(mouse.x,mouse.y,view,w,h));
                }
            }
            if(e.type==SDL_EVENT_MOUSE_WHEEL) camera.zoom=std::clamp(camera.zoom-e.wheel.y*.65f,3.0f,26.0f);
            if(e.type==SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button==SDL_BUTTON_LEFT) {
                drag=true;start=mouse={e.button.x,e.button.y};
            }
            if(e.type==SDL_EVENT_MOUSE_MOTION) mouse={e.motion.x,e.motion.y};
            if(e.type==SDL_EVENT_MOUSE_BUTTON_UP && e.button.button==SDL_BUTTON_LEFT && drag) {
                mouse={e.button.x,e.button.y};drag=false;
                if(!(SDL_GetModState()&SDL_KMOD_SHIFT)) selected.clear();
                const bool click=glm::length(mouse-start)<6;
                float closest=24;std::uint32_t candidate=0;
                for(const auto& u:world.units()) if(u.owner==1&&world.alive(u)) {
                    const vec2 p=project(position(u,accumulator/step)+vec3{0,.7f,0},view,w,h);
                    if(click){const float d=glm::length(p-mouse);if(d<closest){closest=d;candidate=u.id;}}
                    else if(p.x>=std::min(start.x,mouse.x)&&p.x<=std::max(start.x,mouse.x)&&p.y>=std::min(start.y,mouse.y)&&p.y<=std::max(start.y,mouse.y)&&!selection_contains(selected,u.id)) selected.push_back(u.id);
                }
                if(candidate&&!selection_contains(selected,candidate))selected.push_back(candidate);
            }
            if(e.type==SDL_EVENT_MOUSE_BUTTON_DOWN&&e.button.button==SDL_BUTTON_RIGHT) world.move(1,selected,pick(e.button.x,e.button.y,view,w,h));
        }
        const bool* keys=SDL_GetKeyboardState(nullptr);
        const float pan=camera.zoom*elapsed;
        if(keys[SDL_SCANCODE_A]||keys[SDL_SCANCODE_LEFT])camera.center.x-=pan;
        if(keys[SDL_SCANCODE_D]||keys[SDL_SCANCODE_RIGHT])camera.center.x+=pan;
        if(keys[SDL_SCANCODE_W]||keys[SDL_SCANCODE_UP])camera.center.z-=pan;
        if(keys[SDL_SCANCODE_S]||keys[SDL_SCANCODE_DOWN])camera.center.z+=pan;
        camera.center.x=std::clamp(camera.center.x,0.0f,static_cast<float>(grid.width));
        camera.center.z=std::clamp(camera.center.z,0.0f,static_cast<float>(grid.height));
        anim_time+=elapsed;accumulator+=elapsed;
        while(accumulator>=step){world.step();accumulator-=step;}
        view=camera.matrix(w,h);
        if(!selected.empty()){
            const auto found=std::find_if(world.units().begin(),world.units().end(),[&](const auto& u){return u.id==selected.front();});
            if(found!=world.units().end()){
                const auto& c=found->combat;
                std::string title="RTS | HP "+std::to_string(c.health)+" | Mana "+std::to_string(c.mana)+" | Points "+std::to_string(c.points)+" | ";
                for(std::size_t i=0;i<c.skills.size()&&i<9;++i){
                    title+=std::to_string(i+1)+":"+world.combat_rules().skills[i].id;
                    if(c.skills[i].learned)title+="*";
                    title+=" ";
                }
                SDL_SetWindowTitle(platform.window,title.c_str());
            }
        }
        int pw=1,ph=1;SDL_GetWindowSizeInPixels(platform.window,&pw,&ph);
        glEnable(GL_DEPTH_TEST);
        const auto center=vec3{grid.width*.5f,0,grid.height*.5f};
        const auto light_view=glm::lookAt(center+glm::normalize(vec3{-.65f,.9f,.45f})*32.0f,center,vec3{0,1,0});
        const float shadow_extent=std::max(grid.width,grid.height)*.85f;
        const auto light=glm::ortho(-shadow_extent,shadow_extent,-shadow_extent,shadow_extent,.1f,70.0f)*light_view;
        const auto draw_world=[&]{
            program.object(mat4(1),0,2);terrain.draw();
            for(auto& prop:props){program.object(prop.transform,0,1);prop.mesh->draw();}
            for(const auto& u:world.units()){
                if(!world.alive(u))continue;
                const auto p=position(u,accumulator/step);
                const bool moving=u.previous!=u.cell;
                if(moving)heading[u.id]=std::atan2(float(u.cell.x-u.previous.x),float(u.cell.z-u.previous.z));
                else if(!heading.contains(u.id))heading[u.id]=u.owner==1?pi:0.0f;
                const auto pose=glm::rotate(glm::translate(mat4(1),p),heading[u.id],vec3{0,1,0});
                auto& animated=u.owner==1?(moving?knight_walk:knight_idle):(moving?barbarian_walk:barbarian_idle);
                animated.animated(program,pose,anim_time+u.id*.19f);
            }
        };
        glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,0);
        glBindFramebuffer(GL_FRAMEBUFFER,shadows.fbo);glViewport(0,0,ShadowMap::resolution,ShadowMap::resolution);glClear(GL_DEPTH_BUFFER_BIT);
        program.use(light);program.shadow(light,true);draw_world();
        glBindFramebuffer(GL_FRAMEBUFFER,0);glBindTexture(GL_TEXTURE_2D,shadows.texture);
        glViewport(0,0,pw,ph);glClearColor(.24f,.29f,.31f,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        program.use(view);program.shadow(light,false);program.viewpoint(camera.viewpoint());draw_world();
        Vertices dynamic;
        for(const auto& u:world.units()) {
            if(!world.alive(u))continue;
            const auto p=position(u,accumulator/step);
            if(selection_contains(selected,u.id))ring(dynamic,p+vec3{0,.02f,0},{.4f,1.0f,.3f},.39f,.46f);
            const auto health=static_cast<float>(u.combat.health)/world.combat_rules().health;
            const auto energy=static_cast<float>(u.combat.mana)/std::max(1,world.combat_rules().mana);
            const auto bar=[&](float y,float fraction,vec3 tint){
                const auto a=p+vec3{-.34f,y,0},b=p+vec3{.34f,y+.06f,0};
                quad(dynamic,a,{b.x,a.y,a.z},b,{a.x,b.y,a.z},{.09f,.09f,.09f});
                const float end=a.x+.68f*fraction;
                quad(dynamic,a+vec3{0,0,.002f},{end,a.y,a.z+.002f},{end,b.y,a.z+.002f},vec3{a.x,b.y,a.z+.002f},tint);
            };
            bar(1.48f,health,{.22f,.9f,.3f});bar(1.57f,energy,{.24f,.55f,1.0f});
            if(u.combat.shield>0)ring(dynamic,p+vec3{0,.03f,0},{.4f,.8f,1.0f},.47f,.51f);
            if(u.combat.burn>0)ring(dynamic,p+vec3{0,.04f,0},{1.0f,.45f,.13f},.51f,.56f);
        }
        program.object(mat4(1),0,false);actors.load(dynamic,GL_STREAM_DRAW);actors.draw();
        if(drag){
            Vertices edges;
            const auto p=[&](vec2 v){return vec3{2*v.x/w-1,1-2*v.y/h,0};};
            const vec2 tl{std::min(start.x,mouse.x),std::min(start.y,mouse.y)},br{std::max(start.x,mouse.x),std::max(start.y,mouse.y)};
            const vec3 c{.4f,1,.3f};
            quad(edges,p(tl),p({br.x,tl.y}),p({br.x,tl.y+1}),p({tl.x,tl.y+1}),c);
            quad(edges,p({tl.x,br.y-1}),p({br.x,br.y-1}),p(br),p({tl.x,br.y}),c);
            quad(edges,p(tl),p({tl.x+1,tl.y}),p({tl.x+1,br.y}),p({tl.x,br.y}),c);
            quad(edges,p({br.x-1,tl.y}),p({br.x,tl.y}),p(br),p({br.x-1,br.y}),c);
            glDisable(GL_DEPTH_TEST);program.use(mat4(1));program.object(mat4(1),0,false);overlay.load(edges,GL_STREAM_DRAW);overlay.draw();
        }
        if(smoke && (smoke_cast || frames==120)) {
            const auto enemy=std::find_if(world.units().begin(),world.units().end(),[&](const auto& u){return u.id==smoke_enemy;});
            if(enemy==world.units().end()||enemy->combat.health>=world.combat_rules().health||!world.units().front().combat.skills.front().learned)
                throw std::runtime_error("skill learning/casting through SDL failed");
            if(!selection_contains(selected,smoke_id)||world.units().front().cell!=smoke_destination)
                throw std::runtime_error("input-to-movement smoke test failed");
            glFinish();
            std::array<unsigned char,4> sample{};
            glReadPixels(pw/2,ph/2,1,1,GL_RGBA,GL_UNSIGNED_BYTE,sample.data());
            if(glGetError()!=GL_NO_ERROR || sample[1]<40)throw std::runtime_error("graphics smoke test failed");
            if(!capture.empty()){
                std::vector<unsigned char> pixels(static_cast<std::size_t>(pw)*ph*4);
                glReadPixels(0,0,pw,ph,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
                for(int y=0;y<ph/2;++y) {
                    const auto n=static_cast<std::ptrdiff_t>(pw)*4;
                    std::swap_ranges(pixels.begin()+y*n,pixels.begin()+(y+1)*n,pixels.begin()+(ph-1-y)*n);
                }
                SDL_Surface* surface=SDL_CreateSurfaceFrom(pw,ph,SDL_PIXELFORMAT_RGBA32,pixels.data(),pw*4);
                if(!surface)throw std::runtime_error(SDL_GetError());
                const bool saved=SDL_SaveBMP(surface,capture.string().c_str());SDL_DestroySurface(surface);
                if(!saved)throw std::runtime_error(SDL_GetError());
            }
            std::cout<<"Mouse selection, move, learn and cast passed in "<<frames+1<<" frames; GPU: "<<glGetString(GL_RENDERER)<<"; sample RGB: "<<static_cast<int>(sample[0])<<","<<static_cast<int>(sample[1])<<","<<static_cast<int>(sample[2])<<"\n";
            running=false;
        }
        SDL_GL_SwapWindow(platform.window);
        ++frames;
        if(!smoke) { const auto frame_ns=SDL_GetTicksNS()-now; constexpr Uint64 target=1000000000ull/60; if(frame_ns<target)SDL_DelayNS(target-frame_ns); }
    }
    return 0;
}
}
int main(int argc,char** argv){
    try{
        bool smoke=false;std::filesystem::path root="assets",capture;
        for(int i=1;i<argc;++i){std::string_view arg=argv[i];if(arg=="--smoke")smoke=true;else if(arg=="--assets"&&i+1<argc)root=argv[++i];else if(arg=="--capture"&&i+1<argc)capture=argv[++i];else throw std::runtime_error("unknown argument");}
        return run(root,smoke,capture);
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
