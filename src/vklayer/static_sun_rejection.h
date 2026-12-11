#pragma once
#include <string>

namespace NorthlightStaticSun {
// The last far build the arena budget refused. The refusal is a property of the snapped cell and crop, so the
// same build is not repeated (it reloads the whole crop every retry); a different cell or crop is allowed.
struct Rejection {
    bool blocks(const std::string& map,float x,float y,float z,float crop)const{
        return active_&&map==map_&&x==x_&&y==y_&&z==z_&&crop==crop_;
    }
    void reject(const std::string& map,float x,float y,float z,float crop){
        active_=true;map_=map;x_=x;y_=y;z_=z;crop_=crop;
    }
    void clear(){active_=false;}
private:
    bool active_=false;
    std::string map_;
    float x_=0.f,y_=0.f,z_=0.f,crop_=0.f;
};
}
