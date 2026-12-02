// Private state of one Vulkan logical device. Included before the dispatch table.
struct Device;

struct Memory {void* mapped=nullptr;VkDeviceSize mapOffset=0,size=0,allocation=0;uint32_t type=0;VkMemoryPropertyFlags flags=0;};
struct Buffer {VkDeviceMemory memory=VK_NULL_HANDLE;VkDeviceSize memoryOffset=0,size=0;VkBufferUsageFlags usage=0;};
struct SetBinding {uint32_t binding;VkDescriptorType type;VkBuffer buffer;VkDeviceSize offset,range;};
struct ModuleClass {nlvk::DrawClass value=nlvk::DrawClass::Unknown;bool listed=false,rain=false,snow=false,sand=false;};
struct PassShape {std::vector<VkAttachmentDescription> attachments;std::vector<VkAttachmentReference> colors;int depth=-1;bool simple=false;};
struct ViewInfo {VkImage image;VkFormat format;VkImageAspectFlags aspect;bool sampled=false,transferSource=false;};
struct FramebufferInfo {std::vector<VkImageView> views;uint32_t width,height;};
// The client can finish writing uniform data between recording and submission.
struct PendingRead {const float* ptr;bool full;int kind=0;const float* rows=nullptr;size_t rowCount=0;};
struct Recording {std::vector<std::string> lines;std::vector<PendingRead> reads;std::vector<VkCommandBuffer> secondaries;VkDescriptorSet set3=VK_NULL_HANDLE;};
struct OpenPass {VkRenderPass rp=VK_NULL_HANDLE;VkFramebuffer fb=VK_NULL_HANDLE;VkRect2D area{};unsigned executes=0;
                std::vector<VkCommandBuffer> secondaries;};
struct LiveProjection {
    nlvk::Projection value,logged;
    unsigned long long frames=0,hits=0,misses=0;
    bool reportedMiss=false;
};
struct LiveFog {nlvk::Fog value,logged;bool has=false;unsigned long long frames=0,hits=0;};
struct FrameStats {unsigned long long stack=0,basis=0,failed=0,sky=0;nlvk::WorldRead last=nlvk::WorldRead::Ok;bool logged=false;char map[64]={};};
struct ReplayOp {enum Kind:uint8_t {State,Pipeline,Draw} kind;VkPipeline pipeline;std::function<void(Device*,VkCommandBuffer)> run;};
struct ReplayList {bool active=false,broken=false;unsigned rainPrimitives=0,snowPrimitives=0,sandPrimitives=0;std::vector<ReplayOp> ops;};
struct MaskVariant {VkPipeline pipeline=VK_NULL_HANDLE;bool water=false;};
// Reusable readback for shot.request on this device.
struct AoShot {bool requested=false,recorded=false;unsigned long long at=0;VkBuffer buffer=VK_NULL_HANDLE;VkDeviceMemory memory=VK_NULL_HANDLE;
               void* mapped=nullptr;VkDeviceSize size=0;uint32_t w=0,h=0;};

constexpr uint32_t HostTextures=16,RegsBinding=16,WeatherArtBinding=17;
constexpr VkDeviceSize RegsBytes=VkDeviceSize(NorthlightEffectRegisters::Rows)*16;

struct HostTarget {VkImage image=VK_NULL_HANDLE;VkDeviceMemory memory=VK_NULL_HANDLE;VkImageView view=VK_NULL_HANDLE;
                   uint32_t w=0,h=0;VkFormat format=VK_FORMAT_UNDEFINED;};
// A sampled input: a view in the layout it is in while the pass runs (the world depth is DEPTH_STENCIL_READ_ONLY).
struct HostTexture {VkImageView view=VK_NULL_HANDLE;bool linear=false;VkImageLayout layout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                    bool operator==(const HostTexture& o)const{return view==o.view&&linear==o.linear&&layout==o.layout;}};
struct HostKey {VkImageView color,depth;VkImage depthImage;uint32_t w,h;
                VkImageLayout colorLayout,depthLayout;VkRect2D area;
                bool operator==(const HostKey& o)const{
                    return color==o.color&&depth==o.depth&&depthImage==o.depthImage&&w==o.w&&h==o.h&&
                           colorLayout==o.colorLayout&&depthLayout==o.depthLayout&&
                           area.offset.x==o.area.offset.x&&area.offset.y==o.area.offset.y&&
                           area.extent.width==o.area.extent.width&&area.extent.height==o.area.extent.height;
                }};
struct HostKeyHash {size_t operator()(const HostKey& k)const{return std::hash<void*>()((void*)k.color)^(std::hash<void*>()((void*)k.depth)<<1)^(size_t(k.w)<<20)^k.h;}};

