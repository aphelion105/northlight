#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace nlvk {
// The cube render passes order writes and subsequent reads on the queue.
// TemporalHistory publishes the revision only when the primary is submitted.
// A discarded primary may have advanced several face cycles or merged actors.
// Invalidate just those slots before testing their refresh deadlines again.
template<size_t Slots> struct LampKeptFaces {
    uint64_t revision=0;
    std::array<uint64_t,Slots> changed{},drawn{};
    std::array<unsigned char,Slots> kept{};

    template<class Invalidate> void begin(uint64_t& published,Invalidate invalidate){
        if(published!=revision)for(size_t slot=0;slot<Slots;++slot){
            if(changed[slot]<=published)continue;
            // A dropped schedule-only refresh hasn't replaced any scenery.
            // Actor merges already cleared precisely their own bits.
            if(drawn[slot]>published)kept[slot]=0;
            changed[slot]=drawn[slot]=0;
            invalidate(slot);
        }
        published=++revision;
    }
    // Even a refresh with no static draws advances the schedule.
    void refresh(unsigned slot){changed[slot]=revision;}
    void drew(unsigned slot,unsigned faces){
        drawn[slot]=revision;
        kept[slot]|=static_cast<unsigned char>(faces);
    }
    // An actor was merged into these faces, or their scenery changed.
    void forget(unsigned slot,unsigned faces){
        kept[slot]&=static_cast<unsigned char>(~faces);
    }
};
}
