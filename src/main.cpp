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
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {
using glm::vec2; using glm::vec3; using glm::vec4; using glm::mat4;
using rts::Cell;
constexpr float pi=3.14159265358979323846f;
struct Vertex {vec3 p; vec3 c;};
using Vertices=std::vector<Vertex>;
void tri(Vertices& v,vec3 a,vec3 b,vec3 c,vec3 color) {v.push_back({a,color});v.push_back({b,color});v.push_back({c,color});}
void quad(Vertices& v,vec3 a,vec3 b,vec3 c,vec3 d,vec3 color) {tri(v,a,b,c,color);tri(v,a,c,d,color);}
void box(Vertices& v,vec3 a,vec3 b,vec3 color) {
    const vec3 p{b.x,a.y,a.z},q{b.x,a.y,b.z},r{a.x,a.y,b.z};
    const vec3 A{a.x,b.y,a.z},P{b.x,b.y,a.z},Q=b,R{a.x,b.y,b.z};
    quad(v,A,R,Q,P,color*1.05f);
    quad(v,a,A,P,p,color*.7f);quad(v,p,P,Q,q,color*.81f);
    quad(v,q,Q,R,r,color*.9f);quad(v,r,R,A,a,color*.65f);
}
void ring(Vertices& v,vec3 pos,vec3 tint,float inner,float outer) {
    constexpr int segments=32;
    for(int i=0;i<segments;++i) {
        const float a=2*pi*static_cast<float>(i)/segments,b=2*pi*static_cast<float>(i+1)/segments;
        vec3 u{std::cos(a),0,std::sin(a)},w{std::cos(b),0,std::sin(b)};
        quad(v,pos+u*inner,pos+u*outer,pos+w*outer,pos+w*inner,tint);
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
    GLint projection{};
    explicit Program(const std::filesystem::path& root) {
        auto vs=compile(GL_VERTEX_SHADER,read(root/"shaders/debug.vert"));
        auto fs=compile(GL_FRAGMENT_SHADER,read(root/"shaders/debug.frag"));
        id=glCreateProgram();glAttachShader(id,vs);glAttachShader(id,fs);glLinkProgram(id);
        glDeleteShader(vs);glDeleteShader(fs);
        GLint ok=0;glGetProgramiv(id,GL_LINK_STATUS,&ok);
        if(!ok){char log[2048]{};glGetProgramInfoLog(id,sizeof(log),nullptr,log);glDeleteProgram(id);throw std::runtime_error(log);}
        projection=glGetUniformLocation(id,"view_projection");
    }
    ~Program(){glDeleteProgram(id);}
    void use(const mat4& matrix) const {glUseProgram(id);glUniformMatrix4fv(projection,1,GL_FALSE,glm::value_ptr(matrix));}
};
struct Mesh {
    GLuint vao{},vbo{};
    GLsizei count{};
    Mesh(){
        glGenVertexArrays(1,&vao);glGenBuffers(1,&vbo);glBindVertexArray(vao);glBindBuffer(GL_ARRAY_BUFFER,vbo);
        glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,sizeof(Vertex),reinterpret_cast<void*>(offsetof(Vertex,p)));glEnableVertexAttribArray(0);
        glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,sizeof(Vertex),reinterpret_cast<void*>(offsetof(Vertex,c)));glEnableVertexAttribArray(1);
    }
    ~Mesh(){glDeleteBuffers(1,&vbo);glDeleteVertexArrays(1,&vao);}
    void load(const Vertices& v,GLenum mode) {
        glBindBuffer(GL_ARRAY_BUFFER,vbo);glBufferData(GL_ARRAY_BUFFER,static_cast<GLsizeiptr>(v.size()*sizeof(Vertex)),v.data(),mode);count=static_cast<GLsizei>(v.size());
    }
    void draw(){glBindVertexArray(vao);glDrawArrays(GL_TRIANGLES,0,count);}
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
    mat4 matrix(int w,int h) const {
        const float aspect=static_cast<float>(w)/static_cast<float>(h);
        return glm::ortho(-zoom*aspect,zoom*aspect,-zoom,zoom,0.1f,100.0f) *
            glm::lookAt(center+vec3{0,26,23},center,vec3{0,1,0});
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
    const auto d=b-a;const vec3 p=vec3(a+d*(-a.y/d.y));
    return {static_cast<int>(std::floor(p.x)),static_cast<int>(std::floor(p.z))};
}
vec3 position(const rts::Unit& u,float alpha) {
    return glm::mix(vec3{u.previous.x+.5f,0,u.previous.z+.5f},vec3{u.cell.x+.5f,0,u.cell.z+.5f},alpha);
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
    Mesh terrain,actors,overlay;
    Vertices tiles;
    auto& grid=world.grid();
    for(int z=0;z<grid.height;++z) for(int x=0;x<grid.width;++x) {
        vec3 a{static_cast<float>(x),0,static_cast<float>(z)};
        const auto color=vec3{.21f,.31f,.20f}*((x+z)%2==0?1.06f:1.0f);
        quad(tiles,a,a+vec3{0,0,1},a+vec3{1,0,1},a+vec3{1,0,0},color);
        if(!grid.passable({x,z})) box(tiles,a+vec3{.03f,0,.03f},a+vec3{.97f,1.2f,.97f},{.43f,.43f,.39f});
    }
    terrain.load(tiles,GL_STATIC_DRAW);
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
            const auto click=project(position(world.units().front(),0)+vec3{0,.4f,0},view,w,h);
            const auto target=project(vec3{smoke_destination.x+.5f,0,smoke_destination.z+.5f},view,w,h);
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
            const auto target=project(vec3{enemy->cell.x+.5f,0,enemy->cell.z+.5f},view,w,h);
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
                    const vec2 p=project(position(u,accumulator/step)+vec3{0,.4f,0},view,w,h);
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
        accumulator+=elapsed;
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
        glViewport(0,0,pw,ph);glEnable(GL_DEPTH_TEST);glClearColor(.08f,.1f,.12f,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        program.use(view);terrain.draw();
        Vertices dynamic;
        for(const auto& u:world.units()) {
            if(!world.alive(u))continue;
            const auto p=position(u,accumulator/step);
            if(selection_contains(selected,u.id))ring(dynamic,p+vec3{0,.02f,0},{.4f,1.0f,.3f},.39f,.46f);
            const vec3 color=u.owner==1?vec3{.22f,.62f,.9f}:vec3{.85f,.25f,.2f};
            box(dynamic,p+vec3{-.25f,0,-.25f},p+vec3{.25f,.65f,.25f},color);
            const auto health=static_cast<float>(u.combat.health)/world.combat_rules().health;
            const auto energy=static_cast<float>(u.combat.mana)/std::max(1,world.combat_rules().mana);
            const auto bar=[&](float y,float fraction,vec3 tint){
                const auto a=p+vec3{-.34f,y,0},b=p+vec3{.34f,y+.06f,0};
                quad(dynamic,a,{b.x,a.y,a.z},b,{a.x,b.y,a.z},{.09f,.09f,.09f});
                const float end=a.x+.68f*fraction;
                quad(dynamic,a+vec3{0,0,.002f},{end,a.y,a.z+.002f},{end,b.y,a.z+.002f},vec3{a.x,b.y,a.z+.002f},tint);
            };
            bar(.78f,health,{.22f,.9f,.3f});bar(.87f,energy,{.24f,.55f,1.0f});
            if(u.combat.shield>0)ring(dynamic,p+vec3{0,.03f,0},{.4f,.8f,1.0f},.47f,.51f);
            if(u.combat.burn>0)ring(dynamic,p+vec3{0,.04f,0},{1.0f,.45f,.13f},.51f,.56f);
        }
        actors.load(dynamic,GL_STREAM_DRAW);actors.draw();
        if(drag){
            Vertices edges;
            const auto p=[&](vec2 v){return vec3{2*v.x/w-1,1-2*v.y/h,0};};
            const vec2 tl{std::min(start.x,mouse.x),std::min(start.y,mouse.y)},br{std::max(start.x,mouse.x),std::max(start.y,mouse.y)};
            const vec3 c{.4f,1,.3f};
            quad(edges,p(tl),p({br.x,tl.y}),p({br.x,tl.y+1}),p({tl.x,tl.y+1}),c);
            quad(edges,p({tl.x,br.y-1}),p({br.x,br.y-1}),p(br),p({tl.x,br.y}),c);
            quad(edges,p(tl),p({tl.x+1,tl.y}),p({tl.x+1,br.y}),p({tl.x,br.y}),c);
            quad(edges,p({br.x-1,tl.y}),p({br.x,tl.y}),p(br),p({br.x-1,br.y}),c);
            glDisable(GL_DEPTH_TEST);program.use(mat4(1));overlay.load(edges,GL_STREAM_DRAW);overlay.draw();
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
