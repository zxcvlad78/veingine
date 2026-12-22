#include "renderer.hpp"
#include <GL/glew.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
namespace rts::client {
namespace {
using glm::vec2; using glm::vec3; using glm::vec4; using glm::mat4;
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
    unsigned frame_a{},frame_b{};bool layout_valid{};
    std::size_t capacity{};
    float duration{1};
    Mesh(){glGenVertexArrays(1,&vao);glGenBuffers(1,&vbo);}
    Mesh(const Mesh&)=delete;Mesh& operator=(const Mesh&)=delete;
    ~Mesh(){glDeleteBuffers(1,&vbo);glDeleteVertexArrays(1,&vao);}
    void layout(unsigned a,unsigned b){
        glBindVertexArray(vao);glBindBuffer(GL_ARRAY_BUFFER,vbo);
        if(layout_valid&&a==frame_a&&b==frame_b)return;
        frame_a=a;frame_b=b;layout_valid=true;
        const auto attr=[&](unsigned location,std::size_t offset){
            glVertexAttribPointer(location,3,GL_FLOAT,GL_FALSE,sizeof(Vertex),reinterpret_cast<void*>(offset));
            glEnableVertexAttribArray(location);
        };
        const auto base=static_cast<std::size_t>(a)*count*sizeof(Vertex),next=static_cast<std::size_t>(b)*count*sizeof(Vertex);
        attr(0,base+offsetof(Vertex,p));attr(1,base+offsetof(Vertex,c));attr(2,base+offsetof(Vertex,n));
        attr(3,next+offsetof(Vertex,p));attr(4,next+offsetof(Vertex,n));
    }
    void load(const Vertices& v,GLenum mode,unsigned nframes=1) {
        frames=nframes;const auto new_count=static_cast<GLsizei>(v.size()/frames);
        if(new_count!=count)layout_valid=false;
        count=new_count;
        const std::size_t size=v.size()*sizeof(Vertex);
        glBindBuffer(GL_ARRAY_BUFFER,vbo);
        if(mode==GL_STATIC_DRAW){glBufferData(GL_ARRAY_BUFFER,static_cast<GLsizeiptr>(size),v.data(),mode);capacity=size;}
        else{
            if(size>capacity){capacity=std::max(size,capacity*2);glBufferData(GL_ARRAY_BUFFER,static_cast<GLsizeiptr>(capacity),nullptr,mode);}
            if(size)glBufferSubData(GL_ARRAY_BUFFER,0,static_cast<GLsizeiptr>(size),v.data());
        }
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
}
struct Renderer::Impl {
    Program program;
    Mesh terrain,actors,overlay;
    ShadowMap shadows;
    std::map<std::string,std::unique_ptr<Mesh>> models;
    struct Prop{Mesh* mesh;mat4 transform;};
    std::vector<Prop> props;
    struct Appearance{Mesh* idle;Mesh* walk;float initial_heading;};
    std::map<std::uint32_t,Appearance> appearances;
    std::map<std::uint32_t,float> heading;
    struct UnitDraw{Mesh* mesh;mat4 transform;float time;};
    std::vector<UnitDraw> unit_draws;
    Vertices dynamic,edges;
    mat4 light{1};
    Impl(const std::filesystem::path& root,const std::string& map,const Grid& grid):program(root){
    Vertices tiles;
    constexpr float spacing=.5f;
    struct Road {vec2 a,b;float width;};
    std::vector<Road> roads;
    std::ifstream path_data(root/"maps"/(map+".paths"));Road road;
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
    const auto mesh=[&](const std::string& name)->Mesh&{
        auto& m=models[name];if(!m){m=std::make_unique<Mesh>();m->file(root/"meshes"/(name+".rtm"));}return *m;
    };
    const auto place=[&](const std::string& name,float x,float z,float scale,float angle){
        const auto model=glm::scale(glm::rotate(glm::translate(mat4(1),ground(x,z)),angle,vec3{0,1,0}),vec3(scale));
        props.push_back({&mesh(name),model});
    };
    std::vector<bool> covered(grid.solid.size());
    std::ifstream art(root/"maps"/(map+".art"));std::string name;int x,z,w0,h0;float scale;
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
    std::ifstream appearance(root/"maps"/(map+".units"));
    std::uint32_t owner;std::string idle,walk;float degrees;
    while(appearance>>owner>>idle>>walk>>degrees){
        if(!std::isfinite(degrees)||appearances.contains(owner))throw std::runtime_error("invalid unit appearance");
        appearances.emplace(owner,Appearance{&mesh(idle),&mesh(walk),glm::radians(degrees)});
    }
    if(!appearance.eof()||appearances.empty())throw std::runtime_error("missing or invalid unit appearances");
    const auto center=vec3{grid.width*.5f,0,grid.height*.5f};
    const auto light_view=glm::lookAt(center+glm::normalize(vec3{-.65f,.9f,.45f})*32.0f,center,vec3{0,1,0});
    const float extent=std::max(grid.width,grid.height)*.85f;
    light=glm::ortho(-extent,extent,-extent,extent,.1f,70.0f)*light_view;

    }
    void draw(const Simulation& world,const Camera& camera,Viewport viewport,std::span<const std::uint32_t> selected,SelectionBox box,float alpha,float time){
        const auto [w,h,pw,ph]=viewport;
        const auto view=camera.matrix(w,h);
        const auto [drag,start,mouse]=box;
        glEnable(GL_DEPTH_TEST);
        unit_draws.clear();
        for(const auto& u:world.units()){
            if(!world.alive(u))continue;
            const auto found=appearances.find(u.owner);
            if(found==appearances.end())throw std::runtime_error("missing appearance for owner");
            const auto& appearance=found->second;
            const auto p=position(u,alpha);
            const bool moving=u.previous!=u.cell;
            if(moving)heading[u.id]=std::atan2(float(u.cell.x-u.previous.x),float(u.cell.z-u.previous.z));
            else heading.try_emplace(u.id,appearance.initial_heading);
            const auto pose=glm::rotate(glm::translate(mat4(1),p),heading.at(u.id),vec3{0,1,0});
            unit_draws.push_back({moving?appearance.walk:appearance.idle,pose,time+u.id*.19f});
        }
        const auto draw_world=[&]{
            program.object(mat4(1),0,2);terrain.draw();
            for(auto& prop:props){program.object(prop.transform,0,1);prop.mesh->draw();}
            for(auto& item:unit_draws)item.mesh->animated(program,item.transform,item.time);
        };
        glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,0);
        glBindFramebuffer(GL_FRAMEBUFFER,shadows.fbo);glViewport(0,0,ShadowMap::resolution,ShadowMap::resolution);glClear(GL_DEPTH_BUFFER_BIT);
        program.use(light);program.shadow(light,true);draw_world();
        glBindFramebuffer(GL_FRAMEBUFFER,0);glBindTexture(GL_TEXTURE_2D,shadows.texture);
        glViewport(0,0,pw,ph);glClearColor(.24f,.29f,.31f,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        program.use(view);program.shadow(light,false);program.viewpoint(camera.viewpoint());draw_world();
        dynamic.clear();
        for(const auto& u:world.units()) {
            if(!world.alive(u))continue;
            const auto p=position(u,alpha);
            if(std::find(selected.begin(),selected.end(),u.id)!=selected.end())ring(dynamic,p+vec3{0,.02f,0},{.4f,1.0f,.3f},.39f,.46f);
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
            edges.clear();
            const auto p=[&](vec2 v){return vec3{2*v.x/w-1,1-2*v.y/h,0};};
            const vec2 tl{std::min(start.x,mouse.x),std::min(start.y,mouse.y)},br{std::max(start.x,mouse.x),std::max(start.y,mouse.y)};
            const vec3 c{.4f,1,.3f};
            quad(edges,p(tl),p({br.x,tl.y}),p({br.x,tl.y+1}),p({tl.x,tl.y+1}),c);
            quad(edges,p({tl.x,br.y-1}),p({br.x,br.y-1}),p(br),p({tl.x,br.y}),c);
            quad(edges,p(tl),p({tl.x+1,tl.y}),p({tl.x+1,br.y}),p({tl.x,br.y}),c);
            quad(edges,p({br.x-1,tl.y}),p({br.x,tl.y}),p(br),p({br.x-1,br.y}),c);
            glDisable(GL_DEPTH_TEST);program.use(mat4(1));program.object(mat4(1),0,false);overlay.load(edges,GL_STREAM_DRAW);overlay.draw();
        }

    }
};
Renderer::Renderer(const std::filesystem::path& assets,const std::string& map,const Grid& grid):impl_(std::make_unique<Impl>(assets,map,grid)){}
Renderer::~Renderer()=default;
void Renderer::draw(const Simulation& world,const Camera& camera,Viewport vp,std::span<const std::uint32_t> selection,SelectionBox box,float alpha,float time){
    impl_->draw(world,camera,vp,selection,box,alpha,time);
}
std::array<unsigned char,4> Renderer::sample(int x,int y)const{
    std::array<unsigned char,4> result{};glReadPixels(x,y,1,1,GL_RGBA,GL_UNSIGNED_BYTE,result.data());
    if(glGetError()!=GL_NO_ERROR)throw std::runtime_error("graphics readback failed");
    return result;
}
std::vector<unsigned char> Renderer::capture(int width,int height)const{
    std::vector<unsigned char> pixels(static_cast<std::size_t>(width)*height*4);
    glReadPixels(0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
    if(glGetError()!=GL_NO_ERROR)throw std::runtime_error("graphics capture failed");
    const auto row=static_cast<std::ptrdiff_t>(width)*4;
    for(int y=0;y<height/2;++y)std::swap_ranges(pixels.begin()+y*row,pixels.begin()+(y+1)*row,pixels.begin()+(height-1-y)*row);
    return pixels;
}
std::string Renderer::gpu()const{return reinterpret_cast<const char*>(glGetString(GL_RENDERER));}
void Renderer::finish()const{glFinish();}
}
