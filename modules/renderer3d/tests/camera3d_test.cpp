#include "veingine/renderer3d/camera.hpp"
#include "veingine/renderer3d/material.hpp"
#include "veingine/renderer3d/skin.hpp"
#include <float.h>
#include <math.h>
#include <stdio.h>
using namespace veingine::renderer3d;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x);                                          \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)
static bool near(float a, float b) { return fabsf(a - b) < .0001f; }
int main() {
    const View3D camera{{1, 2, 3}, {1, 2, 2}, {0, 1, 0}, 1.57079632679f, 2, 1, 10};
    Matrix4 m{};
    CHECK(camera3d_matrix(&m, camera));
    ScreenPoint3D p{};
    CHECK(project3d(&p, m, {1, 2, 2}, 800, 400));
    CHECK(near(p.x, 400) && near(p.y, 200) && near(p.depth, -1));
    CHECK(project3d(&p, m, {1, 2, -7}, 800, 400) && near(p.depth, 1));
    CHECK(!project3d(&p, m, {1, 2, 4}, 800, 400));
    CHECK(project3d(&p, m, {3, 3, 2}, 800, 400) && near(p.x, 800) && near(p.y, 0));
    Ray3D ray{};
    CHECK(camera3d_ray(&ray, camera, 800, 0, 800, 400));
    CHECK(near(ray.direction.x, 2 / sqrtf(6)) && near(ray.direction.y, 1 / sqrtf(6)) &&
          near(ray.direction.z, -1 / sqrtf(6)));
    CHECK(camera3d_ray(&ray, camera, 400, 200, 800, 400) && near(ray.direction.z, -1));
    CHECK(!view_look_at(&m, {0, 0, 0}, {0, 0, 0}, {0, 1, 0}));
    CHECK(!view_look_at(&m, {0, 0, 0}, {0, 0, 1}, {0, 0, 1}));
    CHECK(!projection_perspective(&m, 1, 0, 1, 2));
    CHECK(projection_orthographic(&m, -2, 2, -1, 1, 1, 3));
    CHECK(project3d(&p, m, {2, 1, -1}, 800, 400) && near(p.x, 800) && near(p.y, 0) && near(p.depth, -1));
    CHECK(projection_orthographic(&m, -FLT_MAX, FLT_MAX, -1, 1, 1, 3));
    CHECK(m.values[0] > 0 && fabs(double(m.values[0]) * FLT_MAX - 1) < .00001);
    CHECK(projection_perspective(&m, 1, 1, 1e20f, 2e20f));
    CHECK(fabs(double(m.values[14]) / -4e20 - 1) < .00001);
    // The FOV/aspect pair has a nonzero mathematical scale, but that scale
    // rounds to zero in float. Reject without overwriting the caller output.
    const float previous = m.values[0];
    CHECK(!projection_perspective(&m, nextafterf(3.14159265358979323846f, 0), FLT_MAX, 1, 2));
    CHECK(m.values[0] == previous);
    // Logical viewport may be large: don't overflow intermediary 2*x or 2*w.
    CHECK(camera3d_ray(&ray, camera, FLT_MAX, FLT_MAX * .5f, FLT_MAX, FLT_MAX));
    CHECK(near(ray.direction.x, 2 / sqrtf(5)) && near(ray.direction.z, -1 / sqrtf(5)));
    const Matrix4 identity{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}};
    CHECK(project3d(&p, identity, {1, -1, 0}, FLT_MAX, FLT_MAX) && p.x == FLT_MAX && p.y == FLT_MAX);
    // Direction can be normalized even if subtracting finite endpoints would overflow float.
    CHECK(view_look_at(&m, {-FLT_MAX, 0, 0}, {FLT_MAX, 0, 0}, {0, 1, 0}));
    CHECK(m.values[2] == -1 && m.values[14] == -FLT_MAX);
    // Two individually overflowing float products cancel exactly. Matrix
    // multiplication must not manufacture NaN when the result is representable.
    Matrix4 a = identity, b = identity;
    a.values[0] = a.values[4] = FLT_MAX;
    b.values[0] = 2;
    b.values[1] = -2;
    const auto product = matrix_multiply(a, b);
    CHECK(product.values[0] == 0 && product.values[1] == -2);
    b.values[1] = 0;
    CHECK(isinf(matrix_multiply(a, b).values[0]));
    PerspectiveFit fit{};View3D fitted{};
    CHECK(!perspective_fit_add(&fit,{0,0,0})&&!perspective_fit_view(fit,1,1,1.1f,&fitted));
    CHECK(!perspective_fit_begin(&fit,{0,1,0},{0,1,0}));
    // Tilted camera, translated asymmetric bounds plus extended equipment.
    CHECK(perspective_fit_begin(&fit,{.45f,.28f,1},{0,1,0}));
    Vec3 points[9]{};
    for(unsigned i=0;i<8;++i){points[i]={20+(i&1?1.4f:-.5f),-3+(i&2?2.4f:0),7+(i&4?.8f:-.3f)};CHECK(perspective_fit_add(&fit,points[i]));}
    points[8]={23.1f,-1.7f,7.6f};CHECK(perspective_fit_add(&fit,points[8]));
    const float narrow=.6f,wide=1.8f;
    const float aspects[]{narrow,wide};
    for(float aspect:aspects){
        CHECK(perspective_fit_view(fit,.6f,aspect,1.15f,&fitted)&&camera3d_matrix(&m,fitted));
        for(auto point:points){CHECK(project3d(&p,m,point,aspect*500,500));
            CHECK(p.x>0&&p.x<aspect*500&&p.y>0&&p.y<500&&p.depth>-1&&p.depth<1);}
    }
    const auto old_view=fitted;
    CHECK(!perspective_fit_view(fit,.6f,0,1.15f,&fitted)&&fitted.eye.x==old_view.eye.x);
    CHECK(!perspective_fit_add(&fit,{INFINITY,0,0}));
    fit.axes[0]={0,0,0};CHECK(!perspective_fit_view(fit,.6f,1,1.15f,&fitted));
    // Actual weighted vertex oracle: two clips, non-unit accepted weight sum
    // and enormous unused joint. Conservative posed envelope stays finite and
    // includes every scalar skinning result for each interpolated pose.
    namespace as=veingine::assets;namespace an=veingine::animation;
    as::SkinnedMeshVertex vertices[3]{};
    const float coords[3][3]{{-1,0,0},{.4f,1.1f,-.2f},{2,-.4f,.7f}};
    for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j)vertices[i].vertex.vertex.position[j]=coords[i][j];
    vertices[0].weights[0]=1;vertices[1].weights[0]=.60004f;vertices[1].weights[1]=.4f;vertices[1].joints[1]=1;
    vertices[2].weights[0]=1;vertices[2].joints[0]=1;
    SkinInfluenceBounds influence[3]{};Mesh3D posed_mesh{};posed_mesh.joint_count=3;
    CHECK(skin_influence_bounds(vertices,3,3,influence,&posed_mesh.skin_weight_min,&posed_mesh.skin_weight_max)&&
          influence[0].used&&influence[1].used&&!influence[2].used&&posed_mesh.skin_weight_min<=1&&posed_mesh.skin_weight_max>1);
    posed_mesh.influence_bounds=influence;
    const an::AffineMatrix first[3]{{{1,0,0,1,0,1,0,0,0,0,1,0}},{{0,-1,0,0,1,0,0,2,0,0,1,0}},{{1,0,0,1e15f,0,1,0,0,0,0,1,0}}};
    const an::AffineMatrix second[3]{{{1,0,0,-1,0,1,0,2,0,0,1,0}},{{1,0,0,3,0,1,0,-1,0,0,1,2}},{{1,0,0,-1e15f,0,1,0,0,0,0,1,0}}};
    const float fractions[]{0,.25f,.5f,.75f,1};
    for(float fraction:fractions){
        const an::PaletteView pose{first,second,3,fraction};Bounds3D bounds{};
        CHECK(skin_pose_bounds(posed_mesh,pose,&bounds));
        CHECK(bounds.min[0]>-10&&bounds.max[0]<10);
        for(unsigned v=0;v<3;++v)for(unsigned row=0;row<3;++row){
            double exact=0;
            for(unsigned k=0;k<4;++k){const auto j=vertices[v].joints[k];double transformed=0;
                for(unsigned col=0;col<4;++col){const auto a=first[j].values[row*4+col],b=second[j].values[row*4+col];
                    transformed+=(double(a)+(double(b)-a)*fraction)*(col==3?1:coords[v][col]);}
                exact+=vertices[v].weights[k]*transformed;}
            CHECK(exact>=bounds.min[row]&&exact<=bounds.max[row]);
        }
    }
    Bounds3D bad_bound{};CHECK(!skin_pose_bounds(posed_mesh,{first,second,2,.5f},&bad_bound));
    vertices[2].weights[0]=-.5f;CHECK(!skin_influence_bounds(vertices,3,3,influence,&posed_mesh.skin_weight_min,&posed_mesh.skin_weight_max));
    veingine::graphics::RenderError error{};
    Mesh3D incomplete{};
    incomplete.vertices = 1;
    CHECK(!mesh_create(&incomplete, &error) && incomplete.vertices == 1);
    Mesh3D mesh{};
    mesh.vao = 1;
    mesh.layout_valid = true;
    Instance3D projective{{1, 0, 0, 1, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}};
    CHECK(!mesh_upload_instances(&mesh, &projective, 1, veingine::graphics::BufferUsage::stream, &error));
    LitProgram program{};
    program.id = 1;
    const Material3D material{nullptr, {1, 1, 1, 1}};
    const DirectionalLightParams light{{0, 1, 0}, {1, 1, 1}, {0, 0, 0}};
    Matrix4 singular = identity;
    singular.values[0] = 0;
    CHECK(!lit_draw(program, mesh, material, light, nullptr, identity.values, singular.values, 0, false,
                    &error));
    puts("Perspective, orthographic, look-at, project and camera ray passed");
}
