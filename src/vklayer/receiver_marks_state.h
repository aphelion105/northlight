// State of the receiver marks (lights-gi step 9 Part B, receiver_marks.inl): D3D9 marks unlit, prelit and room receivers in the stencil
// and runs WorldUnlitComposite/WorldPrelitComposite over them. The layer marks the WMO and M2 draws its classifier calls prelit/authored by
// drawing them again into the stencil after the world pass, and clears its bits after the room passes.
#pragma once
#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include <vulkan/vulkan.h>

struct ReceiverMarks {
    enum Fallback : unsigned {None, NoStencil, VariantFailed, DepthBind, ClientWriter, ResetSkipped, UnknownPass, Count};
    struct Variant {VkPipeline pipeline;bool rigid,unlit;};
    std::unordered_map<VkPipeline,Variant> variants;   // receiver pipeline -> the one that only writes the mark (classLock)
    std::mutex lock;                                      // guards the reset objects
    std::atomic<unsigned> failure{None};                  // the first fallback: every receiver is ordinary from then on
    std::atomic<unsigned> logged{0};                      // fallback reasons already logged
    std::atomic<bool> activeLogged{false},passLogged{false};
    struct Reset {VkFormat depth;VkImageLayout layout;VkRenderPass pass;VkPipeline pipeline;};
    std::vector<Reset> resets;                            // the stencil pass and its clearing pipeline per depth format and layout
};
// Evidence-only counters (NORTHLIGHT_VKLAYER_EVIDENCE=Lights): receiver-class pipeline decisions and WMO draws, summarised every 600 presents.
struct ReceiverMarkStats {
    std::mutex lock;
    unsigned pipelines = 0, variants = 0, byClass[2][2] = {};   // [wmo, model][variant, fallback]
    std::map<std::string, unsigned> reasons;
    std::atomic<unsigned> wmoDraws{0}, wmoMarked{0}, marksNow{0};
};
// What the marks of one world pass need from the composite: the levels recorded (bits 0..5 the room levels of
// NorthlightUnlitReceiver::RoomRef, bit ReceiverUnlit the unlit mark) and whether the stencil can be read.
constexpr unsigned ReceiverUnlit = 1u << 8;
struct ReceiverFrame {unsigned levels = 0; bool active = false;};
