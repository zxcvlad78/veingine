#include "simulation.hpp"
#include "mods.hpp"
#include "platform.hpp"
#include "renderer.hpp"
#include "view.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>
namespace {
using namespace rts::client;
using glm::vec2;using glm::vec3;using rts::Cell;
bool selection_contains(const std::vector<std::uint32_t>& ids,std::uint32_t id) {
    return std::find(ids.begin(),ids.end(),id)!=ids.end();
}
int run(const std::filesystem::path& root,bool smoke,const std::filesystem::path& capture,int benchmark,const std::vector<std::filesystem::path>& scripts) {
    std::ifstream input(root/"maps/diagnostic.rts");
    if(!input) throw std::runtime_error("cannot open diagnostic map");
    std::ifstream rules_input(root/"rules/combat.rts");
    if(!rules_input)throw std::runtime_error("cannot open combat rules");
    auto scenario=rts::read_scenario(input);auto rules=rts::read_combat_rules(rules_input);
    rts::LuaMods mods;
    for(const auto& script:scripts)mods.load(script,scenario,rules);
    rts::Simulation world(std::move(scenario),std::move(rules));
    Platform platform(smoke||benchmark>0);
    Renderer renderer(root,"diagnostic",world.grid());
    const auto& grid=world.grid();
    float anim_time=0;
    Camera camera{{grid.width*.5f,0,grid.height*.5f},grid.height*.5f+.8f};
    std::vector<std::uint32_t> selected;
    std::string last_title;
    bool running=true,drag=false; vec2 start{},mouse{};
    SDL_GetMouseState(&mouse.x,&mouse.y);
    float accumulator=0;const float step=world.tick_ms()/1000.0f;
    Uint64 last=SDL_GetTicksNS();
    int frames=0,w=1,h=1;
    std::vector<double> timings;timings.reserve(static_cast<std::size_t>(benchmark));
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
        const float elapsed=smoke?step:benchmark>0?1.0f/60.0f:std::min(.2f,static_cast<float>(now-last)*1e-9f);last=now;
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
        while(accumulator>=step){mods.before_tick(world);world.step();accumulator-=step;}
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
                if(title!=last_title){SDL_SetWindowTitle(platform.window,title.c_str());last_title=std::move(title);}
            }
        }
        int pw=1,ph=1;SDL_GetWindowSizeInPixels(platform.window,&pw,&ph);
        const auto render_start=SDL_GetTicksNS();
        renderer.draw(world,camera,{w,h,pw,ph},selected,{drag,start,mouse},accumulator/step,anim_time);
        if(benchmark>0){
            renderer.finish();
            if(frames>=20)timings.push_back(static_cast<double>(SDL_GetTicksNS()-render_start)/1e6);
            if(static_cast<int>(timings.size())==benchmark){
                std::sort(timings.begin(),timings.end());
                std::cout<<"Render submit + GPU completion, "<<pw<<"x"<<ph<<", "<<world.units().size()<<" units, "<<timings.size()<<" frames: median "<<timings[timings.size()/2]<<" ms, p95 "<<timings[(timings.size()-1)*95/100]<<" ms; "<<renderer.gpu()<<"\n";
                running=false;
            }
        }
        if(smoke && (smoke_cast || frames==120)) {
            const auto enemy=std::find_if(world.units().begin(),world.units().end(),[&](const auto& u){return u.id==smoke_enemy;});
            if(enemy==world.units().end()||enemy->combat.health>=world.combat_rules().health||!world.units().front().combat.skills.front().learned)
                throw std::runtime_error("skill learning/casting through SDL failed");
            if(!selection_contains(selected,smoke_id)||world.units().front().cell!=smoke_destination)
                throw std::runtime_error("input-to-movement smoke test failed");
            renderer.finish();
            const auto sample=renderer.sample(pw/2,ph/2);
            if(sample[1]<40)throw std::runtime_error("graphics smoke test failed");
            if(!capture.empty()){auto pixels=renderer.capture(pw,ph);save_bmp(capture,pixels,pw,ph);}
            std::cout<<"Mouse selection, move, learn and cast passed in "<<frames+1<<" frames; GPU: "<<renderer.gpu()<<"; sample RGB: "<<static_cast<int>(sample[0])<<","<<static_cast<int>(sample[1])<<","<<static_cast<int>(sample[2])<<"\n";
            running=false;
        }
        SDL_GL_SwapWindow(platform.window);
        ++frames;
        if(!smoke&&benchmark==0) { const auto frame_ns=SDL_GetTicksNS()-now; constexpr Uint64 target=1000000000ull/60; if(frame_ns<target)SDL_DelayNS(target-frame_ns); }
    }
    return 0;
}
}
int main(int argc,char** argv){
    try{
        bool smoke=false;int benchmark=0;std::vector<std::filesystem::path> scripts;std::filesystem::path root="assets",capture;
        for(int i=1;i<argc;++i){std::string_view arg=argv[i];if(arg=="--smoke")smoke=true;else if(arg=="--assets"&&i+1<argc)root=argv[++i];else if(arg=="--capture"&&i+1<argc)capture=argv[++i];else if(arg=="--mod"&&i+1<argc)scripts.emplace_back(argv[++i]);else if(arg=="--benchmark"&&i+1<argc){benchmark=std::stoi(argv[++i]);if(benchmark<1||benchmark>2000)throw std::runtime_error("benchmark frame count out of range");}else throw std::runtime_error("unknown argument");}
        if(smoke&&benchmark)throw std::runtime_error("choose smoke or benchmark");
        return run(root,smoke,capture,benchmark,scripts);
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
