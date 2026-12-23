#include "client/ui/minimap_data.hpp"
#include "presentation/surface/terrain_paint.hpp"
#include "veingine/assets/binary.hpp"
#include <math.h>
#include <stdlib.h>
namespace veingine::examples::veinbash {
namespace {
bool colour_valid(const float p[3]){
    if(!p)return false;
    for(unsigned i=0;i<3;++i)if(!isfinite(p[i])||p[i]<0||p[i]>1)return false;
    return true;
}
uint8_t channel(double v){return uint8_t(lround(fmin(1.,fmax(0.,v))*255));}
void paint(uint8_t *pixels,uint32_t cell,const float rgb[3],double factor=1){
    for(unsigned i=0;i<3;++i)pixels[size_t(cell)*4+i]=channel(rgb[i]*factor);
    pixels[size_t(cell)*4+3]=255;
}
bool bounds_valid(const TerrainDefinition &t,TerrainCellRect p){return p.x0<p.x1&&p.z0<p.z1&&p.x1<=t.columns&&p.z1<=t.rows;}
}
bool minimap_stamp(const TerrainDefinition &t,uint8_t *rgba,size_t bytes,TerrainCellRect rect,const float rgb[3],
                   uint8_t priority,const uint8_t *fog,float memory_darkness){
    uint32_t count{};
    if(!rgba||!priority||!terrain_dimensions(t.columns,t.rows,t.cell_size,&count,nullptr,nullptr)||
       bytes!=uint64_t(count)*4||!bounds_valid(t,rect)||!colour_valid(rgb)||
       !isfinite(memory_darkness)||memory_darkness<0||memory_darkness>1)return false;
    for(uint32_t z=rect.z0;z<rect.z1;++z)for(uint32_t x=rect.x0;x<rect.x1;++x){
        const uint32_t cell=z*t.columns+x;
        const uint8_t visible=fog?fog[cell]:uint8_t(FOG_VISIBLE);
        if(visible==FOG_UNKNOWN||visible>FOG_VISIBLE)continue;
        auto *p=rgba+size_t(cell)*4;
        if(p[3]>priority)continue;
        const double factor=visible==FOG_EXPLORED?1.-memory_darkness:1.;
        for(unsigned j=0;j<3;++j)p[j]=channel(rgb[j]*factor);
        p[3]=priority;
    }
    return true;
}
bool minimap_base_data(const Content &c,const ClientPalette &palette,const float water[3],size_t budget,uint8_t **out,size_t *out_size){
    const auto &t=c.terrain;uint32_t count{},vertices{};float map_w{},map_d{};
    if(!out||!out_size||!t.costs||!terrain_dimensions(t.columns,t.rows,t.cell_size,&count,&map_w,&map_d)||
       map_w!=c.map_width||map_d!=c.map_depth||!terrain_vertex_count(t,&vertices)||(t.bridge_count&&!t.bridges)||(c.object_count&&!c.objects)||
       !colour_valid(palette.ground)||!colour_valid(palette.rough)||!colour_valid(palette.blocked)||
       !colour_valid(palette.map_path)||!colour_valid(palette.map_obstacle)||!colour_valid(water)||
       count>(SIZE_MAX-8)/4||budget<8||count>(budget-8)/4)return false;
    // Normalized topography uses the real terrain vertices, not a decorative
    // minimap image. Flat maps preserve palette exactly. A normalized height
    // interval contributes a relative factor centred about one; steepness
    // uses the mean physical triangle normal's vertical incidence.
    double low=0,high=0;
    if(t.heights){
        low=INFINITY;high=-INFINITY;
        for(uint32_t i=0;i<vertices;++i){const float h=t.heights[i];if(!isfinite(h))return false;low=fmin(low,h);high=fmax(high,h);}
    }
    const size_t size=8+size_t(count)*4;
    // Reuse the exact-grid path coverage image as the base buffer. Read each
    // cell's mask before overwriting that cell, so no additional texture-sized
    // scratch allocation is necessary.
    uint8_t *data{};size_t path_bytes{};
    if(c.path_count){
        if(!path_control_texture_grid(c,t.columns,t.rows,t.cell_size,0,budget,&data,&path_bytes)||path_bytes!=size){free(data);return false;}
    }else{
        data=static_cast<uint8_t *>(malloc(size));if(!data)return false;
        assets::write_u32_le(data,t.columns);assets::write_u32_le(data+4,t.rows);
    }
    uint8_t *pixels=data+8;
    for(uint32_t i=0;i<count;++i){
        const auto cost=t.costs[i];
        const bool flooded=t.water_enabled&&terrain_cell_flooded(t,i);
        const float *base=flooded?(cost?palette.map_path:water):!cost?palette.blocked:cost>1?palette.rough:palette.ground;
        const double blend=c.path_count&&cost?double(pixels[size_t(i)*4])/255:0;
        double shade=1.;
        if(t.heights&&!flooded){
            // At the exact cell center both authored triangles share the
            // (0,0)->(1,1) diagonal, so this is the true terrain interpolation.
            const size_t x=i%t.columns,z=i/t.columns,stride=size_t(t.columns)+1;
            const double elevation=(double(t.heights[z*stride+x])+t.heights[(z+1)*stride+x+1])*.5;
            const double normalized=high>low?(elevation-low)/(high-low):.5;
            float a[3]{},b[3]{};
            if(!terrain_triangle_normal(t,i,false,a)||!terrain_triangle_normal(t,i,true,b)){free(data);return false;}
            // Relative elevation and up-facing normal cosine, centred on a
            // flat middle altitude. Keep relief within the authored palette.
            shade=(.75+.5*normalized)*(.75+.25*fmax(0.,fmin(1.,(double(a[1])+b[1])*.5)));
        }
        for(unsigned j=0;j<3;++j)pixels[size_t(i)*4+j]=channel(base[j]*shade*(1-blend)+palette.map_path[j]*blend);
        pixels[size_t(i)*4+3]=255;
    }
    // Deck is physically elevated even on dry approach cells.
    for(uint32_t i=0;i<t.bridge_count;++i){const auto &bridge=t.bridges[i];
        const TerrainCellRect rect{bridge.x0,bridge.z0,bridge.x1,bridge.z1};
        if(!bounds_valid(t,rect)){free(data);return false;}
        for(uint32_t z=rect.z0;z<rect.z1;++z)for(uint32_t x=rect.x0;x<rect.x1;++x)paint(pixels,z*t.columns+x,palette.map_path);
    }
    // Static decorations with meaningful footprints, excluding finite resource
    // deposits: their occupancy is drawn from observed live simulation state.
    for(uint32_t i=0;i<c.object_count;++i){
        const auto &o=c.objects[i];if((o.resource&&*o.resource)||(o.width==0&&o.depth==0))continue;
        TerrainCellRect rect{};
        if(!terrain_footprint_cells(t,o.x,o.z,o.width,o.depth,&rect)){free(data);return false;}
        for(uint32_t z=rect.z0;z<rect.z1;++z)for(uint32_t x=rect.x0;x<rect.x1;++x)paint(pixels,z*t.columns+x,palette.map_obstacle);
    }
    *out=data;*out_size=size;return true;
}
} // namespace veingine::examples::veinbash
