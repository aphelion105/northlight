#pragma once

// Included inside the Vulkan layer namespace. Access under Geometry::lock.
// The build owns only an immutable vertex packet, never the device or the lock.
struct MenuGeometryCapture {
    using Points=std::vector<NorthlightGI::Vec3>;
    using Bvh=std::shared_ptr<const NorthlightGI::BVH>;
    struct Mesh {Bvh bvh;std::string shelterKey;};
    static constexpr size_t MaxTriangles=16384;

    uint64_t generation=0,capture=0,due=0;
    bool recording=false;
    Points captured;
    std::shared_ptr<const Points> vertices;
    std::shared_ptr<const Mesh> published;
    uint64_t revision=0,building=0;
    std::future<Bvh> pending;

    void invalidate(){vertices.reset();published.reset();}
    void beginScene(uint64_t next){
        if(next<=generation)return;
        generation=next;due=0;recording=false;captured.clear();
        invalidate(); // Do not drop a running async future on the recording thread.
    }
    bool fits(size_t count)const{return count<=MaxTriangles*3-captured.size();}
    void reject(uint64_t packet){
        if(!recording||packet!=capture)return;
        recording=false;captured.clear();invalidate();
    }
    void append(uint64_t packet,const Points& triangles){
        if(!recording||packet!=capture)return;
        if(!fits(triangles.size()))return reject(packet);
        captured.insert(captured.end(),triangles.begin(),triangles.end());
    }
    std::shared_ptr<const Mesh> update(const std::string& scene,uint64_t epoch,uint64_t now){
        if(epoch!=generation)return {};
        if(recording){
            recording=false;
            if(captured.size()<3)invalidate();
            else if(!vertices||!std::equal(captured.begin(),captured.end(),vertices->begin(),vertices->end(),
                        [](const auto& a,const auto& b){return a.x==b.x&&a.y==b.y&&a.z==b.z;})){
                invalidate();
                revision=capture;
                try{vertices=std::make_shared<const Points>(std::move(captured));}
                catch(const std::bad_alloc&){}
            }
        }
        // Keep only the newest packet while a superseded build finishes.
        if(pending.valid()&&pending.wait_for(std::chrono::seconds(0))==std::future_status::ready){
            const bool current=vertices&&building==revision;
            try{
                auto result=pending.get();
                if(current){
                    if(result)published=std::make_shared<Mesh>(Mesh{std::move(result),scene+"#"+std::to_string(revision)});
                    else invalidate();
                }
            }catch(const std::exception&){if(current)invalidate();}
        }
        if(vertices&&!published&&!pending.valid()){
            building=revision;
            try{
                pending=std::async(std::launch::async,[points=vertices]{
                    return NorthlightMenuBackdrop::buildTriangleBvh(*points,true);
                });
            }catch(const std::exception&){invalidate();}
        }
        if(now>=due){
            ++capture;recording=true;captured.clear();due=now+250;
        }
        return published;
    }
};
