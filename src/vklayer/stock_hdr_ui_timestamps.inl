// Lab-only observation of the original stock GPU phase timestamps.
void traceStockHdrUiTimestamp(VkCommandBuffer cb,VkPipelineStageFlagBits stage,VkQueryPool pool,uint32_t query){
    if(!capturing.load(std::memory_order_relaxed)||stage!=VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT)return;
    static const bool enabled=[] {
        const char* value=getenv("NORTHLIGHT_VKLAYER_HDR_UI_TIMESTAMPS");
        return value&&std::strcmp(value,"1")==0;
    }();
    if(!enabled)return;
    const char* label=nullptr;
    switch(query){
        case 0x03:label="world-enter";break;
        case 0x0a:label="ui-layer-enter";break;
        case 0x0b:label="ui-layer-return";break;
        case 0x0d:label="world-return";break;
        default:return;
    }
    using namespace NorthlightX64World;
    using Reader=bool(*)(uintptr_t,void*,size_t);
    const auto reader=static_cast<Reader>(read);
    constexpr StockCodeProof markerCode[]={
        {0x103466,15,UINT64_C(0xf1a04d40ae87863e)}, // screen layer entry ID 10
        {0x103568,11,UINT64_C(0x9e197fc587507725)}, // screen layer return ID 11
        {0x67d797,11,UINT64_C(0x5811b3c17618f936)}, // world entry ID 3
        {0x67d8dd,11,UINT64_C(0x436083a6debf3d51)}, // world return ID 13
        {0x9de429,12,UINT64_C(0x474cd4dd3a9ead49)}, // deferred opcode and marker ID
        {0xa0ee94,4,UINT64_C(0x87f2bc75e6c5642f)},  // opcode 10 switch entry
        {0xa0eda5,11,UINT64_C(0x60b59c1167994b81)}, // deferred replay consumes the ID
        {0xa2f400,40,UINT64_C(0x3a02b8f4c0051ec8)}, // current open slot and query pool
        {0xa2f446,53,UINT64_C(0x6cbf7bd49fcf25c6)}, // primary, pool, stage, index, dispatch
    };
    const auto& image=verifiedImage();
    const auto base=image.world.base;
    static const auto proof=[&] {
        if(!image.vulkanDeviceVtable||!verifyStockCode(reader,base,image.text,markerCode))return StockRendererFrame{};
        return verifyStockRendererFrame(reader,base,image.text,image.data);
    }();
    uint64_t serial=0;
    if(!readStockRendererFrame(reader,proof,serial))return;
    constexpr uintptr_t slotIndex=0x11620d0,slotTable=0x115c590,slotStride=0x1690;
    uint32_t slot=0;
    if(!image.data.contains(slotIndex,sizeof slot)||!reader(base+slotIndex,&slot,sizeof slot)||slot>=3)return;
    const uintptr_t entry=slotTable+slot*slotStride;
    VkCommandBuffer primary=VK_NULL_HANDLE;
    VkQueryPool expected=VK_NULL_HANDLE;
    if(!image.data.contains(entry+0x28,sizeof primary)||!image.data.contains(entry+0xe0,sizeof expected)||
       !reader(base+entry+0x28,&primary,sizeof primary)||!reader(base+entry+0xe0,&expected,sizeof expected)||primary!=cb||expected!=pool)return;
    void* callstack[16]{};
    const unsigned depth=CaptureStackBackTrace(0,uint32_t(std::size(callstack)),callstack,nullptr);
    const auto hasReturn=[&](uintptr_t address){
        return std::find(callstack,callstack+depth,reinterpret_cast<void*>(base+address))!=callstack+depth;
    };
    if(!hasReturn(0xa2f473))return;
    const char* route=hasReturn(0xa0edb0)?"deferred":hasReturn(0x9de44d)?"inline":"unknown";
    uint64_t current=0;
    if(!readStockRendererFrame(reader,proof,current)||current!=serial)return;
    record(cb,fmt("STOCK_HDR_PHASE query=%u phase=%s native_frame=%llu slot=%u primary=%llx query_pool=%llx route=%s",
                  query,label,(unsigned long long)serial,slot,hid(cb),hid(pool),route));
}
