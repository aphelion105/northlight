#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <future>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace NorthlightGI {
struct Vec3 {float x,y,z;};
struct BVH {bool roof;};
}
using Points=std::vector<NorthlightGI::Vec3>;
const Points roof{{-1,-1,1},{1,-1,1},{0,1,1}},clear{{4,-1,1},{6,-1,1},{5,1,1}};
std::promise<void> release,started,finish;
auto gate=release.get_future().share();
std::atomic<unsigned> builds{};
namespace NorthlightMenuBackdrop {
// A single horizontal triangle over the origin or translated clear of it.
std::shared_ptr<const NorthlightGI::BVH> buildTriangleBvh(const Points& points,bool){
    if(++builds==1)gate.wait();
    if(points[0].x==10)throw std::runtime_error("controlled build failure");
    if(points[0].x==11)return {};
    if(points[0].x==12){started.set_value();finish.get_future().wait();}
    return std::make_shared<NorthlightGI::BVH>(NorthlightGI::BVH{points.at(0).x<0});
}
}
#include "menu_geometry_state.h"

int main(){
    MenuGeometryCapture g;
    g.beginScene(1);
    assert(!g.update("A",1,1000)&&g.recording);
    const auto first=g.capture;
    g.append(first,roof);
    assert(!g.update("A",1,1001)&&g.pending.valid());
    g.beginScene(2); // Dry B never asks for weather.
    g.beginScene(3);
    assert(!g.update("A",3,1003)&&g.recording);
    g.append(first,roof); // Late draw from a previous packet.
    assert(g.captured.empty());
    g.append(g.capture,clear);
    release.set_value();
    g.pending.wait();
    assert(!g.update("A",3,1004)&&g.pending.valid());
    g.pending.wait();
    const auto a=g.update("A",3,1005);
    const auto fresh=NorthlightMenuBackdrop::buildTriangleBvh(clear,true);
    assert(a&&a->bvh->roof==fresh->roof);
    assert(!g.update("A",1,1006));

    // At the normal 250 ms cadence an identical capture keeps the shelter
    // answer. A different pose cannot use either the old mesh or its answer.
    const auto count=builds.load();
    assert(g.update("A",3,1253)==a&&g.recording);
    g.append(g.capture,clear);
    assert(g.update("A",3,1254)==a&&!g.pending.valid()&&builds==count);
    assert(g.update("A",3,1503)==a);
    g.append(g.capture,roof);
    assert(!g.update("A",3,1504));
    g.pending.wait();
    const auto changed=g.update("A",3,1505);
    assert(changed&&changed->bvh->roof&&changed->shelterKey!=a->shelterKey);
    assert(g.update("A",3,1753)==changed);
    assert(!g.update("A",3,1754)&&!g.pending.valid()); // Empty capture.
    uint64_t now=2003;
    for(float x:{10.f,11.f}){
        assert(!g.update("A",3,now));
        auto bad=clear;bad[0].x=x;
        g.append(g.capture,bad);
        assert(!g.update("A",3,now+1));
        g.pending.wait();
        assert(!g.update("A",3,now+2)&&!g.pending.valid());
        now+=250;
    }

    // Two actor draws can individually fit at lookup and overflow at append.
    // The first draw alone would falsely report an unobstructed sky.
    const auto beforeOverflow=builds.load();
    const Points full(MenuGeometryCapture::MaxTriangles*3,roof[0]);
    assert(!g.update("A",3,now));
    const auto packet=g.capture;
    assert(g.fits(full.size()));
    g.append(packet,clear);
    assert(!g.fits(full.size()));
    g.append(packet,full);
    g.append(packet,clear);
    assert(!g.update("A",3,now+1)&&!g.pending.valid()&&builds==beforeOverflow);
    assert(!g.update("A",3,now+250));
    g.append(g.capture,roof);
    g.append(packet,full);
    g.reject(packet);
    assert(!g.update("A",3,now+251)&&g.pending.valid());
    g.pending.wait();
    auto recovered=g.update("A",3,now+252);
    assert(recovered&&recovered->bvh->roof);
    // A confirmed actor read failure invalidates both prior mesh and partial packet.
    assert(g.update("A",3,now+500)==recovered);
    g.append(g.capture,clear);
    g.reject(g.capture);
    assert(!g.update("A",3,now+501)&&!g.pending.valid());

    // Destruction drains the running job, which owns its vertices independently.
    auto dying=std::make_unique<MenuGeometryCapture>();
    dying->beginScene(1);
    dying->update("A",1,1000);
    auto blocked=clear;blocked[0].x=12;
    dying->append(dying->capture,blocked);
    dying->update("A",1,1001);
    started.get_future().wait();
    std::weak_ptr<const Points> vertices=dying->vertices;
    dying->beginScene(2);
    assert(!vertices.expired());
    auto teardown=std::async(std::launch::async,[owner=std::move(dying)]() mutable{owner.reset();});
    finish.set_value();
    teardown.get();
    assert(vertices.expired());
    std::puts("PASS menu geometry generation, pose revision, conservative failure and teardown");
}
