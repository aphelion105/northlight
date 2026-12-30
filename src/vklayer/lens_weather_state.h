#pragma once
#include "../sky/weather_sand_lens.h"
#include "menu_geometry_state.h"

// Included inside the Vulkan layer's namespace, before Device.
// Uploaded images the screen-weather family identifies (weather_textures.inl). Guarded by objectLock, never by LensWeatherState::lock.
struct WeatherImage {
    unsigned code=0,width=0,height=0;   // identity format and size of the picked mip
    int level=0;bool bgra=true;
    nlvk::weathertex::Tag tag=nlvk::weathertex::Tag::None;
    uint64_t hash=0;
    const char* scene=nullptr;unsigned mood=0;   // Backdrop only
};
struct WeatherTextures {
    std::unordered_map<VkImage,WeatherImage> images;
    std::unordered_set<VkPipeline> alphaBlend;   // pipelines with D3D9's mist blend: SrcAlpha/InvSrcAlpha
    std::atomic<unsigned long long> rainFrame{0},mistNextLog{0};   // the world frame that last saw rain; the next frame a MISTSKIP line may log
    std::atomic<bool> mistLogPending{false};
    bool wasRaining=false;
    std::atomic<unsigned> mistSkipped{0},mistLogged{0};
};
// Menu backdrop recognition (menu_backdrop.inl, plan slice 4 step 8). `lock` guards everything but the atomics and is never
// held with objectLock or LensWeatherState::lock.
struct MenuBackdropFrame {   // what this glue frame's draws have proven so far
    VkImage color=VK_NULL_HANDLE,depth=VK_NULL_HANDLE;   // the model draw's targets (its framebuffer's attachments)
    uint32_t width=0,height=0;
    nlvk::Projection projection;bool camera=false;
    NorthlightMenuBackdrop::Light light{};bool lit=false;
    struct Hit {VkImage color,depth;const char* scene;unsigned mood;};
    Hit hits[4]{};unsigned hitCount=0;                    // draws that sampled a Backdrop-tagged image at full viewport
    struct Seen {uint64_t hash;unsigned code,width,height;};
    Seen seen[8]{};unsigned seenCount=0;                  // images those full-viewport draws sampled (identity log)
    unsigned reads=0;                                     // row reads this frame (bounded)
};
struct MenuBackdropState {
    std::mutex lock;
    std::atomic<bool> glue{true};     // the last world read found no world camera (true until a world frame is seen)
    std::atomic<bool> proven{false};  // the last glue frame was a proven backdrop
    std::atomic<unsigned> draws{0};   // full-viewport draws examined this present (bounded)
    std::atomic<unsigned long long> drawFrame{0},glueVerdictFrame{0},drawnFrame{0},lastWorldPresent{0};
    MenuBackdropFrame frame;
    VkImage color=VK_NULL_HANDLE,depth=VK_NULL_HANDLE;
    unsigned lightingLogged=0;
    uint64_t generation=0;
    std::string scene;unsigned mood=0;NorthlightWeather::State climate;
    nlvk::Projection projection;float rows[NorthlightEffectRegisters::TargetSize+1][4]{};   // camera rows with viewRows(), as D3D11's MenuFrame
    NorthlightMenuBackdrop::Light light{};
    unsigned reasonsLogged=0;unsigned long long nextLog=0;bool identityLogged=false;
    std::unique_ptr<NorthlightWeatherShelter::Worker> shelter;
    std::string weatherLoggedScene;unsigned weatherSkipLogged=0;
    struct Geometry : MenuGeometryCapture {
        struct Pipe {int32_t offset=-1;uint32_t stride=0,binding=0;VkFormat format=VK_FORMAT_UNDEFINED;bool triangles=false;};
        std::mutex lock;   // never held with objectLock or MenuBackdropState::lock
        std::unordered_map<VkPipeline,Pipe> pipes;
        std::atomic<unsigned> unreadableLogged{0};
    } geometry;
    // hostLock. Primary command buffers keep their own pins until reset.
    std::shared_ptr<const nlvk::static_mirror::DeviceArena> casters;
    std::weak_ptr<const MenuGeometryCapture::Mesh> casterMesh;
};
struct LensWeatherState {
    std::mutex lock;
    MenuBackdropState menu;
    NorthlightWeatherLens::State drops;
    NorthlightWeatherSand::State sand;
    NorthlightWeatherMotion::Tracker motion;
    WeatherTextures textures;
    std::unique_ptr<nlvk::LensWeatherWorld> world;
    nlvk::LensExposure exposure=nlvk::LensExposure::Unavailable;
    bool worldTried=false,rainLogged=false,snowLogged=false,sandLogged=false,frostLogged=false,heatLogged=false;
};
