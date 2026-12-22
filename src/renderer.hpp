#pragma once
#include "view.hpp"
#include <array>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace rts::client {
struct Viewport {int width,height,pixel_width,pixel_height;};
struct SelectionBox {bool visible;glm::vec2 start,end;};
class Renderer {
public:
    Renderer(const std::filesystem::path& assets,const std::string& map,const Grid&);
    ~Renderer();
    Renderer(const Renderer&)=delete;
    Renderer& operator=(const Renderer&)=delete;
    void draw(const Simulation&,const Camera&,Viewport,std::span<const std::uint32_t> selection,SelectionBox,float alpha,float time);
    std::array<unsigned char,4> sample(int x,int y) const;
    std::vector<unsigned char> capture(int width,int height) const;
    std::string gpu() const;
    void finish() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
