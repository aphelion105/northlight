#pragma once
#include <array>
#include <cstddef>

namespace nlvk {
// The faces of every lamp cube that hold its scenery alone, so they need no redraw. A face counts only once the GPU ran a
// recording that drew it: a recording can be dropped.
template<size_t Slots> struct LampKeptFaces {
    static constexpr unsigned Recordings=8;
    struct Recording {
        bool waiting=false;
        std::array<unsigned char,Slots> faces{};
    };
    std::array<unsigned char,Slots> kept{};
    std::array<Recording,Recordings> recordings;
    unsigned last=Recordings-1;

    // Takes the oldest entry. One still waiting by then was dropped.
    unsigned begin(){
        last=(last+1)%Recordings;
        recordings[last]={};recordings[last].waiting=true;
        return last;
    }
    void drew(unsigned slot,unsigned faces){recordings[last].faces[slot]|=static_cast<unsigned char>(faces);}
    void executed(unsigned index){
        auto& recording=recordings[index];
        for(size_t slot=0;slot<Slots;++slot)kept[slot]|=recording.faces[slot];
        recording={};
    }
    // An actor was merged into these faces, or their scenery changed.
    void forget(unsigned slot,unsigned faces){
        const auto keep=static_cast<unsigned char>(~faces);
        kept[slot]&=keep;
        for(auto& recording:recordings)recording.faces[slot]&=keep;
    }
};
}
