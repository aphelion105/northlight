#pragma once
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace nlvk {
// A draw's world x view matrix, one row per view axis: vertex registers c31 to c33 of a building (WMO), bone 0 of a model (M2).
struct BuildingRows {float m[3][4];};

// The placed models near the camera, and the rows of this frame's draws that may show them. Their draws are view-space and their
// placement is known, so together they tell which camera the frame was drawn with. One draw proves nothing: a character may stand
// close to a placed model, and an animated model is a little off its placement.
class SceneryCamera {
public:
    static constexpr float Tolerance=.02f,Turn=.002f;   // yards, and per axis entry of a model of scale 1
    static constexpr unsigned Needed=3,MaxRows=16;
    struct Placement {float axes[3][3],at[3],scale;};   // axes: the world directions of the model's x, y and z
    struct Fit {unsigned count=0;float error=0;};

    std::vector<Placement> placements;
    std::vector<BuildingRows> rows;

    // `matrix` holds the model's axes in its columns.
    void place(const float (&matrix)[9],const float (&at)[3]){
        Placement p;
        for(unsigned axis=0;axis<3;++axis)for(unsigned w=0;w<3;++w)p.axes[axis][w]=matrix[3*w+axis];
        std::copy_n(at,3,p.at);
        float length[3];
        for(unsigned axis=0;axis<3;++axis)length[axis]=std::sqrt(dot(p.axes[axis],p.axes[axis]));
        p.scale=length[0];
        if(!(p.scale>1e-3f&&std::fabs(length[1]-p.scale)<=.01f*p.scale&&std::fabs(length[2]-p.scale)<=.01f*p.scale))return;
        if(std::none_of(placements.begin(),placements.end(),[&](const Placement& known){return away(known.at,p.at)<=Tolerance;}))placements.push_back(p);
    }
    // One model has many draws with the same rows.
    void add(const BuildingRows& row){
        if(rows.size()<MaxRows&&std::none_of(rows.begin(),rows.end(),[&](const BuildingRows& known){
            return std::fabs(known.m[0][3]-row.m[0][3])+std::fabs(known.m[1][3]-row.m[1][3])+std::fabs(known.m[2][3]-row.m[2][3])<=Tolerance;}))rows.push_back(row);
    }
    // How many draws this camera puts at a placement, and how far off they are on average.
    Fit fit(const float* inverseView)const{
        Fit out;
        for(const auto& row:rows){
            float at[3],axes[3][3];
            for(unsigned w=0;w<3;++w){
                at[w]=inverseView[12+w];
                for(unsigned k=0;k<3;++k)at[w]+=row.m[k][3]*inverseView[4*k+w];
                for(unsigned axis=0;axis<3;++axis){
                    axes[axis][w]=0;
                    for(unsigned k=0;k<3;++k)axes[axis][w]+=row.m[k][axis]*inverseView[4*k+w];
                }
            }
            float least=std::numeric_limits<float>::infinity();
            for(const auto& p:placements){
                const float moved=away(p.at,at);
                if(!(moved<=Tolerance&&moved<least))continue;
                float turned=0;
                for(unsigned axis=0;axis<3;++axis)turned=std::max(turned,away(p.axes[axis],axes[axis]));
                if(turned<=Turn*std::max(1.f,p.scale))least=moved;
            }
            if(least<=Tolerance){++out.count;out.error+=least;}
        }
        if(out.count)out.error/=float(out.count);
        return out;
    }
    // The camera, at most a yard from `around`, that puts the most draws at a placement. False when fewer than Needed fit.
    bool solve(const float (&around)[3],float (&view)[16],float (&inverseView)[16])const{
        Fit best{Needed-1,0};
        for(const auto& row:rows){
            float scale=0;
            for(unsigned k=0;k<3;++k)scale+=row.m[k][0]*row.m[k][0];
            scale=std::sqrt(scale);
            for(const auto& p:placements){
                if(!(std::fabs(scale-p.scale)<=.01f*p.scale))continue;
                float inverse[16]={};
                bool rigid=true;
                for(unsigned k=0;k<3;++k){
                    for(unsigned w=0;w<3;++w){
                        for(unsigned axis=0;axis<3;++axis)inverse[4*k+w]+=row.m[k][axis]*p.axes[axis][w];
                        inverse[4*k+w]/=scale*p.scale;
                    }
                    rigid=rigid&&std::fabs(dot(inverse+4*k,inverse+4*k)-1.f)<=.01f;
                }
                if(!rigid)continue;
                for(unsigned w=0;w<3;++w){
                    inverse[12+w]=p.at[w];
                    for(unsigned k=0;k<3;++k)inverse[12+w]-=row.m[k][3]*inverse[4*k+w];
                }
                if(!(away(inverse+12,around)<=1.f))continue;
                inverse[15]=1;
                const Fit found=fit(inverse);
                if(found.count<best.count||found.count<Needed||(found.count==best.count&&found.error>=best.error))continue;
                best=found;
                std::copy_n(inverse,16,inverseView);
            }
        }
        if(best.count<Needed)return false;
        for(unsigned k=0;k<3;++k){
            for(unsigned w=0;w<3;++w)view[4*w+k]=inverseView[4*k+w];
            view[12+k]=-dot(inverseView+12,inverseView+4*k);
            view[4*k+3]=0;
        }
        view[15]=1;
        return true;
    }
private:
    static float dot(const float* a,const float* b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
    static float away(const float* a,const float* b){return std::max({std::fabs(a[0]-b[0]),std::fabs(a[1]-b[1]),std::fabs(a[2]-b[2])});}
};
}