// The world pass's attachments, from its render pass and framebuffer (hostWorld).
struct HostWorld {HostKey key{};VkImage colorImage=VK_NULL_HANDLE;VkFormat colorFormat=VK_FORMAT_UNDEFINED,depthFormat=VK_FORMAT_UNDEFINED;
                  VkImageLayout colorLayout=VK_IMAGE_LAYOUT_UNDEFINED,depthLayout=VK_IMAGE_LAYOUT_UNDEFINED;VkRect2D area{};
                  bool sampledColor=false,transferColor=false;};

struct HostFrame {
    bool ok=false;HostWorld world;
    VkImageView depth=VK_NULL_HANDLE;   // the world depth's depth aspect, for sampling
    std::list<std::pair<const char*,HostTarget>> targets;   // a list: hostTarget hands out pointers
    struct Fb {VkRenderPass pass;std::vector<VkImageView> views;VkFramebuffer fb;};
    std::vector<Fb> framebuffers;
    struct Set {HostTexture t[HostTextures];VkDescriptorSet set;bool weatherArt;};
    std::vector<Set> sets;
};

// One fullscreen triangle into a target, as GxEffects::Pass describes one.
struct HostPass {
    const char* name="pass";                         // the timing stage (and the log)
    const uint32_t* code=nullptr;size_t bytes=0;     // fragment SPIR-V
    const uint32_t* vertexCode=nullptr;size_t vertexBytes=0;uint32_t vertexCount=3;
    const HostTarget* target=nullptr;                // null: the world colour, loaded and kept in its layout
    VkRect2D viewport{};                             // zero extent: the whole target; the world colour is clipped to the pass's area
    HostTexture textures[HostTextures]{};bool weatherArt=false;
    const float (*rows)[4]=nullptr;uint32_t rowCount=0;   // Regs c[0 .. rowCount-1]; the rest keep what an earlier pass wrote
    VkPipelineColorBlendAttachmentState blend{VK_FALSE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ZERO,VK_BLEND_OP_ADD,
                                              VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ZERO,VK_BLEND_OP_ADD,0xf};
};

// blend: src.rgb + dst.rgb * src.a, alpha kept (contact AO's composite: the AO factor in alpha, kept light in rgb).
inline VkPipelineColorBlendAttachmentState hostBlendScaleDestination(){
    return {VK_TRUE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_SRC_ALPHA,VK_BLEND_OP_ADD,VK_BLEND_FACTOR_ZERO,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_ADD,
            VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT};
}
// blend: alpha over the target, the target's alpha kept.
inline VkPipelineColorBlendAttachmentState hostBlendAlpha(){
    return {VK_TRUE,VK_BLEND_FACTOR_SRC_ALPHA,VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,VK_BLEND_OP_ADD,VK_BLEND_FACTOR_ZERO,VK_BLEND_FACTOR_ONE,
            VK_BLEND_OP_ADD,0xf};
}

// GPU time per pass: two timestamps per pass, Slots world passes in flight, read back (without waiting)
// when a slot comes round again or the device goes, summed per name and logged every LogFrames passes.
struct HostTimer {
    static constexpr unsigned Slots=4,Stages=16,LogFrames=3600;
    VkQueryPool pool=VK_NULL_HANDLE;double msPerTick=0;uint64_t mask=~0ull;
    unsigned slot=0,used[Slots]={};bool written[Slots]={},open=false;
    const char* names[Slots][Stages]={};
    struct Total {const char* name;double ms;unsigned long long n;};
    std::vector<Total> totals;unsigned long long frames=0;
};

struct HostState {
    bool tried=false,ok=false;
    VkSampler nearest=VK_NULL_HANDLE,linear=VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout=VK_NULL_HANDLE;
    VkPipelineLayout layout=VK_NULL_HANDLE;
    VkDescriptorPool pool=VK_NULL_HANDLE;
    VkShaderModule vertex=VK_NULL_HANDLE;
    VkBuffer weatherArt=VK_NULL_HANDLE;VkDeviceMemory weatherArtMemory=VK_NULL_HANDLE;
    VkBuffer regs=VK_NULL_HANDLE;VkDeviceMemory regsMemory=VK_NULL_HANDLE;
    struct PassKey {VkFormat format;VkAttachmentLoadOp load;VkImageLayout initial,final;VkRenderPass pass;};
    std::vector<PassKey> passes;
    struct Pipe {const uint32_t* code;const uint32_t* vertexCode;VkRenderPass pass;VkPipelineColorBlendAttachmentState blend;VkPipeline pipeline;};
    std::vector<Pipe> pipelines;
    std::unordered_map<const uint32_t*,VkShaderModule> modules;
    std::unordered_map<HostKey,HostFrame,HostKeyHash> frames;
    HostTimer timer;
    uint32_t timestampBits=0;float timestampPeriod=0;   // set by CreateDevice: the smallest valid bits of the queue families the client asked for
};
