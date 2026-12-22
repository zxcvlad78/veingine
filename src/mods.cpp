#include "mods.hpp"
extern "C" {
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
#include <luajit.h>
}
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace rts {
namespace {
constexpr std::size_t memory_limit=16*1024*1024;
constexpr std::size_t source_limit=1024*1024;
constexpr int instruction_limit=200000;
constexpr int hook_interval=1000;
constexpr std::size_t command_limit=4096;

enum class Op{move,learn,cast};
struct Command{Op op;std::uint32_t owner,unit;std::size_t skill;Cell target;};

std::string string_at(lua_State* l,int index){
    if(lua_type(l,index)!=LUA_TSTRING)throw std::runtime_error("expected string");
    std::size_t size=0;const char* value=lua_tolstring(l,index,&size);
    if(size>256||std::string_view(value,size).find('\0')!=std::string_view::npos)throw std::runtime_error("invalid string");
    return std::string(value,size);
}
int integer_at(lua_State* l,int index,int min,int max){
    if(lua_type(l,index)!=LUA_TNUMBER)throw std::runtime_error("expected integer");
    const double n=lua_tonumber(l,index);
    if(!std::isfinite(n)||n<min||n>max||n!=std::floor(n))throw std::runtime_error("integer out of bounds");
    return static_cast<int>(n);
}
int absolute(lua_State* l,int index){return index>0||index<=LUA_REGISTRYINDEX?index:lua_gettop(l)+index+1;}
void field(lua_State* l,int table,const char* key){
    table=absolute(l,table);if(lua_type(l,table)!=LUA_TTABLE)throw std::runtime_error("expected table");
    lua_pushstring(l,key);lua_rawget(l,table);
}
int int_field(lua_State* l,int i,const char* key,int min,int max){
    field(l,i,key);auto value=integer_at(l,-1,min,max);lua_pop(l,1);return value;
}
std::string str_field(lua_State* l,int i,const char* key){
    field(l,i,key);auto value=string_at(l,-1);lua_pop(l,1);return value;
}
std::size_t skill_id(const CombatRules& rules,std::string_view name){
    auto it=std::find_if(rules.skills.begin(),rules.skills.end(),[&](const Skill& s){return s.id==name;});
    if(it==rules.skills.end())throw std::runtime_error("unknown skill: "+std::string(name));
    return static_cast<std::size_t>(it-rules.skills.begin());
}
void write_int(lua_State* l,const char* key,lua_Integer n){lua_pushinteger(l,n);lua_setfield(l,-2,key);}
struct VM{
    lua_State* state{};
    std::size_t used{};
    int budget{};
    Scenario* scenario{};
    CombatRules* rules{};
    const Simulation* world{};
    std::vector<int> callbacks;
    std::vector<Command> commands;
    std::string name;
    static void* allocate(void* u,void* ptr,std::size_t old,std::size_t size){
        auto& self=*static_cast<VM*>(u);if(!ptr)old=0;
        if(!size){std::free(ptr);self.used-=std::min(self.used,old);return nullptr;}
        if(size>old&&size-old>memory_limit-self.used)return nullptr;
        auto* next=std::realloc(ptr,size);if(next)self.used=self.used-std::min(self.used,old)+size;
        return next;
    }
    static void hook(lua_State* l,lua_Debug*){
        void* opaque=nullptr;lua_getallocf(l,&opaque);auto& self=*static_cast<VM*>(opaque);
        self.budget-=hook_interval;if(self.budget<=0)luaL_error(l,"instruction budget exceeded");
    }
    static VM& get(lua_State* l){return *static_cast<VM*>(lua_touserdata(l,lua_upvalueindex(1)));}
    template<int(*Function)(VM&,lua_State*)>static int dispatch(lua_State* l){
        try{return Function(get(l),l);}
        catch(const std::exception& e){lua_pushstring(l,e.what());}
        return lua_error(l);
    }
    void add(const char* key,lua_CFunction fn){lua_pushlightuserdata(state,this);lua_pushcclosure(state,fn,1);lua_setfield(state,-2,key);}
    void unset(const char* key){lua_pushnil(state);lua_setglobal(state,key);}
    void library(const char* name,lua_CFunction open){
        lua_pushcfunction(state,open);lua_pushstring(state,name);lua_call(state,1,0);
    }
    explicit VM(std::string_view label):name(label){
        state=lua_newstate(allocate,this);
        if(!state)throw std::runtime_error("cannot allocate LuaJIT VM");
        // Count hooks cover the interpreter; untrusted scripts must not enable the JIT or FFI.
        luaJIT_setmode(state,0,LUAJIT_MODE_ENGINE|LUAJIT_MODE_OFF);
        library("",luaopen_base);library(LUA_TABLIBNAME,luaopen_table);library(LUA_STRLIBNAME,luaopen_string);library(LUA_MATHLIBNAME,luaopen_math);
        for(const char* key:{"dofile","loadfile","loadstring","load","require","module","collectgarbage","gcinfo","getfenv","setfenv","getmetatable","setmetatable","newproxy","pcall","xpcall","coroutine","debug","os","io","package","ffi","jit","print","pairs","next"})unset(key);
        lua_getglobal(state,"math");lua_pushnil(state);lua_setfield(state,-2,"random");lua_pushnil(state);lua_setfield(state,-2,"randomseed");lua_pop(state,1);
        lua_getglobal(state,"string");lua_pushnil(state);lua_setfield(state,-2,"dump");lua_pop(state,1);
        lua_newtable(state);
        write_int(state,"api_version",1);
        add("skill",dispatch<register_lua_skill>);add("override_skill",dispatch<override_lua_skill>);add("rules",dispatch<configure_rules>);add("spawn",dispatch<spawn>);add("tile",dispatch<tile>);
        add("on_tick",dispatch<on_tick>);add("units",dispatch<units>);add("move",dispatch<move>);add("learn",dispatch<learn>);add("cast",dispatch<cast>);
        lua_setglobal(state,"rts");
    }
    ~VM(){if(state)lua_close(state);}
    VM(const VM&)=delete;VM& operator=(const VM&)=delete;
    void call(int args){
        budget=instruction_limit;lua_sethook(state,hook,LUA_MASKCOUNT,hook_interval);
        const int result=lua_pcall(state,args,0,0);
        lua_sethook(state,nullptr,0,0);
        if(result){const char* message=lua_tostring(state,-1);std::string error=message?message:"Lua error";lua_pop(state,1);throw std::runtime_error(name+": "+error);}
    }
    void load(std::string_view text,Scenario& s,CombatRules& r){
        if(text.size()>source_limit)throw std::runtime_error("Lua source exceeds limit");
        if(luaL_loadbufferx(state,text.data(),text.size(),name.c_str(),"t")){
            const char* message=lua_tostring(state,-1);throw std::runtime_error(message?message:"Lua compilation failed");
        }
        scenario=&s;rules=&r;call(0);scenario=nullptr;rules=nullptr;
    }
    static Skill parse_lua_skill(VM& self,lua_State* l){
        if(!self.rules)throw std::runtime_error("skill registration only during load");
        auto& rules=*self.rules;Skill s;
        s.id=str_field(l,1,"id");s.points=int_field(l,1,"points",1,1000);s.mana=int_field(l,1,"mana",0,rules.mana);
        s.cooldown=int_field(l,1,"cooldown",1,1000000);s.range=int_field(l,1,"range",0,4096);s.radius=int_field(l,1,"radius",0,4096);
        s.target=target_from_name(str_field(l,1,"target"));
        field(l,1,"requires");
        if(lua_type(l,-1)!=LUA_TTABLE)throw std::runtime_error("requires must be an array");
        auto count=lua_objlen(l,-1);if(count>256)throw std::runtime_error("too many prerequisites");
        for(std::size_t i=1;i<=count;++i){lua_rawgeti(l,-1,static_cast<int>(i));s.prerequisites.push_back(skill_id(rules,string_at(l,-1)));lua_pop(l,1);}
        lua_pop(l,1);
        field(l,1,"effects");if(lua_type(l,-1)!=LUA_TTABLE)throw std::runtime_error("effects must be an array");
        count=lua_objlen(l,-1);if(!count||count>64)throw std::runtime_error("invalid effect count");
        for(std::size_t i=1;i<=count;++i){
            lua_rawgeti(l,-1,static_cast<int>(i));const auto kind=effect_from_name(str_field(l,-1,"kind"));
            const auto amount=int_field(l,-1,"amount",0,1000000);const auto duration=int_field(l,-1,"duration",0,1000000);
            const auto condition=condition_from_name(str_field(l,-1,"condition"));
            s.effects.push_back({kind,amount,duration,condition});lua_pop(l,1);
        }
        lua_pop(l,1);return s;
    }
    static int register_lua_skill(VM& self,lua_State* l){auto s=parse_lua_skill(self,l);register_skill(*self.rules,std::move(s));return 0;}
    static int override_lua_skill(VM& self,lua_State* l){auto s=parse_lua_skill(self,l);replace_skill(*self.rules,std::move(s));return 0;}
    static int configure_rules(VM& self,lua_State* l){
        if(!self.rules)throw std::runtime_error("rules only during load");
        auto& r=*self.rules;
        r.health=int_field(l,1,"health",1,1000000);
        r.mana=int_field(l,1,"mana",0,1000000);
        r.points=int_field(l,1,"points",0,1000);
        r.armor=int_field(l,1,"armor",0,1000000);
        r.active_slots=int_field(l,1,"active_slots",1,64);
        r.regen=int_field(l,1,"regen",0,1000000);
        for(const auto& skill:r.skills)if(skill.mana>r.mana)throw std::runtime_error("mana below existing skill cost");
        return 0;
    }
    static int spawn(VM& self,lua_State* l){
        if(!self.scenario)throw std::runtime_error("spawn only during load");
        auto& s=*self.scenario;const auto owner=static_cast<std::uint32_t>(int_field(l,1,"owner",1,std::numeric_limits<int>::max()));
        const Cell c{int_field(l,1,"x",0,s.grid.width-1),int_field(l,1,"z",0,s.grid.height-1)};
        if(s.units.size()>=65536||!s.grid.passable(c)||std::any_of(s.units.begin(),s.units.end(),[&](const Unit& u){return u.cell==c;}))
            throw std::runtime_error("invalid spawn");
        const auto id=static_cast<std::uint32_t>(s.units.size()+1);
        s.units.push_back({id,owner,c,c,c,{},{},0,0});lua_pushinteger(l,id);return 1;
    }
    static int tile(VM& self,lua_State* l){
        if(!self.scenario)throw std::runtime_error("tile only during load");
        auto& s=*self.scenario;Cell c{integer_at(l,1,0,s.grid.width-1),integer_at(l,2,0,s.grid.height-1)};
        if(lua_type(l,3)!=LUA_TBOOLEAN)throw std::runtime_error("expected walkable boolean");
        const bool walkable=lua_toboolean(l,3);
        if(!walkable&&std::any_of(s.units.begin(),s.units.end(),[&](const Unit& u){return u.cell==c;}))throw std::runtime_error("tile occupied");
        s.grid.solid[s.grid.index(c)]=!walkable;return 0;
    }
    static int on_tick(VM& self,lua_State* l){
        if(!self.scenario||lua_type(l,1)!=LUA_TFUNCTION||self.callbacks.size()>=16)throw std::runtime_error("invalid tick callback");
        lua_pushvalue(l,1);self.callbacks.push_back(luaL_ref(l,LUA_REGISTRYINDEX));return 0;
    }
    static int units(VM& self,lua_State* l){
        if(!self.world)throw std::runtime_error("units only during tick");
        const auto& units=self.world->units();lua_createtable(l,static_cast<int>(units.size()),0);
        int i=0;
        for(const auto& u:units){
            lua_createtable(l,0,8);write_int(l,"id",u.id);write_int(l,"owner",u.owner);write_int(l,"x",u.cell.x);write_int(l,"z",u.cell.z);
            write_int(l,"health",u.combat.health);write_int(l,"mana",u.combat.mana);write_int(l,"points",u.combat.points);
            lua_pushboolean(l,self.world->alive(u));lua_setfield(l,-2,"alive");lua_rawseti(l,-2,++i);
        }
        return 1;
    }
    Command order(lua_State* l,Op op){
        if(!world||commands.size()>=command_limit)throw std::runtime_error("command unavailable or limit exceeded");
        Command c{op,static_cast<std::uint32_t>(integer_at(l,1,1,std::numeric_limits<int>::max())),
                  static_cast<std::uint32_t>(integer_at(l,2,1,std::numeric_limits<int>::max())),0,{}};
        if(op!=Op::move)c.skill=skill_id(world->combat_rules(),string_at(l,3));
        if(op!=Op::learn){int arg=op==Op::move?3:4;c.target={integer_at(l,arg,0,world->grid().width-1),integer_at(l,arg+1,0,world->grid().height-1)};}
        return c;
    }
    static int move(VM& self,lua_State* l){self.commands.push_back(self.order(l,Op::move));return 0;}
    static int learn(VM& self,lua_State* l){self.commands.push_back(self.order(l,Op::learn));return 0;}
    static int cast(VM& self,lua_State* l){self.commands.push_back(self.order(l,Op::cast));return 0;}
    void tick(const Simulation& w){
        world=&w;commands.clear();
        try{for(auto ref:callbacks){lua_rawgeti(state,LUA_REGISTRYINDEX,ref);lua_pushnumber(state,static_cast<lua_Number>(w.tick()));call(1);}}
        catch(...){world=nullptr;commands.clear();throw;}
        world=nullptr;
    }
};
}
struct LuaMods::Impl{std::vector<std::unique_ptr<VM>> scripts;};
LuaMods::LuaMods():impl_(std::make_unique<Impl>()){}
LuaMods::~LuaMods()=default;
void LuaMods::load(const std::filesystem::path& path,Scenario& s,CombatRules& rules){
    std::ifstream input(path,std::ios::binary|std::ios::ate);
    if(!input||input.tellg()<0||input.tellg()>static_cast<std::streamoff>(source_limit))throw std::runtime_error("invalid mod file");
    std::string text(static_cast<std::size_t>(input.tellg()),'\0');input.seekg(0);input.read(text.data(),static_cast<std::streamsize>(text.size()));
    if(!input)throw std::runtime_error("cannot read mod");
    load_source(path.filename().string(),text,s,rules);
}
void LuaMods::load_source(std::string_view name,std::string_view text,Scenario& s,CombatRules& rules){
    if(impl_->scripts.size()>=64)throw std::runtime_error("mod count exceeded");
    auto draft_s=s;auto draft_rules=rules;
    auto vm=std::make_unique<VM>(name);vm->load(text,draft_s,draft_rules);
    impl_->scripts.push_back(std::move(vm));
    s=std::move(draft_s);rules=std::move(draft_rules);
}
void LuaMods::before_tick(Simulation& world){
    for(auto& vm:impl_->scripts)vm->tick(world);
    for(auto& vm:impl_->scripts)for(const auto& c:vm->commands){
        switch(c.op){
        case Op::move:world.move(c.owner,std::span(&c.unit,1),c.target);break;
        case Op::learn:world.learn(c.owner,c.unit,c.skill);break;
        case Op::cast:world.cast(c.owner,c.unit,c.skill,c.target);break;
        }
    }
}
}
