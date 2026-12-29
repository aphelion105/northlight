#pragma once
#include <d3d9.h>
#include "m2_receiver_plan.h"
#include <chrono>
#include <unordered_map>
#include "model_normal_mrt_patch.h"

// Owns programs and a frame transaction, but borrows the existing normal RT.
// The immutable replay queue remains the rollback journal until commit.
class NorthlightNativeModelNormals {
    template<class T> static void drop(T*& p){if(p)p->Release();p=nullptr;}
    using Clock=std::chrono::steady_clock;
    struct Vertex {IDirect3DVertexShader9* source=nullptr;IDirect3DVertexShader9* shader[16]={};Clock::time_point ready[16]={};unsigned tried=0,semantics=0;bool valid=false;};
    struct Pixel {IDirect3DPixelShader9* source=nullptr;IDirect3DPixelShader9* normal[16][3]={},*zero[3]={};Clock::time_point ready[16][3]={};unsigned tried[16]={},zeroTried=0,semantics=0,outputs=0;bool valid=false;};
    std::chrono::milliseconds hybridWarmup{};
    Clock::time_point frameTime{};
    IDirect3DDevice9* d;
    void* rasterContext=nullptr;bool(*rasterReader)(void*,const D3DRENDERSTATETYPE*,unsigned,DWORD*)=nullptr;
    void* targetContext=nullptr;bool(*emptyTargets)(void*)=nullptr;
    std::unordered_map<IDirect3DVertexShader9*,Vertex> vertices;
    std::unordered_map<IDirect3DPixelShader9*,Pixel> pixels;
    // Sources are retained; unordered_map rehash preserves entry addresses.
    using VS=IDirect3DVertexShader9;
    void* shaderOwner=nullptr;
    VS* (*sceneProgram)(void*,VS*,VS*,VS*)=nullptr;
    VS* selected(VS* original,VS* source,VS* program)const{
        return sceneProgram&&program?sceneProgram(shaderOwner,original,source,program):program;
    }
    Vertex* recentVertex=nullptr;Pixel* recentPixel=nullptr;
    IDirect3DSurface9* describedColor=nullptr;D3DSURFACE_DESC colorDescription{};
    IDirect3DSurface9* sceneDepth=nullptr;
    D3DCAPS9 caps{};bool capable=false,linearTarget=false,blendTarget=false,enabled=false,lastComplete=false,allowed=false,complete=true,started=false,refused=false,depthOnlySeen=false;
    const char* reason="none";
    unsigned probes=0,modelDraws=0,zeroDraws=0,builds=0,committed=0,fallbacks=0,coldPairs=0;
    enum HybridRefusal { RasterState,DepthOrRgb,SrgbFormat,PostBlend,BlendReceiver,BlendState,BlendFunction,
        TargetState,TargetMsaa,FixedPixel,Allocation,PixelProgram,TargetQuery,OccupiedMrt,VertexProvenance,
        VertexProgram,Varyings,VertexFactory,PixelFactory,ShaderWarmup,ShaderFactory,PendingReplay,ClearFailed,
        WriteMask,BindFailed,SubmitFailed,RefusalCount };
    static constexpr const char* refusalNames[]={"raster-state","depth-or-rgb","srgb-format","post-blend","blended-receiver",
        "blend-state","blend-function","target-state","target-msaa","fixed-pixel","allocation","pixel-program",
        "target-query","occupied-mrt","vertex-provenance","vertex-program","varyings","vertex-factory","pixel-factory",
        "shader-warmup","shader-factory","pending-replay","clear","write-mask","bind","draw-restore"};
    static_assert(std::size(refusalNames)==RefusalCount);
    unsigned hybridRefusals[RefusalCount]={};
    unsigned retryFrames=0;
    struct BlendRefusal {
        DWORD source=0,destination=0,operation=0,alphaTest=0,writeMask=0,depthFunction=0;
        bool mainColor=false;
        std::uint64_t vertex=0,pixel=0;
    } blendRefusal;
    template<class Shader> static bool code(Shader* shader,std::vector<std::uint32_t>& words){UINT bytes=0;
        if(!shader||FAILED(shader->GetFunction(nullptr,&bytes))||bytes<8||bytes>65536||bytes%4)return false;
        words.resize(bytes/4);return SUCCEEDED(shader->GetFunction(reinterpret_cast<DWORD*>(words.data()),&bytes));
    }
    template<class T> struct Ref {T* p=nullptr;~Ref(){if(p)p->Release();}};
    template<class Shader> static std::uint64_t fingerprint(Shader* shader){
        try{
            std::vector<std::uint32_t> words;
            if(!code(shader,words))return 0;
            std::uint64_t hash=UINT64_C(14695981039346656037);
            for(auto word:words)for(unsigned byte=0;byte<4;++byte)
                hash=(hash^((word>>(byte*8))&255))*UINT64_C(1099511628211);
            return hash;
        }catch(const std::bad_alloc&){return 0;}
    }
    static unsigned semantics(const std::uint32_t* words,const NorthlightTerrainCoverage::Program& p){unsigned bits=0;
        for(const auto& op:p.ops)if(op.code==31&&(words[op.at+1]&15)==5&&NorthlightWaterShaderPatch::regType(words[op.at+2])==(p.vertex?6u:1u)){unsigned s=(words[op.at+1]>>16)&15;if(s<8)bits|=1u<<s;}return bits;
    }
    Pixel* pixel(IDirect3DPixelShader9* source){if(recentPixel&&recentPixel->source==source)return recentPixel;
        auto found=pixels.find(source);if(found!=pixels.end())return recentPixel=&found->second;if(pixels.size()>=512)return nullptr;
        Pixel entry;entry.source=source;std::vector<std::uint32_t> words;NorthlightTerrainCoverage::Program p;
        entry.valid=code(source,words)&&NorthlightTerrainCoverage::analyse(words.data(),words.size(),p)&&!p.vertex&&NorthlightModelNormalMrt::terminalFlow(p);
        if(entry.valid){entry.semantics=semantics(words.data(),p);entry.outputs=NorthlightModelNormalMrt::outputMask(words.data(),p);}
        auto* added=&pixels.emplace(source,entry).first->second;source->AddRef();return recentPixel=added;
    }
    Vertex* vertex(IDirect3DVertexShader9* source){if(recentVertex&&recentVertex->source==source)return recentVertex;
        auto found=vertices.find(source);if(found!=vertices.end())return recentVertex=&found->second;if(vertices.size()>=256)return nullptr;
        Vertex entry;entry.source=source;std::vector<std::uint32_t> words;NorthlightTerrainCoverage::Program p;
        entry.valid=code(source,words)&&NorthlightTerrainCoverage::analyse(words.data(),words.size(),p,true)&&p.vertex;
        if(entry.valid)entry.semantics=semantics(words.data(),p);auto* added=&vertices.emplace(source,entry).first->second;source->AddRef();return recentVertex=added;
    }
    bool programs(Vertex* v,Pixel& p,unsigned slot,unsigned semantic,IDirect3DVertexShader9*& vs,IDirect3DPixelShader9*& ps,bool terrain=false){
        std::vector<std::uint32_t> words,patched;const unsigned variant=semantic+(terrain?8:0);
        if(v){
            if(!(v->tried&(1u<<variant))){std::vector<std::uint32_t> pixelWords;unsigned actual=8;
                if(code(v->source,words)&&code(p.source,pixelWords)&&NorthlightModelNormalMrt::vertex(words.data(),words.size(),pixelWords.data(),pixelWords.size(),patched,actual,terrain)&&actual==semantic){
                    if(SUCCEEDED(d->CreateVertexShader(reinterpret_cast<const DWORD*>(patched.data()),v->shader+variant))){
                        ++builds;if(hybridWarmup.count())v->ready[variant]=Clock::now()+hybridWarmup;
                    }else drop(v->shader[variant]);}
                v->tried|=1u<<variant;
            }
            vs=v->shader[variant];if(!vs)return false;
        }
        auto& tried=v?p.tried[variant]:p.zeroTried;auto& shader=v?p.normal[variant][slot-1]:p.zero[slot-1];
        if(!(tried&(1u<<slot))){
            if(code(p.source,words)&&NorthlightModelNormalMrt::pixel(words.data(),words.size(),slot,v!=nullptr,semantic,patched,terrain)){
                if(SUCCEEDED(d->CreatePixelShader(reinterpret_cast<const DWORD*>(patched.data()),&shader))){
                    ++builds;if(v&&hybridWarmup.count())p.ready[variant][slot-1]=Clock::now()+hybridWarmup;
                }else drop(shader);}
            tried|=1u<<slot;
        }
        ps=shader;return ps!=nullptr;
    }
    template<class Call> static bool retry(Call call){return SUCCEEDED(call())||SUCCEEDED(call());}
    bool clear(IDirect3DSurface9* target){
        // Avoid changing the native render targets when FP16 fills are supported.
        if(SUCCEEDED(d->ColorFill(target,nullptr,0)))return true;
        Ref<IDirect3DSurface9> old[4],depth;D3DVIEWPORT9 vp{};
        for(unsigned i=0;i<4;++i){auto hr=d->GetRenderTarget(i,&old[i].p);if(FAILED(hr)&&hr!=D3DERR_NOTFOUND)return false;}
        auto hr=d->GetDepthStencilSurface(&depth.p);if((FAILED(hr)&&hr!=D3DERR_NOTFOUND)||FAILED(d->GetViewport(&vp)))return false;
        bool ok=SUCCEEDED(d->SetDepthStencilSurface(nullptr));
        for(unsigned i=1;i<4;++i)ok=SUCCEEDED(d->SetRenderTarget(i,nullptr))&&ok;
        ok=SUCCEEDED(d->SetRenderTarget(0,target))&&ok;
        if(ok)ok=SUCCEEDED(d->Clear(0,nullptr,D3DCLEAR_TARGET,0,1,0));
        bool restored=retry([&]{return d->SetRenderTarget(0,old[0].p);});
        for(unsigned i=1;i<4;++i)restored=retry([&]{return d->SetRenderTarget(i,old[i].p);})&&restored;
        restored=retry([&]{return d->SetDepthStencilSurface(depth.p);})&&restored;
        restored=retry([&]{return d->SetViewport(&vp);})&&restored;
        return restored&&ok;
    }
public:
    // The active factory may promise to restore a shader after submit returns.
    enum PairProof:unsigned {PairValid=1,OuterRestoresVertex=2,OuterRestoresPixel=4};
    struct Result {HRESULT hr=D3D_OK;bool probed=false,written=false;};
    void setSceneProgram(void* context,VS* (*select)(void*,VS*,VS*,VS*)){
        shaderOwner=context;sceneProgram=select;
    }
    void setRasterStateSource(void* context,bool(*reader)(void*,const D3DRENDERSTATETYPE*,unsigned,DWORD*)){rasterContext=context;rasterReader=context==d?reader:nullptr;}
    void setEmptyTargetSource(void* context,bool(*reader)(void*)){targetContext=context;emptyTargets=context==d?reader:nullptr;}
    explicit NorthlightNativeModelNormals(IDirect3DDevice9* device):d(device){
        capable=d&&SUCCEEDED(d->GetDeviceCaps(&caps))&&caps.NumSimultaneousRTs>=2&&caps.PixelShaderVersion>=D3DPS_VERSION(3,0);
        Ref<IDirect3D9> api;D3DDEVICE_CREATION_PARAMETERS creation{};D3DDISPLAYMODE mode{};
        if(capable&&SUCCEEDED(d->GetDirect3D(&api.p))&&api.p&&SUCCEEDED(d->GetCreationParameters(&creation))&&SUCCEEDED(d->GetDisplayMode(0,&mode))){
            // sRGB writes are ignored for formats without sRGB-write support.
            // Prove that the existing FP16 normal target stays linear once.
            linearTarget=api.p->CheckDeviceFormat(creation.AdapterOrdinal,creation.DeviceType,mode.Format,D3DUSAGE_RENDERTARGET|D3DUSAGE_QUERY_SRGBWRITE,D3DRTYPE_TEXTURE,D3DFMT_A16B16G16R16F)==D3DERR_NOTAVAILABLE;
            blendTarget=SUCCEEDED(api.p->CheckDeviceFormat(creation.AdapterOrdinal,creation.DeviceType,mode.Format,D3DUSAGE_RENDERTARGET|D3DUSAGE_QUERY_POSTPIXELSHADER_BLENDING,D3DRTYPE_TEXTURE,D3DFMT_A16B16G16R16F));
        }
    }
    ~NorthlightNativeModelNormals(){reset();}
    void configure(bool on){enabled=on;if(!on){lastComplete=false;cancel("disabled");}}
    void setHybridShaderWarmup(std::chrono::milliseconds duration){hybridWarmup=duration;}
    bool usesDepth(IDirect3DSurface9* value)const{return sceneDepth&&sceneDepth==value;}
    bool accepting()const{return enabled&&capable&&!refused&&complete;}
    bool acceptingHybrid()const{return enabled&&capable&&!refused;}
    // Limit continuation to the opaque slot-one variant. A hit is valid
    // only while this very vertex/pixel pair and surface remain installed.
    template<class Mirror> bool heldModel(const Mirror& m,IDirect3DSurface9* target,IDirect3DSurface9* color,IDirect3DSurface9* depth,
                                        UINT width,UINT height,IDirect3DVertexShader9* original)const{
        const auto& pair=m.normalPair;
        if(!pair.backend||!pair.installedVertex||!pair.installedPixel||!target||!color||!original||
           original!=pair.vertex||!recentVertex||!recentPixel||
           recentVertex->source!=original||recentPixel->source!=pair.pixel||
           sceneDepth!=depth||describedColor!=color||m.viewport.X||m.viewport.Y||
           m.viewport.Width!=width||m.viewport.Height!=height||!m.viewportKnown||m.viewportWrites||
           !m.depthKnown||m.depth!=depth||!m.targetKnown[0]||m.targets[0]!=color||
           !m.deferredModelNormal[1]||m.deferredTargetMask!=2||m.deferredTargets[1]!=target||
           !m.targetAbsent[2]||!m.targetAbsent[3]||
           !m.vertexShaderKnown||!m.pixelShaderKnown||m.vertexShader!=original||m.pixelShader!=pair.pixel)return false;
        const auto known=[&](auto key,DWORD value){return m.renderStateKnown[key]&&m.renderStates[key]==value;};
        if(!known(D3DRS_ZENABLE,D3DZB_TRUE)||!known(D3DRS_ZWRITEENABLE,TRUE)||
           !known(D3DRS_ALPHABLENDENABLE,FALSE)||!known(D3DRS_SRGBWRITEENABLE,FALSE)||
           !known(D3DRS_ALPHATESTENABLE,FALSE)||!known(D3DRS_COLORWRITEENABLE,15)||
           !known(D3DRS_COLORWRITEENABLE1,15)||
           (!known(D3DRS_ZFUNC,D3DCMP_LESS)&&!known(D3DRS_ZFUNC,D3DCMP_LESSEQUAL)))return false;
        const unsigned used=recentVertex->semantics|recentPixel->semantics;
        unsigned semantic=0;while(semantic<8&&(used&(1u<<semantic)))++semantic;
        return semantic<8&&selected(original,recentVertex->source,recentVertex->shader[semantic])==pair.installedVertex&&
           recentPixel->normal[semantic][0]==pair.installedPixel;
    }
    // Resolve only the already compiled variant that draw() would choose
    // for a skinned model with an opaque material in slot three. The native
    // program caches retain both source shaders. Cold pairs use draw().
    bool preparedMaterial(const NorthlightM2Receiver::Input& in,UINT width,UINT height,
                          NorthlightM2Receiver::Output& out)const{
        if(!acceptingHybrid()||sceneDepth!=in.depth||describedColor!=in.color||
           !in.depth||!in.color||caps.NumSimultaneousRTs<4||
           (in.zfunc!=D3DCMP_LESS&&in.zfunc!=D3DCMP_LESSEQUAL)||
           in.viewport.X||in.viewport.Y||in.viewport.Width!=width||in.viewport.Height!=height||
           colorDescription.Width!=width||colorDescription.Height!=height||
           colorDescription.MultiSampleType!=D3DMULTISAMPLE_NONE||
           (colorDescription.Format!=D3DFMT_A16B16G16R16F&&!(caps.PrimitiveMiscCaps&D3DPMISCCAPS_MRTINDEPENDENTBITDEPTHS)))return false;
        const auto* v=recentVertex;
        const auto* p=recentPixel;
        if(!v||v->source!=in.material){
            const auto found=vertices.find(in.material);if(found==vertices.end())return false;
            v=&found->second;
        }
        if(!p||p->source!=in.pixel){
            const auto found=pixels.find(in.pixel);if(found==pixels.end())return false;
            p=&found->second;
        }
        if(!v->valid||!p->valid||(p->outputs&2))return false;
        unsigned semantic=0;
        while(semantic<8&&((v->semantics|p->semantics)&(1u<<semantic)))++semantic;
        if(semantic==8||!v->shader[semantic]||!p->normal[semantic][0]||
           (hybridWarmup.count()&&std::max(v->ready[semantic],p->ready[semantic][0])>frameTime))return false;
        out.vertex=selected(in.original,v->source,v->shader[semantic]);out.pixel=p->normal[semantic][0];
        return true;
    }
    void noteHeldModel(HRESULT hr){
        ++probes;
        if(SUCCEEDED(hr))++modelDraws;
        else{++hybridRefusals[SubmitFailed];cancel("draw-restore");}
    }
    bool clearHybrid(IDirect3DSurface9* target){return clear(target);}
    void cancel(const char* cause){if(complete){reason=cause;
            // Structural refusal keeps exact replay. Probe again shortly so a
            // changed scene can resume MRT, without redoing failed admission
            // on every frame of the same depth/MRT configuration.
            if(!std::strcmp(cause,"depth-only-before-rgb")||!std::strcmp(cause,"occupied-mrt")||!std::strcmp(cause,"fixed-pixel")||
               !std::strcmp(cause,"blend-function")||
               (!std::strcmp(cause,"capture-hazard")&&probes&&!allowed))retryFrames=3;
        }complete=false;lastComplete=false;}
    void frameTarget(IDirect3DSurface9* color,const D3DSURFACE_DESC& desc){
        describedColor=color;colorDescription=desc;
        if(desc.MultiSampleType!=D3DMULTISAMPLE_NONE||
           (desc.Format!=D3DFMT_A16B16G16R16F&&!(caps.PrimitiveMiscCaps&D3DPMISCCAPS_MRTINDEPENDENTBITDEPTHS)))cancel("target-msaa");
    }
    void beginFrame(){if(hybridWarmup.count())frameTime=Clock::now();drop(sceneDepth);describedColor=nullptr;allowed=enabled&&lastComplete;complete=retryFrames==0;if(retryFrames)--retryFrames;started=depthOnlySeen=false;reason=complete?"none":"structural-retry";probes=modelDraws=zeroDraws=builds=committed=fallbacks=coldPairs=0;std::fill_n(hybridRefusals,RefusalCount,0u);}
    void reset(){retryFrames=0;beginFrame();lastComplete=allowed=false;refused=false;blendRefusal={};
        recentVertex=nullptr;recentPixel=nullptr;
        for(auto& item:vertices){for(auto*& shader:item.second.shader)drop(shader);drop(item.second.source);}vertices.clear();
        for(auto& item:pixels){for(auto& row:item.second.normal)for(auto*& shader:row)drop(shader);for(auto*& shader:item.second.zero)drop(shader);drop(item.second.source);}pixels.clear();
    }
    bool finish(bool allProbed,bool allWritten,unsigned packets){
        lastComplete=enabled&&capable&&!refused&&complete&&allProbed&&packets!=0;
        if(lastComplete&&allowed&&started&&allWritten){committed=packets;return true;}
        if(packets)++fallbacks;return false;
    }
    template<class Log> void report(unsigned frame,Log log)const{
        log("MODEL_NORMALS MRT frame=%u enabled=%u allowed=%u complete=%u committed=%u probes=%u modelDraws=%u occluderDraws=%u shaderBuilds=%u fallbacks=%u reason=%s vertices=%zu pixels=%zu retryFrames=%u",frame,unsigned(enabled),unsigned(allowed),unsigned(lastComplete),committed,probes,modelDraws,zeroDraws,builds,fallbacks,reason,vertices.size(),pixels.size(),retryFrames);
        if(blendRefusal.pixel)log("MODEL_NORMALS MRT blend witness frame=%u src=%lu dst=%lu op=%lu alphaTest=%lu rgbMask=%lu depthFunc=%lu mainColor=%u vs=%016llx ps=%016llx",
            frame,blendRefusal.source,blendRefusal.destination,blendRefusal.operation,blendRefusal.alphaTest,blendRefusal.writeMask,blendRefusal.depthFunction,unsigned(blendRefusal.mainColor),
            (unsigned long long)blendRefusal.vertex,(unsigned long long)blendRefusal.pixel);
        for(unsigned i=0;i<RefusalCount;++i)if(hybridRefusals[i])
            log("MODEL_NORMALS hybrid fallback frame=%u reason=%s draws=%u",frame,refusalNames[i],hybridRefusals[i]);
    }
    template<class Draw,class Prove> Result draw(Draw submit,IDirect3DSurface9* target,IDirect3DSurface9* color,UINT width,UINT height,
                                              IDirect3DVertexShader9* original,bool receiver,Prove prove,bool terrain=false,
                                              void* hybridOwner=nullptr,bool(*prepareHybrid)(void*)=nullptr,
                                              HRESULT(*releaseHybridTarget)(void*,unsigned,IDirect3DSurface9*)=nullptr,
                                              IDirect3DSurface9* requiredDepth=nullptr,const D3DVIEWPORT9* knownViewport=nullptr,
                                              void(*peek)(void*,IDirect3DVertexShader9*&,IDirect3DPixelShader9*&)=nullptr,
                                              bool(*transition)(void*,bool,IDirect3DVertexShader9*,IDirect3DPixelShader9*,IDirect3DVertexShader9*,IDirect3DPixelShader9*)=nullptr){
        const bool hybrid=prepareHybrid!=nullptr;
        auto fallback=[&](HybridRefusal cause){if(hybrid){reason=refusalNames[cause];++hybridRefusals[cause];}else cancel(refusalNames[cause]);return Result{submit(),false,false};};
        if(!enabled||!capable||refused||(!hybrid&&!complete))return {submit(),false,false};
        // Receivers are opaque. Blended depth writers clear auxiliary RGB with
        // alpha=1 independently of their original native colour/alpha output.
        const D3DRENDERSTATETYPE keys[]={D3DRS_ZENABLE,D3DRS_ZWRITEENABLE,D3DRS_ALPHABLENDENABLE,D3DRS_SRGBWRITEENABLE,D3DRS_ALPHATESTENABLE,D3DRS_COLORWRITEENABLE,D3DRS_ZFUNC};DWORD values[7]={};
        if(!(rasterReader&&rasterReader(rasterContext,keys,7,values)))
            for(unsigned i=0;i<7;++i)if(FAILED(d->GetRenderState(keys[i],values+i)))return fallback(RasterState);
        const auto z=values[0],write=values[1],blend=values[2],srgb=values[3],alpha=values[4];
        if(!z||!write)return {submit(),false,false};
        // The replay queue ignores draws without scene RGB writes too. Keep
        // previous normals; their stored distance is checked against final depth.
        if(!receiver&&!(values[5]&7)){depthOnlySeen|=values[6]!=D3DCMP_EQUAL&&values[6]!=D3DCMP_NEVER;const auto hr=submit();if(FAILED(hr))cancel("native-submit");return {hr,false,false};}
        // A later RGB depth writer could fail native Z against that invisible
        // occluder but pass the replay's private depth. Retain exact rollback.
        if(!hybrid&&depthOnlySeen){cancel("depth-only-before-rgb");return {submit(),false,false};}
        if(hybrid&&((values[5]&7)!=7||(values[6]!=D3DCMP_LESS&&values[6]!=D3DCMP_LESSEQUAL)))return fallback(DepthOrRgb);
        if(srgb&&!linearTarget)return fallback(SrgbFormat);
        if((blend||alpha)&&(!blendTarget||!(caps.PrimitiveMiscCaps&D3DPMISCCAPS_MRTPOSTPIXELSHADERBLENDING)))return fallback(PostBlend);
        if(blend){
            if(receiver)return fallback(BlendReceiver);
            const D3DRENDERSTATETYPE states[]={D3DRS_SRCBLEND,D3DRS_DESTBLEND,D3DRS_BLENDOP};DWORD factors[3]={};
            if(!(rasterReader&&rasterReader(rasterContext,states,3,factors)))
                for(unsigned i=0;i<3;++i)if(FAILED(d->GetRenderState(states[i],factors+i)))return fallback(BlendState);
            if((factors[0]!=D3DBLEND_ONE&&factors[0]!=D3DBLEND_SRCALPHA)||
               (factors[1]!=D3DBLEND_ZERO&&factors[1]!=D3DBLEND_INVSRCALPHA)||factors[2]!=D3DBLENDOP_ADD){
                if(!blendRefusal.pixel){
                    Ref<IDirect3DSurface9> rt;
                    Ref<IDirect3DVertexShader9> vs;
                    Ref<IDirect3DPixelShader9> ps;
                    d->GetRenderTarget(0,&rt.p);d->GetVertexShader(&vs.p);d->GetPixelShader(&ps.p);
                    blendRefusal={factors[0],factors[1],factors[2],alpha,values[5],values[6],rt.p==color,fingerprint(vs.p),fingerprint(ps.p)};
                }
                return fallback(BlendFunction);
            }
        }
        Ref<IDirect3DSurface9> rt,depth;D3DVIEWPORT9 vp{};
        auto* activeDepth=requiredDepth;
        if(knownViewport&&requiredDepth){
            vp=*knownViewport;
        }else{
            if(FAILED(d->GetRenderTarget(0,&rt.p))||!rt.p||rt.p!=color||
               FAILED(d->GetDepthStencilSurface(&depth.p))||!depth.p||(requiredDepth&&depth.p!=requiredDepth)||
               FAILED(d->GetViewport(&vp)))return fallback(TargetState);
            activeDepth=depth.p;
        }
        if(describedColor&&describedColor!=color)return fallback(TargetState);
        // The owner retains frameTarget. Surface dimensions/format/sample count
        // are immutable; current RT/DS/viewport ownership is still proved above.
        if(!describedColor){if(FAILED(color->GetDesc(&colorDescription)))return fallback(TargetState);describedColor=color;}
        const auto& desc=colorDescription;
        if(vp.X||vp.Y||vp.Width!=width||vp.Height!=height||desc.Width!=width||desc.Height!=height||
           desc.MultiSampleType!=D3DMULTISAMPLE_NONE||(sceneDepth&&sceneDepth!=activeDepth)||
           (desc.Format!=D3DFMT_A16B16G16R16F&&!(caps.PrimitiveMiscCaps&D3DPMISCCAPS_MRTINDEPENDENTBITDEPTHS)))return fallback(TargetMsaa);
        // The last compiled pair holds its own COM references through
        // restoration. A borrowed binding alone would stop being valid the
        // moment the MRT shaders replaced it. Cold programs retain Get*.
        IDirect3DVertexShader9* boundVS=nullptr;
        IDirect3DPixelShader9* boundPS=nullptr;
        if(hybrid&&peek)peek(hybridOwner,boundVS,boundPS);
        auto* heldPixel=recentPixel;
        auto* heldVertex=recentVertex;
        const bool warm=heldPixel&&heldVertex&&boundPS==heldPixel->source&&boundVS==heldVertex->source;
        Ref<IDirect3DPixelShader9> oldPS;
        if(!warm&&(FAILED(d->GetPixelShader(&oldPS.p))||!oldPS.p))return fallback(FixedPixel);
        Pixel* p=nullptr;try{p=warm?heldPixel:pixel(oldPS.p);}catch(const std::bad_alloc&){return fallback(Allocation);}if(!p||!p->valid)return fallback(PixelProgram);
        const bool vacant=emptyTargets&&emptyTargets(targetContext);
        unsigned slot=0;for(unsigned i=1;i<4&&i<caps.NumSimultaneousRTs;++i){if(p->outputs&(1u<<i))continue;if(vacant){slot=i;break;}Ref<IDirect3DSurface9> used;const auto hr=d->GetRenderTarget(i,&used.p);
            if(FAILED(hr)&&hr!=D3DERR_NOTFOUND)return fallback(TargetQuery);if(!used.p){slot=i;break;}}
        if(!slot)return fallback(OccupiedMrt);
        Ref<IDirect3DVertexShader9> oldVS;Vertex* v=nullptr;unsigned semantic=0,proof=0;
        if(receiver){if(!original||(!warm&&(FAILED(d->GetVertexShader(&oldVS.p))||!oldVS.p)))return fallback(VertexProvenance);
            proof=prove(original,warm?boundVS:oldVS.p,p->source);if(!(proof&PairValid))return fallback(VertexProvenance);
            try{v=warm?heldVertex:vertex(oldVS.p);}catch(const std::bad_alloc&){return fallback(Allocation);}if(!v||!v->valid)return fallback(VertexProgram);
            while(semantic<8&&((v->semantics|p->semantics)&(1u<<semantic)))++semantic;if(semantic==8)return fallback(Varyings);}
        IDirect3DVertexShader9* vs=nullptr;IDirect3DPixelShader9* ps=nullptr;
        const unsigned variant=semantic+(terrain?8:0);
        const bool vertexTried=v&&(v->tried&(1u<<variant));
        const bool pixelTried=(v?p->tried[variant]:p->zeroTried)&(1u<<slot);
        // A known ineligible program must not monopolize the cold-pair budget.
        if(hybrid&&vertexTried&&!v->shader[variant])return fallback(VertexFactory);
        if(hybrid&&pixelTried&&!(v?p->normal[variant][slot-1]:p->zero[slot-1]))return fallback(PixelFactory);
        const bool cold=(v&&!vertexTried)||!pixelTried;
        if(cold){if(coldPairs)return fallback(ShaderWarmup);++coldPairs;}
        const auto beforeBuilds=builds;
        try{if(!programs(v,*p,slot,semantic,vs,ps,terrain))return fallback(ShaderFactory);}catch(const std::bad_alloc&){return fallback(Allocation);}
        // A newly encountered pair is prepared on an ordinary replay frame.
        // Never pay a partial MRT plus its full rollback every steady frame.
        if(builds!=beforeBuilds){if(hybrid)return fallback(ShaderWarmup);allowed=false;}
        if(hybrid&&v&&hybridWarmup.count()&&std::max(v->ready[variant],p->ready[variant][slot-1])>frameTime)
            return fallback(ShaderWarmup);
        ++probes;
        if(!sceneDepth){sceneDepth=activeDepth;sceneDepth->AddRef();}
        if(!hybrid&&!allowed){const auto hr=submit();if(FAILED(hr)){cancel("native-submit");return {hr,false,false};}return {hr,true,false};}
        if(hybrid){if(!prepareHybrid(hybridOwner))return fallback(PendingReplay);}
        else if(!started){if(!clear(target)){refused=true;return fallback(ClearFailed);}started=true;}
        const auto key=slot==1?D3DRS_COLORWRITEENABLE1:slot==2?D3DRS_COLORWRITEENABLE2:D3DRS_COLORWRITEENABLE3;
        DWORD mask=0;if(FAILED(d->GetRenderState(key,&mask)))return fallback(WriteMask);
        auto preserveViewport=[&]{
            D3DVIEWPORT9 current{};
            return (SUCCEEDED(d->GetViewport(&current))&&!std::memcmp(&current,&vp,sizeof vp))||
                retry([&]{return d->SetViewport(&vp);});
        };
        bool touchedTarget=false,touchedMask=false,touchedVS=false,touchedPS=false;
        // Use the identical physical program for drawing, continuing a
        // material batch and checking the retained normal pair.
        if(receiver&&!terrain)vs=selected(original,v->source,vs);
        // Only a warm game pair is retained. The shader caches own both
        // originals throughout this call, including an immediate rebind.
        const bool repeat=transition&&warm&&proof==PairValid&&boundVS==original&&mask==15;
        auto restore=[&](bool failedBind,bool retainTarget){bool ok=true;
            if(repeat&&retainTarget&&!failedBind&&transition(hybridOwner,true,boundVS,boundPS,vs,ps))
                touchedPS=touchedVS=false;
            if(touchedPS&&(failedBind||!(proof&OuterRestoresPixel)))ok=retry([&]{return d->SetPixelShader(warm?boundPS:oldPS.p);})&&ok;
            if(touchedVS&&(failedBind||!(proof&OuterRestoresVertex)))ok=retry([&]{return d->SetVertexShader(warm?boundVS:oldVS.p);})&&ok;
            if(touchedMask)ok=retry([&]{return d->SetRenderState(key,mask);})&&ok;
            if(touchedTarget){
                const bool retain=retainTarget&&ok&&releaseHybridTarget;
                ok=retry([&]{return retain?releaseHybridTarget(hybridOwner,slot,target):d->SetRenderTarget(slot,nullptr);})&&ok;
            }
            if(touchedTarget&&hybrid)ok=preserveViewport()&&ok;
            return ok;};
        touchedTarget=true;bool bound=SUCCEEDED(d->SetRenderTarget(slot,target));
        if(bound&&hybrid)bound=preserveViewport();
        if(bound&&mask!=15){touchedMask=true;bound=SUCCEEDED(d->SetRenderState(key,15));}
        if(bound&&repeat&&transition(hybridOwner,false,boundVS,boundPS,vs,ps))touchedVS=touchedPS=true;
        else{
            if(bound&&receiver){touchedVS=true;bound=SUCCEEDED(d->SetVertexShader(vs));}
            if(bound){touchedPS=true;bound=SUCCEEDED(d->SetPixelShader(ps));}
        }
        if(!bound){refused=true;if(hybrid)++hybridRefusals[BindFailed];cancel("bind");const bool restored=restore(true,false);return {restored?submit():E_FAIL,false,false};}
        const auto hr=submit();const bool restored=restore(false,SUCCEEDED(hr));
        if(FAILED(hr)||!restored){if(hybrid)++hybridRefusals[SubmitFailed];cancel("draw-restore");return {FAILED(hr)?hr:E_FAIL,false,false};}
        if(receiver)++modelDraws;else ++zeroDraws;return {hr,true,receiver};
    }
};
