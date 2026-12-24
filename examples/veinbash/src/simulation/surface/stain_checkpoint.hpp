#pragma once
#include "simulation/surface/stains.hpp"
#include "veingine/schema/schema.hpp"
namespace veingine::examples::veinbash {
// u32 rather than native u16 because the portable schema has no u16 field.
// This is an encoding adapter only; the cumulative clock lives in StainState.
struct StainClockRow {uint64_t simulation_ns,rain_ns,last_batch_ns;uint32_t rain_fraction;bool has_batch;};
extern const schema::Schema stain_clock_schema,stain_record_schema;
StainClockRow stain_clock_row(surface::StainClock);
bool stain_clock_native(const StainClockRow &,surface::StainClock *);
}
