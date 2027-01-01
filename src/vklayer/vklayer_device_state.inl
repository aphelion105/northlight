// Private state of one Vulkan logical device. Included before the dispatch table.
struct Device;

struct Memory {void* mapped=nullptr;VkDeviceSize mapOffset=0,size=0,allocation=0;uint32_t type=0;VkMemoryPropertyFlags flags=0;};
struct Buffer {VkDeviceMemory memory=VK_NULL_HANDLE;VkDeviceSize memoryOffset=0,size=0;VkBufferUsageFlags usage=0;};
struct SetBinding {uint32_t binding;VkDescriptorType type;VkBuffer buffer;VkDeviceSize offset,range;};
struct ModuleClass {
    nlvk::DrawClass value=nlvk::DrawClass::Unknown;
    bool listed=false;
    NorthlightWeather::Kind weather=NorthlightWeather::Kind::None;
    uint64_t hash=0;
    unsigned pointLights=0;
    nlvk::ModelLighting modelLighting=nlvk::ModelLighting::Unknown;
    // Shared with dynamic depth copies and fragment passes that preserve the stock shader.
    std::shared_ptr<const std::vector<uint32_t>> words;
    nlvk::LiquidSurface liquid=nlvk::LiquidSurface::Unknown;
    bool worldGlow=false;
    nlvk::stock_material::Source material;
    unsigned varyings=0;     // Typed vertex outputs for stock patch stages.
    unsigned diffuseMask=3;  // M2 environment coordinates never supply height.
    bool actorMultiDraw=false;
    uint32_t usedSets=~0u;   // Bitmask of DescriptorSet decorations referenced by this SPIR-V module.
};
struct PassShape {
    std::vector<VkAttachmentDescription> attachments;
    std::vector<VkAttachmentReference> colors;
    int depth=-1;
    bool simple=false,waterLayout=false;
    std::vector<VkSubpassDependency> dependencies;
};
struct ViewInfo {VkImage image;VkFormat format;VkImageAspectFlags aspect;bool sampled=false,transferSource=false,baseView=false;};
struct FramebufferInfo {
    std::vector<VkImageView> views;
    uint32_t width,height,layers=1;
    VkFramebuffer marker=VK_NULL_HANDLE;
    bool plain=false;
};
// The client can finish writing uniform data between recording and submission.
struct PendingRead {const float* ptr;bool full;int kind=0;const float* rows=nullptr;size_t rowCount=0;};
struct TerrainWeatherBind {VkPipeline pipeline;NorthlightX64World::StockPrecipitationSample sample;};
struct EquipmentFogTrace {
    std::atomic<unsigned> binds{0},draws{0},direct{0},indirect{0},withoutJournal{0};
    std::atomic<unsigned> reports{0};
};
struct Recording {
    std::vector<std::string> lines;std::vector<PendingRead> reads;std::vector<VkCommandBuffer> secondaries;VkDescriptorSet set3=VK_NULL_HANDLE;
    uint64_t terrainGeneration=0;
    VkRenderPass terrainPass=VK_NULL_HANDLE;
    std::vector<TerrainWeatherBind> terrainWeatherBinds;
};
struct OpenPass {VkRenderPass rp=VK_NULL_HANDLE;VkFramebuffer fb=VK_NULL_HANDLE;VkRect2D area{};unsigned executes=0;
                std::vector<VkCommandBuffer> secondaries;bool legacySecondary=false,waterCaptured=false,waterBlocked=false;
                uint64_t earlySpellStamp=0;bool earlySpellSplit=false,magmaBracket=false,magmaColourBracket=false;
                bool inlinePass=false,secondaryContents=false;};
