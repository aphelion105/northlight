// Presentation has a separate command buffer and a fence per image. Keep the
// queries on that same lifetime, outside the world's budget and trace slots.
struct HdrWsiTimer {
    static constexpr unsigned Capacity=16;
    VkQueryPool pool=VK_NULL_HANDLE;
    const char* names[Capacity]{};   // stockhdr pass names are string literals
    uint64_t issuedAt=0;
    unsigned count=0;
    bool attempted=false,overflow=false;

    int reserve(const char* name){
        if(!issuedAt)return -1;
        if(count==Capacity){overflow=true;return -1;}
        names[count]=name;
        return int(2*count++);
    }
};

// The display swapchain and the client's SDR images have the same indices.
// Only the driver-owned images may ever enter PRESENT_SRC_KHR.
struct HdrWsiImage {
    HostTarget proxy;
    HostFrame frame;
    HdrWsiTimer timer;
    VkCommandBuffer command=VK_NULL_HANDLE;
    VkSemaphore done=VK_NULL_HANDLE;
    VkFence fence=VK_NULL_HANDLE;
    bool submitted=false;
};

struct HdrWsiSwap {
    uint64_t generation=0;
    float peak=0.f;
    VkCommandPool pool=VK_NULL_HANDLE;
    std::vector<HdrWsiImage> images;
};

struct HdrWsiState {
    PFN_vkGetPhysicalDeviceSurfaceSupportKHR surfaceSupport=nullptr;
    PFN_vkGetPhysicalDeviceFormatProperties formatProperties=nullptr;
    uint32_t family=VK_QUEUE_FAMILY_IGNORED;
    std::atomic<float> peak{0.f};
    std::atomic<uint64_t> generation{0};
    std::atomic<bool> failed{false};
    NorthlightPerformance::EffectDetails timings;   // hostLock, consumed on the next present
    // The client may present on index 1 of the same graphics family.
    bool multipleQueues=false;
    std::atomic<VkSemaphore> timeline{VK_NULL_HANDLE};
    std::mutex orderLock;
    std::condition_variable orderReady;
    bool busy=false;
    VkQueue lastQueue=VK_NULL_HANDLE;
    uint64_t lastUse=0;
    // presentationLock. A retired chain can still have outstanding presents.
    VkSwapchainKHR current=VK_NULL_HANDLE;
    std::unordered_map<VkSwapchainKHR,std::unique_ptr<HdrWsiSwap>> swaps;
    // objectLock. These alternate passes differ only in attachment layouts.
    std::unordered_set<VkImage> proxies;
    std::unordered_map<VkRenderPass,VkRenderPass> passes;
    std::atomic<bool> hasProxies{false};
};

// Serialize publication from concurrent queue threads. Neither the order lock
// nor any host/recording lock is held across driver calls by this guard.
struct HdrWsiTurn {
    HdrWsiState& state;
    const bool active;
    HdrWsiTurn(HdrWsiState& wsi,bool needed):state(wsi),active(needed&&wsi.timeline.load()!=VK_NULL_HANDLE){
        if(!active)return;
        std::unique_lock<std::mutex> guard(state.orderLock);
        state.orderReady.wait(guard,[this]{return !state.busy;});
        state.busy=true;
    }
    HdrWsiTurn(const HdrWsiTurn&)=delete;
    HdrWsiTurn& operator=(const HdrWsiTurn&)=delete;
    ~HdrWsiTurn(){
        if(!active)return;
        {
            std::lock_guard<std::mutex> guard(state.orderLock);
            state.busy=false;
        }
        state.orderReady.notify_one();
    }
};

bool hdrColorSpaceAvailable(PFN_vkGetInstanceProcAddr next){
    const auto enumerate=reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(
        next(VK_NULL_HANDLE,"vkEnumerateInstanceExtensionProperties"));
    uint32_t count=0;
    if(!enumerate||enumerate(nullptr,&count,nullptr)!=VK_SUCCESS||!count||count>1024)return false;
    std::vector<VkExtensionProperties> extensions(count);
    if(enumerate(nullptr,&count,extensions.data())!=VK_SUCCESS)return false;
    return std::any_of(extensions.begin(),extensions.begin()+count,[](const VkExtensionProperties& entry){
        return !strcmp(entry.extensionName,VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
    });
}
