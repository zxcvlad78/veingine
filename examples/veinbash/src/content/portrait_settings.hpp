#pragma once
#include <stdint.h>
#include <math.h>
namespace veingine::examples::veinbash {
// Authored camera/lighting choices; no renderer dependencies in config.
// Angle units: radians. Frame fractions are relative to conservative mesh
// height; linear radiance permits HDR key lights. Limits protect FBO budget
// (two square attachments) and invalid perspective configurations.
struct PortraitSettings {
    uint32_t size{},refresh_hz{};
    float vertical_fov{},yaw{},pitch{},actor_center{},actor_span{},building_margin{},key_yaw_offset{},key_elevation{};
    float background[3]{},exposure{};
    float light[3]{},ambient[3]{},sky[3]{},ground[3]{},rim[3]{},rim_strength{};
};
// Optional inventory presentation. Only framing/resolution/cadence differs
// from the HUD portrait; both borrow the same lighting and real actor pose.
struct PortraitInspectionSettings {
    uint32_t target_width{},target_height{},refresh_hz{},display_height{},min_vicinity_rows{};
    float yaw{},pitch{},margin{};
    bool present{};
};
inline bool portrait_inspection_valid(const PortraitInspectionSettings &s){
    return s.present&&s.target_width>=64&&s.target_width<=512&&s.target_height>=64&&s.target_height<=512&&
        s.refresh_hz>0&&s.refresh_hz<=60&&s.display_height>=64&&s.display_height<=512&&
        s.min_vicinity_rows>0&&s.min_vicinity_rows<=4&&isfinite(s.yaw)&&fabsf(s.yaw)<=3.141593f&&
        isfinite(s.pitch)&&fabsf(s.pitch)<=1.2f&&isfinite(s.margin)&&s.margin>=1&&s.margin<=2;
}
inline bool portrait_settings_valid(const PortraitSettings &s){
    const auto rgb=[](const float v[3],float hi){
        for(unsigned i=0;i<3;++i)if(!isfinite(v[i])||v[i]<0||v[i]>hi)return false;
        return true;
    };
    return s.size>=64&&s.size<=512&&s.refresh_hz>0&&s.refresh_hz<=60&&
        isfinite(s.vertical_fov)&&s.vertical_fov>=.1f&&s.vertical_fov<=1.5f&&
        isfinite(s.yaw)&&fabsf(s.yaw)<=3.141593f&&isfinite(s.pitch)&&fabsf(s.pitch)<=1.2f&&
        isfinite(s.actor_center)&&s.actor_center>=.5f&&s.actor_center<=1&&
        isfinite(s.actor_span)&&s.actor_span>=.2f&&s.actor_span<=1&&
        s.actor_center-s.actor_span*.5f>=0&&s.actor_center+s.actor_span*.5f<=1.4f&&
        isfinite(s.key_yaw_offset)&&fabsf(s.key_yaw_offset)<=3.141593f&&
        isfinite(s.key_elevation)&&s.key_elevation>=0&&s.key_elevation<=1.5f&&
        isfinite(s.building_margin)&&s.building_margin>=1&&s.building_margin<=4&&
        isfinite(s.exposure)&&s.exposure>=.05f&&s.exposure<=16&&
        isfinite(s.rim_strength)&&s.rim_strength>=0&&s.rim_strength<=1&&
        rgb(s.background,1)&&rgb(s.light,16)&&rgb(s.ambient,16)&&rgb(s.sky,16)&&rgb(s.ground,16)&&rgb(s.rim,16);
}
} // namespace veingine::examples::veinbash