struct LiveProjection {
    nlvk::Projection value,logged;
    VkRect2D area{};
    uint32_t cursor=0,candidates=0;
    unsigned long long frames=0,hits=0,misses=0;
    bool valid=false,reportedMiss=false;
};
struct LiveFog {nlvk::Fog value,logged;bool has=false;unsigned long long frames=0,hits=0;};
struct FrameStats {unsigned long long stack=0,basis=0,failed=0,sky=0,drawAge[5]={},buildings=0,scenery=0,drawUnmatched=0,drawNone=0;nlvk::WorldRead last=nlvk::WorldRead::Ok;bool logged=false;char map[64]={};};
struct HazeDraw {VkDescriptorSet set{};uint32_t instance=0;};
// An indirect actor draw's command source: the host reads its draws to split them between the near and detail maps.
struct ReplayIndirect {VkBuffer args=VK_NULL_HANDLE,count=VK_NULL_HANDLE;VkDeviceSize argsOffset=0,countOffset=0;uint32_t max=0,stride=0;bool indexed=false;};
struct BuildingBatch {VkDescriptorSet set{};ReplayIndirect call;};
// A journaled command. Descriptor-set binds and push constants, which every command buffer journals, are kept inline
// (no heap); anything larger or rarer goes through the callable.
struct ReplayRun {
    static constexpr uint32_t MaxSets=8,MaxOffsets=8,MaxPushBytes=128;   // 128 = the Vulkan minimum maxPushConstantsSize
    struct Sets {VkPipelineBindPoint point;VkPipelineLayout layout;uint32_t first,setCount,offsetCount;
                 VkDescriptorSet sets[MaxSets];uint32_t offsets[MaxOffsets];};
    struct Push {VkPipelineLayout layout;VkShaderStageFlags stages;uint32_t offset,size;unsigned char bytes[MaxPushBytes];};
    enum class Tag:uint8_t {Call,Sets,Push} tag=Tag::Call;
    std::function<void(Device*,VkCommandBuffer)> call;
    union {Sets sets;Push push;};
    ReplayRun() {}
    template<class F,class=std::enable_if_t<!std::is_same_v<std::decay_t<F>,ReplayRun>>> ReplayRun(F&& f):call(std::forward<F>(f)) {}
    // False when the arguments do not fit inline; the caller then journals a callable instead.
    static bool bindSets(ReplayRun& r,VkPipelineBindPoint point,VkPipelineLayout layout,uint32_t first,uint32_t setCount,const VkDescriptorSet* sets,
                         uint32_t offsetCount,const uint32_t* offsets){
        if(setCount>MaxSets||offsetCount>MaxOffsets)return false;
        r.tag=Tag::Sets;r.sets={point,layout,first,setCount,offsetCount,{},{}};
        if(setCount)std::memcpy(r.sets.sets,sets,setCount*sizeof(VkDescriptorSet));
        if(offsetCount)std::memcpy(r.sets.offsets,offsets,offsetCount*sizeof(uint32_t));
        return true;
    }
    static bool pushConstants(ReplayRun& r,VkPipelineLayout layout,VkShaderStageFlags stages,uint32_t offset,uint32_t size,const void* values){
        if(size>MaxPushBytes)return false;
        r.tag=Tag::Push;r.push={layout,stages,offset,size,{}};
        if(size)std::memcpy(r.push.bytes,values,size);
        return true;
    }
    explicit operator bool() const {return tag!=Tag::Call||bool(call);}
    void operator()(Device* d,VkCommandBuffer c) const;   // defined after Device
};
struct ReplayOp {
    enum Kind:uint8_t {State,Pipeline,Draw,Actor,SceneDraw,Receiver,SkyEmission,Terrain,Grass} kind;
    VkPipeline pipeline;
    ReplayRun run;
    HazeDraw actor{};
    uint32_t instances=0;
    uint8_t equipmentBank=0;   // point lights the draw's vertex shader reads
    bool nameDraw=false;       // a Draw of the world-name program (AoBloom name mask), with the viewport it was recorded under
    VkViewport nameViewport{};
    nlvk::DrawClass receiver{};   // what a Receiver draw is
    uint32_t primitives=0;     // triangles per instance of a direct Actor draw; 0 when the range comes from an indirect command
    ReplayIndirect indirect{}; // set for indirect Actor draws
    uint8_t skyLayerRole=0;    // 0=none, 1=SkyBackground, 2=SkyForeground, 3=filtered star/cloud transmission (ReplayMask::SkyLayers)
    bool skyOpaqueBg=false;    // true when opaque SkyBackground (for after-foreground fail-closed guard)
    VkPipeline livePipeline=VK_NULL_HANDLE; // driver-facing game bind, used for restore
    bool dynamicPipeline=false;
    uint32_t restartState=0; // dynamic values or buffer bindings supplied by this command
    bool usesDrawPipeline=false;
    bool felMagma=false;       // a liquid draw that samples a fel magma texture (ReplayMask::FelMagma)
    bool rigidReceiver=false,unlitReceiver=false;
    bool hdrOpaque=false,hdrLight=false; // depth-equal FP16 reference and eligible lifted draws
    bool particleLightDraw=false;
    bool skyFlashDraw=false;   // true when additive SkyLightning draw (ReplayMask::SkyFlash)
};
struct QuestCullInput;
struct ReplayList {
    nlvk::WorldBoundary boundary;
    nlvk::BoundaryPipeline boundaryPipeline;
    VkViewport boundaryViewport{};
    VkExtent2D boundaryExtent{};
    VkFramebuffer boundaryWorld{};
    bool boundaryStateLost=false;
    // Only the client's begin can establish this proof. Internal LOADs never reset it.
    VkRenderPass stencilFreePass=VK_NULL_HANDLE;
    bool stencilPipelineKnown=false;
    bool active=false,broken=false;std::vector<ReplayOp> ops;
    bool oneTime=false;
    uint32_t lampBytes=0; // append-only within one recording, including multiple world passes
    unsigned actorDraws=0,grassDraws=0,terrainDraws=0,nameDraws=0,skyLayerDraws=0,skyFlashDraws=0,felDraws=0,sceneDraws=0;   // sceneDraws: nlvk::sceneDrawClass
    unsigned hdrDraws=0,hdrLightDraws=0,skyEmitterDraws=0,particleLightDraws=0;
    bool actorCaptured=false,terrainCaptured=false;
    unsigned receiverDraws=0;  // draws that receivermarks::mark may replay
    unsigned surfaceDraws=0;   // nlvk::worldSurfaceClass, counted without a journal too
    bool skyPreserveNative=false,skyDomeSeen=false,skyForegroundSeen=false;
    bool nativeCelestial=false;
    unsigned activeQueries=0;
    bool simultaneousUse=false,conditionalRendering=false,transformFeedback=false;
    VkPrimitiveTopology dynamicTopology=VK_PRIMITIVE_TOPOLOGY_MAX_ENUM;
    VkDescriptorSet set3{};HazeDraw models[4]{},buildings[4]{};BuildingBatch buildingBatches[4]{};unsigned modelCount=0,buildingCount=0,buildingBatchCount=0,rainPrimitives=0,snowPrimitives=0,sandPrimitives=0;
    nlvk::LiquidOrder liquidOrder=nlvk::LiquidOrder::Unclassified;
    size_t firstLiquid=0;
    VkViewport viewport{},waterViewport{};
    bool waterDraw=false,waterViewportChanged=false;
    bool waterJournal=false,waterUnsupported=false,waterPrimaryGuard=false;
    bool directWater=false;   // a world pass drawn into the primary, whose liquid captureDirectWater can handle
    uint64_t earlySpellStamp=0;
    VkRenderPass inheritedPass=VK_NULL_HANDLE;
    VkFramebuffer inheritedFramebuffer=VK_NULL_HANDLE;
    std::shared_ptr<QuestCullInput> questCull;
    nlvk::aurora::Recording aurora;
    // A primary's state commands (graphics pipeline, sets, push constants, buffers, dynamic state) outside the
    // journaled world pass, so a world pass drawn inline can be replayed and the primary's state restored after the
    // layer's passes. Cleared when the primary executes secondaries (its state is then undefined); primaryBroken when
    // a command could not be kept or the journal hit PrimaryStateCap.
    bool primaryJournal=false,primaryBroken=false,primaryStateLost=false;std::vector<ReplayOp> primaryState;
};
constexpr size_t PrimaryStateCap=16384;
enum class MaskKind:uint8_t {Effect,Water,Actor,Inert};   // Inert: the draw writes nothing; the replay skips it (no pipeline)
struct MaskVariant {VkPipeline pipeline=VK_NULL_HANDLE;MaskKind kind=MaskKind::Effect;bool gpuSkinned=false;VkPipeline distant=VK_NULL_HANDLE;};
struct LiquidMaskVariant {VkPipeline pipeline=VK_NULL_HANDLE;nlvk::LiquidSurface material=nlvk::LiquidSurface::Unknown;
                          VkPipeline projected=VK_NULL_HANDLE,stock=VK_NULL_HANDLE;};   // stock: draws the liquid's own colour
