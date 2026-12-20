#pragma once
// 0.3.192 (CS): where the bytes of the write the replay thread is performing right now come from. The stream replays its own UnlockBuffer
// (queue payload or Block: ordinary cached memory) as Lock, memcpy, Unlock through the tracked wrapper, whose replay-side CPU copy
// (replay_copies.h) would otherwise be refreshed by reading the mapped DXVK pointer back, which can be write-combined memory with uncached,
// very slow CPU reads. The scope names the source for the range being written; the copy takes its bytes from there. Outside a scope (a pass-through
// lock the game writes through) the mapped pointer is read as before. thread_local: only the replay thread writes buffers.
#include <cstdint>
#include "geometry_handoff.h"
#if (defined(_WIN32) && defined(__i386__) && !defined(NORTHLIGHT_REPLAY_STAND) && !defined(NORTHLIGHT_PROFILE_BUILD)) || defined(NORTHLIGHT_TEST_REPLAY_UPLOAD)
#define NORTHLIGHT_REPLAY_UPLOAD 1
#endif
namespace NorthlightReplayCopies {
#ifdef NORTHLIGHT_REPLAY_UPLOAD
struct UploadWork {bool active=false;unsigned copies=0,bytes=0;};
inline thread_local UploadWork uploadWork;
#endif
struct UnlockSource {const unsigned char* bytes=nullptr;std::uint32_t off=0,size=0;const void* target=nullptr;bool skipped=false,retiredVertexStorage=false;
#ifdef NORTHLIGHT_REPLAY_UPLOAD
    // Only the stream can hand off its immediate memcpy to a tracked Unlock.
    void* offered=nullptr;
    void* deferred=nullptr;
#ifdef NORTHLIGHT_GEOMETRY_HANDOFF
    NorthlightGeometry::Loan* loan=nullptr;
    bool audit=false;
#endif
#endif
};
inline thread_local UnlockSource unlockSource;
class UnlockSourceScope {
    UnlockSource saved_;
public:
    // A replay naming its exact target must check skipped() after Lock and omit memcpy/Unlock
    // when the tracked wrapper proves the upload identical without a driver lock.
    UnlockSourceScope(const unsigned char* bytes,std::uint32_t off,std::uint32_t size,const void* target=nullptr,bool retiredVertexStorage=false):saved_(unlockSource){unlockSource={bytes,off,size,target,false,retiredVertexStorage};}
#ifdef NORTHLIGHT_REPLAY_UPLOAD
    bool deferCopy(void* dst)const{
        if(!dst||unlockSource.offered!=dst)return false;
        unlockSource.deferred=dst;
        return true;
    }
#endif
    bool skipped()const{return unlockSource.skipped;}
    ~UnlockSourceScope(){unlockSource=saved_;}
    UnlockSourceScope(const UnlockSourceScope&)=delete;UnlockSourceScope& operator=(const UnlockSourceScope&)=delete;
};
}
