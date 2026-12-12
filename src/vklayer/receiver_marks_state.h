// State of the receiver marks (lights-gi step 9 Part B, receiver_marks.inl): D3D9 marks unlit, prelit and room receivers in the stencil
// and runs WorldUnlitComposite/WorldPrelitComposite over them. The layer marks the WMO draws its classifier calls prelit/authored with a
// stencil-writing twin of the client's pipeline and clears its bits after the room passes.
#pragma once
#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include <vulkan/vulkan.h>

struct ReceiverMarks {
    enum Fallback : unsigned {None, NoStencil, StoreOp, LoadDontCare, TwinFailed, DepthBind, ClientWriter, StencilClear, ResetSkipped, UnknownPass, Count};
    std::unordered_map<VkPipeline,VkPipeline> twins;      // receiver pipeline -> its stencil-writing twin (classLock)
    std::mutex lock;                                      // guards marked and the reset objects
    std::unordered_map<VkCommandBuffer,unsigned> marked;  // levels recorded by each command buffer since it began
    std::atomic<unsigned> failure{None};                  // the first fallback: every receiver is ordinary from then on
    std::atomic<unsigned> logged{0};                      // fallback reasons already logged
    std::atomic<bool> m2Logged{false},activeLogged{false},passLogged{false};
    struct Reset {VkFormat depth;VkImageLayout layout;VkRenderPass pass;VkPipeline pipeline;};
    std::vector<Reset> resets;                            // the stencil-clearing pass and pipeline per depth format and layout
};
// Evidence-only counters (NORTHLIGHT_VKLAYER_EVIDENCE=Lights): receiver-class pipeline decisions and WMO draws, summarised every 600 presents.
struct ReceiverMarkStats {
    std::mutex lock;
    unsigned pipelines = 0, twins = 0, byClass[2][2] = {};   // [wmo, model][twin, fallback]
    std::map<std::string, unsigned> reasons;
    std::atomic<unsigned> wmoDraws{0}, wmoMarked{0}, marksNow{0};
};
// What the marks of one world pass need from the composite: the levels recorded (bits 0..5 the room levels of
// NorthlightUnlitReceiver::RoomRef, bit ReceiverUnlit the unlit mark) and whether the stencil can be read.
constexpr unsigned ReceiverUnlit = 1u << 8;
struct ReceiverFrame {unsigned levels = 0; bool active = false;};