// Reusable readback for shot.request on this device.
struct AoShot {bool requested=false,recorded=false;unsigned long long at=0;VkBuffer buffer=VK_NULL_HANDLE;VkDeviceMemory memory=VK_NULL_HANDLE;
               void* mapped=nullptr;VkDeviceSize size=0;uint32_t w=0,h=0;bool rgba=false;};
// shot.request also copies the world target between the layer's passes: the file written for each stage, and what it holds.
struct ShotStage {const wchar_t* file;const char* what;};
constexpr ShotStage ShotStages[]={{L"\\shot-pre.bmp","before any layer pass"},{L"\\shot-composite.bmp","after the lighting composite"},
                                  {L"\\shot-aonight.bmp","after contact AO and night brightness"},{L"\\shot-sky.bmp","after sky clouds"},
                                  {L"\\shot-worldfog.bmp","after world fog"},{L"\\shot-fogs.bmp","after haze, regional fog, fog clouds and lamp fog"},
                                    {L"\\shot-veil.bmp","after solar veil"},
                                    {L"\\shot-bloom.bmp","after contact bloom"},{L"\\shot-appear.bmp","after stock regional appearance"},
                                    {L"\\shot-names.bmp","after name restore"}};
constexpr unsigned ShotStageCount=sizeof ShotStages/sizeof *ShotStages;

constexpr uint32_t HostTextures=16,RegsBinding=16,WeatherArtBinding=17;
constexpr uint32_t StorageImageBinding=17;   // the compute layout's storage image (WeatherArtBinding is the graphics layout's)
constexpr VkDeviceSize RegsBytes=VkDeviceSize(NorthlightEffectRegisters::Rows)*16;

struct HostTarget {VkImage image=VK_NULL_HANDLE;VkDeviceMemory memory=VK_NULL_HANDLE;VkImageView view=VK_NULL_HANDLE;
                   uint32_t w=0,h=0;VkFormat format=VK_FORMAT_UNDEFINED;
                   uint32_t failedFrame=0;};   // Only for a named target without a view.
// A sampled input: a view in the layout it is in while the pass runs (the world depth is DEPTH_STENCIL_READ_ONLY).
struct HostTexture {VkImageView view=VK_NULL_HANDLE;bool linear=false;VkImageLayout layout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                    VkSampler sampler=VK_NULL_HANDLE;
                    bool operator==(const HostTexture& o)const{return view==o.view&&linear==o.linear&&layout==o.layout&&sampler==o.sampler;}};
struct HostImmutableTexture {
    bool tried=false,usable=false,resident=false;
    nlvk::RegionRetry retry;
    HostTarget image;
    std::vector<VkBufferImageCopy> copies;
    VkSampler wrap=VK_NULL_HANDLE;
    VkBuffer staging=VK_NULL_HANDLE;
    VkDeviceMemory memory=VK_NULL_HANDLE;
    VkEvent uploaded=VK_NULL_HANDLE;
};
struct HostKey {VkImageView color,depth;VkImage depthImage;uint32_t w,h;
                VkImageLayout colorLayout,depthLayout;VkRect2D area;
                VkCommandBuffer owner=VK_NULL_HANDLE;
                bool operator==(const HostKey& o)const{
                    return color==o.color&&depth==o.depth&&depthImage==o.depthImage&&w==o.w&&h==o.h&&owner==o.owner&&
                           colorLayout==o.colorLayout&&depthLayout==o.depthLayout&&
                           area.offset.x==o.area.offset.x&&area.offset.y==o.area.offset.y&&
                           area.extent.width==o.area.extent.width&&area.extent.height==o.area.extent.height;
                }};
