#pragma once

namespace veingine::renderer2d {

// Screen/world coordinates use positive X right and positive Y down.
struct Point2 {
    float x{}, y{};
};
struct Camera2D {
    Point2 center;
    Point2 viewport_center;
    float zoom, rotation;
};
Point2 camera2d_project(const Camera2D &, Point2);
Point2 camera2d_unproject(const Camera2D &, Point2);

} // namespace veingine::renderer2d
