#pragma once
#include <atomic>
namespace NorthlightDiagnosticCapture {
struct ShadowProjection {
    float rows[3][4]={};
    float origin[3]={};
    float texelCenterBias=0;
    bool flipY=false;
    bool reversedDepth=false;
};
enum Scope : unsigned { World=1, AO=2, Materials=4, Fog=8, Weather=16, Hdr=32 };
inline constexpr unsigned EffectScopes=World|AO|Materials|Fog|Weather;
enum class VulkanStatus { Idle, Recording, Writing, Saved, Partial, Failed };
inline std::atomic<VulkanStatus> vulkanStatus{VulkanStatus::Idle};
inline std::atomic<unsigned>& pending(){static std::atomic<unsigned> value{0};return value;}
inline void request(unsigned scope){pending().fetch_or(scope&(EffectScopes|Hdr),std::memory_order_relaxed);}
inline unsigned take(){return pending().exchange(0,std::memory_order_relaxed);}
inline unsigned take(unsigned scope){return pending().fetch_and(~scope,std::memory_order_relaxed)&scope;}
}