struct HostKeyHash {size_t operator()(const HostKey& k)const{return std::hash<void*>()((void*)k.color)^(std::hash<void*>()((void*)k.depth)<<1)^
    std::hash<void*>()(k.owner)^(size_t(k.w)<<20)^k.h;}};

// The world pass's attachments, from its render pass and framebuffer (hostWorld).
struct HostWorld {HostKey key{};VkImage colorImage=VK_NULL_HANDLE;VkFormat colorFormat=VK_FORMAT_UNDEFINED,depthFormat=VK_FORMAT_UNDEFINED;
                  VkImageLayout colorLayout=VK_IMAGE_LAYOUT_UNDEFINED,depthLayout=VK_IMAGE_LAYOUT_UNDEFINED;VkRect2D area{};
                  bool sampledColor=false,transferColor=false;};

struct MagmaPatterns;
struct MagmaBakeRecording {};

struct TideglassGroundHeights {
    std::vector<float> bed,shore;   // four floats a cell
    float origin[2]{};
    bool liquid=false,slime=false;
};

// One bank per full extent. Half-resolution light and fog round down, but
// froxel grids round up. The last submitted set can outlive its HostFrames.
struct HostHistoryImages {
    uint64_t id=0;
    uint32_t w=0,h=0;
    size_t frames=0;
    HostTarget light[2],distance[2],fog[2][2];
    HostTarget froxels[3];
    nlvk::RegionRetry froxelRetry;
    int froxelLogKey=-1;
};
struct HdrWsiTimer;
struct HostFrame {
    bool ok=false;uint32_t failedFrame=0;HostWorld world;
    HostHistoryImages* history=nullptr;
    uint64_t skippedHistoryFrame=0;
    VkFramebuffer sourceFramebuffer=VK_NULL_HANDLE;
    VkRenderPass sourcePass=VK_NULL_HANDLE;
    HdrWsiTimer* presentationTimer=nullptr;   // only the frame owned by a scRGB swapchain image
    VkDescriptorSet actorSunSet=VK_NULL_HANDLE;
    VkBuffer lampDraws{};
    VkDeviceMemory lampDrawMemory{};
    void* lampMapped=nullptr;
    bool lampUploadTried=false;
    VkDescriptorSet lampMergeSet=VK_NULL_HANDLE;
    VkDescriptorPool lampMergePool=VK_NULL_HANDLE;   // the pool lampMergeSet came from
    VkImageView depth=VK_NULL_HANDLE;   // the world depth's depth aspect, for sampling
    VkImageView depthStencil=VK_NULL_HANDLE;   // both aspects, to bind it as a read-only attachment (receiver marks); null without stencil
    VkBuffer regs=VK_NULL_HANDLE;
    VkDeviceMemory regsMemory=VK_NULL_HANDLE;
    std::list<std::pair<const char*,HostTarget>> targets;   // a list: hostTarget hands out pointers
    // The image and completion event are private to a single primary.
    struct UploadCompletion {
        enum State {Empty,Pending,Resident,Untracked} state=Empty;
        VkEvent uploaded=VK_NULL_HANDLE;
        void restart(Device*);
        bool resident(Device*);
        void record(Device*,VkCommandBuffer) const;
        void destroy(Device*);
    };
    struct TerrainUpload {
        bool tried=false;
        HostTarget image;
        VkBuffer buffer=VK_NULL_HANDLE;
        VkDeviceMemory memory=VK_NULL_HANDLE;
        std::weak_ptr<const NorthlightRegionalFog::Field> field;
        UploadCompletion completion;
    } terrain;
    struct AppearanceUpload {
        bool counted=false;
        std::array<HostTarget,NorthlightTone::StopCount> images{};
        std::array<UploadCompletion,NorthlightTone::StopCount> completion{};
        NorthlightTone::BakeKeys staged{};
        VkBuffer buffer=VK_NULL_HANDLE;
        VkDeviceMemory memory=VK_NULL_HANDLE;
        unsigned char* mapped=nullptr;
    } appearance;
    struct Fb {VkRenderPass pass;std::vector<VkImageView> views;VkFramebuffer fb;};
    struct NeutralImage {
        const HostTarget* image=nullptr;   // Stable entry in targets until hostFreeFrame.
        UploadCompletion completion;
    } neutral[NorthlightScreenNeutral::Count];
    std::vector<Fb> framebuffers;
    struct Set {HostTexture t[HostTextures];VkDescriptorSet set;VkDescriptorPool pool;bool weatherArt;};
    std::vector<Set> sets;
    struct ComputeSet {HostTexture t[HostTextures];VkImageView storage;VkDescriptorSet set;VkDescriptorPool pool;};
    std::vector<ComputeSet> computeSets;
    std::vector<std::shared_ptr<const nlvk::static_mirror::DeviceArena>> staticMirrorPins;
    bool replayableLampWrites=false;
    uint64_t sunMapOwner=0;
    struct LiquidMediaUpload {
        HostImmutableTexture texture;
        std::shared_ptr<const NorthlightLiquidArchive::LiquidMedia> source;
    } liquidMedia;
    struct GroundUpload {
        HostImmutableTexture bed,shore;
        std::shared_ptr<const TideglassGroundHeights> source;
    } tideglassGround,tideglassFarGround;
    std::shared_ptr<MagmaBakeRecording> magmaBake;
    bool usesMagmaPatterns=false;
    HostTarget magmaGlowHalo;
    VkImageView magmaGlowMips=VK_NULL_HANDLE;
    HostTarget magmaGlowColours;   // the halo's ordinary and fel shares, only while both are drawn
    VkImageView magmaGlowColourMips=VK_NULL_HANDLE;
    uint32_t magmaGlowLevels=1;
};

