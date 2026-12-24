#include "simulation/surface/stain_checkpoint.hpp"
namespace veingine::examples::veinbash {
namespace {
using schema::Property;using schema::PropertyType;
#define CLOCK(n,t) {#n,#n,PropertyType::t,offsetof(StainClockRow,n),0}
const Property clocks[]{CLOCK(simulation_ns,u64),CLOCK(rain_ns,u64),CLOCK(last_batch_ns,u64),CLOCK(rain_fraction,u32),CLOCK(has_batch,boolean)};
#undef CLOCK
#define KEY(n) {#n,#n,PropertyType::u32,offsetof(surface::StainRecord,key)+offsetof(surface::StainKey,n),0}
#define RECORD(n,t) {#n,#n,PropertyType::t,offsetof(surface::StainRecord,n),0}
const Property records[]{KEY(cell),KEY(subcell),KEY(fluid),RECORD(surface,u32),RECORD(volume_ul,u32),RECORD(wet_ul,u32),
    RECORD(dry_remainder_ns,u64),RECORD(wash_remainder_ns,u64),RECORD(last_deposit_ns,u64)};
#undef KEY
#undef RECORD
bool clock_width(const void *p){return static_cast<const StainClockRow *>(p)->rain_fraction<UINT16_MAX;}
}
const schema::Schema stain_clock_schema{"veinbash.save.stain_clock","Surface stain clock",clocks,nullptr,{sizeof(StainClockRow),alignof(StainClockRow),ecs::ECS_ARCHETYPE},uint32_t(sizeof(clocks)/sizeof(*clocks)),false,clock_width};
const schema::Schema stain_record_schema{"veinbash.save.stain_record","Surface stain record",records,nullptr,{sizeof(surface::StainRecord),alignof(surface::StainRecord),ecs::ECS_ARCHETYPE},uint32_t(sizeof(records)/sizeof(*records)),false};
StainClockRow stain_clock_row(surface::StainClock c){return {c.simulation_ns,c.rain_ns,c.last_batch_ns,c.rain_fraction,c.has_batch};}
bool stain_clock_native(const StainClockRow &c,surface::StainClock *out){
    if(!out||!clock_width(&c))return false;
    *out={c.simulation_ns,c.rain_ns,c.last_batch_ns,uint16_t(c.rain_fraction),c.has_batch};return true;
}
}
