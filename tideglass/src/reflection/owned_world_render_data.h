#pragma once
// A loaded world scene made ready to draw: each terrain tile's buffers and alpha atlas, and the bounds and instance
// groups that let a receiving water reject what it cannot reflect. Prepared off the render thread, before any GPU work.
#include "world/world_scene.h"
#include "reflection/owned_receiver_views.h"
#include <atomic>

namespace water
{
// Only the preparation worker writes these sections. Draws use GPU buffers;
// a partial upload or device reset borrows just the requested source range.
struct OwnedTerrainView {
    OwnedTerrainView()=default;
    OwnedTerrainView(const OwnedTerrainView&)=delete;
    OwnedTerrainView& operator=(const OwnedTerrainView&)=delete;
    ~OwnedTerrainView();
    const uint8_t* Read(void* section,std::size_t offset,std::size_t bytes);
private:
    const void* base=nullptr;
};
struct OwnedTerrainRenderData
{
    std::vector<float> waterHeights; // one per retained vertex, established vertical warp
    std::vector<uint32_t> vertexOffsets; // cell starts plus terminal size
    std::vector<uint8_t> alphaAtlas; // BGRA: layer 3/2/1 and source shadow, packed admitted cells
    unsigned alphaWidth=0,alphaHeight=0;
#if defined(_WIN32) && !defined(_WIN64)
    std::shared_ptr<void> upload;
    std::size_t packedAlpha=0,packedVertices=0;
    std::size_t UploadBytes() const { return packedAlpha+packedVertices; }
    std::size_t AlphaSize() const { return upload?packedAlpha:alphaAtlas.size(); }
    bool Packed() const { return bool(upload); }
#else
    std::size_t UploadBytes() const { return 0; }
    std::size_t AlphaSize() const { return alphaAtlas.size(); }
    bool Packed() const { return false; }
#endif
    const uint8_t* Alpha(OwnedTerrainView& view,std::size_t offset,std::size_t bytes) const;
    const uint8_t* Vertices(OwnedTerrainView& view,std::size_t first,std::size_t count) const;
    std::vector<std::array<float,4>> alphaRects; // UV origin and span to texel centres
    std::vector<std::array<float,6>> reflectedBounds,sourceBounds;
    std::array<float,6> sourceExtent={};
    // Four-by-four source-cell groups allow conservative rejection before the
    // material-ordered cell loop, preserving its batching and draw order.
    static constexpr unsigned GroupCount=16;
    static unsigned Group(unsigned x,unsigned y){return (y/4)*4+x/4;}
    std::array<std::array<float,6>,GroupCount> sourceGroups={};
    uint16_t groupMask=0;
};
// Static instances in a spatial bucket. One conservative test can reject all
// its copies for a small receiver; accepted copies still use the exact test.
struct OwnedInstanceGroup
{
    std::array<float,6> bounds={};
    std::vector<unsigned> instances;
};
struct OwnedWorldRenderData
{
    std::vector<OwnedTerrainRenderData> terrain;
    std::vector<float> instanceHeights;
    std::vector<OwnedInstanceGroup> instanceGroups;
    OwnedWaterReceivers receivers;
    std::vector<OwnedReceiverView> views;
    std::vector<OwnedReceiverVertex> receiverVertices;
    unsigned receiverBody=OwnedWaterReceivers::Missing;
    bool horizontalReceiver=false;
    float receiverHeight=0;
    std::size_t workspaceReservationBytes = 0;
    bool HasHorizontalView()const {
        return horizontalReceiver || std::any_of(views.begin(),views.end(),[](const auto& view){return view.horizontal;});
    }
    std::size_t Bytes() const;
};
// Called on a complete, exclusively owned candidate before publication.
std::size_t CompactOwnedTerrain(world::WorldScene& scene,OwnedWorldRenderData& data);
std::size_t ShareOwnedTexturePixels(world::WorldScene& scene,const world::WorldScene& previous);
enum class OwnedWorldDataResult { Ready, Cancelled, Invalid, Budget };
// CPU worker only. Optional SHA-256 identities never replace source validation;
// missing crypto support leaves zero keys and the ordinary upload path intact.
bool PrepareOwnedTextureKeys(world::WorldScene&,const std::atomic<bool>&,bool extension=false);
// Append optional far silhouettes after mandatory scenery/derived data fit. A
// missing, malformed or over-budget WDL never rejects the usable detailed scene.
void PrepareOwnedWorldHorizon(world::ArchiveReader&,world::WorldScene&,const OwnedWorldRenderData&,
                             const std::atomic<bool>&,world::SceneResult&);
// CPU worker only, before immutable publication. Reuses WaterHeightField for
// terrain/rigid-object placement; no camera, game pointers or D3D calls. Consumes
// raw layer alpha and shadow masks after their atlas is built. Caller exclusively owns the candidate
// asset scene and discards it on failure; accepted/active scenes are never edited.
OwnedWorldDataResult PrepareOwnedWorldRenderData(world::WorldScene& scene, const std::atomic<bool>& cancelled,
                                OwnedWorldRenderData& output, std::size_t residentLimit=world::SceneBytes,
                                std::size_t workspaceLimit=world::SceneWorkspaceBytes,const float* receiver=nullptr);
}