// One fullscreen triangle into a target, as GxEffects::Pass describes one.
struct HostPass {
    const char* name="pass";                         // the timing stage (and the log)
    const uint32_t* code=nullptr;size_t bytes=0;     // fragment SPIR-V
    const uint32_t* vertexCode=nullptr;size_t vertexBytes=0;uint32_t vertexCount=3;
    const HostTarget* target=nullptr;                // null: the world colour, loaded and kept in its layout
    bool clearTarget=false;
    bool loadTarget=false;                           // keep the target's contents (it is in SHADER_READ_ONLY); ignored with clearTarget
    VkClearColorValue clearColor{};                  // the value clearTarget clears to
    VkPipelineLayout extraLayout=VK_NULL_HANDLE;
    VkDescriptorSet extraSet=VK_NULL_HANDLE;
    VkDescriptorSet secondExtraSet=VK_NULL_HANDLE;   // only with extraSet
    VkRect2D viewport{};                             // zero extent: the whole target; the world colour is clipped to the pass's area
    VkRect2D scissor{};                              // non-zero extent: draw only inside it (a target pass; the viewport stays)
    HostTexture textures[HostTextures]{};bool weatherArt=false;
    // The world colour pass with the world's depth-stencil bound read-only and the stencil tested EQUAL ((stencil & compareMask) == reference),
    // for the receiver marks (receiver_marks.inl). Also valid on a populated full-size HDR target.
    struct Stencil {bool on=false;uint32_t compareMask=0,reference=0;} stencil;
    const float (*rows)[4]=nullptr;uint32_t rowCount=0;   // Regs c[0 .. rowCount-1]; the rest keep what an earlier pass wrote
    VkPipelineColorBlendAttachmentState blend{VK_FALSE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ZERO,VK_BLEND_OP_ADD,
                                              VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ZERO,VK_BLEND_OP_ADD,0xf};
    // Extra targets share the first target's size and clear/load behaviour.
    // A shader may still write locations for which no image is bound.
    const HostTarget* more[2]={};
    uint32_t colorOutputs=1;
    uint32_t colorSlots()const{
        const uint32_t bound=!target?1u:more[1]?3u:more[0]?2u:1u;
        return std::max(bound,colorOutputs);
    }
    VkPipelineColorBlendAttachmentState moreBlend[2]{
        {VK_FALSE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ZERO,VK_BLEND_OP_ADD,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ZERO,VK_BLEND_OP_ADD,0xf},
        {VK_FALSE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ZERO,VK_BLEND_OP_ADD,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ZERO,VK_BLEND_OP_ADD,0xf}};
};

