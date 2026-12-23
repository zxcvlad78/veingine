#include "presentation/surface/water.hpp"
#include "content/content.hpp"
#include "asset_wait.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/assets/binary.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
namespace v=veingine::examples::veinbash;
namespace a=veingine::assets;
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Water surface: %s\n",label);exit(1);}}
int main(int argc,char **argv){
    check(argc==2,"shipped scenario asset root");
    const uint16_t cost[]{1};
    const float h[]{-1,1,-1,1};
    v::TerrainDefinition def{1,1,2,cost,h,2};
    const v::WaterSurfaceStyle style{1,{1,1,1},{.2f,.4f,.8f}};
    uint8_t *bytes{};size_t size{};
    check(v::water_surface_mesh(def,style,4096,&bytes,&size)&&!bytes&&!size,"legacy dry map");
    def.water_enabled=true;def.water_level=0;
    check(v::water_surface_mesh(def,style,4096,&bytes,&size)&&bytes&&size>16,"clipped native mesh");
    const auto count=a::read_u32_le(bytes);
    check(count==9&&a::read_u32_le(bytes+12)==1&&size==16+44*count,"three nondegenerate textured triangles");
    double total_area=0;
    for(uint32_t i=0;i<count;i+=3){
        const auto *p=bytes+16+44*i;
        const double ax=a::read_f32_le(p),az=a::read_f32_le(p+8),
            bx=a::read_f32_le(p+44),bz=a::read_f32_le(p+52),
            cx=a::read_f32_le(p+88),cz=a::read_f32_le(p+96);
        const double area=((bz-az)*(cx-ax)-(bx-ax)*(cz-az))*.5;
        check(area>0,"upward winding");total_area+=area;
        for(unsigned j=0;j<3;++j){
            const auto *q=p+44*j;
            const float x=a::read_f32_le(q),y=a::read_f32_le(q+4),z=a::read_f32_le(q+8);
            check(x>=-1&&x<=0&&z>=-1&&z<=1&&y==0,"exact wet half and plane");
            check(a::read_f32_le(q+28)==1,"up normal");
            check(fabs(a::read_f32_le(q+12)-(.2f+.8f*(x+1)))<1e-6,"depth tint reaches shoreline");
            check(a::read_f32_le(q+36)>=0&&a::read_f32_le(q+36)<=1&&a::read_f32_le(q+40)>=0&&a::read_f32_le(q+40)<=1,"bounded UV");
        }
    }
    check(fabs(total_area-2)<1e-6,"exact inundated area");
    free(bytes);bytes=nullptr;size=0;
    check(!v::water_surface_mesh(def,style,64,&bytes,&size)&&!bytes&&!size,"mesh budget rejection");
    const float wet[]{-.5f,5,0},dry[]{.5f,5,0},down[]{0,-1,0};double hit{};
    check(v::world_surface_raycast(def,wet,down,&hit)&&fabs(hit-5)<1e-6,"water hit ahead of river bed");
    check(v::world_surface_raycast(def,dry,down,&hit)&&fabs(hit-4.5)<1e-6,"dry land still picked");
    const v::BridgeDef bridge{0,0,1,1,1,1,true};def.bridges=&bridge;def.bridge_count=1;
    check(v::world_surface_raycast(def,wet,down,&hit)&&fabs(hit-4)<1e-6,"bridge deck hit ahead of water");
    def.bridges=nullptr;def.bridge_count=0;def.water_level=-2;
    check(v::water_surface_mesh(def,style,4096,&bytes,&size)&&!bytes&&!size,"empty flood plane");
    // Load the shipped scenario and decode the actual generated mesh through
    // AssetServer's CPU native loader; no GL context is created.
    const v::ContentLimits limits{4096,16*1024*1024,16*1024*1024,1024*1024,8000000};
    auto *server=a::asset_server_create({argv[1],5,2,1,1,1024,16*1024*1024,32*1024*1024,4096});
    a::AssetTypeId ct{},mt{};a::AssetHandle content{},mesh{},bridge_asset{};a::AssetInfo info{};
    check(server&&a::asset_register(server,v::content_asset_loader(&limits),&ct)==a::ASSET_OK&&
          a::asset_register(server,a::mesh_source_loader(false),&mt)==a::ASSET_OK&&
          a::asset_request(server,ct,"veinbash.lua",0,&content)==a::ASSET_OK&&
          veinbash_test::wait_asset(server,content,&info,5000)&&info.state==a::ASSET_READY,"shipped scenario loads");
    const auto *c=static_cast<const v::Content *>(a::asset_get(server,content,ct));
    check(c&&c->terrain.water_enabled&&c->terrain.bridge_count&&
          v::water_surface_mesh(c->terrain,style,16*1024*1024,&bytes,&size)&&bytes&&size>16,"shipped water geometry");
    check(a::asset_request_memory(server,mt,"test/river.mesh",0,bytes,size,&mesh)==a::ASSET_OK&&
          veinbash_test::wait_asset(server,mesh,&info,5000)&&info.state==a::ASSET_READY,"native water mesh CPU decode");
    free(bytes);
    c=static_cast<const v::Content *>(a::asset_get(server,content,ct));
    const auto *native=static_cast<const a::MeshData *>(a::asset_get(server,mesh,mt));
    check(c&&native&&native->textured&&native->count>0&&native->count%3==0&&!native->index_count,"valid native water topology");
    const auto *verts=static_cast<const a::TexturedMeshVertex *>(native->vertices);
    double wet_area=0;
    for(uint32_t i=0;i<native->count;i+=3){
        const auto *p=verts[i].vertex.position,*q=verts[i+1].vertex.position,*r=verts[i+2].vertex.position;
        const double triangle=((double(q[2])-p[2])*(double(r[0])-p[0])-(double(q[0])-p[0])*(double(r[2])-p[2]))*.5;
        check(triangle>0,"authored terrain water winding");wet_area+=triangle;
        const float x=(p[0]+q[0]+r[0])/3,z=(p[2]+q[2]+r[2])/3;float elevation{};
        check(v::terrain_sample(c->terrain,x,z,&elevation)&&elevation<=c->terrain.water_level+1e-4f,
              "shipped water never covers dry triangle centroid");
    }
    printf("Shipped river: %u triangles, clipped area %.2f m².\n",native->count/3,wet_area);
    check(a::asset_request(server,mt,"models/bridge.mesh",0,&bridge_asset)==a::ASSET_OK&&
          veinbash_test::wait_asset(server,bridge_asset,&info,5000)&&info.state==a::ASSET_READY,"authored bridge CPU native asset decode");
    const auto *bridge_mesh=static_cast<const a::MeshData *>(a::asset_get(server,bridge_asset,mt));
    check(bridge_mesh&&bridge_mesh->textured&&bridge_mesh->index_count>0&&bridge_mesh->bounds_min[0]<=-6&&
          bridge_mesh->bounds_max[0]>=6&&bridge_mesh->bounds_min[2]<=-2&&bridge_mesh->bounds_max[2]>=2,
          "bridge covers authored deck span and lane");
    a::asset_server_destroy(server);
    puts("Water surface: exact clipped triangles, depth tints, ray ordering and budget passed.");
}
