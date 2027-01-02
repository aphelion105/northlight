#pragma once
#include "gi_solve_pool.h"
#include "probe_local_visibility.h"
#include <chrono>
#include <type_traits>

namespace NorthlightGI {
// A covered passage can be narrower than one regular cell. Refine only
// cells under a ceiling and their trilinear neighbours, including the open
// side of a doorway. Both regular cascades retain their full world reach.
struct DetailProbeVolume {
    using Texel=ProbeLocalVisibility::Texel;
    static constexpr int Side=20,Depth=10,Spacing=2,Tile=ProbeLocalVisibility::Side;
    static constexpr unsigned Count=Side*Side*Depth,Width=Side*Depth*Tile,Height=Side*(Tile+1);
    static constexpr size_t Bytes=size_t(Width)*Height*sizeof(Texel);
    ProbeGridKey origin,previousOrigin;
    uint64_t generation;
    std::vector<Texel> pixels;
    DetailProbeVolume(ProbeGridKey start,uint64_t serial,ProbeGridKey previous)
        :origin(start),previousOrigin(previous),generation(serial),pixels(Width*Height){}
    std::array<float,8> window(float now)const{
        return {float(origin.x),float(origin.y),float(origin.z),now,
                float(previousOrigin.x),float(previousOrigin.y),float(previousOrigin.z),0};
    }
    // Keep at least 14 horizontal and 6 vertical units in common at a
    // boundary. A turn in place leaves the whole field unchanged.
    static ProbeGridKey start(Vec3 camera){
        const auto anchor=[](float v){return int32_t(std::floor(v/8))*4+2;};
        return {anchor(camera.x)-Side/2,anchor(camera.y)-Side/2,
                int32_t(std::floor(camera.z/4))*2+1-Depth/2};
    }
    static Vec3 position(ProbeGridKey key){return Vec3(float(key.x*Spacing),float(key.y*Spacing),float(key.z*Spacing));}
    static bool inside(int x,int y,int z){return unsigned(x)<Side&&unsigned(y)<Side&&unsigned(z)<Depth;}
    static unsigned index(int x,int y,int z){return x+Side*(y+Side*z);}
    ProbeGridKey key(unsigned i)const{return {origin.x+int(i%Side),origin.y+int(i/Side%Side),origin.z+int(i/(Side*Side))};}
    static unsigned offset(unsigned i){return (i%Side+i/(Side*Side)*Side)*Tile+i/Side%Side*(Tile+1)*Width;}
    const Texel* find(ProbeGridKey k)const{
        const int x=k.x-origin.x,y=k.y-origin.y,z=k.z-origin.z;
        if(!inside(x,y,z))return nullptr;
        const Texel* tile=&pixels[offset(index(x,y,z))];
        return tile[Tile*Width+3][1]?tile:nullptr;
    }
    // Nine visibility rows plus one row of current SH, flags and previous SH.
    // The full tile is packed off the render thread, ready for a pitched copy.
    void write(unsigned i,const Texel* prior,const Probe* probe){
        auto* tile=&pixels[offset(i)];
        auto* row=tile+Tile*Width;
        const auto* old=prior?prior+Tile*Width:nullptr;
        if(!probe){
            for(int y=0;y<=Tile;++y)std::copy_n(prior+y*Width,Tile,tile+y*Width);
        }else if(probe->valid&&probe->localVisibility){
            using LocalProbeVisibility::half;
            for(unsigned k=0;k<4;++k){
                row[0][k]=half(probe->sh[k].x);row[1][k]=half(probe->sh[k].y);row[2][k]=half(probe->sh[k].z);
            }
            row[3][0]=ProbeLocalVisibility::Uniform;
            for(unsigned k=0;k<ProbeLocalVisibility::Count;++k)
                tile[k/Tile*Width+k%Tile]=probe->localVisibility->texel(k);
        }
        // Coverage includes the one-cell apron on the open side. Restricting
        // it to upward hits would cut the light off at the lip of an arch.
        row[3][1]=ProbeLocalVisibility::Uniform;
        row[3][2]=old?old[3][0]:0;
        row[3][3]=old?ProbeLocalVisibility::Uniform:0;
        if(old)std::copy_n(old,3,row+4);
    }
    void accountMemory(NorthlightMemoryFootprint::Counter& memory)const{
        if(memory.visit(this))memory.vector(NorthlightMemoryFootprint::Probes,pixels);
    }
};

class DetailProbeLayer {
public:
    struct RefineStats {
        unsigned checks=0,reused=0,solved=0,remaining=0;
        unsigned gpuConsumed=0,gpuUnused=0;
        double beginMs=0,visibilityMs=0;
    };
private:
    using Volume=DetailProbeVolume;
    using Bank=std::shared_ptr<const Volume>;
    std::string map_;
    ProbeGridKey origin_{};
    uint64_t generation_=0;
    bool started_=false;
    Bank displayed_;
    std::shared_ptr<Volume> building_;
    std::vector<unsigned> pending_;

