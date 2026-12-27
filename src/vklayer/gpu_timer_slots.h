#pragma once

namespace nlvk {
// The host's GPU timer gives every recording of a frame a query slot of its own and reads it when the slot comes round again.
// A frame has up to three recordings and the GPU can be three frames behind, so a slot returns after more than four frames.
constexpr unsigned TimerSlots=16;
enum class TimerSlot{Busy,Abandoned,Complete,Partial};
// What such a slot holds. executed: its recording began on the GPU. ready: every timestamp is written. forgotten: the client
// took the command buffer back. last: the device goes away.
inline TimerSlot timerSlot(bool executed,bool ready,bool forgotten,bool last){
    if(!executed)return forgotten?TimerSlot::Abandoned:TimerSlot::Busy;
    if(ready)return TimerSlot::Complete;
    return forgotten||last?TimerSlot::Partial:TimerSlot::Busy;
}
}
