#include "veingine/renderer3d/shadow.hpp"
#include <float.h>
#include <math.h>

namespace veingine::renderer3d {
namespace {
bool extent(float *out,double value) {
    if (!(value>0) || value>FLT_MAX) return false;
    *out=float(value);
    if (double(*out)<value) *out=nextafterf(*out,FLT_MAX);
    return *out>0;
}
double coordinate(const Matrix4 &basis,unsigned axis,unsigned row) {
    return basis.values[axis*4+row];
}
// Check all receiver and extruded caster vertices against the actual
// narrowed projection. Include a conservative binary32 evaluation bound;
// fail closed if large translations make a reliable fit unrepresentable.
bool contains(const Matrix4 &matrix,const double point[3]) {
    for(unsigned row=0;row<3;++row) {
        double value=matrix.values[12+row], magnitude=fabs(value);
        for(unsigned axis=0;axis<3;++axis) {
            const double term=coordinate(matrix,axis,row)*point[axis];
            value+=term;magnitude+=fabs(term);
        }
        if (!isfinite(value)||fabs(value)+8*FLT_EPSILON*magnitude>1) return false;
    }
    return true;
}
}
bool shadow_cascade_fit(ShadowCascades *out,const View3D &camera,Vec3 towards,
                        const CascadeShadowView &view,int resolution) {
    Matrix4 basis{},projection{};
    if (!out||view.count<2||view.count>max_shadow_cascades||resolution<=0||
        (view.stabilize&&resolution<2)||!isfinite(view.caster_extension)||view.caster_extension<0||
        !isfinite(view.margin)||view.margin<0||!isfinite(view.transition_fraction)||
        view.transition_fraction<0||view.transition_fraction>=.5f||!isfinite(view.bias)||view.bias<0||view.bias>1||
        !view_look_at(&basis,camera.eye,camera.target,camera.up)||
        !camera3d_projection(&projection,camera))
        return false;
    const double length=hypot(hypot(double(towards.x),towards.y),towards.z);
    if (!(length>0)||!isfinite(length)) return false;
    const double sun[]{towards.x/length,towards.y/length,towards.z/length};
    const double eye[]{camera.eye.x,camera.eye.y,camera.eye.z};
    const bool orthographic=camera.orthographic_height>0;
    const double tangent=orthographic?0:tan(double(camera.vertical_fov)*.5);
    ShadowCascades fit{};
    fit.count=view.count;fit.eye=camera.eye;
    fit.forward={-basis.values[2],-basis.values[6],-basis.values[10]};
    fit.near_depth=camera.near_plane;
    double previous=camera.near_plane;
    for(uint32_t i=0;i<view.count;++i) {
        const double far=view.far_depth[i];
        if (!isfinite(far)||far<=previous||far>camera.far_plane) return false;
        fit.far_depth[i]=float(far);
        previous=far;
    }
    if(view.transition_fraction>0){
        float before=fit.near_depth;
        for(uint32_t i=0;i+1<fit.count;++i){
            const double split=fit.far_depth[i];
            const double preceding=i?fit.far_depth[i-1]:fit.near_depth;
            const double next=fit.far_depth[i+1];
            const double half=fmin(split-preceding,next-split)*view.transition_fraction;
            const float start=float(split-half),end=float(split+half);
            // Use the *same* rounded boundaries for fitting and GLSL sampling.
            // Reject nonrepresentable/adjacent transitions instead of guessing.
            if(!(start>before&&start<split&&end>split&&end<next))return false;
            fit.blend_depths[i][0]=start;fit.blend_depths[i][1]=end;
            before=end;
        }
    }
    for(uint32_t i=0;i<view.count;++i) {
        const double near=i?(view.transition_fraction>0?fit.blend_depths[i-1][0]:fit.far_depth[i-1]):fit.near_depth;
        const double far=i+1<view.count&&view.transition_fraction>0?fit.blend_depths[i][1]:fit.far_depth[i];
        const double mid=near+(far-near)*.5;
        double center[3],delta[3]{};
        float narrowed[3];
        for(unsigned axis=0;axis<3;++axis) {
            center[axis]=eye[axis]-coordinate(basis,axis,2)*mid+sun[axis]*view.caster_extension*.5;
            if (!isfinite(center[axis])||fabs(center[axis])>FLT_MAX) return false;
            narrowed[axis]=float(center[axis]);
            delta[axis]=center[axis]-narrowed[axis];
        }
        // Stable radius depends on slice dimensions, not camera orientation.
        // Include center narrowing and a small rounding margin for the
        // float camera/light basis and projection, then half a texel of snap.
        const double half=orthographic?double(camera.orthographic_height)*.5:far*tangent;
        const double radius=hypot(hypot(half*camera.aspect,half),mid-near);
        const double padding=hypot(hypot(delta[0],delta[1]),delta[2])+view.margin;
        const double diameter=2*(radius+padding)*(1+32*FLT_EPSILON);
        ShadowView volume{{narrowed[0],narrowed[1],narrowed[2]},0,0,0,view.bias,view.stabilize};
        if (!extent(&volume.width,diameter/(view.stabilize?1-1/double(resolution):1))||
            !extent(&volume.depth,(diameter+view.caster_extension)*(1+32*FLT_EPSILON))) return false;
        volume.height=volume.width;
        auto &matrix=fit.matrices[i];
        if (!shadow_view_projection(&matrix,towards,volume,resolution)) return false;
        const double depths[]{near,far};const int sides[]{-1,1};
        for(double depth:depths) for(int x:sides) for(int y:sides) {
            double point[3];
            for(unsigned axis=0;axis<3;++axis) {
                const double offset=x*camera.aspect*coordinate(basis,axis,0)+y*coordinate(basis,axis,1);
                point[axis]=orthographic?eye[axis]-depth*coordinate(basis,axis,2)+half*offset:
                    eye[axis]+depth*(-coordinate(basis,axis,2)+tangent*offset);
            }
            if (!contains(matrix,point)) return false;
            for(unsigned axis=0;axis<3;++axis) point[axis]+=sun[axis]*view.caster_extension;
            if (!contains(matrix,point)) return false;
        }
    }
    *out=fit;
    return true;
}
}
