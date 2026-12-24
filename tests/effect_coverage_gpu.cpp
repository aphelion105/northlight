// Real native draws and production compositors on an independent hidden device.
#define main northlight_unused_composite_replay
#include "composite_distance_gpu.cpp"
#undef main
#include "effect_coverage.h"
#include "device_mirror.h"
#include "forwarders.h"
#include <array>
using namespace NorthlightEffectCoverage;
#include "effect_coverage_benchmark.h"
static Image solid(float r,float g=0,float b=0,float a=0){
    Image im{1,1,D3DFMT_A32B32G32R32F,16,std::vector<unsigned char>(16)};
    const float p[]={r,g,b,a};std::memcpy(im.pixels.data(),p,16);return im;
}
static float linear(float x){return x<.04045f?x/12.92f:std::pow((x+.055f)/1.055f,2.4f);}
int main(int argc,char** argv){
    assert(argc==5);constexpr unsigned N=8;const bool allowMsaa=argv[4][0]=='1';
    assert(classify(false,true,false,0,0,0,15,true)==Write::None);
    assert(classify(true,true,false,0,0,0,15,true)==Write::Clear);
    assert(classify(false,false,true,5,6,1,15,true)==Write::Alpha);
    assert(classify(false,false,true,2,6,1,15,true)==Write::Premultiplied);
    assert(classify(false,false,true,5,2,1,15,true)==Write::Additive);
    assert(classify(true,false,true,5,6,2,15,true)==Write::None);
    // Lit M2/WMO and projected alpha receivers have the same native blend as
    // portals. Blend/depth alone cannot grant an exemption from world lighting.
    for(bool zWrite:{false,true})for(bool overlay:{false,true}){
        const bool protect=overlay&&!zWrite;
        assert(classify(false,zWrite,true,5,6,1,15,overlay)==(protect?Write::Alpha:!zWrite?Write::LitAlpha:Write::None));
        assert(classify(true,zWrite,true,5,6,1,15,overlay)==(protect?Write::Alpha:!zWrite?Write::LitAlpha:Write::Clear));
        assert(classify(true,zWrite,true,2,6,1,15,overlay)==(protect?Write::Premultiplied:!zWrite?Write::LitPremultiplied:Write::Clear));
        assert(classify(false,zWrite,false,0,0,0,15,overlay)==(protect?Write::Replace:Write::None));
    }
    assert(classify(false,false,true,9,3,1,15,false)==Write::None); // Projected modulate shadow.
    assert(classify(true,false,true,9,3,1,15,false)==Write::Modulate);
    for(bool active:{false,true})for(bool blend:{false,true})
        for(unsigned src=D3DBLEND_ZERO;src<=D3DBLEND_INVSRCCOLOR2;++src)
            for(unsigned dst=D3DBLEND_ZERO;dst<=D3DBLEND_INVSRCCOLOR2;++dst)
                for(unsigned op=D3DBLENDOP_ADD;op<=D3DBLENDOP_MAX;++op)
                    assert(classify(active,true,blend,src,dst,op,15,true)==classify(active,true,blend,src,dst,op,15,false));
    WNDCLASSW wc{};wc.lpfnWndProc=DefWindowProcW;wc.lpszClassName=L"NorthlightEffectCoverage";wc.hInstance=GetModuleHandleW(nullptr);assert(RegisterClassW(&wc));
    auto window=CreateWindowExW(0,wc.lpszClassName,L"",WS_OVERLAPPED,0,0,N,N,nullptr,nullptr,wc.hInstance,nullptr);assert(window);
    auto module=LoadLibraryA(argv[2]);assert(module);auto create=reinterpret_cast<IDirect3D9*(WINAPI*)(UINT)>(GetProcAddress(module,"Direct3DCreate9"));assert(create);auto api=create(D3D_SDK_VERSION);assert(api);
    D3DPRESENT_PARAMETERS pp{};pp.Windowed=TRUE;pp.hDeviceWindow=window;pp.BackBufferWidth=pp.BackBufferHeight=N;pp.BackBufferFormat=D3DFMT_X8R8G8B8;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;
    IDirect3DDevice9* d=nullptr;ok(api->CreateDevice(0,D3DDEVTYPE_HAL,window,D3DCREATE_HARDWARE_VERTEXPROCESSING|D3DCREATE_FPU_PRESERVE,&pp,&d));
    auto shader=[&](const std::string& path){auto code=read(path);IDirect3DPixelShader9* ps=nullptr;ok(d->CreatePixelShader(reinterpret_cast<const DWORD*>(code.data()),&ps));return ps;};
    IDirect3DPixelShader9* native[]={shader(std::string(argv[3])+"/native2.bin"),shader(std::string(argv[3])+"/native3.bin")};
    IDirect3DPixelShader9* nativeMrt[]={shader(std::string(argv[3])+"/native-mrt2.bin"),shader(std::string(argv[3])+"/native-mrt3.bin")};
    {D3DCAPS9 caps{};ok(d->GetDeviceCaps(&caps));std::printf("caps mrt=%lu misc=%08lx\n",caps.NumSimultaneousRTs,caps.PrimitiveMiscCaps);std::fflush(stdout);
     for(unsigned sm=2;sm<=3;++sm){auto bytes=read(std::string(argv[3])+"/native"+std::to_string(sm)+".bin");for(auto write:{Write::Alpha,Write::Premultiplied,Write::Replace,Write::Clear,Write::LitAlpha,Write::LitPremultiplied}){std::vector<std::uint32_t> patched;assert(patch(reinterpret_cast<const std::uint32_t*>(bytes.data()),bytes.size()/4,write,patched));IDirect3DPixelShader9* p=nullptr;const HRESULT hr=d->CreatePixelShader(reinterpret_cast<const DWORD*>(patched.data()),&p);if(FAILED(hr)){std::printf("patch sm=%u write=%u\n",sm,unsigned(write));for(auto word:patched)std::printf("%08x ",word);std::puts("");std::fflush(stdout);}ok(hr);p->Release();}}}
    const char* entries[]={"WorldComposite","WorldUnlitComposite","WorldCompositeHdr","WorldUnlitCompositeHdr","MaterialComposite","MaterialCompositeHdr","WorldMaterialCompositeHdr","Composite","HdrLegacyComposite","WorldPrelitComposite","WorldPrelitCompositeHdr"};
    IDirect3DPixelShader9* composites[11]{};for(unsigned i=0;i<11;++i)composites[i]=shader(std::string(argv[1])+"/"+entries[i]+".bin");
    IDirect3DTexture9* scene=nullptr;IDirect3DSurface9 *surface=nullptr,*stage=nullptr,*output=nullptr,*outputStage=nullptr;
    ok(d->CreateTexture(N,N,1,D3DUSAGE_RENDERTARGET,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&scene,nullptr));ok(scene->GetSurfaceLevel(0,&surface));
    ok(d->CreateOffscreenPlainSurface(N,N,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,&stage,nullptr));
    ok(d->CreateRenderTarget(N*2,N*11,D3DFMT_A16B16G16R16F,D3DMULTISAMPLE_NONE,0,FALSE,&output,nullptr));
    ok(d->CreateOffscreenPlainSurface(N*2,N*11,D3DFMT_A16B16G16R16F,D3DPOOL_SYSTEMMEM,&outputStage,nullptr));
    auto pixels=[&](IDirect3DSurface9* from){ok(d->GetRenderTargetData(from,stage));D3DLOCKED_RECT lock{};ok(stage->LockRect(&lock,nullptr,D3DLOCK_READONLY));std::vector<unsigned char> p(N*N*4);for(unsigned y=0;y<N;++y)std::memcpy(p.data()+y*N*4,static_cast<char*>(lock.pBits)+y*lock.Pitch,N*4);ok(stage->UnlockRect());return p;};
    auto quad=[&](float z,bool left=false,unsigned offsetX=0,unsigned offsetY=0){const float x=float(offsetX)-.5f,y=float(offsetY)-.5f,w=float(left?N/2:N);const Vertex v[]={{x,y,z,1,0,0},{x+w,y,z,1,1,0},{x,y+N,z,1,0,1},{x+w,y+N,z,1,1,1}};return d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,v,sizeof(Vertex));};
    auto baseState=[&]{ok(d->SetVertexShader(nullptr));ok(d->SetFVF(D3DFVF_XYZRHW|D3DFVF_TEX1));for(auto k:{D3DRS_ALPHATESTENABLE,D3DRS_ALPHABLENDENABLE,D3DRS_FOGENABLE,D3DRS_SRGBWRITEENABLE,D3DRS_SCISSORTESTENABLE,D3DRS_STENCILENABLE,D3DRS_SEPARATEALPHABLENDENABLE})ok(d->SetRenderState(k,FALSE));ok(d->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE));ok(d->SetRenderState(D3DRS_COLORWRITEENABLE,15));};
    auto* fg=shader(std::string(argv[1])+"/TideglassLitForeground.bin");
    for(int mode:{3,4})for(int kind:{0,1,2})for(bool glow:{false,true})for(bool lit:{false,true}){
        const float red=glow?.25f:0.f,blue=red+(1-red)*(lit?.5f:0.f),em=glow?.125f:0.f;
        auto* nativeColor=texture(d,solid(.625f,.625f,.625f,1));
        auto* testDepth=texture(d,solid(kind==2?.25f:1.f));
        auto* cov=texture(d,solid(red,blue,blue,0));
        auto* layer=texture(d,solid(em,em,em,red));
        auto* liquid=texture(d,solid(kind==0?0.f:1.f));
        baseState();ok(d->SetRenderTarget(0,output));ok(d->SetDepthStencilSurface(nullptr));ok(d->SetRenderState(D3DRS_ZENABLE,FALSE));ok(d->SetPixelShader(fg));
        ok(d->SetTexture(0,nativeColor));ok(d->SetTexture(1,testDepth));ok(d->SetTexture(2,cov));ok(d->SetTexture(3,layer));ok(d->SetTexture(4,liquid));
        const float info[]={.5f,0.f,float(mode),0.f};ok(d->SetPixelShaderConstantF(0,info,1));
        ok(d->Clear(0,nullptr,D3DCLEAR_TARGET,0,1,0));ok(d->BeginScene());ok(quad(0));ok(d->EndScene());
        ok(d->GetRenderTargetData(output,outputStage));D3DLOCKED_RECT lock{};ok(outputStage->LockRect(&lock,nullptr,D3DLOCK_READONLY));
        std::uint16_t pix[4];std::memcpy(pix,lock.pBits,sizeof pix);ok(outputStage->UnlockRect());
        const float expected=kind!=1?0.f:mode==4?.625f*blue:em+(.625f-em)*(lit?.5f:0.f);
        for(unsigned c=0;c<3;c++)assert(std::fabs(half(pix[c])-expected)<.001f);
        assert(std::fabs(half(pix[3])-(kind==1?blue:0.f))<.001f);
        for(unsigned q=0;q<5;q++)ok(d->SetTexture(q,nullptr));for(auto* t:{nativeColor,testDepth,cov,layer,liquid})t->Release();
    }
    fg->Release();
    puts("WATER_RESTORE_PASS visible dry occluded lit glow mixed modes=3,4 cases=24");
    auto* rainForeground=shader(std::string(argv[1])+"/RainForeground.bin");
    for(bool hdr:{false,true})for(bool packed:{false,true})for(float rain:{0.f,.5f,1.f})
    for(bool bright:{false,true})for(float background:{.4f,.9f}){
        const float rainColor=(bright?.80f:.1f)*rain,sceneColor=background*(1-rain)+rainColor;
        const float alpha=.5f,emission=packed?.1f:background*alpha;
        auto* underlay=texture(d,solid(sceneColor,sceneColor,sceneColor));
        auto* mask=texture(d,solid(rain));
        auto* streak=texture(d,solid(rainColor,rainColor,rainColor));
        auto* foreground=texture(d,packed?solid(emission,emission,emission,alpha):solid(alpha));
        baseState();ok(d->SetRenderTarget(0,output));ok(d->SetDepthStencilSurface(nullptr));
        ok(d->SetRenderState(D3DRS_ZENABLE,FALSE));ok(d->SetPixelShader(rainForeground));
        ok(d->SetTexture(0,underlay));ok(d->SetTexture(1,mask));ok(d->SetTexture(2,streak));ok(d->SetTexture(3,foreground));ok(d->SetTexture(4,nullptr));
        const float info[]={float(!packed),float(packed),float(hdr),0.f};
        ok(d->SetPixelShaderConstantF(0,info,1));ok(d->BeginScene());ok(quad(0));ok(d->EndScene());
        ok(d->GetRenderTargetData(output,outputStage));D3DLOCKED_RECT lock{};
        ok(outputStage->LockRect(&lock,nullptr,D3DLOCK_READONLY));
        std::uint16_t pixel[4];std::memcpy(pixel,lock.pBits,sizeof pixel);ok(outputStage->UnlockRect());
        const float behind=rain==1?0.f:background-emission;
        const float receiver=hdr?behind:sceneColor*linear(behind)/linear(sceneColor);
        const float expected=rain>0?sceneColor-receiver*(1-rain):emission;
        for(unsigned c=0;c<3;++c)assert(std::fabs(half(pixel[c])-expected)<.001f);
        float fogRain=rain;
        if(hdr&&bright&&rain<1.f){
            const float energy=2.f*sceneColor/.80f-rain;
            const float soft=std::clamp(rain*1.72f*(energy-.49f),0.f,1.f);
            const float storm=std::clamp(rain*1.72f*(energy-.83f),0.f,rain);
            fogRain=(soft+2.f*storm)/3.f;
        }
        assert(std::fabs(half(pixel[3])-(1-(1-fogRain)*(1-alpha)))<.001f);
        underlay->Release();mask->Release();streak->Release();foreground->Release();
    }
    rainForeground->Release();
    std::puts("RAIN_FOREGROUND_PASS packed and alpha-only overlays retain colour in wet and dry pixels");
    // Two distant Saltain glyph pixels and one gray quest pixel from renderer
    // frame 2932. Only the name stencil may receive the linear ink correction.
    auto* nameContrast=shader(std::string(argv[1])+"/HdrNameContrast.bin");
    struct NamePixel {float scene[3],ink[3],alpha;};
    const NamePixel annotationPixels[]={
        {{.078431f,.145098f,.070588f},{0,.070557f,0},.070557f},
        {{.039216f,.654902f,.035294f},{0,.611328f,0},.611328f},
        {{.054902f,.054902f,.054902f},{.054901f,.054901f,.054901f},1.f}
    };
    IDirect3DSurface9* nameStencil=nullptr;
    ok(d->CreateDepthStencilSurface(N*2,N*11,D3DFMT_D24S8,D3DMULTISAMPLE_NONE,0,FALSE,&nameStencil,nullptr));
    for(const auto& input:annotationPixels){
        auto* raw=texture(d,solid(input.scene[0],input.scene[1],input.scene[2]));
        auto* ink=texture(d,solid(input.ink[0],input.ink[1],input.ink[2],input.alpha));
        baseState();ok(d->SetRenderTarget(0,output));ok(d->SetDepthStencilSurface(nameStencil));
        const D3DVIEWPORT9 full={0,0,N*2,N*11,0,1};ok(d->SetViewport(&full));
        ok(d->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_STENCIL,0,1,0));
        const D3DRECT left={0,0,N/2,N};
        ok(d->Clear(1,&left,D3DCLEAR_STENCIL,0,1,0x80));
        ok(d->SetRenderState(D3DRS_ZENABLE,FALSE));ok(d->SetRenderState(D3DRS_ZWRITEENABLE,FALSE));
        ok(d->SetRenderState(D3DRS_STENCILENABLE,TRUE));ok(d->SetRenderState(D3DRS_STENCILFUNC,D3DCMP_EQUAL));
        ok(d->SetRenderState(D3DRS_STENCILREF,0x80));ok(d->SetRenderState(D3DRS_STENCILMASK,0x80));
        ok(d->SetRenderState(D3DRS_STENCILWRITEMASK,0));
        ok(d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE));ok(d->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_ONE));ok(d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_ONE));
        ok(d->SetPixelShader(nameContrast));ok(d->SetTexture(0,raw));ok(d->SetTexture(1,ink));
        ok(d->BeginScene());ok(quad(0));ok(d->EndScene());ok(d->GetRenderTargetData(output,outputStage));
        D3DLOCKED_RECT lock{};ok(outputStage->LockRect(&lock,nullptr,D3DLOCK_READONLY));
        std::uint16_t named[4],outside[4];
        std::memcpy(named,lock.pBits,sizeof named);std::memcpy(outside,static_cast<const unsigned char*>(lock.pBits)+(N/2)*sizeof outside,sizeof outside);
        ok(outputStage->UnlockRect());
        for(unsigned c=0;c<3;++c){
            const float original=linear(input.scene[c])-linear(std::max(input.scene[c]-input.ink[c],0.f));
            const float correct=linear(std::min(input.ink[c]/input.alpha,1.f))*input.alpha;
            assert(std::fabs(half(named[c])-std::max(correct-original,0.f))<.001f);
            assert(outside[c]==0);
        }
        raw->Release();ink->Release();
    }
    ok(d->SetDepthStencilSurface(nullptr));nameStencil->Release();nameContrast->Release();
    std::puts("HDR_NAME_CONTRAST_PASS capture frame 2932, gamma correction restricted to name stencil");
    for(unsigned sm:{2u,3u}){
        const auto suffix=std::to_string(sm);
        const auto native=read(std::string(argv[3])+"/native"+suffix+".bin");
        const auto transfer=read(std::string(argv[1])+"/HdrQuestGray-ps_"+suffix+"_0.bin");
        std::vector<std::uint32_t> patched;
        assert(NorthlightHdrUi::patch(reinterpret_cast<const std::uint32_t*>(native.data()),native.size()/4,
            reinterpret_cast<const std::uint32_t*>(transfer.data()),transfer.size()/4,80,false,patched));
        IDirect3DPixelShader9* gray=nullptr;
        ok(d->CreatePixelShader(reinterpret_cast<const DWORD*>(patched.data()),&gray));
        baseState();ok(d->SetRenderTarget(0,surface));ok(d->SetPixelShader(gray));
        ok(d->SetRenderState(D3DRS_ZENABLE,FALSE));
        // Shadowed body levels from frame 2932 and brighter inputs. Gray
        // shading must remain visible, preserve alpha and never clip to white.
        for(float level:{0.f,9/255.f,14/255.f,.2f,.4f,1.f}){
            const float color[]={level,level,level,.57f};
            ok(d->SetPixelShaderConstantF(0,color,1));
            ok(d->BeginScene());ok(quad(0));ok(d->EndScene());
            const auto pixel=pixels(surface);
            for(unsigned c=0;c<3;++c)assert(std::abs(int(pixel[c])-int(std::round(255*.70f*level/(level+.018f))))<=1);
            assert(std::abs(int(pixel[3])-145)<=1);
        }
        gray->Release();
    }
    std::puts("QUEST_GRAY_BODY_PASS gray lift, highlight shoulder and unchanged native opacity");
    Capture capture;capture.allowMultisample(allowMsaa);unsigned cases=0,compositeCases=0,negativeControls=0,bannerCounterfactuals=0,projectedCounterfactuals=0;float worst=0,bannerLift=0;
    std::array<std::vector<float>,11> blanketReceiver;
    for(unsigned i=0;i<10000;++i)ok(capture.draw(nullptr,classify(false,true,false,0,0,0,15,false),[]{return D3D_OK;}));
    assert(!capture.active()&&capture.draws==0&&capture.bindings==0); // No device call/allocation for an opaque-only frame.
    for(unsigned ms:{0u,2u}){
        IDirect3DSurface9 *aux=nullptr,*auxResolve=nullptr;ok(d->CreateRenderTarget(N,N,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_TYPE(ms),0,FALSE,&aux,nullptr));ok(d->CreateRenderTarget(N,N,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,&auxResolve,nullptr));
        IDirect3DSurface9 *target=surface,*depth=nullptr;if(ms)ok(d->CreateRenderTarget(N,N,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_TYPE(ms),0,FALSE,&target,nullptr));
        ok(d->CreateDepthStencilSurface(N,N,D3DFMT_D24S8,D3DMULTISAMPLE_TYPE(ms),0,FALSE,&depth,nullptr));
        for(unsigned sm=0;sm<2;++sm)for(unsigned blend=0;blend<4;++blend)for(float alpha:{0.f,.25f,.8f,1.f})for(unsigned layers:{1u,3u})for(unsigned control=0;control<8;++control){
            const bool premult=blend==1||blend==3,additive=blend>=2;
            const auto dest=additive?D3DBLEND_ONE:D3DBLEND_INVSRCALPHA;
            capture.endFrame();std::vector<unsigned char> reference,actual,coverage,auxReference;unsigned submits=0;
            auto* nativeShader=control==3?nativeMrt[sm]:native[sm];
            for(bool tracked:{false,true}){
                for(unsigned s=0;s<16;++s)ok(d->SetTexture(s,nullptr));baseState();ok(d->SetRenderTarget(0,target));ok(d->SetRenderTarget(1,control==3?aux:nullptr));ok(d->SetDepthStencilSurface(depth));ok(d->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0));ok(d->SetPixelShader(nativeShader));
                ok(d->SetRenderState(D3DRS_ZENABLE,TRUE));ok(d->SetRenderState(D3DRS_ZWRITEENABLE,TRUE));ok(d->SetRenderState(D3DRS_ZFUNC,D3DCMP_LESSEQUAL));
                const bool black=additive&&!premult&&alpha==0;
                ok(d->BeginScene());const float background[]={black?0.f:.2f,black?0.f:.25f,black?0.f:.3f,1};ok(d->SetPixelShaderConstantF(0,background,1));ok(quad(.5f));
                ok(d->SetRenderState(D3DRS_ZWRITEENABLE,FALSE));ok(d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE));ok(d->SetRenderState(D3DRS_SRCBLEND,premult?D3DBLEND_ONE:D3DBLEND_SRCALPHA));ok(d->SetRenderState(D3DRS_DESTBLEND,dest));ok(d->SetRenderState(D3DRS_BLENDOP,D3DBLENDOP_ADD));
                if(control==2){ok(d->SetRenderState(D3DRS_ALPHATESTENABLE,TRUE));ok(d->SetRenderState(D3DRS_ALPHAFUNC,D3DCMP_GREATER));ok(d->SetRenderState(D3DRS_ALPHAREF,128));}
                const float scale=blend==1?alpha:1;const bool banner=control>=5;
                const float portal[]={(banner?.025f:.1f)*scale,(banner?.015f:.8f)*scale,(banner?.005f:.4f)*scale,alpha};ok(d->SetPixelShaderConstantF(0,portal,1));
                // 5: the old all-alpha admission on a dark lit receiver.
                // 6/7: the same no-Z-write alpha draw, classified as lit M2/WMO
                // or a projected alpha shadow; both remain below world fog.
                for(unsigned i=0;i<layers;++i){auto draw=[&]{if(tracked)++submits;return quad(control==1?.75f:.25f);};
                    const auto write=classify(capture.active(),false,true,premult?D3DBLEND_ONE:D3DBLEND_SRCALPHA,dest,D3DBLENDOP_ADD,15,control<6);
                    ok(tracked?capture.draw(d,write,draw,layers>1):draw());}
                capture.endBatch();
                if(control==3){ok(d->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE));ok(d->SetRenderState(D3DRS_ZWRITEENABLE,TRUE));ok(d->SetPixelShaderConstantF(0,background,1));auto draw=[&]{if(tracked)++submits;return quad(.1f,true);};ok(tracked?capture.draw(d,Write::Clear,draw):draw());}
                if(control==4){ok(d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));const float litReceiver[]={.03f,.02f,.01f,.6f};ok(d->SetPixelShaderConstantF(0,litReceiver,1));
                    auto draw=[&]{if(tracked)++submits;return quad(.1f,true);};
                    const auto write=classify(capture.active(),false,true,premult?D3DBLEND_ONE:D3DBLEND_SRCALPHA,D3DBLEND_INVSRCALPHA,D3DBLENDOP_ADD,15,false);
                    ok(tracked?capture.draw(d,write,draw):draw());}
                ok(d->EndScene());
                IDirect3DPixelShader9* restored=nullptr;ok(d->GetPixelShader(&restored));assert(restored==nativeShader);restored->Release();IDirect3DSurface9* rt2=nullptr;assert(d->GetRenderTarget(2,&rt2)==D3DERR_NOTFOUND);DWORD cw=0;ok(d->GetRenderState(D3DRS_COLORWRITEENABLE2,&cw));assert(cw==15);
                if(control==3){ok(d->StretchRect(aux,nullptr,auxResolve,nullptr,D3DTEXF_NONE));const auto a=pixels(auxResolve);if(tracked)assert(a==auxReference);else auxReference=a;}ok(d->SetRenderTarget(1,nullptr));
                if(ms)ok(d->StretchRect(target,nullptr,surface,nullptr,D3DTEXF_NONE));if(tracked)actual=pixels(surface);else reference=pixels(surface);
            }
            if(actual!=reference){for(unsigned i=0;i<actual.size();++i)if(actual[i]!=reference[i]){std::printf("native mismatch sm=%u ms=%u premult=%u alpha=%g layers=%u control=%u byte=%u before=%u after=%u\n",sm+2,ms,unsigned(premult),alpha,layers,control,i,unsigned(reference[i]),unsigned(actual[i]));std::fflush(stdout);break;}}
            assert(actual==reference&&submits==layers+(control==3||control==4));auto* mask=capture.texture(d,target);
            if(ms&&!allowMsaa){assert(!mask&&!capture.active()&&capture.draws==0&&capture.bindings==0);++cases;continue;}
            if(ms&&mask&&!additive){
                const unsigned copies=capture.resolveCopies(),reused=capture.resolveReuses();
                auto* alphaMask=capture.aoTexture(d,target);
                assert(alphaMask&&capture.aoTexture(d,target)==alphaMask);
                assert(copies==(capture.hasEmission()?2u:1u)&&capture.resolveCopies()==copies&&capture.resolveReuses()==reused+2);
            }
            if(!mask&&control<6){std::fprintf(stderr,"missing mask sm=%u ms=%u blend=%u alpha=%g layers=%u control=%u draws=%u bindings=%u active=%u emission=%u\n",sm+2,ms,blend,alpha,layers,control,capture.draws,capture.bindings,unsigned(capture.active()),unsigned(capture.hasEmission()));}
            assert(mask||control>=6);
            assert(control>=6&&additive?!capture.active():capture.active());
            const bool packed=capture.hasEmission();
            assert(capture.draws==(control>=6&&additive?0:layers)+(control==4)+(!additive&&packed?layers:0));
            if(!additive)assert(capture.bindings==(1+unsigned(packed))*(1+unsigned(control==3||control==4))); // Three-layer early drain binds once per plane.
            if(additive&&control==3)assert(capture.bindings==2); // Opaque erasure only needs the emission plane.
            if(mask){IDirect3DSurface9* maskSurface=nullptr;ok(mask->GetSurfaceLevel(0,&maskSurface));coverage=pixels(maskSurface);maskSurface->Release();}
            else coverage.assign(N*N*4,0);
            std::vector<unsigned char> alphaCoverage(N*N*4,0);
            if(auto* alphaMask=capture.aoTexture(d,target)){IDirect3DSurface9* alphaSurface=nullptr;ok(alphaMask->GetSurfaceLevel(0,&alphaSurface));alphaCoverage=pixels(alphaSurface);alphaSurface->Release();}
            if(!additive&&control==4)for(unsigned y=0;y<N;++y)for(unsigned x=0;x<N;++x){const float value=alphaCoverage[(y*N+x)*4+2]/255.f;
                const float portalCoverage=1-std::pow(1-alpha,float(layers)),expected=portalCoverage*(x<N/2?.4f:1.f);assert(std::fabs(value-expected)<.012f);}
            float a=0;for(unsigned i=0;i<layers;++i)a=std::round(255*alpha+(1-alpha)*a*255)/255;
            if(control==1||(control==2&&alpha<=128.f/255))a=0;
            for(unsigned y=0;y<N;++y)for(unsigned x=0;x<N;++x){
                if(!additive){const float expected=control>=6||(control==3&&x<N/2)?0:control==4&&x<N/2?a*.4f:a;assert(std::fabs(alphaCoverage[(y*N+x)*4+2]/255.f-expected)<.012f);
                    const float all=(control==3&&x<N/2)?0:control==4&&x<N/2?a*.4f+.6f:a;
                    assert(std::fabs(alphaCoverage[(y*N+x)*4+1]/255.f-all)<.012f);
                    if(packed)assert(std::fabs(coverage[(y*N+x)*4+3]/255.f-expected)<.012f);}
                if(packed)for(unsigned k=0;k<3;++k){
                    const float glow[]={control>=5?.025f:.1f,control>=5?.015f:.8f,control>=5?.005f:.4f};
                    float expected=0;for(unsigned i=0;i<layers;++i)expected=std::min(1.f,std::round((expected*(additive?1:1-alpha)+glow[k]*(additive&&premult?1:alpha))*255)/255);
                    if(control>=6||control==1||(control==2&&alpha<=128.f/255)||(control==3&&x<N/2))expected=0;
                    if(control==4&&x<N/2)expected*=.4f;
                    assert(std::fabs(coverage[(y*N+x)*4+2-k]/255.f-expected)<.012f);
                }
            }
            ++cases;
            // Alpha coverage attenuates every correction. Additive radiance protects
            // emission but leaves atmospheric in-scattering intact. Unmasked output
            // is a negative control; fully covered portal pixels retain Scene.
            baseState();ok(d->SetRenderState(D3DRS_ZENABLE,FALSE));ok(d->SetRenderState(D3DRS_ZWRITEENABLE,FALSE));ok(d->SetDepthStencilSurface(nullptr));ok(d->SetRenderTarget(0,output));
            std::vector<IDirect3DTexture9*> owned;
            auto bind=[&](unsigned slot,Image im){auto* t=texture(d,im);owned.push_back(t);ok(d->SetTexture(slot,t));};
            Image lin{N,N,D3DFMT_A32B32G32R32F,16,std::vector<unsigned char>(N*N*16)};
            for(unsigned i=0;i<N*N;++i){float p[4]={linear(actual[i*4+2]/255.f),linear(actual[i*4+1]/255.f),linear(actual[i*4]/255.f),actual[i*4+3]/255.f};std::memcpy(lin.pixels.data()+i*16,p,16);}
            auto* linearScene=texture(d,lin);owned.push_back(linearScene);
            for(unsigned s=0;s<16;++s){for(auto k:{D3DSAMP_MINFILTER,D3DSAMP_MAGFILTER})ok(d->SetSamplerState(s,k,D3DTEXF_POINT));ok(d->SetSamplerState(s,D3DSAMP_MIPFILTER,D3DTEXF_NONE));ok(d->SetSamplerState(s,D3DSAMP_SRGBTEXTURE,FALSE));for(auto k:{D3DSAMP_ADDRESSU,D3DSAMP_ADDRESSV})ok(d->SetSamplerState(s,k,D3DTADDRESS_CLAMP));}
            for(unsigned variant=0;variant<11;++variant){
                for(unsigned s=0;s<16;++s)ok(d->SetTexture(s,nullptr));const bool hdr=variant==2||variant==3||variant==5||variant==6||variant==8||variant==10;
                float c[80][4]{};const float nearZ=.2f,farZ=1000,nd=farZ/(farZ-nearZ)*(1-nearZ/10);
                c[0][0]=c[0][1]=1.f/N;c[0][2]=nearZ;c[0][3]=farZ;c[1][0]=c[1][1]=c[1][2]=c[2][0]=1;c[25][1]=c[25][2]=c[25][3]=1;
                c[33][0]=c[33][1]=c[33][2]=c[33][3]=N;c[73][0]=1;c[73][1]=48;c[74][0]=1;c[76][0]=c[76][1]=c[76][2]=.3f;c[20][2]=c[30][2]=1;
                bind(1,solid(nd));bind(2,solid(0));bind(3,solid(.2f,.1f,.05f));bind(4,solid(.05f,.02f,0,.7f));bind(6,solid(1,1,1,1));bind(8,solid(.2f,.1f,.15f,1));bind(9,solid(.05f,.02f,0,.7f));bind(10,solid(0,0,0,.5f));bind(11,solid(0));bind(12,solid(.6f,.6f,.6f));bind(13,solid(0));bind(14,solid(0,0,1,1));bind(15,solid(10));
                if(control>=5){bind(4,solid(.4f,.35f,.3f,.8f));bind(9,solid(.4f,.35f,.3f,.8f));}
                ok(d->SetTexture(0,(variant==5||variant==8)?linearScene:scene));ok(d->SetTexture(5,scene));if(hdr&&variant!=8)ok(d->SetTexture(2,linearScene));
                if(variant==4||variant==5||variant==6)bind(9,solid(.9f,.5f,-10,1));
                if(variant==7){c[1][2]=.5f;c[2][0]=0;c[2][1]=3;c[3][1]=1;c[3][2]=1;bind(2,solid(0,0,0,.5f));bind(3,solid(0));}
                if(variant==8){bind(2,solid(0,0,0,.5f));ok(d->SetTexture(3,scene));}
                ok(d->SetPixelShaderConstantF(0,c[0],80));ok(d->SetPixelShader(composites[variant]));
                auto composite=[&](bool protected_){Capture::bind(d,protected_?mask:nullptr,capture.hasEmission());ok(d->BeginScene());ok(quad(0,false,protected_?N:0,variant*N));ok(d->EndScene());};
                composite(false);composite(true);
            }
            // Keep the native capture/state-order matrix intact. Only its
            // independent compositor outputs share one readback per case.
            ok(d->GetRenderTargetData(output,outputStage));D3DLOCKED_RECT lock{};ok(outputStage->LockRect(&lock,nullptr,D3DLOCK_READONLY));
            auto compositePixels=[&](unsigned variant,bool protected_){std::vector<float> p(N*N*4);for(unsigned y=0;y<N;++y)for(unsigned x=0;x<N*4;++x){std::uint16_t h;std::memcpy(&h,static_cast<char*>(lock.pBits)+(variant*N+y)*lock.Pitch+((protected_?N*4:0)+x)*2,2);p[y*N*4+x]=half(h);}return p;};
            for(unsigned variant=0;variant<11;++variant){
                const bool hdr=variant==2||variant==3||variant==5||variant==6||variant==8||variant==10;
                const bool world=variant<4||variant==6||variant>=9;
                // SDR world and material composites encode after doing their coverage math in linear light.
                const bool encodedLinear=!hdr&&(world||variant==4);
                const auto unmasked=compositePixels(variant,false),masked=compositePixels(variant,true);
                if(control==5)blanketReceiver[variant]=masked;
                if(control>=6){assert(masked==unmasked);assert(blanketReceiver[variant].size()==masked.size());
                    if(!additive&&variant==0&&alpha==1){const float lift=masked[0]-blanketReceiver[variant][0];assert(lift>.05f);bannerLift=std::max(bannerLift,lift);if(control==6)++bannerCounterfactuals;else ++projectedCounterfactuals;}}
                for(unsigned i=0;i<N*N;++i)for(unsigned k=0;k<3;++k){float original=actual[i*4+2-k]/255.f;
                    const float opacity=alphaCoverage[i*4+2]/255.f;
                    float cover=opacity;
                    if(packed){float remaining=std::max(original-coverage[i*4+2-k]/255.f,0.f);cover=std::clamp(((hdr?linear(original):original)-(hdr?linear(remaining):remaining))/std::max(hdr?linear(original):original,.000001f),0.f,1.f);}
                    if(hdr||encodedLinear)original=linear(original);
                    const float open=encodedLinear?linear(unmasked[i*4+k]):unmasked[i*4+k];
                    const float protectedColor=encodedLinear?linear(masked[i*4+k]):masked[i*4+k];
                    const float fogRgb[3]={control>=5?.4f:.05f,control>=5?.35f:.02f,control>=5?.3f:0.f};
                    const float expected=open*(1-cover)+original*cover+(world?fogRgb[k]*(cover-opacity):0);
                    const float error=std::fabs(protectedColor-expected);worst=std::max(worst,error);if(!(error<.003f)){std::fprintf(stderr,"variant=%s sm=%u ms=%u a=%g cover=%g actual=%g expected=%g\n",entries[variant],sm+2,ms,alpha,cover,protectedColor,expected);std::abort();}
                    if(cover==1&&std::fabs(open-original)>.05f)++negativeControls;
                }
                ++compositeCases;
            }
            ok(outputStage->UnlockRect());
            for(unsigned s=0;s<16;++s)ok(d->SetTexture(s,nullptr));for(auto* t:owned)t->Release();
            capture.colorWrite(output);assert(control>=6&&additive?!capture.active():capture.active());
            if(ms&&allowMsaa&&sm==1&&blend==0&&alpha==.25f&&layers==1&&control==0){
                const unsigned copies=capture.resolveCopies();
                baseState();ok(d->SetRenderTarget(0,target));ok(d->SetPixelShader(nativeShader));
                ok(d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE));ok(d->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA));
                ok(d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));
                const float next[]={.2f,.1f,.04f,.5f};ok(d->SetPixelShaderConstantF(0,next,1));
                ok(d->BeginScene());ok(capture.draw(d,Write::Alpha,[&]{return quad(.5f);}));ok(d->EndScene());
                auto* refreshedMask=capture.aoTexture(d,target);assert(refreshedMask&&capture.resolveCopies()==copies+1);
                IDirect3DSurface9* refreshed=nullptr;ok(refreshedMask->GetSurfaceLevel(0,&refreshed));
                assert(pixels(refreshed)[2]>alphaCoverage[2]);refreshed->Release();
            }
            capture.colorWrite(target);assert(!capture.active()&&!capture.texture(d,target));
        }
        capture.endFrame();depth->Release();aux->Release();auxResolve->Release();if(ms)target->Release();
    }
    // A diffuse layer after a water tile must not be added back as a
    // foreground glow by world lighting. Only the water pass needs its alpha.
    for(bool premult:{false,true}){
        capture.endFrame();for(unsigned s=0;s<16;++s)ok(d->SetTexture(s,nullptr));baseState();
        ok(d->SetRenderTarget(0,surface));ok(d->SetDepthStencilSurface(nullptr));ok(d->SetRenderState(D3DRS_ZENABLE,FALSE));
        ok(d->SetRenderState(D3DRS_ZWRITEENABLE,FALSE));ok(d->SetPixelShader(native[1]));ok(d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE));
        ok(d->SetRenderState(D3DRS_SRCBLEND,premult?D3DBLEND_ONE:D3DBLEND_SRCALPHA));ok(d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));
        const auto kind=premult?Write::Premultiplied:Write::Alpha;
        assert(waterLayer(kind,true,false)==kind&&waterLayer(Write::Additive,true,true)==Write::Additive);
        const float color[]={.1f,.2f,.3f,.75f};ok(d->SetPixelShaderConstantF(0,color,1));ok(d->BeginScene());
        ok(capture.draw(d,waterLayer(kind,true,true),[&]{return quad(.5f);}));
        ok(d->EndScene());auto* mask=capture.aoTexture(d,surface);assert(mask&&capture.waterDraws==1);
        IDirect3DSurface9* ms=nullptr;ok(mask->GetSurfaceLevel(0,&ms));auto decoded=pixels(ms);ms->Release();
        for(unsigned j=0;j<N*N;++j){
            assert(decoded[j*4+2]==0);
            assert(std::abs(int(decoded[j*4])-191)<=1&&std::abs(int(decoded[j*4+1])-191)<=1);
        }
    }
    std::puts("WATER_LIT_OVERLAY_PASS rgb=0,0.75,0.75 straight=1 premultiplied=1");
    // Dalaran creek. The last alpha-tested fixed world decals use FVF
    // 338. Test both texture argument orders and compare actual color to FF.
    for(unsigned twice:{0u,1u})for(unsigned mode:{0u,1u,2u}){
        capture.endFrame();baseState();
        for(unsigned s=0;s<16;++s)ok(d->SetTexture(s,nullptr));
        ok(d->SetRenderTarget(0,surface));ok(d->SetDepthStencilSurface(nullptr));
        ok(d->SetRenderState(D3DRS_ZENABLE,FALSE));ok(d->SetRenderState(D3DRS_LIGHTING,FALSE));
        ok(d->SetRenderState(D3DRS_SPECULARENABLE,FALSE));
        ok(d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE));
        ok(d->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA));ok(d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));
        ok(d->SetPixelShader(native[1]));const float opaque[]={1,1,1,1};
        ok(d->SetPixelShaderConstantF(0,opaque,1));ok(d->BeginScene());
        ok(capture.draw(d,Write::Alpha,[&]{return quad(.5f);}));
        ok(d->EndScene());ok(d->SetPixelShader(nullptr));
        auto* tx=texture(d,solid(.7f,.4f,.3f,.6f));ok(d->SetTexture(0,tx));tx->Release();
        ok(d->SetRenderState(D3DRS_ALPHATESTENABLE,TRUE));ok(d->SetRenderState(D3DRS_ALPHAFUNC,D3DCMP_GREATEREQUAL));
        ok(d->SetRenderState(D3DRS_ALPHAREF,1));ok(d->SetRenderState(D3DRS_ZWRITEENABLE,TRUE));
        ok(d->SetTextureStageState(0,D3DTSS_COLOROP,twice?D3DTOP_MODULATE2X:D3DTOP_MODULATE));
        ok(d->SetTextureStageState(0,D3DTSS_COLORARG1,twice?D3DTA_TEXTURE:D3DTA_DIFFUSE));
        ok(d->SetTextureStageState(0,D3DTSS_COLORARG2,twice?D3DTA_DIFFUSE:D3DTA_TEXTURE));
        ok(d->SetTextureStageState(0,D3DTSS_ALPHAOP,mode==1?D3DTOP_SELECTARG1:mode==2?D3DTOP_SELECTARG2:D3DTOP_MODULATE));
        ok(d->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE));ok(d->SetTextureStageState(0,D3DTSS_ALPHAARG2,D3DTA_DIFFUSE));
        ok(d->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE));
        ok(d->SetFVF(D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_DIFFUSE|D3DFVF_TEX1));
        struct Decal {float x,y,z,nx,ny,nz;DWORD color;float u,v;};
        Decal vertices[4]{};
        for(int k=0;k<4;++k)vertices[k]={k&1?1.1f:-1.1f,k&2?-1.1f:1.1f,.5f,0,0,1,0x80607080,.5f,.5f};
        auto draw=[&]{return d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,vertices,sizeof(Decal));};
        auto render=[&](bool track){
            ok(d->Clear(0,nullptr,D3DCLEAR_TARGET,0,1,0));ok(d->BeginScene());
            ok(track?capture.draw(d,Write::Clear,draw):draw());ok(d->EndScene());return pixels(surface);
        };
        auto expected=render(false);auto actual=render(true);
        assert(expected[0]>0&&capture.active()&&capture.fixedClears()==1&&capture.rejectedErases()==0);
        for(unsigned j=0;j<expected.size();++j)assert(std::abs(int(expected[j])-int(actual[j]))<=1);
        auto* mask=capture.aoTexture(d,surface);assert(mask);
        IDirect3DSurface9* ms=nullptr;ok(mask->GetSurfaceLevel(0,&ms));auto decoded=pixels(ms);ms->Release();
        const int residual=mode==1?102:mode==2?127:178;
        for(unsigned j=0;j<N*N;++j)assert(std::abs(int(decoded[4*j+2])-residual)<=1);
    }
    std::puts("CREEK_FIXED_PASS cases=6 nativeColorTolerance=1 coverageTolerance=1");
    unsigned mixed=0;
    unsigned aoCases=0;
    auto* blur=shader(std::string(argv[1])+"/AOBlurNoWater.bin");
    for(bool premult:{false,true})for(float alpha:{0.f,.25f,.75f,1.f})for(bool overlay:{false,true}){
        capture.endFrame();for(unsigned s=0;s<16;++s)ok(d->SetTexture(s,nullptr));baseState();
        ok(d->SetRenderTarget(0,surface));ok(d->SetDepthStencilSurface(nullptr));ok(d->SetRenderState(D3DRS_ZENABLE,FALSE));
        ok(d->SetRenderState(D3DRS_ZWRITEENABLE,FALSE));ok(d->SetPixelShader(native[1]));ok(d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE));
        ok(d->SetRenderState(D3DRS_SRCBLEND,premult?D3DBLEND_ONE:D3DBLEND_SRCALPHA));ok(d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));
        const float color[]={.1f,.2f,.3f,alpha};ok(d->SetPixelShaderConstantF(0,color,1));ok(d->BeginScene());
        ok(capture.draw(d,premult?Write::LitPremultiplied:Write::LitAlpha,[&]{return quad(.5f);}));
        if(overlay){const float unlit[]={.2f,.1f,.3f,.5f};ok(d->SetPixelShaderConstantF(0,unlit,1));
            ok(d->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA));ok(capture.draw(d,Write::Alpha,[&]{return quad(.5f);}));}
        ok(d->EndScene());auto* mask=capture.aoTexture(d,surface);assert(mask);
        auto* raw=texture(d,solid(.1f,.2f,.3f,.2f));auto* depth=texture(d,solid(1));
        baseState();ok(d->SetRenderTarget(0,output));ok(d->SetRenderState(D3DRS_ZENABLE,FALSE));
        D3DVIEWPORT9 vp={0,0,N,N,0,1};ok(d->SetViewport(&vp));ok(d->SetTexture(0,raw));ok(d->SetTexture(1,depth));ok(d->SetTexture(2,raw));
        for(unsigned s:{0u,1u,2u}){for(auto state:{D3DSAMP_MINFILTER,D3DSAMP_MAGFILTER})ok(d->SetSamplerState(s,state,D3DTEXF_POINT));ok(d->SetSamplerState(s,D3DSAMP_SRGBTEXTURE,FALSE));}
        const float image[]={1.f/N,1.f/N,.1f,100};ok(d->SetPixelShaderConstantF(0,image,1));
        Capture::bind(d,mask);ok(d->SetPixelShader(blur));ok(d->BeginScene());ok(quad(.5f));ok(d->EndScene());
        ok(d->GetRenderTargetData(output,outputStage));D3DLOCKED_RECT lock{};ok(outputStage->LockRect(&lock,nullptr,D3DLOCK_READONLY));
        for(unsigned y=0;y<N;++y)for(unsigned x=0;x<N;++x){unsigned short value;std::memcpy(&value,static_cast<char*>(lock.pBits)+y*lock.Pitch+x*8+6,2);
            const float expected=.2f+.8f*alpha;assert(std::fabs(half(value)-expected)<.012f);}
        ok(outputStage->UnlockRect());for(unsigned s=0;s<16;++s)ok(d->SetTexture(s,nullptr));raw->Release();depth->Release();++aoCases;
    }
    blur->Release();assert(aoCases==16);
    std::printf("AO_ALPHA_ORDER_PASS cases=%u straight/premultiplied lit alpha below AO; unlit coverage applied once\n",aoCases);
    struct PixelCalls:ForwardIDirect3DDevice9{
        using ForwardIDirect3DDevice9::ForwardIDirect3DDevice9;
        unsigned sets=0,primaryReads=0,auxiliaryMaskSets=0;
        bool failNext=false;
        HRESULT STDMETHODCALLTYPE SetPixelShader(IDirect3DPixelShader9* shader)override{
            ++sets;
            if(failNext){failNext=false;return E_FAIL;}
            return real->SetPixelShader(shader);
        }
        HRESULT STDMETHODCALLTYPE GetRenderTarget(DWORD slot,IDirect3DSurface9** surface)override{
            primaryReads+=slot==0;
            return real->GetRenderTarget(slot,surface);
        }
        HRESULT STDMETHODCALLTYPE SetRenderState(D3DRENDERSTATETYPE state,DWORD value)override{
            auxiliaryMaskSets+=state==D3DRS_COLORWRITEENABLE1||state==D3DRS_COLORWRITEENABLE2||state==D3DRS_COLORWRITEENABLE3;
            return real->SetRenderState(state,value);
        }
    } calls(d);
    for(unsigned sm=0;sm<2;++sm)for(bool alphaFirst:{false,true})for(bool batch:{false,true})for(unsigned modulate=0;modulate<4;++modulate){
        capture.endFrame();std::vector<unsigned char> reference;float expected[3]={};
        for(bool tracked:{false,true}){
            for(unsigned s=0;s<16;++s)ok(d->SetTexture(s,nullptr));baseState();ok(d->SetRenderTarget(0,surface));for(unsigned s=1;s<4;++s)ok(d->SetRenderTarget(s,nullptr));ok(d->SetDepthStencilSurface(nullptr));
            ok(d->SetRenderState(D3DRS_ZENABLE,FALSE));ok(d->SetRenderState(D3DRS_ZWRITEENABLE,FALSE));ok(d->SetPixelShader(native[sm]));ok(d->Clear(0,nullptr,D3DCLEAR_TARGET,0x202020,1,0));
            ok(d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE));ok(d->SetRenderState(D3DRS_BLENDOP,D3DBLENDOP_ADD));ok(d->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA));ok(d->BeginScene());
            for(unsigned layer=0;layer<2;++layer){const bool alpha=(layer==0)==alphaFirst;const float rgba[]={alpha?.2f:.3f,alpha?.1f:.15f,alpha?.05f:.04f,alpha?.4f:.5f};ok(d->SetPixelShaderConstantF(0,rgba,1));ok(d->SetRenderState(D3DRS_DESTBLEND,alpha?D3DBLEND_INVSRCALPHA:D3DBLEND_ONE));
                auto draw=[&]{return quad(.5f);};const unsigned before=calls.sets,reads=calls.primaryReads,masks=calls.auxiliaryMaskSets;
                ok(tracked?capture.draw(&calls,alpha?Write::Alpha:Write::Additive,draw,batch):draw());
                assert(calls.sets-before==(tracked?2u:0u));
                assert(calls.primaryReads-reads==unsigned(tracked)&&calls.auxiliaryMaskSets==masks);}
            if(modulate){const float tint[]={.25f,.5f,.75f,.6f};ok(d->SetPixelShaderConstantF(0,tint,1));
                ok(d->SetRenderState(D3DRS_SRCBLEND,modulate==2?D3DBLEND_ZERO:D3DBLEND_DESTCOLOR));ok(d->SetRenderState(D3DRS_DESTBLEND,modulate==1?D3DBLEND_ZERO:D3DBLEND_SRCCOLOR));
                auto draw=[&]{return quad(.5f);};ok(tracked?capture.draw(&calls,Write::Modulate,draw,batch):draw());}
            capture.endBatch();ok(d->EndScene());const auto actual=pixels(surface);if(tracked)assert(actual==reference);else reference=actual;
        }
        assert(capture.pairedDraws==1);
        auto* mask=capture.texture(d,surface);assert(mask&&capture.hasEmission());IDirect3DSurface9* ms=nullptr;ok(mask->GetSurfaceLevel(0,&ms));const auto value=pixels(ms);ms->Release();
        const float glow[]={.3f,.15f,.04f},tint[]={.25f,.5f,.75f},alphaColor[]={.2f,.1f,.05f};
        for(unsigned k=0;k<3;++k){
            if(alphaFirst)expected[k]=std::round((std::round(alphaColor[k]*.4f*255)/255+glow[k]*.5f)*255)/255;
            else expected[k]=std::round((std::round(glow[k]*.5f*255)/255*.6f+alphaColor[k]*.4f)*255)/255;
            if(modulate)expected[k]=std::min(1.f,std::round(expected[k]*tint[k]*(modulate==3?2:1)*255)/255);}
        for(unsigned pixel=0;pixel<N*N;++pixel){if(std::fabs(value[pixel*4+3]/255.f-.4f)>=.012f)std::fprintf(stderr,"mixed alpha sm=%u alphaFirst=%u batch=%u modulate=%u pixel=%u got=%u\n",sm+2,unsigned(alphaFirst),unsigned(batch),modulate,pixel,unsigned(value[pixel*4+3]));assert(std::fabs(value[pixel*4+3]/255.f-.4f)<.012f);for(unsigned k=0;k<3;++k)assert(std::fabs(value[pixel*4+2-k]/255.f-expected[k])<.012f);}
        // Removing an original program invalidates variants chained through its
        // coverage shader before their COM addresses can be reused.
        capture.forget(native[sm]);++mixed;
    }
    for(Write write:{Write::Alpha,Write::Additive}){
        capture.endFrame();baseState();ok(d->SetRenderTarget(0,surface));ok(d->SetPixelShader(native[1]));
        ok(d->SetRenderState(D3DRS_COLORWRITEENABLE1,D3DCOLORWRITEENABLE_RED));ok(d->BeginScene());
        const unsigned masks=calls.auxiliaryMaskSets;
        ok(capture.draw(&calls,write,[&]{
            DWORD color=0;ok(d->GetRenderState(D3DRS_COLORWRITEENABLE1,&color));
            // All three coverage channels must track occlusion, including water foreground.
            assert(color==7u);return quad(.5f);
        }));
        DWORD restored=0;ok(d->GetRenderState(D3DRS_COLORWRITEENABLE1,&restored));assert(restored==D3DCOLORWRITEENABLE_RED);
        assert(calls.auxiliaryMaskSets-masks==2&&capture.writeMaskOverrides()==1);
        ok(d->EndScene());ok(d->SetRenderState(D3DRS_COLORWRITEENABLE1,15));
    }
    for(bool batch:{false,true}){
        capture.endFrame();baseState();ok(d->SetRenderTarget(0,surface));ok(d->SetPixelShader(native[1]));
        ok(d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE));ok(d->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA));
        ok(d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_ONE));ok(d->BeginScene());
        ok(capture.draw(&calls,Write::Additive,[&]{return quad(.5f);},batch));
        ok(d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));calls.failNext=true;
        unsigned submits=0;
        ok(capture.draw(&calls,Write::Alpha,[&]{
            ++submits;
            IDirect3DPixelShader9* bound=nullptr;ok(d->GetPixelShader(&bound));assert(bound==native[1]);bound->Release();
            for(unsigned slot:{1u,2u}){IDirect3DSurface9* extra=nullptr;assert(d->GetRenderTarget(slot,&extra)==D3DERR_NOTFOUND);}
            return quad(.5f);
        },batch));
        ok(d->EndScene());assert(submits==1&&!capture.active()&&!calls.failNext);
    }
    assert(negativeControls>0&&bannerCounterfactuals>0&&projectedCounterfactuals>0);std::printf("EFFECT_COVERAGE_PASS native=%u composites=%u mixedOrder=%u negativeControls=%u maxError=%g mrtMsaa=%u bannerCounterfactuals=%u projectedCounterfactuals=%u bannerLift=%g sm2 sm3 msaa0 msaa2 alpha premultiplied additive depth alphaTest opaqueOverwrite modulate modulate2x litAlphaErasesProportionally litBannerReceivesFog oldBlanketAlphaDarkControl projectedShadowBelowFog blackZeroEmission nativePixelsExact oneDrawPerInput batchedReplay opaqueOnlyNoDeviceCalls\n",cases,compositeCases,mixed,negativeControls,worst,unsigned(allowMsaa),bannerCounterfactuals,projectedCounterfactuals,bannerLift);
    if(argc==5&&allowMsaa){
        DeviceMirror mirror;ExtensionDevice ext(d,&mirror);MirrorGuard gate(mirror.gate);
        std::vector<unsigned char> expected,expectedScene;
        for(bool retain:{false,true}){
            Capture tracked;
            if(retain)tracked.setTargetRelease([](IDirect3DDevice9* device,unsigned slot,IDirect3DSurface9* image){
                static_cast<ExtensionDevice*>(device)->releaseCoverageTarget(slot,image);
            });
            baseState();mirror.invalidate();ok(ext.SetDepthStencilSurface(nullptr));ok(ext.SetRenderTarget(0,surface));
            ok(ext.Clear(0,nullptr,D3DCLEAR_TARGET,0,1,0));ok(ext.SetRenderState(D3DRS_ZENABLE,FALSE));
            ok(ext.SetRenderState(D3DRS_ZWRITEENABLE,FALSE));ok(ext.SetPixelShader(native[1]));ok(ext.BeginScene());
            const Vertex q[]={{-.5f,-.5f,.5f,1,0,0},{N-.5f,-.5f,.5f,1,1,0},{-.5f,N-.5f,.5f,1,0,1},{N-.5f,N-.5f,.5f,1,1,1}};
            auto draw=[&]{return ext.DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,q,sizeof(Vertex));};
            const float light[]={.05f,.1f,.025f,.2f};ok(ext.SetPixelShaderConstantF(0,light,1));
            ok(ext.SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE));ok(ext.SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA));
            ok(ext.SetRenderState(D3DRS_DESTBLEND,D3DBLEND_ONE));ok(tracked.draw(&ext,Write::Additive,draw));
            ok(ext.SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));
            for(unsigned i=0;i<8;++i)ok(tracked.draw(&ext,Write::Alpha,draw));
            ok(ext.EndScene());assert(!mirror.deferredTargetMask);
            auto* packed=tracked.texture(&ext,surface);assert(packed&&tracked.hasEmission());
            IDirect3DSurface9* packedSurface=nullptr;ok(packed->GetSurfaceLevel(0,&packedSurface));
            auto mask=pixels(packedSurface),sceneImage=pixels(surface);packedSurface->Release();
            if(retain){assert(mask==expected&&sceneImage==expectedScene&&mirror.coverageTargetReuses>=12);
                std::printf("EFFECT_COVERAGE_ATTACHMENT_PASS reuse=%u pixels=bitexact\n",mirror.coverageTargetReuses);}
            else{expected=std::move(mask);expectedScene=std::move(sceneImage);assert(!mirror.coverageTargetReuses);}
        }
    }
    capture.reset();coverageBenchmark(d,native[1]);for(auto* p:native)p->Release();for(auto* p:nativeMrt)p->Release();for(auto* p:composites)p->Release();surface->Release();stage->Release();output->Release();outputStage->Release();scene->Release();d->Release();api->Release();FreeLibrary(module);DestroyWindow(window);
}