    template<class Covered> void begin(ProbeGridKey origin,uint64_t generation,const std::string& map,const Covered& covered,RefineStats* stats){
        if(map_!=map)displayed_.reset();
        started_=false;map_=map;generation_=generation;origin_=origin;
        building_.reset();pending_.clear();
        std::vector<uint8_t> needed(Volume::Count);
        for(int z=0;z<Volume::Depth;++z)for(int y=0;y<Volume::Side;++y)for(int x=0;x<Volume::Side;++x){
            const ProbeGridKey key{origin.x+x,origin.y+y,origin.z+z};
            if(!covered(Volume::position(key)))continue;
            for(int dz=-1;dz<=1;++dz)for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx)
                if(Volume::inside(x+dx,y+dy,z+dz))needed[Volume::index(x+dx,y+dy,z+dz)]=1;
        }
        for(unsigned i=0;i<Volume::Count;++i)if(needed[i]){
            if(!building_)building_=std::make_shared<Volume>(origin,generation,displayed_?displayed_->origin:origin);
            const auto* old=displayed_&&displayed_->generation==generation?displayed_->find(building_->key(i)):nullptr;
            if(old){building_->write(i,old,nullptr);if(stats)++stats->reused;}
            else pending_.push_back(i);
        }
        if(pending_.empty())displayed_=std::move(building_);
        started_=true;
    }
public:
    Bank atlas(const std::string& map)const{return map_==map?displayed_:nullptr;}
    void accountMemory(NorthlightMemoryFootprint::Counter& memory)const{
        if(displayed_)displayed_->accountMemory(memory);
        if(building_)building_->accountMemory(memory);
        memory.vector(NorthlightMemoryFootprint::Probes,pending_);
    }
    // Interrupted slices keep their work private. Only complete windows are
    // published, so the shader can address tiles relative to one exact origin.
    template<class Covered,class Solve,class Cancel,class Batch=std::nullptr_t>
    Bank run(Vec3 camera,uint64_t generation,const std::string& map,SolvePool* pool,
             const Covered& covered,const Solve& solve,const Cancel& cancel,unsigned budget=Volume::Count,RefineStats* stats=nullptr,Batch batch=nullptr) try {
        if(stats)*stats={};
        // Outside this range adjacent cells are indistinguishable as floats.
        for(float v:{camera.x,camera.y,camera.z})if(!(std::abs(v)<16777216.f))return {};
        const auto origin=Volume::start(camera);
        if(!started_||generation!=generation_||map_!=map||!(origin==origin_)){
            using Clock=std::chrono::steady_clock;
            const auto start=stats?Clock::now():Clock::time_point{};
            begin(origin,generation,map,covered,stats);
            if(stats){
                stats->checks=Volume::Count;
                stats->beginMs=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
            }
        }
        // A batch can supply a prefix of the pending stack. Commit it in
        // the same cancellable groups as the ordinary per-cell solver.
        std::vector<Probe> ready;
        unsigned next=0;
        while(!pending_.empty()&&budget&&!cancel()){
            unsigned count=std::min({unsigned(pending_.size()),budget,64u});
            if constexpr(!std::is_same_v<Batch,std::nullptr_t>){
                if(next==ready.size()){
                    ready.clear();next=0;
                    if(!batch(*building_,pending_,budget,ready))break;
                }
                if(!ready.empty())count=std::min(count,unsigned(ready.size())-next);
            }
            const auto work=[&](size_t j){
                const unsigned i=pending_[pending_.size()-1-j];
                const auto key=building_->key(i);
                const auto probe=[&]{
                    if constexpr(std::is_same_v<Batch,std::nullptr_t>)return solve(key,Volume::position(key));
                    else return solve(key,Volume::position(key),ready.empty()?nullptr:&ready[next+j]);
                }();
                building_->write(i,displayed_?displayed_->find(key):nullptr,&probe);
            };
            const auto workStart=stats?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
            if(pool)pool->run(count,work);
            else for(unsigned j=0;j<count;++j)work(j);
            if(stats)stats->visibilityMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-workStart).count();
            if(!ready.empty()){
                next+=count;
                if(stats)stats->gpuConsumed+=count;
            }
            if(stats)stats->solved+=count;
            pending_.resize(pending_.size()-count);budget-=count;
            if(pending_.empty())displayed_=std::move(building_);
        }
        if(stats){
            if(next<ready.size())stats->gpuUnused+=unsigned(ready.size()-next);
            stats->remaining=unsigned(pending_.size());
        }
        return displayed_;
    }catch(const std::bad_alloc&){
        // This optional window must not stop the regular GI worker on x86.
        // Drop the incomplete bank and retry on the next window or relight.
        building_.reset();displayed_.reset();
        std::vector<unsigned>().swap(pending_);
        started_=true;
        return {};
    }
    template<class Cancel,class Batch=std::nullptr_t>
    Bank refine(Vec3 camera,uint64_t generation,const std::string& map,SolvePool* pool,
                const BVH& geometry,const PreparedLighting& lighting,unsigned rays,const Cancel& cancel,unsigned budget,RefineStats* stats=nullptr,Batch batch=nullptr){
        const auto covered=[&](Vec3 p){
            const auto h=geometry.trace(p,Vec3(0,0,1),.02f,LocalProbeVisibility::Reach);
            return h.hit&&!h.backFace;
        };
        const auto solve=[&](ProbeGridKey key,Vec3 p,const Probe* supplied=nullptr){
            auto probe=supplied?*supplied:solveProbePrepared(geometry,p,lighting,rays,probeSeed(key));
            if(probe.valid)probe.localVisibility=LocalProbeVisibility::build(geometry,p);
            return probe;
        };
        return run(camera,generation,map,pool,covered,solve,cancel,budget,stats,batch);
    }
};
}
