// Exercise the internal scene builder without requiring a private MPQ or a particular disk cache.
#include "world/world_scene.cpp"
#include <cassert>

namespace water::world
{
ArchiveReader::ArchiveReader() : m_owner(std::this_thread::get_id()) {}
ArchiveReader::~ArchiveReader() = default;
ArchiveError ArchiveReader::Validate() const { return ArchiveError::None; }
ArchiveError ArchiveReader::Contains(const std::string&,const std::atomic<bool>&,bool) { return ArchiveError::Missing; }
ArchiveError ArchiveReader::Read(const std::string& name,const std::atomic<bool>&,ArchiveEntry& entry,std::size_t limit)
{
    if(name!="dbfilesclient\\gameobjectdisplayinfo.dbc")return ArchiveError::Missing;
    constexpr char path[]="fresh.wmo";
    const uint32_t rows[]={0x43424457,1,2,8,sizeof(path),1,0};
    if(limit<sizeof(rows)+sizeof(path))return ArchiveError::Budget;
    entry.name=name;
    entry.bytes.resize(sizeof(rows)+sizeof(path));
    std::memcpy(entry.bytes.data(),rows,sizeof(rows));
    std::memcpy(entry.bytes.data()+sizeof(rows),path,sizeof(path));
    return ArchiveError::None;
}
ArchiveError ArchiveReader::ReadSnapshot(const std::string&,const std::atomic<bool>&,ArchiveEntry&,std::size_t)
{ return ArchiveError::Missing; }
unsigned ArchiveReader::SourceCount() const { return 1; }
const ArchiveIdentity* ArchiveReader::Source(unsigned index) const
{
    static const ArchiveIdentity archive{L"fixture.mpq"};
    return index?nullptr:&archive;
}
std::size_t TexturePackReader::Bytes() const { return 1024; }
unsigned TextureStore::Bucket(const std::string& name) { return name.back()%Buckets; }
TexturePackLimits TextureStore::Limits() { return {}; }
TexturePackError TextureStore::Readable(const std::filesystem::path&) { return TexturePackError::None; }
std::filesystem::path TextureStore::Pack(const std::filesystem::path& root,unsigned bucket)
{ return root/std::to_wstring(bucket); }
unsigned bucketChanges=0;
TexturePackError TexturePackReader::Open(const std::filesystem::path& path,const std::string&,const std::atomic<bool>&)
{
    ++bucketChanges;
    if(path.parent_path()==L"missing")return TexturePackError::Missing;
    m_entries.resize(1);return TexturePackError::None;
}
const TexturePackEntry* TexturePackReader::Find(const TexturePackKey&,unsigned& index) const
{ index=0;return m_entries.empty()?nullptr:&m_entries.front(); }
TexturePackError TexturePackReader::Read(unsigned index,const std::atomic<bool>&,std::size_t,
                                         Texture& texture,TexturePackReadStats&)
{
    assert(index==0);
    texture.mips.push_back({1,1,{0,0,0,0}});
    return TexturePackError::None;
}

void MissingBuckets()
{
    ArchiveReader archives;
    std::atomic<bool> cancelled{false};
    TextureCache cache;
    Texture texture;ArchiveIdentity source;TexturePackReadStats stats;
    bucketChanges=0;
    assert(cache.OpenDirectory(archives,L"missing",cancelled,SceneWorkspaceBytes)==TexturePackError::None);
    for(unsigned i=0;i<32;++i){
        TexturePackKey key{"asset"+std::to_string(i%2)};
        assert(cache.Read(key,cancelled,SceneWorkspaceBytes,texture,source,stats)==TexturePackError::Missing);
    }
    assert(bucketChanges==2);
    assert(cache.OpenDirectory(archives,L"present",cancelled,SceneWorkspaceBytes)==TexturePackError::None);
    assert(cache.Read({"asset0"},cancelled,SceneWorkspaceBytes,texture,source,stats)==TexturePackError::None);
    assert(bucketChanges==3 && !texture.mips.empty());
}

void Import(unsigned sources,unsigned textures)
{
    ArchiveReader archives;
    std::atomic<bool> cancelled{false};
    Builder b{archives,cancelled,SceneBytes,SceneWorkspaceBytes};
    b.options.textureCacheDirectory=L"fixture";
    b.scene.sources.reserve(MaxSources);
    for(unsigned i=0;i<sources;++i)b.scene.sources.push_back({"source"+std::to_string(i),{}});
    auto& terrain=b.scene.region.Edit().terrain.emplace_back();
    for(unsigned i=0;i<textures;++i) {
        b.scene.textures.push_back({"texture"+std::to_string(i)});
        terrain.textures.push_back(i);
    }

    bucketChanges=0;
    const auto start=std::chrono::steady_clock::now();
    const bool success=b.Textures();
    const auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    std::fprintf(stderr,"%u sources, %u textures, %u bucket changes, %.3f ms\n",sources,textures,bucketChanges,ms);
    assert(bucketChanges<=10);
    assert(b.RetainedBytes()==b.scene.Bytes());
    if(sources+textures>MaxSources) {
        assert(!success && b.result.error==SceneError::Budget && b.result.asset=="texture0");
    } else {
        assert(success && b.result.textureCacheHits==textures && b.scene.sources.size()==sources+textures);
        for(unsigned i=0;i<textures;++i)assert(b.scene.textures[i].name=="texture"+std::to_string(i));
    }
}
bool ExtendPlacements()
{
    ArchiveReader archives;
    std::atomic<bool> cancelled{false};
    Builder b{archives,cancelled,SceneBytes,SceneWorkspaceBytes};
    b.options.streaming=true;b.options.buildings=true;b.options.region.map=0;
    b.options.liveDisplays[0]=1;
    b.scene.wmoSources.push_back({"resident.wmo"});
    const auto firstSource=unsigned(b.scene.wmoSources.size());
    auto& tile=b.scene.region.Edit().terrain.emplace_back().tile;
    tile.wmoModels={"resident.wmo","fresh.wmo","unrelated.wmo"};
    for(unsigned i=0;i<3;++i)tile.wmoInstances.emplace_back().model=i;
    b.FinishTiles();
    assert(b.LiveAssets() && b.scene.wmoSources.size()==2);
    const bool released=b.inputBytes==0;
    if(!released)std::fprintf(stderr,"FAIL: display DBC is still charged after LiveAssets\n");
    // The extension only needs the newly imported source. The resident and
    // unrelated placements must not consume this one-entry workspace.
    const auto limit=b.scene.Bytes()+sizeof(decltype(b.buildings)::Item);
    Builder tight{archives,cancelled,SceneBytes,limit};
    tight.scene=std::move(b.scene);tight.options=b.options;
    const bool indexed=tight.IndexPlacements(firstSource) && tight.buildings.items.size()==1 &&
        tight.buildings.items[0].source==firstSource && tight.buildings.items[0].index==1;
    if(!indexed)std::fprintf(stderr,"FAIL: extension charged unrelated placements\n");
    return released && indexed;
}

void PlaceAcrossTiles(std::size_t workspace)
{
    ArchiveReader archives;
    std::atomic<bool> cancelled{false};
    Builder b{archives,cancelled,SceneBytes,workspace};
    b.options.streaming=true;b.options.buildings=true;b.options.region.map=0;
    b.scene.modelSources.push_back({"prop.m2",0});
    b.scene.wmoSources.push_back({"building.wmo",{1,2}});
    b.scene.models.resize(3);
    auto& region=b.scene.region.Edit();
    region.terrain.resize(2);
    for(auto& terrain:region.terrain){
        auto& tile=terrain.tile;
        tile.models={"prop.m2"};
        tile.wmoModels={"building.wmo"};
        auto& p=tile.placements.emplace_back();
        p.uid=1;p.pose.position={17000,1,17000};p.pose.rotation[2]=30;
        auto& w=tile.wmoInstances.emplace_back();
        w.uid=2;w.pose=p.pose;
        tile.placements.emplace_back(); // Outside the streaming window.
    }
    b.FinishTiles();
    const auto initial=b.scene.Bytes();
    if(workspace==0){
        Builder tight{archives,cancelled,SceneBytes,initial};
        tight.options=b.options;tight.scene=std::move(b.scene);
        assert(tight.Fits());
        assert(!tight.IndexPlacements() && tight.result.error==SceneError::Budget);
        assert(tight.props.items.empty() && tight.buildings.items.empty());
        return;
    }
    assert(b.IndexPlacements());
    assert(b.props.items.size()==2 && b.buildings.items.size()==2);
    assert(b.RetainedBytes()==initial && b.ScratchBytes()>0);
    assert(b.result.peakWorkspaceBytes==initial+b.ScratchBytes());
    assert(b.ModelDetail(b.scene.models[0].geometry->mesh,0u)==0);
    assert(b.BuildingDetail(0,b.scene.models[1].geometry->mesh)==0);
    assert(b.Instances());
    assert(region.instances.size()==3);
    std::array<float,16> expected{};
    assert(PlacementMatrix(region.terrain[0].tile.placements[0].pose,expected));
    for(unsigned i=0;i<region.instances.size();++i)
        assert(region.instances[i].model==i && region.instances[i].transform==expected);
    assert(b.RetainedBytes()==b.scene.Bytes());
}
}

int main()
{
    using namespace water::world;
    MissingBuckets();
    for(int i=0;i<3;++i)Import(MaxSources-1024,1024);
    Import(MaxSources,1);
    PlaceAcrossTiles(0);
    PlaceAcrossTiles(SceneWorkspaceBytes);
    return ExtendPlacements()?0:1;
}
