#include "render/ripple_grid.h"
#include <cstdio>

namespace fixture
{
struct FrameInputs {};
struct Config {};
enum class LiquidKind { Magma, Slime, Fade };
struct NativeLiquidFrame { enum { FelMagma = 1 }; };
constexpr unsigned kFrameConstants = 9;
struct IDirect3DTexture9 {};
struct IDirect3DSurface9 {
    inline static bool msaa = false;
    HRESULT GetDesc(D3DSURFACE_DESC* desc) { desc->Width = desc->Height = 256;
        desc->MultiSampleType = msaa ? D3DMULTISAMPLE_4_SAMPLES : D3DMULTISAMPLE_NONE; return S_OK; }
};
struct IDirect3DDevice9 {
    unsigned passes = 0, draws = 0;
    bool rejectClear = false, rejectUndo = false;
    bool fail = false, mrt = true, failFirst = false, partial = false, rejectPartial = false;
    HRESULT SetViewport(const D3DVIEWPORT9*) { return S_OK; }
    HRESULT SetPixelShaderConstantF(UINT, const float*, UINT) { return S_OK; }
    HRESULT Clear(DWORD, const D3DRECT*, DWORD, DWORD, float, DWORD) { return rejectClear ? E_FAIL : S_OK; }
    HRESULT CreateTexture(UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DTexture9**, HANDLE*) { return E_FAIL; }
    HRESULT SetRenderState(D3DRENDERSTATETYPE, DWORD) { return S_OK; }
    HRESULT SetRenderTarget(DWORD, IDirect3DSurface9*) { return S_OK; }
};
struct SavedTargets {
    IDirect3DSurface9 source;
    IDirect3DSurface9* color[1] = {&source};
    explicit SavedTargets(bool&) {}
    bool Restore() { return true; }
};
struct DeferredSurface {
    IDirect3DTexture9 *depth{}, *stock{}, *fade{};
    RECT area{};
    bool thisFrame{}, outdoorThisFrame{}, areaWhole{}, fadeThisFrame{}, fadeKept{};
};
struct Renderer {
    IDirect3DTexture9 snapshot;
    IDirect3DTexture9 *m_snapshot = &snapshot, *m_surfaceBaseDepth{}, *m_sceneWithWater{}, *m_sceneBefore{};
    bool m_snapshotValid = true, m_sceneValid = true, m_passRestoreFailed{}, m_buildingSlime{}, m_slimeCaptured{};
    int m_slimeCapturePs{}, m_slimeUndoPs{};
    DeferredSurface m_slime;
    struct {
        DeferredSurface surface;
        bool ordinarySeen{}, felSeen{};
        struct { int captures{}; } work;
    } m_lava;
    bool CaptureAndUndoSurface(IDirect3DDevice9*, IDirect3DTexture9*, IDirect3DSurface9*, const FrameInputs&,
                               const Config&, bool, LiquidKind, bool, const RECT*, int);
    bool Skip(const char*) { return false; }
    bool BeginPass(IDirect3DDevice9* dev, IDirect3DSurface9*, SavedTargets&) { ++dev->passes; return true; }
    template<class... T> bool BuildFrameConstants(T&&...) { return true; }
    template<class... T> bool EnsureDeferredTargets(T&&...) { return true; }
    bool CopyToTexture(IDirect3DDevice9* dev, IDirect3DSurface9*, IDirect3DTexture9*, const RECT* area = nullptr) {
        dev->partial = area != nullptr;
        return !dev->partial || !dev->rejectPartial;
    }
    bool SetTarget(IDirect3DDevice9* dev, IDirect3DTexture9*, DWORD slot = 0) { return !slot || dev->mrt; }
    template<class... T> HRESULT BindPixelShader(T&&...) { return S_OK; }
    bool BindPointTexture(IDirect3DDevice9* dev, int, IDirect3DTexture9*) { return !dev->rejectUndo || !dev->draws; }
    template<class... T> void WriteDepthAlways(T&&...) {}
    HRESULT DrawScreenArea(IDirect3DDevice9* dev, const RECT*) { ++dev->draws; return dev->fail || (dev->failFirst && dev->draws == 1) ? E_FAIL : S_OK; }
};
#include "capture_method.inl"

int run()
{
    int errors = 0;
    auto expect = [&](bool ok, const char* message) {
        if (!ok) { std::puts(message); ++errors; }
    };
    using namespace ripples;
    WaterMover movers[kWaterMaxMovers + 4]{};
    for (auto& m : movers) m.radius = 1;
    struct { float rows[kRippleRows][4]; float guard[4][4]; } block{};
    for (int count : {-1, kWaterMaxMovers + 4}) {
        StepRows(block.rows, WaterPhysics(0), {}, {}, 0, 0, movers, count);
        expect(block.rows[2][0] == std::clamp(count, 0, kWaterMaxMovers), "invalid mover count uploaded");
        expect(block.guard[0][0] == 0, "mover packing overwrote guard");
    }
    Renderer r;
    IDirect3DDevice9 dev;
    IDirect3DSurface9 z;
    auto capture = [&](const RECT* area) {
        return r.CaptureAndUndoSurface(&dev, &r.snapshot, &z, {}, {}, false, LiquidKind::Slime, false, area, 0);
    };
    RECT empty{}, bounds{100,100,200,200}, other{20,30,110,130};
    capture(&empty);
    expect(!dev.passes && !r.m_slime.thisFrame, "empty capture published or submitted");
    expect(capture(&bounds) && EqualRect(&r.m_slime.area, &bounds), "empty rectangle enlarged union");
    expect(dev.draws == 1, "paired capture took more than one draw");
    dev.fail = true;
    expect(!capture(&other) && EqualRect(&r.m_slime.area, &bounds), "failed capture enlarged union");
    r.m_slime = {};
    expect(!capture(&bounds) && !r.m_slime.thisFrame, "failed draw published");
    dev.fail = false;
    expect(capture(&bounds) && capture(&other) && r.m_slime.area.left == 20 && r.m_slime.area.bottom == 200,
           "valid rectangles did not merge");
    expect(capture(nullptr) && capture(&bounds) && r.m_slime.areaWhole, "whole capture lost");
    dev.mrt = false;
    dev.draws = 0;
    expect(capture(&bounds) && dev.draws == 2, "missing single-target fallback");
    expect(dev.partial, "single-sample capture should bound its copy");
    dev.rejectPartial = true;
    expect(capture(&bounds) && !dev.partial, "unsupported partial copy needs a full resolve");
    dev.rejectPartial = false;
    IDirect3DSurface9::msaa = true;
    expect(capture(&bounds) && !dev.partial, "MSAA capture needs a full resolve");
    dev.mrt = dev.failFirst = true;
    dev.draws = 0;
    expect(capture(&bounds) && dev.draws == 3, "rejected MRT draw needs a single-target retry");
    dev.failFirst = false;
    r.m_slime.fade = &r.snapshot;
    dev.rejectClear = true;
    expect(!r.CaptureAndUndoSurface(&dev, &r.snapshot, &z, {}, {}, false, LiquidKind::Fade, false, &bounds, 0)
           && !r.m_slime.fadeThisFrame, "failed fade clear published");
    dev.rejectClear = false;
    dev.rejectUndo = true;
    dev.draws = 0;
    r.m_slime = {};
    expect(!r.CaptureAndUndoSurface(&dev, &r.snapshot, &z, {}, {}, false, LiquidKind::Slime, true, &bounds, 0)
           && !r.m_slime.thisFrame, "failed undo binding published");
    return errors;
}
}
int main() { return fixture::run(); }
