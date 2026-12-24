#include "projection_fog.hpp"
#include <string.h>
namespace veingine::examples::veinbash::server {
namespace {
constexpr schema::Property envelope_fields[]{
    {"owned_bytes","Owned projection bytes",schema::PropertyType::u32,offsetof(ProjectionEnvelope,own_bytes),0},
    {"foreign_bytes","Visible foreign projection bytes",schema::PropertyType::u32,offsetof(ProjectionEnvelope,foreign_bytes),0},
    {"deposit_bytes","Visible deposit projection bytes",schema::PropertyType::u32,offsetof(ProjectionEnvelope,deposit_bytes),0},
    {"equipment_bytes","Visible occupied equipment bytes",schema::PropertyType::u32,offsetof(ProjectionEnvelope,equipment_bytes),0},
    {"environment_bytes","Current environment bytes",schema::PropertyType::u32,offsetof(ProjectionEnvelope,environment_bytes),0},
    {"columns","Terrain columns",schema::PropertyType::u32,offsetof(ProjectionEnvelope,columns),0},
    {"rows","Terrain rows",schema::PropertyType::u32,offsetof(ProjectionEnvelope,rows),0},
    {"fog_revision","Actual per-seat fog revision",schema::PropertyType::u64,offsetof(ProjectionEnvelope,fog_revision),0}};
bool envelope_valid(const void *opaque){
    const auto &h=*static_cast<const ProjectionEnvelope *>(opaque);size_t cells{},bytes{};
    return h.own_bytes&&h.foreign_bytes&&h.deposit_bytes&&h.equipment_bytes&&h.environment_bytes&&h.fog_revision&&fog_projection_size(h.columns,h.rows,&cells,&bytes);
}
constexpr schema::Schema envelope{"veinbash.view.envelope","Projection envelope",envelope_fields,nullptr,
    {sizeof(ProjectionEnvelope),alignof(ProjectionEnvelope),ecs::ECS_ARCHETYPE},uint32_t(sizeof(envelope_fields)/sizeof(*envelope_fields)),false,envelope_valid,3};
constexpr size_t cells_per_byte=4;constexpr unsigned bits_per_cell=2;
}
const schema::Schema &projection_envelope_schema(){return envelope;}
bool fog_projection_size(uint32_t columns,uint32_t rows,size_t *cells,size_t *bytes){
    if(!columns||!rows||!cells||!bytes||uint64_t(columns)*rows>fog_wire_limit*cells_per_byte)return false;
    const auto count=size_t(columns)*rows;
    *cells=count;*bytes=count/cells_per_byte+(count%cells_per_byte!=0);return true;
}
bool fog_projection_encode(const uint8_t *cells,size_t count,uint8_t *wire,size_t bytes){
    if(!cells||!wire||!count||count>fog_wire_limit*cells_per_byte||bytes!=count/cells_per_byte+(count%cells_per_byte!=0))return false;
    memset(wire,0,bytes);
    for(size_t i=0;i<count;++i){
        if(cells[i]>FOG_VISIBLE)return false;
        wire[i/cells_per_byte]|=uint8_t(cells[i]<<((i%cells_per_byte)*bits_per_cell));
    }
    return true;
}
bool fog_projection_validate(const uint8_t *wire,size_t bytes,size_t cells){
    if(!wire||!cells||cells>fog_wire_limit*cells_per_byte||bytes!=cells/cells_per_byte+(cells%cells_per_byte!=0))return false;
    for(size_t i=0;i<bytes;++i){const auto v=wire[i];for(unsigned j=0;j<cells_per_byte;++j)
        if(((v>>(j*bits_per_cell))&3u)>FOG_VISIBLE)return false;}
    if(cells%cells_per_byte&&wire[bytes-1]>>(bits_per_cell*(cells%cells_per_byte)))return false;
    return true;
}
FogCell fog_projection_at(const uint8_t *wire,size_t cells,uint32_t index){
    if(!wire||index>=cells)return FOG_UNKNOWN;
    const auto value=uint8_t((wire[index/cells_per_byte]>>((index%cells_per_byte)*bits_per_cell))&3u);
    return value<=FOG_VISIBLE?FogCell(value):FOG_UNKNOWN;
}
}
