#include "view.hpp"
#include <iostream>
#include <stdexcept>
#define CHECK(condition) do {if(!(condition))throw std::runtime_error(#condition);}while(false)
int main(){
    using namespace rts;
    using namespace rts::client;
    for(float zoom:{4.0f,9.0f,20.0f})for(auto size:{std::pair{1100,760},std::pair{1920,1080}}){
        Camera camera{{10,0,8},zoom};
        const auto matrix=camera.matrix(size.first,size.second);
        for(Cell cell:{Cell{10,8},Cell{9,7},Cell{11,9}}){
            const auto p=project(ground(cell.x+.5f,cell.z+.5f),matrix,size.first,size.second);
            CHECK(pick(p.x,p.y,matrix,size.first,size.second)==cell);
        }
    }
    Unit u;u.previous={1,1};u.cell={2,1};
    const auto mid=position(u,.5f);
    CHECK(mid.x==2.0f&&mid.z==1.5f&&mid.y==terrain_height(mid.x,mid.z));
    CHECK((pick(1,1,glm::mat4(0),100,100)==Cell{-1,-1}));
    std::cout<<"perspective projection, terrain picking and interpolation passed\n";
}
