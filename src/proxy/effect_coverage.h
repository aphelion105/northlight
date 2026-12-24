#pragma once
#include <d3d9.h>
#include <unordered_map>
#include <memory>
#include "hdr_ui_patch.h"
#include "saved_state.h"
#include "hdr_sky_foreground.h"
#include "foreground_blend.h"

// Coverage of proven native overlays already drawn into Scene before composition.
// Depth still belongs to the surface behind them. Accumulate A = a+(1-a)*A
// in a free MRT using the native shader's final alpha and unchanged blend/test state.
// A second MRT preserves early additive RGB; world receivers erase both planes
// using the native blend. No geometry replay or change to native colour/depth;
// ordinary translucent models still receive lighting/fog; green keeps AO behind them.
namespace NorthlightEffectCoverage {
enum class Write { None, Alpha, Premultiplied, Replace, Clear, Additive, Modulate, LitAlpha, LitPremultiplied, WaterAlpha, WaterPremultiplied };
constexpr bool waterOnly(Write w){return w==Write::WaterAlpha||w==Write::WaterPremultiplied;}
constexpr bool litLayer(Write w){return w==Write::LitAlpha||w==Write::LitPremultiplied||waterOnly(w);}
// A diffuse model stays in the room-lighting path even if some unrelated
// tile of water has been submitted. B minus R tracks it only for liquid restoration.
constexpr Write waterLayer(Write w,bool water,bool diffuse){
    if(water&&diffuse){
        if(w==Write::Alpha)return Write::WaterAlpha;
        if(w==Write::Premultiplied)return Write::WaterPremultiplied;
    }
    return w;
}
inline NorthlightForeground::Blend foregroundBlend(bool blend,unsigned src,unsigned dst,unsigned op){
    constexpr NorthlightForeground::Factors factors{D3DBLEND_ONE,D3DBLEND_SRCALPHA,D3DBLEND_INVSRCALPHA};
    return factors.classify(blend,op==D3DBLENDOP_ADD,src,dst);
}
inline Write classify(bool active,bool zWrite,bool blend,unsigned src,unsigned dst,unsigned op,unsigned rgb,bool nativeOverlay){
    if((rgb&7)!=7)return Write::None;
    const bool protect=nativeOverlay&&!zWrite;
    if(!blend||(src==D3DBLEND_ONE&&dst==D3DBLEND_ZERO&&op==D3DBLENDOP_ADD))
        return protect?Write::Replace:(active?Write::Clear:Write::None);
    using NorthlightForeground::Blend;
    switch(foregroundBlend(blend,src,dst,op)){
    case Blend::Straight: return protect?Write::Alpha:!zWrite?Write::LitAlpha:(active?Write::Clear:Write::None);
    case Blend::Premultiplied: return protect?Write::Premultiplied:!zWrite?Write::LitPremultiplied:(active?Write::Clear:Write::None);
    case Blend::Additive: return protect?Write::Additive:Write::None;
    case Blend::Other: break;
    }
    if(active&&op==D3DBLENDOP_ADD&&((src==D3DBLEND_DESTCOLOR&&dst==D3DBLEND_ZERO)||
       (src==D3DBLEND_ZERO&&dst==D3DBLEND_SRCCOLOR)||(src==D3DBLEND_DESTCOLOR&&dst==D3DBLEND_SRCCOLOR)))return Write::Modulate;
    return Write::None;
}
inline bool patch(const std::uint32_t* words,size_t count,Write write,std::vector<std::uint32_t>& out,unsigned slot=1){
    using namespace NorthlightHdrUi;
    std::vector<Instruction> ops;unsigned cost=0;out.clear();
    if(write==Write::None||!parse(words,count,ops,cost))return false;
    const unsigned major=(words[0]>>8)&255,temps=major==2?12:32,constants=major==2?32:224;
    bool usedTemps[32]={},usedConstants[224]={};unsigned mask=0,outputs=0;
    for(const auto& ins:ops){
        unsigned first=ins.op==31?2:1,last=(ins.op==47||ins.op==48||ins.op==81)?1:unsigned(ins.count-1);
        for(unsigned j=first;j<=last;++j){const Word w=words[ins.at+j];const unsigned t=type(w),r=index(w);
            if(t==0){if(r>=temps)return false;usedTemps[r]=true;}
            if(t==2){if(r>=constants)return false;usedConstants[r]=true;}
            if(t==8){if(r>=4||j!=1)return false;if(!r)mask|=(w>>16)&15;outputs|=1u<<r;}
            if(t==9)return false;
        }
    }
    unsigned tmp=0,c=0;while(tmp<temps&&usedTemps[tmp])++tmp;while(c<constants&&usedConstants[c])++c;
    const bool lit=litLayer(write);
    if(mask!=15||tmp==temps||c==constants||slot<1||slot>3||(outputs&(1u<<slot))||cost+(lit?4:3)>(major==2?64u:512u))return false;
    out.assign(words,words+count-1);
    // def cN = (0,1,0,0), local to this shader; no game constants are changed.
    out.insert(out.begin()+1,{0x05000051u,reg(0xa00f0000u,2,c),0,0x3f800000u,0,0});
    for(const auto& ins:ops)if(ins.op!=31&&ins.op!=47&&ins.op!=48&&ins.op!=81&&ins.count>1){
        const Word dst=words[ins.at+1];if(type(dst)==8&&index(dst)==0)out[ins.at+7]=reg(dst,0,tmp);
    }
    const Word value=write==Write::Premultiplied?reg(0x80ff0000u,0,tmp):reg(write==Write::Clear||lit?0xa0000000u:0xa0550000u,2,c);
    out.insert(out.end(),{0x02000001u,0x800f0800u,reg(0x80e40000u,0,tmp)});
    if(write!=Write::Additive&&write!=Write::Modulate)
        out.insert(out.end(),{0x02000001u,reg(0x80070000u,0,tmp),value});
    // Red protects native overlays from relighting. Green includes every
    // no-depth alpha layer, so AO can stay behind lit translucent models too.
    if(lit)out.insert(out.end(),{0x02000001u,reg(waterOnly(write)?0x80060000u:0x80020000u,0,tmp),
        (write==Write::LitPremultiplied||write==Write::WaterPremultiplied)?reg(0x80ff0000u,0,tmp):reg(0xa0550000u,2,c)});
    out.insert(out.end(),{0x02000001u,reg(0x800f0000u,8,slot),reg(0x80e40000u,0,tmp),0x0000ffffu});
    return true;
}
// Borrowed only inside the factory's submission. Reapply our owned MRT writes
// after another native material transform instead of treating them as game code.
struct NativePixel {
    IDirect3DPixelShader9 *source=nullptr,*bound=nullptr;
    Write writes[2]{};unsigned slots[2]{},count=0;
    bool matches(IDirect3DPixelShader9* ps)const{return source&&bound==ps&&count&&count<=2;}
    unsigned recipe()const{unsigned key=count;for(unsigned i=0;i<count;++i)key|=(unsigned(writes[i])|(slots[i]<<4))<<(2+6*i);return key;}
    bool compose(std::vector<std::uint32_t>& code)const{
        if(!source||!count||count>2)return false;
        std::vector<std::uint32_t> next;
        for(unsigned i=0;i<count;++i){if(!patch(code.data(),code.size(),writes[i],next,slots[i]))return false;code.swap(next);}
        return true;
    }
    unsigned addedSlots()const{unsigned cost=0;for(unsigned i=0;i<count;++i)cost+=writes[i]==Write::Additive||writes[i]==Write::Modulate?2:litLayer(writes[i])?4:3;return cost;}
};
struct PixelSubmission {
    using ReleaseTarget=void(*)(IDirect3DDevice9*,unsigned,IDirect3DSurface9*);
    IDirect3DDevice9* device;
    IDirect3DPixelShader9* original=nullptr;
    IDirect3DSurface9* primary=nullptr;
    bool failed=false,restoreFailed=false;
    ReleaseTarget releaseTarget=nullptr;
    ~PixelSubmission(){if(primary)primary->Release();if(original)original->Release();}
    bool read(){return SUCCEEDED(device->GetPixelShader(&original));}
    bool readPrimary(){
        // The two planes only change auxiliary slots before submitting.
        if(primary)return true;
        if(SUCCEEDED(device->GetRenderTarget(0,&primary)))return primary!=nullptr;
        if(primary){primary->Release();primary=nullptr;}
        return false;
    }
    template<class Draw> HRESULT draw(IDirect3DPixelShader9* shader,Draw& submit){
        if(shader==original)return submit();
        const HRESULT hr=device->SetPixelShader(shader);
        if(FAILED(hr)){failed=true;restoreFailed=FAILED(device->SetPixelShader(original));return hr;}
        struct Restore {
            PixelSubmission& submission;
            ~Restore(){submission.restoreFailed=FAILED(submission.device->SetPixelShader(submission.original));}
        } restore{*this};
        return submit();
    }
};
class Plane {
    static constexpr unsigned Writes=unsigned(Write::WaterPremultiplied);
    struct Shaders {IDirect3DPixelShader9* shader[3*Writes]={};bool tried[3*Writes]={};};
    std::unordered_map<IDirect3DPixelShader9*,Shaders> shaders;
    IDirect3DTexture9* mask=nullptr;IDirect3DSurface9 *surface=nullptr,*msaa=nullptr,*target=nullptr;
    D3DSURFACE_DESC desc{};bool capsChecked=false,capsOk=false,valid=true,marked=false,multisample=false,resolved=false;unsigned targets=0,boundSlot=0;
    IDirect3DDevice9* boundDevice=nullptr;
    IDirect3DPixelShader9* fixedModulate=nullptr;
    IDirect3DPixelShader9* fixedWorld[6]{};
    // Only the alpha-tested XYZ world decal contract. Derive a PS 2.0
    // equivalent for the exact stage combination, never replay the geometry.
    IDirect3DPixelShader9* worldClearSource(IDirect3DDevice9* d){
        DWORD fvf=0,value=0;
        if(FAILED(d->GetFVF(&fvf))||fvf!=(D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_DIFFUSE|D3DFVF_TEX1)||
           FAILED(d->GetRenderState(D3DRS_ALPHATESTENABLE,&value))||!value)return nullptr;
        IDirect3DVertexShader9* vs=nullptr;
        if(FAILED(d->GetVertexShader(&vs)))return nullptr;
        if(vs){vs->Release();return nullptr;}
        for(auto rs:{D3DRS_FOGENABLE,D3DRS_SPECULARENABLE})if(FAILED(d->GetRenderState(rs,&value))||value)return nullptr;
        auto stage=[&](D3DTEXTURESTAGESTATETYPE key){
            DWORD v=0;return SUCCEEDED(d->GetTextureStageState(0,key,&v))?v:DWORD(~0u);
        };
        if(FAILED(d->GetTextureStageState(1,D3DTSS_COLOROP,&value))||value!=D3DTOP_DISABLE||
           stage(D3DTSS_TEXCOORDINDEX)!=0||stage(D3DTSS_TEXTURETRANSFORMFLAGS)!=D3DTTFF_DISABLE||
           stage(D3DTSS_RESULTARG)!=D3DTA_CURRENT)return nullptr;
        auto diffuse=[](DWORD v){return v==D3DTA_DIFFUSE||v==D3DTA_CURRENT;};
        auto pair=[&](DWORD a,DWORD b){return (a==D3DTA_TEXTURE&&diffuse(b))||(b==D3DTA_TEXTURE&&diffuse(a));};
        const auto color=stage(D3DTSS_COLOROP),alpha=stage(D3DTSS_ALPHAOP);
        if((color!=D3DTOP_MODULATE&&color!=D3DTOP_MODULATE2X)||!pair(stage(D3DTSS_COLORARG1),stage(D3DTSS_COLORARG2)))return nullptr;
        const auto a=stage(D3DTSS_ALPHAARG1),b=stage(D3DTSS_ALPHAARG2);
        unsigned mode=0;
        if(alpha==D3DTOP_SELECTARG1||alpha==D3DTOP_SELECTARG2){
            const auto arg=alpha==D3DTOP_SELECTARG1?a:b;
            if(arg!=D3DTA_TEXTURE&&!diffuse(arg))return nullptr;
            mode=arg==D3DTA_TEXTURE?1:2;
        }else if(alpha!=D3DTOP_MODULATE||!pair(a,b))return nullptr;
        IDirect3DBaseTexture9* tx=nullptr;
        if(FAILED(d->GetTexture(0,&tx))||!tx)return nullptr;
        const auto type=tx->GetType();tx->Release();if(type!=D3DRTYPE_TEXTURE)return nullptr;
        auto& shader=fixedWorld[(color==D3DTOP_MODULATE2X?3:0)+mode];
        if(shader)return shader;
        // dcl v0, t0.xy and s0 / texld r0,t0,s0 / mul_sat r0.rgb,r0,v0
        DWORD code[36]={0xffff0200,0x0200001f,0x80000000,0x900f0000,0x0200001f,0x80000000,0xb0030000,
            0x0200001f,0x90000000,0xa00f0800,0x03000042,0x800f0000,0xb0e40000,0xa0e40800,
            0x03000005,mode?0x80170000u:0x801f0000u,0x80e40000,0x90e40000};
        unsigned n=18;
        if(mode==2){code[n++]=0x02000001;code[n++]=0x80080000;code[n++]=0x90ff0000;}
        if(color==D3DTOP_MODULATE2X){code[n++]=0x03000002;code[n++]=0x80170000;code[n++]=0x80e40000;code[n++]=0x80e40000;}
        code[n++]=0x02000001;code[n++]=0x800f0800;code[n++]=0x80e40000;code[n]=0x0000ffff;
        return SUCCEEDED(d->CreatePixelShader(code,&shader))?shader:nullptr;
    }
    template<class T> static void drop(T*& p){if(p){p->Release();p=nullptr;}}
    void releaseImage(){drop(msaa);drop(surface);drop(mask);desc={};}
    IDirect3DPixelShader9* replacement(IDirect3DDevice9* d,IDirect3DPixelShader9* original,Write write,unsigned slot)try{
        auto it=shaders.find(original);if(it==shaders.end()){if(shaders.size()>=256)return nullptr;it=shaders.emplace(original,Shaders{}).first;}
        auto& bank=it->second;const unsigned index=(slot-1)*Writes+unsigned(write)-1;if(bank.tried[index])return bank.shader[index];bank.tried[index]=true;
        UINT bytes=0;if(FAILED(original->GetFunction(nullptr,&bytes))||bytes<12||bytes>262144||bytes%4)return nullptr;
        std::vector<std::uint32_t> words(bytes/4),patched;
        if(FAILED(original->GetFunction(words.data(),&bytes))||!patch(words.data(),words.size(),write,patched,slot))return nullptr;
        if(FAILED(d->CreatePixelShader(reinterpret_cast<const DWORD*>(patched.data()),&bank.shader[index])))return nullptr;
        return bank.shader[index];
    }catch(const std::bad_alloc&){return nullptr;}
public:
    unsigned draws=0,bindings=0,resolves=0,reusedResolves=0,maskOverrides=0,fixedClears=0,rejectedErases=0;
    unsigned rejectedSlot=0;Write rejectedWrite=Write::None;const char* rejectedReason="none";
    ~Plane(){reset();}
    bool active()const{return marked&&valid;}
    // Native D3D9 does not guarantee MRT+MSAA. Enable only on validated backends.
    void allowMultisample(bool allow){multisample=allow;}
    void endBatch(){if(boundDevice){IDirect3DSurface9* current=nullptr;if(SUCCEEDED(boundDevice->GetRenderTarget(boundSlot,&current))&&current==(msaa?msaa:surface))boundDevice->SetRenderTarget(boundSlot,nullptr);drop(current);boundDevice=nullptr;boundSlot=0;}}
    void endFrame(){endBatch();drop(target);marked=resolved=false;valid=true;draws=bindings=resolves=reusedResolves=maskOverrides=fixedClears=rejectedErases=0;}
    void colorWrite(IDirect3DSurface9* destination){if(destination&&destination==target)endFrame();}
    template<class Forget> void forget(IDirect3DPixelShader9* original,Forget derived){auto it=shaders.find(original);if(it!=shaders.end()){for(auto*& p:it->second.shader){if(p)derived(p);drop(p);}shaders.erase(it);}}
    void forget(IDirect3DPixelShader9* original){forget(original,[](IDirect3DPixelShader9*){});}
    void reset(){endFrame();for(auto& entry:shaders)for(auto*& p:entry.second.shader)drop(p);shaders.clear();drop(fixedModulate);for(auto*& p:fixedWorld)drop(p);releaseImage();capsChecked=capsOk=false;}
    void invalidate(){valid=false;endBatch();}
    template<class Draw> HRESULT prepare(PixelSubmission& submission,Write write,IDirect3DPixelShader9* ps,Draw submit,bool batch,bool rgb,const NativePixel** activePixel){
        auto* d=submission.device;
        auto fallback=[&]{endBatch();return submit(ps);};
        if(write==Write::None||!valid||(write==Write::Clear&&!marked))return fallback();
        const bool erases=write==Write::Clear||litLayer(write);
        if(!capsChecked){D3DCAPS9 caps{};capsChecked=true;capsOk=SUCCEEDED(d->GetDeviceCaps(&caps))&&caps.NumSimultaneousRTs>=2&&
            (caps.PrimitiveMiscCaps&D3DPMISCCAPS_INDEPENDENTWRITEMASKS)&&(caps.PrimitiveMiscCaps&D3DPMISCCAPS_MRTPOSTPIXELSHADERBLENDING);targets=caps.NumSimultaneousRTs;}
        if(!capsOk)return fallback();
        IDirect3DSurface9* aux=nullptr;DWORD color=0;D3DSURFACE_DESC current{};
        unsigned slot=1;D3DRENDERSTATETYPE colorState=D3DRS_COLORWRITEENABLE1;
        struct Restore {PixelSubmission& pixel;IDirect3DSurface9*& aux;DWORD& color;unsigned& slot;D3DRENDERSTATETYPE& colorState;
            IDirect3DSurface9* attached=nullptr;bool keep=false,maskChanged=false;
            ~Restore(){auto* d=pixel.device;if(maskChanged)d->SetRenderState(colorState,color);
                if(attached&&!keep){if(pixel.releaseTarget)pixel.releaseTarget(d,slot,attached);else d->SetRenderTarget(slot,nullptr);}drop(aux);}} restore{submission,aux,color,slot,colorState};
        HRESULT got=d->GetRenderTarget(1,&aux);
        while(SUCCEEDED(got)&&aux&&!(boundDevice==d&&boundSlot==slot&&aux==(msaa?msaa:surface))&&slot+1<targets){drop(aux);++slot;got=d->GetRenderTarget(slot,&aux);}
        colorState=slot==1?D3DRS_COLORWRITEENABLE1:slot==2?D3DRS_COLORWRITEENABLE2:D3DRS_COLORWRITEENABLE3;
        const bool already=boundDevice==d&&boundSlot==slot&&aux==(msaa?msaa:surface);
        if(already)drop(aux);
        if(slot>=targets||(FAILED(got)&&got!=D3DERR_NOTFOUND)||aux||!submission.readPrimary()||
           (!target&&FAILED(submission.primary->GetDesc(&current)))||FAILED(d->GetRenderState(colorState,&color))){if(erases)valid=false;return fallback();}
        if(target&&submission.primary!=target)return fallback();
        if((target?desc:current).MultiSampleType&&!multisample)return fallback();
        auto* source=ps?ps:NorthlightHdr::fixedModulateSource(d,fixedModulate);
        if(!source&&write==Write::Clear&&!ps)source=worldClearSource(d);
        auto* patched=source?replacement(d,source,write,slot):nullptr;if(!patched){
            if(erases){
                valid=false;++rejectedErases;rejectedSlot=slot;rejectedWrite=write;
                rejectedReason=!source?"fixed-state":shaders.size()>=256&&!shaders.count(source)?"shader-cap":"shader-variant";
            }
            return fallback();
        }
        if(!ps&&write==Write::Clear)++fixedClears;
        if(!target){
            if(desc.Width!=current.Width||desc.Height!=current.Height||desc.Format!=current.Format||desc.MultiSampleType!=current.MultiSampleType||desc.MultiSampleQuality!=current.MultiSampleQuality)releaseImage();
            // Match RT0's bit depth, including MSAA. This also supports devices
            // without MRTINDEPENDENTBITDEPTH; coverage consumes red, emission RGB.
            if(!mask){
                desc=current;const auto format=rgb&&desc.Format==D3DFMT_X8R8G8B8?D3DFMT_A8R8G8B8:desc.Format;
                HRESULT hr=d->CreateTexture(desc.Width,desc.Height,1,D3DUSAGE_RENDERTARGET,format,D3DPOOL_DEFAULT,&mask,nullptr);
                if(SUCCEEDED(hr))hr=mask->GetSurfaceLevel(0,&surface);
                if(SUCCEEDED(hr)&&desc.MultiSampleType)hr=d->CreateRenderTarget(desc.Width,desc.Height,format,desc.MultiSampleType,desc.MultiSampleQuality,FALSE,&msaa,nullptr);
                if(FAILED(hr)){releaseImage();valid=false;return fallback();}
            }
            if(FAILED(d->ColorFill(msaa?msaa:surface,nullptr,0))){valid=false;return fallback();}
            target=submission.primary;target->AddRef();
        }
        if(!already)++bindings;
        const bool attached=already||SUCCEEDED(d->SetRenderTarget(slot,msaa?msaa:surface));
        const DWORD required=7;
        // Coverage consumes RGB and emission consumes RGB; packing overwrites
        // emission alpha. Other enabled channels need no mask transition.
        const bool changeMask=attached&&(color&required)!=required;
        if(!attached||(changeMask&&FAILED(d->SetRenderState(colorState,required)))){
            if(changeMask)d->SetRenderState(colorState,color);
            d->SetRenderTarget(slot,nullptr);valid=false;return fallback();}
        restore.attached=msaa?msaa:surface;restore.maskChanged=changeMask;
        if(changeMask)++maskOverrides;
        NativePixel pixel;
        if(activePixel&&*activePixel&&(*activePixel)->matches(ps))pixel=**activePixel;else pixel.source=ps;
        if(pixel.count<2){pixel.writes[pixel.count]=write;pixel.slots[pixel.count++]=slot;pixel.bound=patched;}else pixel={};
        struct Provenance {const NativePixel** owner;const NativePixel* previous;~Provenance(){if(owner)*owner=previous;}}
            provenance{activePixel,activePixel?*activePixel:nullptr};
        if(activePixel)*activePixel=pixel.source?&pixel:nullptr;
        resolved=false;
        const HRESULT hr=submit(patched);if(SUCCEEDED(hr)&&write!=Write::Clear){marked=true;++draws;}
        if(batch){restore.keep=true;boundDevice=d;boundSlot=slot;}else{boundDevice=nullptr;boundSlot=0;}return hr;
    }
    template<class Draw> HRESULT draw(IDirect3DDevice9* d,Write write,Draw submit,bool batch=false){
        if(write==Write::None||!valid){endBatch();return submit();}
        PixelSubmission pixel{d};
        if(!pixel.read()){invalidate();return submit();}
        const HRESULT hr=prepare(pixel,write,pixel.original,[&](auto* shader){return pixel.draw(shader,submit);},batch,false,nullptr);
        if(pixel.failed){invalidate();return submit();}
        return hr;
    }
    IDirect3DTexture9* texture(IDirect3DDevice9* d,IDirect3DSurface9* scene){
        if(!active()||scene!=target)return nullptr;
        if(msaa){
            if(resolved)++reusedResolves;
            else{
                if(FAILED(d->StretchRect(msaa,nullptr,surface,nullptr,D3DTEXF_NONE)))return nullptr;
                resolved=true;++resolves;
            }
        }
        return mask;
    }
};

// Keep additive radiance separate from alpha coverage: adding opacity for a
// glow would also exempt the opaque wall behind it. Both planes use the native
// blend and depth tests in the same submission. Alpha draws/opaque receivers
// attenuate/erase old emission; modulate shadows multiply it in native order.
class Capture {
    Plane coverage,emission;
    const NativePixel* activePixel=nullptr;
    IDirect3DPixelShader9* pack=nullptr;
    std::unique_ptr<NorthlightStateBlockPool> states;
    bool packed=false;
    Write batchWrite=Write::None;
    PixelSubmission::ReleaseTarget releaseTarget=nullptr;
public:
    unsigned draws=0,bindings=0,pairedDraws=0,waterDraws=0;
    ~Capture(){reset();}
    bool active()const{return coverage.active()||emission.active();}
    bool bothPlanesActive()const{return coverage.active()&&emission.active();}
    unsigned resolveCopies()const{return coverage.resolves+emission.resolves;}
    unsigned resolveReuses()const{return coverage.reusedResolves+emission.reusedResolves;}
    unsigned writeMaskOverrides()const{return coverage.maskOverrides+emission.maskOverrides;}
    bool hasEmission()const{return packed;}
    unsigned alphaDraws()const{return coverage.draws;}
    unsigned fixedClears()const{return coverage.fixedClears;}
    unsigned rejectedErases()const{return coverage.rejectedErases+emission.rejectedErases;}
    const Plane& rejectedPlane()const{return coverage.rejectedErases?coverage:emission;}
    bool rejectedAlpha()const{return coverage.rejectedErases!=0;}
    const NativePixel* nativePixel()const{return activePixel;}
    void setTargetRelease(PixelSubmission::ReleaseTarget release){releaseTarget=release;}
    IDirect3DTexture9* aoTexture(IDirect3DDevice9* d,IDirect3DSurface9* scene){endBatch();return coverage.texture(d,scene);}
    void allowMultisample(bool allow){coverage.allowMultisample(allow);emission.allowMultisample(allow);}
    void endBatch(){emission.endBatch();coverage.endBatch();batchWrite=Write::None;}
    void endFrame(){endBatch();coverage.endFrame();emission.endFrame();packed=false;draws=bindings=pairedDraws=waterDraws=0;}
    void colorWrite(IDirect3DSurface9* dst){coverage.colorWrite(dst);emission.colorWrite(dst);if(!active())packed=false;}
    void forget(IDirect3DPixelShader9* ps){coverage.forget(ps,[&](auto* derived){emission.forget(derived);});emission.forget(ps);}
    void reset(){endFrame();coverage.reset();emission.reset();if(pack){pack->Release();pack=nullptr;}states.reset();}
    template<class Draw> HRESULT draw(IDirect3DDevice9* d,Write write,Draw submit,bool batch=false,
                                      IDirect3DPixelShader9* replacement=nullptr){
        // A glow-only batch owns RT1; an alpha+glow batch needs RT1/RT2.
        // Rebind on the transition so SM2 never sees a hole in COLOR outputs
        // or the same emission surface bound to two targets simultaneously.
        if(write!=batchWrite)endBatch();batchWrite=write;
        // The native blend also accumulates premultiplied foreground colour.
        // Keep it separately so shading never has to guess a glyph's colour
        // from the scene pixel already blended with the world behind it.
        const bool foreground=write==Write::Alpha||write==Write::Premultiplied||write==Write::Replace;
        const auto ew=(foreground||write==Write::Additive)?Write::Additive:
            emission.active()?(write==Write::Modulate?write:write!=Write::None?Write::Clear:Write::None):Write::None;
        const auto cw=write==Write::Additive||write==Write::Modulate?Write::None:write;
        const bool writesPlanes=cw!=Write::None||ew!=Write::None;
        if(!writesPlanes&&!replacement){endBatch();return submit();}
        PixelSubmission pixel{d};
        pixel.releaseTarget=releaseTarget;
        const bool shaderKnown=pixel.read();
        auto native=[&]{
            if(!replacement)return submit();
            if(!shaderKnown)return E_FAIL;
            const HRESULT hr=pixel.draw(replacement,submit);
            return pixel.restoreFailed?E_FAIL:hr;
        };
        auto fallback=[&]{
            if(cw!=Write::None)coverage.invalidate();
            if(ew!=Write::None)emission.invalidate();
            endBatch();return native();
        };
        if(!shaderKnown||!writesPlanes)return fallback();
        auto* source=replacement?replacement:pixel.original;
        // Both planes prepare their shader and targets before the one draw.
        // An unsupported second plane can still submit with the first shader.
        const unsigned emittedBefore=emission.draws;
        const HRESULT hr=coverage.prepare(pixel,cw,source,[&](auto* first){
            return emission.prepare(pixel,ew,first,[&](auto* shader){
                const auto result=pixel.draw(shader,submit);
                if(SUCCEEDED(result)&&first!=source&&shader!=first)++pairedDraws;
                return result;
            },batch,true,&activePixel);
        },batch,false,&activePixel);
        if(foreground&&emission.draws==emittedBefore)emission.invalidate();
        if(waterOnly(write)&&coverage.active()&&SUCCEEDED(hr))++waterDraws;
        draws=coverage.draws+emission.draws;bindings=coverage.bindings+emission.bindings;
        if(pixel.restoreFailed)return E_FAIL;
        return pixel.failed?fallback():hr;
    }
    IDirect3DTexture9* texture(IDirect3DDevice9* d,IDirect3DSurface9* scene,bool* resolvedAlpha=nullptr){
        endBatch();packed=false;
        auto* alpha=coverage.texture(d,scene);auto* energy=emission.texture(d,scene);
        if(resolvedAlpha)*resolvedAlpha=alpha!=nullptr;
        if(!energy)return alpha;
        // Pack coverage in the otherwise unused alpha of the emission image.
        // One alpha-only fullscreen pass, only for frames with early glow draws;
        // the final shaders keep their existing sampler and texture fetch.
        if(!pack){
            static const DWORD code[]={0xffff0200,0x0200001f,0x80000000,0xb0030000,
                0x0200001f,0x90000000,0xa00f0800,0x03000042,0x800f0000,0xb0e40000,0xa0e40800,
                0x03000005,0x800f0000,0x80000000,0xa0000000,0x02000001,0x800f0800,0x80e40000,0x0000ffff};
            if(FAILED(d->CreatePixelShader(code,&pack)))return alpha;
        }
        if(!states)states=std::make_unique<NorthlightStateBlockPool>(d);
        SavedState saved(d,states.get());if(!saved.ok)return alpha;
        IDirect3DSurface9* surface=nullptr;if(FAILED(energy->GetSurfaceLevel(0,&surface)))return alpha;
        D3DSURFACE_DESC desc{};surface->GetDesc(&desc);
        for(unsigned s=0;s<16;++s)d->SetTexture(s,nullptr);
        d->SetDepthStencilSurface(nullptr);for(unsigned i=1;i<4;++i)d->SetRenderTarget(i,nullptr);
        HRESULT hr=d->SetRenderTarget(0,surface);surface->Release();if(FAILED(hr))return alpha;
        const D3DVIEWPORT9 vp={0,0,desc.Width,desc.Height,0,1};d->SetViewport(&vp);
        for(auto key:{D3DRS_ZENABLE,D3DRS_ZWRITEENABLE,D3DRS_ALPHABLENDENABLE,D3DRS_ALPHATESTENABLE,D3DRS_STENCILENABLE,D3DRS_SCISSORTESTENABLE,D3DRS_SRGBWRITEENABLE,D3DRS_FOGENABLE})d->SetRenderState(key,FALSE);
        d->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);d->SetRenderState(D3DRS_COLORWRITEENABLE,D3DCOLORWRITEENABLE_ALPHA);
        d->SetVertexShader(nullptr);d->SetFVF(D3DFVF_XYZRHW|D3DFVF_TEX1);d->SetPixelShader(pack);d->SetTexture(0,alpha);
        const float scale[]={alpha?1.f:0.f,0,0,0};d->SetPixelShaderConstantF(0,scale,1);
        for(auto key:{D3DSAMP_MINFILTER,D3DSAMP_MAGFILTER})d->SetSamplerState(0,key,D3DTEXF_POINT);
        d->SetSamplerState(0,D3DSAMP_MIPFILTER,D3DTEXF_NONE);d->SetSamplerState(0,D3DSAMP_SRGBTEXTURE,FALSE);
        struct V{float x,y,z,w,u,v;};const float w=float(desc.Width)-.5f,h=float(desc.Height)-.5f;
        const V q[]={{-.5f,-.5f,0,1,0,0},{w,-.5f,0,1,1,0},{-.5f,h,0,1,0,1},{w,h,0,1,1,1}};
        const bool ownScene=SUCCEEDED(d->BeginScene());
        hr=d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,q,sizeof(V));if(ownScene)d->EndScene();
        packed=SUCCEEDED(hr);return packed?energy:alpha;
    }
    static void bind(IDirect3DDevice9* d,IDirect3DTexture9* texture,bool emission=false){
        const float info[]={texture?1.f:0.f,emission?1.f:0.f,0,0};d->SetPixelShaderConstantF(79,info,1);d->SetTexture(7,texture);
        for(auto key:{D3DSAMP_MINFILTER,D3DSAMP_MAGFILTER})d->SetSamplerState(7,key,D3DTEXF_POINT);
        d->SetSamplerState(7,D3DSAMP_MIPFILTER,D3DTEXF_NONE);d->SetSamplerState(7,D3DSAMP_SRGBTEXTURE,FALSE);
        for(auto key:{D3DSAMP_ADDRESSU,D3DSAMP_ADDRESSV})d->SetSamplerState(7,key,D3DTADDRESS_CLAMP);
    }
};
}
