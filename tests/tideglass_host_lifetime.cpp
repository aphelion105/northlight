#include <cassert>
#include <chrono>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>
#include "client/liquid.h"
#include "base/log.h"
#include "host_settings.h"
#include "liquid_draw.h"
#include "surface_depth.h"
#include "screen_pass.h"
// Give the fixture direct access to private ownership slots without changing
// production ABI or loading a water DLL or a real device.
#define private public
#include "northlight/water_bridge.h"
#include "client/ground.h"
#undef private
#include "client/ground.cpp"
#include "frame/frame_snapshot.h"

void LogWrite(LogLevel, const char*, ...) {}

struct Texture final:IDirect3DTexture9 {
    ULONG refs=1, probes=0;
    D3DPOOL pool=D3DPOOL_MANAGED;
    DWORD pixels[16]{};
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID,void** out) noexcept override{*out=this;++probes;AddRef();return S_OK;}
    ULONG STDMETHODCALLTYPE AddRef() noexcept override{return ++refs;}
    ULONG STDMETHODCALLTYPE Release() noexcept override{assert(refs>1);return --refs;}
    HRESULT STDMETHODCALLTYPE GetDevice(IDirect3DDevice9**) noexcept override{assert(false);return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID,const void*,DWORD,DWORD) noexcept override{assert(false);return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID,void*,DWORD*) noexcept override{assert(false);return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE FreePrivateData(REFGUID) noexcept override{assert(false);return E_NOTIMPL;}
    DWORD STDMETHODCALLTYPE SetPriority(DWORD) noexcept override{assert(false);return 0;}
    DWORD STDMETHODCALLTYPE GetPriority() noexcept override{assert(false);return 0;}
    void STDMETHODCALLTYPE PreLoad() noexcept override{assert(false);}
    D3DRESOURCETYPE STDMETHODCALLTYPE GetType() noexcept override{return D3DRTYPE_TEXTURE;}
    DWORD STDMETHODCALLTYPE SetLOD(DWORD) noexcept override{assert(false);return 0;}
    DWORD STDMETHODCALLTYPE GetLOD() noexcept override{assert(false);return 0;}
    DWORD STDMETHODCALLTYPE GetLevelCount() noexcept override{return 1;}
    HRESULT STDMETHODCALLTYPE SetAutoGenFilterType(D3DTEXTUREFILTERTYPE) noexcept override{assert(false);return E_NOTIMPL;}
    D3DTEXTUREFILTERTYPE STDMETHODCALLTYPE GetAutoGenFilterType() noexcept override{assert(false);return D3DTEXF_NONE;}
    void STDMETHODCALLTYPE GenerateMipSubLevels() noexcept override{assert(false);}
    HRESULT STDMETHODCALLTYPE GetLevelDesc(UINT level,D3DSURFACE_DESC* out) noexcept override{assert(!level&&out);*out={};out->Width=out->Height=4;out->Format=D3DFMT_A8R8G8B8;out->Pool=pool;return D3D_OK;}
    HRESULT STDMETHODCALLTYPE GetSurfaceLevel(UINT,IDirect3DSurface9**) noexcept override{assert(false);return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE LockRect(UINT,D3DLOCKED_RECT* lock,const RECT*,DWORD) noexcept override{*lock={16,pixels};return S_OK;}
    HRESULT STDMETHODCALLTYPE UnlockRect(UINT) noexcept override{return S_OK;}
    HRESULT STDMETHODCALLTYPE AddDirtyRect(const RECT*) noexcept override{assert(false);return E_NOTIMPL;}
};

struct State final : IDirect3DStateBlock9 {
    ULONG refs = 2;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) noexcept override { return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() noexcept override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() noexcept override { return --refs; }
    HRESULT STDMETHODCALLTYPE GetDevice(IDirect3DDevice9**) noexcept override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Capture() noexcept override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Apply() noexcept override { return E_NOTIMPL; }
};

static void checkShore()
{
    const float eye[3]{};
    auto floor=[](float x,float,float,float,float& z){z=x<0?-0.08f:0.08f;return true;};
    auto liquid=[](float x,float,float,float,float& z){z=0;return x<0;};
    auto ordinary=[](float,float,float,float,float&){return false;};
    auto map=std::make_unique<GroundMap>(GroundMap::kCellSize,false,true);
    map->Update(eye,floor,liquid,60,true,ordinary);
    auto frozen=map->Snapshot();
    const auto* edge=frozen->Swash();
    const unsigned i=(GroundMap::kCells/2)*GroundMap::kCells+unsigned(-map->Origin()[0]/GroundMap::kCellSize+.5f);
    assert(edge && edge[i-1].distance==0 && edge[i].distance>0 && edge[i].height==0 && edge[i+6].distance<0);
    map->ShiftDerived(1,0);
    assert(map->Swash()[i-1].distance==edge[i].distance && map->Swash()[GroundMap::kCells-1].distance<0);
    map->Clear();
    assert(!map->Swash() && edge[i].distance>0);
    map->Update(eye,floor,liquid,60,false,[](float,float,float,float,float&){return true;});
    assert(!map->Swash() || map->Swash()[i].distance<0);
}

static void checkGround()
{
    checkShore();
    using namespace std::chrono_literals;
    auto map = std::make_unique<GroundMap>();
    map->m_worker = std::make_unique<GroundMap::Worker>(*map);
    auto& w = *map->m_worker;
    int checked = 0;
    for (int i = 0; i < 20 && checked < 3; ++i) {
        w.Submit(true, 0, 0);
        // Pause the consumer inside the predicate-to-wait window. Once the
        // worker has dequeued the job, publishing here would lose the wakeup.
        for (;;) {
            std::unique_lock<std::mutex> lock(w.mutex);
            if (!w.queued) {
                if (!w.done.load()) {
                    std::this_thread::sleep_for(50ms);
                    assert(!w.done.load());
                    ++checked;
                }
                break;
            }
            lock.unlock();
            std::this_thread::yield();
        }
        map->FinishPreparation();
        assert(!w.pending && w.done.load());
    }
    assert(checked != 0);
}

static void checkApi(bool scene, unsigned abi)
{
    WaterHostLiquidAPI liquids{};
    liquids.abi = abi;
    liquids.size = abi == 6 ? offsetof(WaterHostLiquidAPI, scene_before) :
                   abi < 9 ? offsetof(WaterHostLiquidAPI, observe_draw) : sizeof(liquids);
    liquids.observe = [](WaterHostContext*, WaterHostStamp, WaterHostLiquidKind kind) {
        assert(kind == WaterHostLiquidMagma);
        return 1;
    };
    if (abi >= 9)
        liquids.observe_draw = [](WaterHostContext*, WaterHostStamp, WaterHostLiquidKind, const float* box) {
            assert(box && *box == 9.f);
            return 1;
        };
    WaterHostAPI api{};
    api.destroy = [](WaterHostContext*) { return 1; };
    WaterHostPasses passes;
    passes.m_context = reinterpret_cast<WaterHostContext*>(&api);
    passes.m_api = &api;
    passes.m_stamp.session = 1;
    passes.m_liquidAPI = &liquids;
    if (scene) {
        IDirect3DTexture9 *colour = nullptr, *depth = nullptr;
        assert(!passes.SceneBeforeLiquid(colour, depth));
        assert(!colour && !depth);
        if (abi >= 7) {
            liquids.scene_before = [](WaterHostContext*, WaterHostStamp, IDirect3DTexture9**, IDirect3DTexture9**) { return 1; };
            assert(passes.SceneBeforeLiquid(colour, depth));
        }
    } else {
        const float bounds[6]{9.f};
        assert(passes.ObserveLiquid(WaterHostLiquidMagma, bounds));
    }
}

static void checkCache(bool managed)
{
    Texture textures[512];
    LiquidClassifier classifier;
    for (auto& texture : textures) {
        texture.pool = managed ? D3DPOOL_MANAGED : D3DPOOL_DEFAULT;
        classifier.Classify(&texture);
        classifier.Classify(&texture);
        assert(texture.probes == 1);
    }
    assert(textures[0].refs == 1);
    assert(textures[511].refs == 2);
    classifier.ReleaseAll();
    for (auto& texture : textures) assert(texture.refs == 1);
}

// Both D3D11 archive lights (float) and live client lights (double) must
// preserve the same cutoff and tie order used when layering the colours.
template<class T> void checkLightOrder()
{
    struct Candidate { unsigned index; T distance, outside; };
    std::vector<Candidate> lights;
    for (unsigned i = 20; i > 0; --i) lights.push_back({i, T(i % 3), T(i % 4)});
    auto expected = lights;
    std::sort(expected.begin(), expected.end(), [](const Candidate& a, const Candidate& b) {
        return a.outside == b.outside ? a.index < b.index : a.outside < b.outside;
    });
    expected.resize(NativeLiquidFrame::MaxStyleLights);
    std::stable_sort(expected.begin(), expected.end(), [](const Candidate& a, const Candidate& b) {
        return a.distance > b.distance;
    });
    NativeLiquidFrame::SelectStyleLights(lights);
    assert(lights.size() == expected.size());
    for (size_t i = 0; i < lights.size(); ++i) assert(lights[i].index == expected[i].index);
}

// Synthetic 12340 data, including two compressed bands and a multi-kind
// animated ramp. The reader counts process crossings without a running client.
static void checkCapture()
{
    checkLightOrder<float>();
    checkLightOrder<double>();
    std::vector<unsigned char> data(0xe00000);
    auto put = [&](size_t p, uint32_t v) { std::memcpy(&data[p], &v, 4); };
    put(0xd39008, 1); put(0xd3900c, 100); put(100, 200); put(200 + 7 * 4, 1);
    put(0xaf49bc + 12, 18); put(0xaf49bc + 32, 500);
    put(500 + 16 * 4, 1000); put(500 + 18 * 4, 1500);
    data[0xc5dea0] = 1;
    for (unsigned i : {16u, 18u}) {
        // id, count=1, time=0, RGB=0, with byte runs across word boundaries.
        unsigned char row[] = {static_cast<unsigned char>(i), 0, 0, 1, 1, 0, 0, 129};
        std::memcpy(&data[i == 16 ? 1000 : 1500], row, sizeof row);
    }
    put(0xad4064 + 12, 15); put(0xad4064 + 32, 2000);
    put(0xd43b18, 16); put(0xd43b1c, 3000);
    put(0xcd8794, 1);
    std::strcpy(reinterpret_cast<char*>(&data[4000]), "ProceduralOceanDepthTex");
    for (unsigned id : {1u, 2u, 15u}) {
        const auto row = 5000 + id * 200, material = 10000 + id * 1200;
        put(2000 + id * 4, row); put(row, id);
        put(row + 12, id == 1 ? 0 : id == 2 ? 3 : 2);
        put(row + 64, 4000);
        put(3000 + id * 4, material); put(material + 0x380, 1);
        put(material + 0x384, 30000 + id * 4); put(30000 + id * 4, 31000 + id * 100);
        put(31000 + id * 100 + 68, 34000 + id * 100);
        put(34000 + id * 100 + 56, id == 15 ? 11 : 22);
    }
    unsigned reads = 0;
    auto read = [&](uintptr_t address, void* dst, size_t bytes) {
        ++reads;
        if (address >= data.size() || bytes > data.size() - address) return false;
        std::memcpy(dst, data.data() + address, bytes);
        return true;
    };
    water::client12340::LiquidSource source(read);
    auto capture = [&] { return source.Capture([](uintptr_t p) { return p; }); };
    auto first = capture();
    assert(first.baseKnown && first.camera == LiquidKind::Water);
    assert(first.Lists(22) && first.Find(22) == LiquidKind::Unknown);
    int style = -1;
    assert(first.Find(11, &style) == LiquidKind::Magma && style == NativeLiquidFrame::FelMagma);
    const unsigned cold = reads;
    reads = 0;
    auto second = capture();
    assert(second.camera == first.camera && second.baseKnown);
    std::fprintf(stderr, "Liquid reader calls: cold %u, warm %u\n", cold, reads);
    assert(cold < 64 && reads < cold);
    put(0xcd8794, 2);
    assert(capture().camera == LiquidKind::Slime);
    assert(second.textures.size() == 2 && second.textures.front().identity == 11);

    FrameInputs input{};
    assert(!input.Liquids().known);
    input.nativeLiquids = std::make_shared<const NativeLiquidFrame>(std::move(second));
    const auto snapshot = water::FrameSnapshot::Capture(input);
    assert(snapshot && &snapshot->Inputs().Liquids() == input.nativeLiquids.get());
    input.nativeLiquids.reset();
    assert(snapshot->Inputs().Liquids().Find(11) == LiquidKind::Magma);

    // Replacing a DBC row invalidates the cached static type without losing
    // the immutable, queued result. The host map still runs on each capture.
    put(2000 + 2 * 4, 8000);
    put(8000, 2); put(8000 + 12, 2);
    const auto moved = source.Capture([](uintptr_t p) { return p + 1; });
    assert(moved.camera == LiquidKind::Magma && !moved.Lists(11) && moved.Lists(12));
    assert(snapshot->Inputs().Liquids().Lists(11));

    // A compact row packed against a page boundary remains readable when
    // the adjacent padding cannot be prefetched.
    auto edgeRead = [&](uintptr_t address, void* dst, size_t bytes) {
        if (address == 1000 && bytes > 8) return false;
        return read(address, dst, bytes);
    };
    water::client12340::LiquidSource edgeSource(edgeRead);
    assert(edgeSource.CaptureView(1).baseKnown);
    // A short, ordinary name can end on the last readable byte of the table.
    constexpr char shortName[] = "lake";
    const auto tail = data.size() - sizeof shortName;
    std::memcpy(data.data() + tail, shortName, sizeof shortName);
    put(5200 + 64, static_cast<uint32_t>(tail));
    water::client12340::LiquidSource shortSource(read);
    assert(shortSource.CaptureView(1).camera == LiquidKind::Water);
    NativeLiquidFrame merged;
    merged.textures = {{5, LiquidKind::Magma, true}, {5, LiquidKind::Magma, false}};
    merged.IndexTextures();
    style = -1;
    assert(merged.Find(5, &style) == LiquidKind::Magma && style == -1);
}

int main(int argc, char** argv)
{
    SetErrorMode(SEM_NOGPFAULTERRORBOX);
    assert(argc == 2);
    const char* test = argv[1];
    if (!std::strcmp(test, "capture")) checkCapture();
    else if (!std::strcmp(test, "ground")) checkGround();
    else if (!std::strncmp(test, "observe", 7)) checkApi(false, test[7] - '0');
    else if (!std::strncmp(test, "scene", 5)) checkApi(true, test[5] - '0');
    else if (!std::strcmp(test, "bridge")) {
        State state;
        {
            NorthlightWaterBridge bridge;
            bridge.m_finalState = &state;
            northlightTracePasses = &bridge.m_passes;
        }
        assert(state.refs == 1 && !northlightTracePasses);
    } else checkCache(!std::strcmp(test, "managed"));
}