// One compute dispatch (hostDispatch): a shader that writes `image` (a storage image at binding 17) and reads the
// sampled textures and Regs rows like a HostPass does.
struct HostCompute {
    const char* name="compute";                      // the timing stage (and the log)
    const uint32_t* code=nullptr;size_t bytes=0;     // compute SPIR-V
    const HostTarget* image=nullptr;
    HostTexture textures[HostTextures]{};
    const float (*rows)[4]=nullptr;uint32_t rowCount=0;
    uint32_t groups[3]={1,1,1};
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
// blend: premultiplied alpha over RGB, alpha untouched (D3D11 Weather::premultiplied, d3d11_weather.h).
inline VkPipelineColorBlendAttachmentState hostBlendPremultiplied(){
    return {VK_TRUE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,VK_BLEND_OP_ADD,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ZERO,
            VK_BLEND_OP_ADD,VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT};
}

// GPU time per pass: two timestamps per pass, Slots recordings in flight, read back (without waiting)
// when a slot comes round again or the device goes, summed per name and logged every LogFrames passes.
struct HostTimer {
    // GpuBudgetMs compares the sum of these passes, so Stages must cover the busiest frame.
    static constexpr unsigned Slots=nlvk::TimerSlots,Stages=128,LogFrames=3600;
    VkQueryPool pool=VK_NULL_HANDLE;double msPerTick=0;uint64_t mask=~0ull;
    unsigned slot=0,used[Slots]={};bool overflow[Slots]={},open=false;
    // One static and one actor interval per recording. Statistics follow
    // the same reset event, ownership and harvest as their timestamps.
    struct ShadowInterval {int stage=-1;unsigned draws=0,faces=0,groups=0,saved=0;uint64_t tick=0;double recordMs=0;};
    bool shadowStats=false;
    VkQueryPool statistics=VK_NULL_HANDLE;
    ShadowInterval shadow[Slots][2]{};
    nlvk::WorldTimerPrefix prefix;
    VkCommandBuffer owner[Slots]={};
    VkEvent reset[Slots]={};
    const char* names[Slots][Stages]={};
    nlvk::Family families[Slots][Stages]={};
    nlvk::GpuStageWindow::Tag tags[Slots]={};
    nlvk::GpuStageWindow stageWindow;   // diagnostics only, GpuBudgetMs never reads it
    struct Total {const char* name;double ms;unsigned long long n;};
    std::vector<Total> totals;unsigned long long frames=0;
    // Completed queries since the last present and the latest published group, under hostLock.
    NorthlightPerformance::EffectGpuCosts pendingGpu,lastGpu;
    NorthlightPerformance::EffectDetails pendingPasses,lastPasses;
    NorthlightPerformance::CpuDetailCollector cpuPasses;
    unsigned long long lastGpuTick=0;
    NorthlightPerformance::FamilyCpuTotals pendingCpu{};
    NorthlightGpuBudget::Controller budget;unsigned long long lastQpc=0,budgetChanges=0,budgetPresents=0;double budgetMsSum=0;unsigned budgetSamples=0;
};

struct HostState {
    bool tried=false,ok=false;
    nlvk::RegionRetry initRetry;
    VkSampler nearest=VK_NULL_HANDLE,linear=VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout=VK_NULL_HANDLE;
    VkPipelineLayout layout=VK_NULL_HANDLE;
    std::vector<VkDescriptorPool> pools;
    VkShaderModule vertex=VK_NULL_HANDLE;
    VkBuffer weatherArt=VK_NULL_HANDLE;VkDeviceMemory weatherArtMemory=VK_NULL_HANDLE;
    VkBuffer regs=VK_NULL_HANDLE;VkDeviceMemory regsMemory=VK_NULL_HANDLE;
    struct NoiseVolume {
        struct Source {std::vector<uint8_t> voxels;NorthlightFogClouds::Quantiles distribution;};
        nlvk::RegionRetry retry;
        std::shared_future<Source> generation;
        HostImmutableTexture texture;
        NorthlightFogClouds::Quantiles distribution;
    } noise;
    HostImmutableTexture skyCloudAtlas;
    HostImmutableTexture menuSnowArt,menuRoofArt,menuZeroMask;
    struct SkyCloudVolume {
        using Levels=std::vector<std::vector<uint8_t>>;
        bool usable=false;
        nlvk::RegionRetry retry;
        std::shared_future<Levels> generation[2];
        HostImmutableTexture textures[2];
        NorthlightX64World::StockCloudCover weather;
    } skyCloudVolume;
    HostImmutableTexture celestialArt[2];
    std::shared_future<std::vector<NorthlightCelestialDisc::Texture>> celestialLevels[2];
    nlvk::RegionRetry celestialRetry[2];
    unsigned celestialArtWidth[2]={};
    bool magmaPatternsSupported=false,magmaGlowSupported=false;
    VkSampler magmaGlowSampler=VK_NULL_HANDLE;
    uint32_t magmaGraphicsQueues=0;
    std::atomic<bool> magmaBakeTracked{false};
    std::atomic<bool> magmaQueueSyncUsed{false};
    std::shared_ptr<MagmaPatterns> magmaPatterns;
    struct UnderwaterArchive {
        NorthlightLiquidArchive::OpenRequest opening;
        NorthlightLiquidArchive::LiquidTiles tiles;
        struct Media {
            char map[sizeof(nlvk::FrameState::map)]{};
            nlvk::RegionRetry retry;
            std::shared_ptr<const NorthlightLiquidArchive::LiquidTiles::Region> source;
            std::shared_ptr<const NorthlightLiquidArchive::LiquidMedia> ready;
            std::future<std::shared_ptr<const NorthlightLiquidArchive::LiquidMedia>> pending;
        } media;
    } underwaterArchive;
    nlvk::static_mirror::State staticMirror;
    nlvk::static_mirror::FarState staticSunNear;
    nlvk::static_mirror::FarState staticSunFar;
    nlvk::static_mirror::FarState staticSunTerrain;   // terrain casters out to the regional shadow reach
    nlvk::TerrainReachMemo terrainReach;
    struct PassKey {VkFormat format;VkAttachmentLoadOp load;VkImageLayout initial,final;VkRenderPass pass;};
    std::vector<PassKey> passes;
    // The world colour pass with the depth-stencil attached read-only: colour and depth formats, colour layout.
    struct StencilPassKey {VkFormat color,depth;VkImageLayout colorLayout;VkRenderPass pass;};
    std::vector<StencilPassKey> stencilPasses;
    // Formats are indexed by shader location. VK_FORMAT_UNDEFINED means the slot has no image.
    struct MultiPassKey {VkFormat format[3];uint32_t count;VkAttachmentLoadOp load;VkImageLayout initial;VkRenderPass pass;VkImageLayout worldLayout=VK_IMAGE_LAYOUT_UNDEFINED;};
    std::vector<MultiPassKey> multiPasses;
    struct Pipe {const uint32_t* code;const uint32_t* vertexCode;VkFormat format;VkPipelineLayout layout;VkPipelineColorBlendAttachmentState blend;VkPipeline pipeline;
                 uint32_t count=1;VkFormat moreFormat[2]={};VkPipelineColorBlendAttachmentState moreBlend[2]={};
                 bool stencil=false;VkRenderPass pass=VK_NULL_HANDLE;};   // a stencil pipeline is also keyed by its render pass
    std::vector<Pipe> pipelines;
    std::unordered_map<const uint32_t*,VkShaderModule> modules;
    // Keep allocation retries local to the layout or the specific shader.
    struct Compute {
        bool storageImages=false;   // CreateDevice: RGBA16F can be a storage image and sampled
        bool tried=false,unavailableLogged=false;
        nlvk::RegionRetry layoutRetry;
        VkDescriptorSetLayout setLayout=VK_NULL_HANDLE;
        VkPipelineLayout layout=VK_NULL_HANDLE;
        struct Pipe {const uint32_t* code;VkPipeline pipeline;nlvk::RegionRetry retry;};
        std::vector<Pipe> pipelines;
    } compute;
    std::unordered_map<HostKey,HostFrame,HostKeyHash> frames;
    // Element addresses stay stable across rehash. Only the current
    // temporal owner can record draws against these images.
    std::unordered_map<uint64_t,HostHistoryImages> historyBanks;
    uint64_t historyId=0;
    nlvk::TemporalHistory temporal;
    // The far sun/moon maps and their fade history, one per source and resolution slot for the device (static_sun.inl):
    // per-frame images change with the client's rotating command buffers, so FarShadowInterval could never reuse them.
    static constexpr unsigned SunResolutionSlots=4; // 512, 1024, 2048, 4096
    HostTarget sunFar[SunResolutionSlots][2],sunFarHistory[SunResolutionSlots][2];
    // Both target addresses and GPU handles can be recycled. Frame identities
    // survive command re-recording and expire with the frame's target list.
    uint64_t nextSunMapOwner=0;
    struct SunMapInputs {
        using Arena=const nlvk::static_mirror::DeviceArena;
        uint64_t owner=0;   // zero identifies the shared device map
        uint32_t mapSize=0;
        std::weak_ptr<Arena> models,terrain;
        bool matches(uint64_t frame,uint32_t size,const std::shared_ptr<Arena>& m,const std::shared_ptr<Arena>& t={})const{
            return owner==frame&&mapSize==size&&!models.owner_before(m)&&!m.owner_before(models)&&
                   !terrain.owner_before(t)&&!t.owner_before(terrain);
        }
    };
    struct SunSourceCascades {
        nlvk::SunCascadeState state;
        SunMapInputs inputs[2];
        float actorCenter[3]{};bool actorCenterValid=false;
    };
    struct SunDeviceCascades {
        SunSourceCascades sources[2];
    } sunCascades[2];
    nlvk::WorldQueueWatch worldQueues;   // under hostLock
    struct TideglassRipples {   // under hostLock
        // Where the waves stand after the last step: which texture has them, and what that step was taken for.
        struct History {
            ripples::GridState state;
            unsigned index=0;
            NorthlightTideglassX64::RippleView view;
            double clock=0;
            float testSeconds=-1.f;
            unsigned long long frame=0;
        };
        // Recorded but not submitted yet. A recording that is dropped changes nothing.
        struct Recording {VkCommandBuffer cb=VK_NULL_HANDLE;unsigned long long frame=0;unsigned generation=0;History next;};
        struct Grid {
            HostTarget image[2];
            History current;
            Recording recording;
            std::vector<VkCommandBuffer> superseded;   // recordings another one replaced before they were submitted
            unsigned generation=0;   // counts submitted steps
            bool logged=false;
        } grids[2];                  // water, slime
        HostTarget marks[2];         // where something crosses the surface, rewritten for each grid
        NorthlightTideglassX64::Contacts contacts;
        char contactMap[64]={};
        unsigned long long contactFrame=0;
        bool contactsSampled=false,unavailableLogged=false;
        const char* unavailable="no filtered 32-bit float targets";   // null when the device can run the grids
    } tideglassRipples;
    struct TideglassSky {   // under hostLock
        struct Recording {VkCommandBuffer cb=VK_NULL_HANDLE;unsigned long long frame=0;char map[64]={};};
        HostTarget sky,update;      // the colours kept from frame to frame, and one frame's step
        Recording recording;        // not submitted yet
        char map[64]={};            // where the kept colours were seen, empty until a submitted recording filled them
        bool logged=false;
    } tideglassSky;
    struct HiddenWaterQueries {   // under hostLock
        static constexpr uint32_t Slots=nlvk::TimerSlots;
        struct Slot {VkEvent reset=VK_NULL_HANDLE;VkCommandBuffer owner=VK_NULL_HANDLE;unsigned epoch=0;bool pending=false;};
        VkQueryPool pool=VK_NULL_HANDLE;
        Slot slots[Slots];
        nlvk::HiddenWater state;
        std::string map;
        bool tried=false,logged=false;
    } hiddenWater;
    bool splashFormat=false;
    struct RainImpacts {
        std::mutex lock;
        NorthlightTideglass::RainPackets packets;
        std::string map;
    } rainImpacts;
    struct TideglassGround {   // under hostLock
        using Heights=TideglassGroundHeights;
        using Field=NorthlightTideglass::GroundField<NorthlightLiquidArchive::LiquidTiles>;
        static constexpr float TerrainDrift=48.f;   // how far the camera goes before the terrain is loaded again
        struct Terrain {std::string map;NorthlightGI::Vec3 at;std::shared_ptr<const NorthlightGI::BVH> scene;bool known=false;} terrain;   // known without a scene: no terrain near
        std::future<Terrain> loading;
        unsigned long long retryAt=0,frame=0;
        std::string map;
        NorthlightLiquidArchive::LiquidTiles::Window window;
        Field field;
        Field::Key wanted;
        std::shared_ptr<const Heights> heights;
        bool updated=false,ready=false,logged=false;
        const char* unavailable="no filtered 32-bit float textures";   // null when the device can sample the heights
    } tideglassGround,tideglassFarGround;   // far: coarse, only updated while lava is on screen
    NorthlightTideglass::GroundWetness groundWetness;   // under hostLock
    nlvk::SlimeTransition slimeTransition;   // under hostLock, like the zone below
    LayerZone slimeZone;
    HostTimer timer;
    uint32_t timestampBits=0;float timestampPeriod=0;   // set by CreateDevice: the smallest valid bits of the queue families the client asked for
};

// Sky-band texture tracking, skyLayers replay variants, and async nativeSkyVisibility readback (sky_textures.inl).
struct SkyTrackedImage {
    unsigned code=0;
    bool bgra=true;
    bool canopy=false,questArt=false;
    int skyLevel=-1,emissionLevel=-1;
    uint32_t skyWidth=0,skyHeight=0,emissionWidth=0,emissionHeight=0;
    uint64_t skyHash=0,emissionHash=0;
    unsigned skyFormat=0,emissionFormat=0;
    std::shared_ptr<const std::vector<uint8_t>> skyBytes;
    nlvk::skytex::Tag tag=nlvk::skytex::Tag::None;
    int billboardIdx=-1;
};
struct SkyPipelineInfo {
    bool blendEnable=false;
    VkBlendOp colorBlendOp=VK_BLEND_OP_ADD;
    VkBlendFactor srcColor=VK_BLEND_FACTOR_ONE,dstColor=VK_BLEND_FACTOR_ZERO;
    VkColorComponentFlags colorWriteMask=0xf;
    VkPrimitiveTopology topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    bool dynamicTopology=false;
    unsigned emissionSlots=0,atlasSlots=0;
    bool dynamicViewportScissor=false;
    bool replayable=false;
    VkPipeline bgPipeline=VK_NULL_HANDLE,fgPipeline=VK_NULL_HANDLE,particlePipeline=VK_NULL_HANDLE;
};
struct SkyReadback : nlvk::SkyReadbackFence {
    uint64_t submittedFrame=0;
};
struct SkyVisReadback : SkyReadback {
    VkBuffer buffer=VK_NULL_HANDLE;
    VkDeviceMemory memory=VK_NULL_HANDLE;
    void* mapped=nullptr;
};
struct SkyFlashSlot : SkyReadback {
    uint64_t selection=0;
    float inverseView[16]{};
    VkImage image=VK_NULL_HANDLE;
    VkDeviceMemory imageMemory=VK_NULL_HANDLE;
    VkImageView view=VK_NULL_HANDLE;
    VkFramebuffer framebuffer=VK_NULL_HANDLE;
    VkBuffer staging=VK_NULL_HANDLE;
    VkDeviceMemory stagingMemory=VK_NULL_HANDLE;
    void* mapped=nullptr;
    float projection[3]{};
};
struct LiquidImage {unsigned code=0;bool bgra=true;uint32_t level=0;bool fel=false;};
struct LiquidTexturesState {
    std::unordered_map<VkImage,LiquidImage> images;   // square sampled images with a 16x16 mip; guarded by objectLock
    std::atomic<unsigned> fel{0};
};
struct SkyTexturesState {
    bool assetsLoaded=false;
    std::vector<NorthlightCelestialDisc::MatchMip> sunMatch,moonMatch;
    NorthlightEmission::Catalog emissionCatalog;
    std::atomic<bool> questArtSeen{false};
    VkDescriptorSet canopySet=VK_NULL_HANDLE;
    std::array<uint32_t,2048> canopySlots{};
    std::unordered_map<VkImage,SkyTrackedImage> images;
    // objectLock. A sky model reuses the same bindless table across batches.
    VkDescriptorSet starSet=VK_NULL_HANDLE;
    unsigned starCount=0;
    uint32_t starSlots[nlvk::aurora::slotLimit]{};
    std::unordered_map<VkPipeline,SkyPipelineInfo> pipelines;
    VkRenderPass layersPass=VK_NULL_HANDLE;
    struct CelestialWarmup {
        std::atomic<uint64_t> disc[2]{{0},{0}},complete{0};
        void record(uint64_t frame,unsigned attempted,unsigned drawn){
            for(unsigned i=0;i<2;++i)if(drawn&(1u<<i))disc[i].store(frame,std::memory_order_relaxed);
            if(drawn&&drawn==attempted)complete.store(frame,std::memory_order_relaxed);
        }
        bool suppress(int index,uint64_t frame,bool enabled)const{
            // Catalog order: suncenter, moon, moon02, sunglare, moonglare.
            // Unidentified celestial layers need all attempted discs to have drawn.
            const auto& last=(index==0||index==3)?disc[0]:(index==1||index==2||index==4)?disc[1]:complete;
            return nlvk::skytex::canSuppressBillboard(last.load(std::memory_order_relaxed),frame,enabled);
        }
    } celestialWarmup;
    SkyVisReadback visReadback[2];
    nlvk::skytex::NativeSkyVisibilitySmoother visSmoother[2];
    // Independent pairs for sky lightning and world emitters. All four use
    // the same command ownership, submission fences and destruction path.
    SkyFlashSlot flashSlots[4];
    std::string flashMap;
    uint64_t flashSelection=0,lastFlashFrame=0,lastParticleFrame=0,lastFlashPoll=0;
    std::atomic<uint64_t> worldPasses{0};
    std::atomic<bool> foreverDomeLogged{false};
    std::atomic<bool> visLogged[2]{{false},{false}};
    std::atomic<bool> flashLogged{false},particleLogged{false};
    std::atomic<bool> emissionMissingLogged{false};
};
