#pragma once
// In-DLL settings window (Dear ImGui), drawn by the Device over the finished frame and toggled with Ctrl+Shift+F11
// ([Renderer] SettingsOverlayKey).
// Input comes from a subclass of the device window's procedure, chained to the previous one; nothing here reads,
// writes or calls the game's memory or code. Threads: create() on the device creation thread; draw() and invalidate()
// on the thread that executes the Device (the replay thread with the command stream), under the device gate; the
// window procedure on the game's window thread only queues messages (overlay_input.h). Destroy before the device.
#include <memory>
#include <d3d9.h>

namespace NorthlightSettings { class Service; }
namespace NorthlightNativeClient { struct VulkanSettingsHost; }

namespace NorthlightOverlay {
using Log=void(*)(const char* line);
struct ShaderWarmupProgress;
#if defined(NORTHLIGHT_NATIVE_GX) || defined(NORTHLIGHT_OVERLAY_VULKAN)
void requestOpen() noexcept;
#endif
class Overlay {
public:
    virtual ~Overlay()=default;
    // Relaxed atomic loads: false while the window is closed and the panel has nothing pending (nothing else runs then).
    // While closed with an unsaved draft it stays true: draw() then keeps the service work moving and shows a one-line reminder.
    virtual bool visible()const=0;
    // Returns whether the window hook owns F10; drains presses even without foreground focus.
    // A missing/failed hook leaves the renderer's polling fallback in charge.
    virtual bool masterHotkey(bool foreground,bool& pressed)=0;
    virtual bool takeCaptureHotkey(bool){return false;}
    // Draws onto back buffer 0 of the implicit swap chain, in its own BeginScene/EndScene. Call only for a Present of that
    // swap chain. The caller holds a RawScope and a SavedState: state need not be restored.
    // uiWhite=0 uses SDR; positive nits select linear scRGB output.
    virtual void draw(float uiWhite=0,IDirect3DSurface9* output=nullptr,const ShaderWarmupProgress* warmup=nullptr)=0;
    // Before the device's Reset: releases every D3DPOOL_DEFAULT object (recreated lazily by the next draw).
    virtual void invalidate()=0;
#if defined(NORTHLIGHT_NATIVE_GX) || defined(NORTHLIGHT_OVERLAY_VULKAN)
    virtual void drawVulkan(HWND, unsigned, unsigned,const ShaderWarmupProgress* =nullptr) {}
#endif
};
// enabled=false ([Renderer] SettingsOverlay=0) installs no settings input. startupProgress allows the passive status card.
// The independent renderer-stability lifecycle below may already own the shared subclass. hotkey: the
// SettingsOverlayKey text ("Ctrl+Shift+F11"; empty or null = that default; unusable = the default and one log line).
// service may be null (the window then says the settings are unavailable). device is the real (extension) device; it is AddRef'ed.
std::unique_ptr<Overlay> create(IDirect3DDevice9* device,bool enabled,const char* hotkey,std::shared_ptr<NorthlightSettings::Service> service,Log log,bool dxvk=false,bool startupProgress=false);
#if defined(NORTHLIGHT_NATIVE_GX) || defined(NORTHLIGHT_OVERLAY_VULKAN)
std::unique_ptr<Overlay> createVulkan(HWND window, const NorthlightNativeClient::VulkanSettingsHost& host,
    const char* hotkey, std::shared_ptr<NorthlightSettings::Service> service, Log log, bool settingsInput=true);
#endif
} // namespace NorthlightOverlay

// Renderer stability uses the shared subclass independently of overlay input.
// owner is a non-owning device identity; these functions never call D3D.
namespace NorthlightWindowHook {
bool attach(IDirect3DDevice9* owner,HWND window,NorthlightOverlay::Log log=nullptr);
void invalidate(IDirect3DDevice9* owner);
void presented(IDirect3DDevice9* owner,HWND window,unsigned width,unsigned height,bool windowed,HRESULT status);
void detach(IDirect3DDevice9* owner);
}
