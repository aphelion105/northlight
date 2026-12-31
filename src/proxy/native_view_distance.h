#pragma once
#include "native_engine_mode.h"
#ifdef _WIN32
#include "blp_mip_guard.h"
#if defined(_WIN64) && !defined(NORTHLIGHT_NATIVE_GX) && !defined(NORTHLIGHT_REPLAY_STAND)
#include "world_context_x64_image.h"
#endif
#endif
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace NorthlightNativeViewDistance {
inline std::atomic<unsigned> requested{0};
inline void request(unsigned distance){requested.store(distance,std::memory_order_release);}
inline unsigned yards(){return requested.load(std::memory_order_acquire);}

// The stock client streams native terrain and object textures within its draw
// distance. Leave headroom before the launch of the next native asset load.
inline constexpr unsigned PressureYards=800;
inline std::atomic<bool> pressureLimit{false};
class AddressSpaceLimit {
    static constexpr uint64_t MiB=1024ull*1024;
    uint32_t healthySince=0;
    bool limited_=false,healthy=false;
public:
    bool limited()const{return limited_;}
    bool update(uint64_t available,uint64_t largest,uint32_t now,bool allowRecovery=true){
        if(!limited_&&(available<1024*MiB||largest<96*MiB)){limited_=true;return true;}
        if(!limited_)return false;
        if(!allowRecovery||available<1536*MiB||largest<256*MiB){healthy=false;return false;}
        if(!healthy){healthy=true;healthySince=now;}
        if(uint32_t(now-healthySince)<12000)return false;
        limited_=healthy=false;return true;
    }
};
inline float effectiveDistance(float wanted,bool limit){return limit&&wanted>PressureYards?float(PressureYards):wanted;}

#if defined(_WIN32) && !defined(NORTHLIGHT_NATIVE_GX) && !defined(NORTHLIGHT_REPLAY_STAND)
#ifdef _WIN64
struct Client {
    uintptr_t current,cvar,apply,floatField;
    // The verified x64 setter already accepts up to 10,000 yards.
    static constexpr uintptr_t limits=0;
    uintptr_t setter() const {return apply;}
};
inline const Client* verifiedClient(){
    const auto& distance=NorthlightX64World::verifiedImage().farClip;
    static const Client client{distance.current,distance.cvar,distance.setter,distance.floatField};
    return client.apply&&client.floatField?&client:nullptr;
}
#else
struct Proof {uintptr_t rva;size_t size;const char* hash;};
struct Client {
    std::array<Proof,3> proofs;
    uintptr_t current,cvar,limits;
    static constexpr uintptr_t floatField=0x2c;
    uintptr_t setter() const {return proofs[0].rva;}
};
inline const Client* verifiedClient(){
#if defined(__i386__) && !defined(NORTHLIGHT_NATIVE_GX)
    if(!NorthlightEngine::enabled())return nullptr;
#endif
    static const Client* const verified=[]()->const Client*{
        static constexpr Client clients[]={
            {{{{0x380800,0x5e,"6a162feea3e44e8d8dc471a87d298d195f01bd909ea08f08b88996f56cca83f3"},
               {0x380770,0x88,"f13484676028c5bd5a54fc0f62725a71787314c6085ce85afe38275d73f96341"},
               {0x381430,0x24,"1b88d111cde25983013c32dcb647a08653c7979c3c1e1da89b2954447e714ffb"}}},
               0x8d7748,0x8d8580,0x63e70c},
        };
        const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
        if(base!=0x400000)return nullptr; // Absolute addresses are part of the x86 proofs.
        for(const auto& client:clients){
            bool valid=true;
            for(const auto& proof:client.proofs){
                unsigned char bytes[0x90];
                if(!NorthlightBlpMipGuard::read(base+proof.rva,bytes,proof.size)||
                   !NorthlightBlpMipGuard::digest(bytes,proof.size,proof.hash)){
                    valid=false;break;
                }
            }
            if(valid)return &client;
        }
        return nullptr;
    }();
    return verified;
}
#endif

using Limits=std::array<LONG,2>;
inline constexpr Limits Stock{{0x4445eaab,0x44c5eaab}},Raised{{0x461c4000,0x461c4000}};
inline bool replaceLimits(uintptr_t address,const Limits& expected,const Limits& next){
    Limits current{};
    if(!NorthlightBlpMipGuard::read(address,current.data(),sizeof current)||current!=expected)return false;
    auto* target=reinterpret_cast<volatile LONG*>(address);
    auto* page=reinterpret_cast<void*>(address);
    DWORD protection=0,ignored=0;
    if(!VirtualProtect(page,sizeof current,PAGE_READWRITE,&protection))return false;
    for(size_t i=0;i<next.size();++i)InterlockedExchange(target+i,next[i]);
    if(VirtualProtect(page,sizeof current,protection,&ignored))return true;
    for(size_t i=0;i<current.size();++i)InterlockedExchange(target+i,current[i]);
    VirtualProtect(page,sizeof current,protection,&ignored);
    return false;
}
#endif

inline bool available(){
#if defined(NORTHLIGHT_NATIVE_GX)
    return true;
#elif !defined(_WIN32) || defined(NORTHLIGHT_REPLAY_STAND)
    return false;
#else
    return verifiedClient()!=nullptr;
#endif
}

// Present is consumed on the game thread. Use the native setter so the engine
// updates its streaming, camera and dirty state together.
inline void producerPresent(){
#if defined(_WIN32) && !defined(NORTHLIGHT_NATIVE_GX) && !defined(NORTHLIGHT_REPLAY_STAND)
    static bool active=false,ownedLimits=false,raised=false,lastLimited=false;
    static unsigned lastRequested=0;
    static float lastDistance=0;
    const unsigned preferred=yards();
    const bool extend=preferred>0;
    const bool limited=pressureLimit.load(std::memory_order_acquire);
    if(!extend&&!limited&&!active)return;
    const auto* client=verifiedClient();
    if(!client)return;
    const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    if(active&&lastRequested==preferred&&lastLimited==limited){
        float current=0;
        if(!NorthlightBlpMipGuard::read(base+client->current,&current,sizeof current)||current==lastDistance)return;
    }
    const auto floatValue=client->floatField;
    uintptr_t cvar=0;
    float configured=0;
    if(!NorthlightBlpMipGuard::read(base+client->cvar,&cvar,sizeof cvar)||cvar<0x10000||cvar>UINTPTR_MAX-floatValue-sizeof configured||
       !NorthlightBlpMipGuard::read(cvar+floatValue,&configured,sizeof configured)||!std::isfinite(configured))return;
    const float distance=effectiveDistance(extend?float(preferred):configured,limited);
    const bool overrideDistance=extend||distance<configured;
    if(!overrideDistance&&!active)return;
    if(client->limits&&extend!=raised){
        const auto address=base+client->limits;
        Limits limits{};
        if(!NorthlightBlpMipGuard::read(address,limits.data(),sizeof limits))return;
        if(extend&&limits!=Raised){
            if(!replaceLimits(address,Stock,Raised))return;
            ownedLimits=true;
        }
        if(!extend&&ownedLimits){
            if(limits==Raised&&!replaceLimits(address,Raised,Stock))return;
            ownedLimits=false;
        }
    }
    using SetFarClip=void(__cdecl*)(float);
    reinterpret_cast<SetFarClip>(base+client->setter())(distance);
    raised=extend;active=overrideDistance;lastDistance=distance;lastRequested=preferred;lastLimited=limited;
#endif
}
}
