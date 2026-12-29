#undef NDEBUG
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wreturn-type"
#define main northlight_hdr_frame_unused
#include "composite_distance_gpu.cpp"
#undef main
#pragma clang diagnostic pop
#include <array>
#include "hdr_frame.h"
#include "hdr_color.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmicrosoft-exception-spec"
#include "forwarders.h"
#pragma clang diagnostic pop
#include "world_compiled_shaders.h"

static constexpr unsigned W=64,H=64;
static void fill(IDirect3DDevice9* device,IDirect3DSurface9* target,IDirect3DPixelShader9* shader,const float (&color)[4]){
    ok(NorthlightHdr::quadState(device,target,W,H));ok(device->SetPixelShader(shader));ok(device->SetPixelShaderConstantF(0,color,1));
    ok(device->BeginScene());ok(NorthlightHdr::drawQuad(device,W,H));ok(device->EndScene());
}
static void sample(IDirect3DDevice9* device,IDirect3DSurface9* target,IDirect3DSurface9* staging,float (&color)[4],unsigned x=0,unsigned y=0){
    ok(device->GetRenderTargetData(target,staging));D3DLOCKED_RECT lock{};ok(staging->LockRect(&lock,nullptr,D3DLOCK_READONLY));
    std::uint16_t values[4];std::memcpy(values,static_cast<char*>(lock.pBits)+y*lock.Pitch+x*8,8);ok(staging->UnlockRect());
    for(unsigned i=0;i<4;++i)color[i]=half(values[i]);
}
static IDirect3DTexture9* legacy(IDirect3DDevice9* device,bool spot,float peak=1.f){
    Image image{W,H,D3DFMT_A32B32G32R32F,16,std::vector<unsigned char>(W*H*16)};
    for(unsigned y=0;y<H;++y)for(unsigned x=0;x<W;++x){
        const float value=spot?(x==W/2&&y==H/2?peak:.1f):1.f;
        const float pixel[]={value,value,value,1};std::memcpy(image.pixels.data()+(y*W+x)*16,pixel,16);
    }
    return texture(device,image);
}
static IDirect3DTexture9* solid(IDirect3DDevice9* device,float r,float g,float b,float a){
    Image image{1,1,D3DFMT_A32B32G32R32F,16,std::vector<unsigned char>(16)};float rgba[]={r,g,b,a};std::memcpy(image.pixels.data(),rgba,16);return texture(device,image);
}
static unsigned hdr10Oracle(IDirect3DDevice9* device){
    const float input[][4]={{0,0,0,1},{1,1,1,1},{12.5f,12.5f,12.5f,1},{1,0,0,1},{0,1,0,1},{0,0,1,1},{-1,.5f,2,1}};
    const int expected[][3]={{0,0,0},{497,497,497},{769,769,769},{451,261,168},{390,489,279},{228,148,486},{0,411,559}};
    constexpr unsigned vectors=sizeof input/sizeof input[0],width=4096;
    Image image{width,1,D3DFMT_A32B32G32R32F,16,std::vector<unsigned char>(width*16)};
    std::memcpy(image.pixels.data(),input,sizeof input);
    for(unsigned i=vectors;i<width;++i){
        const float neutral=i<512?12.5f:(i-512)*125.f/(width-513);
        const float pixel[]={neutral,neutral,neutral,1};
        std::memcpy(image.pixels.data()+i*16,pixel,16);
    }
    auto* linear=texture(device,image);
    IDirect3DPixelShader9* encoder=nullptr;
    IDirect3DSurface9 *pq=nullptr,*readback=nullptr;
    ok(device->CreatePixelShader(reinterpret_cast<const DWORD*>(kHdr10Output),&encoder));
    ok(device->CreateRenderTarget(width,1,D3DFMT_A2B10G10R10,D3DMULTISAMPLE_NONE,0,FALSE,&pq,nullptr));
    ok(device->CreateOffscreenPlainSurface(width,1,D3DFMT_A2B10G10R10,D3DPOOL_SYSTEMMEM,&readback,nullptr));
    {
        SavedState saved(device);
        assert(saved.ok);
        ok(device->BeginScene());
        ok(NorthlightHdr::quadState(device,pq,width,1));
        ok(device->SetTexture(0,linear));
        ok(device->SetPixelShader(encoder));
        ok(NorthlightHdr::drawQuad(device,width,1));
        ok(device->EndScene());
    }
    ok(device->GetRenderTargetData(pq,readback));
    D3DLOCKED_RECT pixels{};
    ok(readback->LockRect(&pixels,nullptr,D3DLOCK_READONLY));
    for(unsigned i=0;i<width;++i){
        const auto pixel=static_cast<const DWORD*>(pixels.pBits)[i];
        if(i<vectors){
            for(unsigned c=0;c<3;++c)assert(std::abs(int((pixel>>(10*c))&1023)-expected[i][c])<=1);
        }else{
            assert((pixel&1023)==((pixel>>10)&1023)&&(pixel&1023)==((pixel>>20)&1023));
            if(i<512)assert(std::abs(int(pixel&1023)-769)<=1);
            if(i==512)assert((pixel&1023)==0);
        }
        assert(pixel>>30==3);
    }
    ok(readback->UnlockRect());
    readback->Release();
    pq->Release();
    encoder->Release();
    linear->Release();
    std::printf("HDR10_OUTPUT_ORACLE cases=%u format=A2B10G10R10 encoding=Rec.2020-PQ\n",width);
    return width;
}
static unsigned gradientOracle(IDirect3DDevice9* d,IDirect3DSurface9* target,IDirect3DSurface9* staging,float glow,bool wide=false){
    Image image{W,H,D3DFMT_A32B32G32R32F,16,std::vector<unsigned char>(W*H*16)};
    for(unsigned y=0;y<H;++y)for(unsigned x=0;x<W;++x){
        const float v=!wide&&x<8?0:!wide&&x>=56?1.5f:(84+x/8)/255.f;
        const float rgba[]={v,v,v,(y&1)?.25f:.75f};
        std::memcpy(image.pixels.data()+(y*W+x)*16,rgba,16);
    }
    auto* ramp=texture(d,image);
    NorthlightHdr::Settings settings;settings.autoExposure=false;settings.bloom=glow;settings.wideBloom=wide;
    settings.legacyExpansion=0;settings.paperWhite=80;
    NorthlightHdr::Frame frame;
    ok(d->BeginScene());ok(frame.prepareLegacy(d,ramp,nullptr,nullptr,W,H,0,1,settings));ok(d->EndScene());
    ramp->Release();
    std::array<float,W*H> before{},after{};
    double squared[2]={};unsigned changed=0;
    for(unsigned mode=0;mode<3;++mode){
        settings.deband=mode!=0;
        ok(d->BeginScene());ok(frame.finish(d,nullptr,target,settings,0,true,true));ok(d->EndScene());
        ok(d->GetRenderTargetData(target,staging));D3DLOCKED_RECT lock{};
        ok(staging->LockRect(&lock,nullptr,D3DLOCK_READONLY));
        for(unsigned y=0;y<H;++y)for(unsigned x=0;x<W;++x){
            auto* p=reinterpret_cast<const std::uint16_t*>(static_cast<const char*>(lock.pBits)+y*lock.Pitch)+4*x;
            float v=half(p[0]);unsigned i=y*W+x;
            assert(p[0]==p[1]&&p[0]==p[2]&&half(p[3])==((y&1)?.25f:.75f));
            if(!mode)before[i]=v;
            else if(mode==1)after[i]=v;
            else assert(after[i]==v);
            if(!wide&&(x<8||x>=56)){assert(v==before[i]&&(x<8?v==0:v>1));continue;}
            if(mode==1&&before[i]!=v)++changed;
            if(x>=16&&x<48&&mode<2){
                double code=84+(x+.5)/8-.5;
                const double error=std::pow((code/255+.055)/1.055,2.4)-v;
                squared[mode]+=error*error;
            }
        }
        ok(staging->UnlockRect());
    }
    std::printf("HDR_GRADIENT_ORACLE changed=%u squaredErrorRatio=%.4f stable=1 alpha=1 bloom=%.0f wide=%d\n",changed,squared[1]/squared[0],glow,int(wide));
    assert(changed>W*H/6 && squared[1]<squared[0]*.85);
    return 3;
}
static unsigned decodeOracle(IDirect3DDevice9* d){
    constexpr unsigned w=256,h=4;
    float maximumError=0,transferError=0,alphaError=0;unsigned cases=0;
    for(auto format:{D3DFMT_A8R8G8B8,D3DFMT_X8R8G8B8}){
        Image encoded{w,h,format,4,std::vector<unsigned char>(w*h*4)};
        Image floats{w,h,D3DFMT_A32B32G32R32F,16,std::vector<unsigned char>(w*h*16)};
        for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x){
            const unsigned a=format==D3DFMT_X8R8G8B8?255:(x+73*y)%256,r=x,g=255-x,b=(x*37+y*13)%256;
            const DWORD pixel=D3DCOLOR_ARGB(a,r,g,b);const float rgba[]={r/255.f,g/255.f,b/255.f,a/255.f};
            std::memcpy(encoded.pixels.data()+(y*w+x)*4,&pixel,4);std::memcpy(floats.pixels.data()+(y*w+x)*16,rgba,16);
        }
        auto* input=texture(d,encoded);auto* reference=texture(d,floats);
        IDirect3DSurface9* staging=nullptr;ok(d->CreateOffscreenPlainSurface(w,h,D3DFMT_A16B16G16R16F,D3DPOOL_SYSTEMMEM,&staging,nullptr));
        NorthlightHdr::Frame frame;NorthlightHdr::Settings settings;
        for(float expansion:{0.f,1.f,2.f}){
            settings.legacyExpansion=expansion;std::vector<std::uint16_t> expected(w*h*4);
            for(bool candidate:{false,true}){
                ok(d->SetSamplerState(0,D3DSAMP_SRGBTEXTURE,TRUE));
                ok(d->BeginScene());ok(frame.prepareLegacy(d,candidate?input:reference,nullptr,nullptr,w,h,0,1,settings));ok(d->EndScene());
                DWORD restored=0;ok(d->GetSamplerState(0,D3DSAMP_SRGBTEXTURE,&restored));assert(restored==TRUE);
                ok(d->GetRenderTargetData(frame.surface(),staging));D3DLOCKED_RECT lock{};ok(staging->LockRect(&lock,nullptr,D3DLOCK_READONLY));
                for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w*4;++x){
                    const unsigned i=y*w*4+x;const auto bits=reinterpret_cast<const std::uint16_t*>(static_cast<const char*>(lock.pBits)+y*lock.Pitch)[x];
                    if(!candidate)expected[i]=bits;else{
                        const float actual=half(bits),baseline=half(expected[i]),error=std::fabs(actual-baseline);
                        assert(std::isfinite(actual));maximumError=std::max(maximumError,error);
                        float value;std::memcpy(&value,floats.pixels.data()+i*4,4);
                        if(x%4==3){assert(bits==expected[i]);alphaError=std::max(alphaError,std::fabs(actual-value));assert(std::fabs(actual-value)<.0005f);}
                        else assert(error<std::max(.001f,std::fabs(baseline)*.002f));
                        if(!expansion&&x%4!=3){
                            const double linear=value<=.04045?value/12.92:std::pow((value+.055)/1.055,2.4);
                            transferError=std::max(transferError,float(std::fabs(actual-linear)));
                            if(std::fabs(actual-linear)>=.001)std::fprintf(stderr,"decode format=%u x=%u y=%u input=%g actual=%g baseline=%g expected=%g\n",unsigned(format),x,y,value,actual,baseline,linear);
                            assert(std::fabs(actual-linear)<.001);
                        }
                    }
                }
                ok(staging->UnlockRect());
            }
            ++cases;
        }
        ok(d->SetTexture(0,nullptr));input->Release();reference->Release();staging->Release();
    }
    ok(d->SetSamplerState(0,D3DSAMP_SRGBTEXTURE,FALSE));
    std::printf("HDR_DECODE_ORACLE cases=%u codes=256 formats=ARGB8/XRGB8 expansion=0/1/2 alpha=exact floatInputControl=true referenceError=%g independentTransferError=%g alphaRoundingError=%g\n",cases,maximumError,transferError,alphaError);return cases;
}
static unsigned batchStateOracle(IDirect3DDevice9* raw,IDirect3DSurface9* source,IDirect3DSurface9* destination,IDirect3DTexture9* encoded){
    struct Meter:ForwardIDirect3DDevice9{
        unsigned states=0,samplers=0,targets=0,failAt=0;
        explicit Meter(IDirect3DDevice9* d):ForwardIDirect3DDevice9(d){}
        HRESULT STDMETHODCALLTYPE SetRenderState(D3DRENDERSTATETYPE s,DWORD v)override{++states;return real->SetRenderState(s,v);}
        HRESULT STDMETHODCALLTYPE SetSamplerState(DWORD n,D3DSAMPLERSTATETYPE s,DWORD v)override{++samplers;return real->SetSamplerState(n,s,v);}
        HRESULT STDMETHODCALLTYPE SetRenderTarget(DWORD n,IDirect3DSurface9* p)override{
            if(n==0&&++targets==failAt)return E_FAIL;return real->SetRenderTarget(n,p);
        }
    } d(raw);
    NorthlightHdr::Frame frame;NorthlightStateBlockPool pool(&d);NorthlightHdr::Settings settings;
    ok(d.BeginScene());ok(frame.prepareLegacy(&d,encoded,nullptr,nullptr,W,H,0,1,settings,&pool));ok(d.EndScene());
    unsigned cases=0;
    for(bool automatic:{false,true})for(bool bloom:{false,true})for(bool valid:{false,true}){
        settings.autoExposure=automatic;settings.bloom=bloom?1:0;
        // Start each public entry with hostile game state. Reuse is legal only
        // inside that entry, never across SavedState or a previous frame.
        ok(raw->SetRenderState(D3DRS_SCISSORTESTENABLE,TRUE));RECT clip={3,5,9,11};ok(raw->SetScissorRect(&clip));
        ok(raw->SetSamplerState(0,D3DSAMP_SRGBTEXTURE,TRUE));
        const unsigned passes=1+(automatic&&valid?4:0)+(bloom?2:0);
        for(unsigned failure=0;failure<=passes;++failure){
            d.states=d.samplers=d.targets=0;d.failAt=failure;
            std::vector<std::string> marks;
            const auto mark=+[](void* context,const char* label){static_cast<std::vector<std::string>*>(context)->emplace_back(label);};
            ok(d.BeginScene());const HRESULT hr=frame.finish(&d,source,destination,settings,1.f/60,valid,true,.18f,&pool,nullptr,nullptr,nullptr,nullptr,nullptr,mark,&marks);ok(d.EndScene());
            assert(failure?FAILED(hr):SUCCEEDED(hr));
            assert(!marks.empty()&&marks.front()=="HDRResolve");
            assert(failure?marks.size()<4:marks.size()==4&&marks.back()=="HDROutput");
            if(!failure){assert(d.states==15&&d.samplers==20+(automatic&&valid?4:0)+(bloom?4:0));assert(d.targets==passes+1);}
            DWORD restored=0;ok(raw->GetRenderState(D3DRS_SCISSORTESTENABLE,&restored));assert(restored==TRUE);
            ok(raw->GetSamplerState(0,D3DSAMP_SRGBTEXTURE,&restored));assert(restored==TRUE);
            RECT actual{};ok(raw->GetScissorRect(&actual));assert(!std::memcmp(&actual,&clip,sizeof clip));
            ++cases;
        }
    }
    ok(raw->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE));ok(raw->SetSamplerState(0,D3DSAMP_SRGBTEXTURE,FALSE));
    std::printf("HDR_BATCH_STATE_ORACLE cases=%u setupPerEntry=1 targetFailureRecovery=true\n",cases);return cases;
}
static unsigned profileOracle(IDirect3DDevice9* d,IDirect3DSurface9* source,IDirect3DSurface9* destination,IDirect3DTexture9* encoded){
    struct Marks {
        IDirect3DQuery9* stamps[4]={};unsigned count=0;
        static void mark(void* context,const char* label){
            auto& self=*static_cast<Marks*>(context);
            const char* expected[]={"HDRResolve","HDRExposure","HDRBloom","HDROutput"};
            assert(self.count<4&&!std::strcmp(label,expected[self.count]));
            ok(self.stamps[self.count++]->Issue(D3DISSUE_END));
        }
        ~Marks(){for(auto* stamp:stamps)if(stamp)stamp->Release();}
    } marks;
    for(auto& stamp:marks.stamps)ok(d->CreateQuery(D3DQUERYTYPE_TIMESTAMP,&stamp));
    IDirect3DSurface9* staging=nullptr;ok(d->CreateOffscreenPlainSurface(W,H,D3DFMT_A16B16G16R16F,D3DPOOL_SYSTEMMEM,&staging,nullptr));
    auto pixels=[&](){
        ok(d->GetRenderTargetData(destination,staging));D3DLOCKED_RECT lock{};ok(staging->LockRect(&lock,nullptr,D3DLOCK_READONLY));
        std::vector<unsigned char> result(W*H*8);
        for(unsigned y=0;y<H;++y)std::memcpy(result.data()+y*W*8,static_cast<const char*>(lock.pBits)+y*lock.Pitch,W*8);
        ok(staging->UnlockRect());return result;
    };
    NorthlightHdr::Frame frame;NorthlightHdr::Settings settings;unsigned cases=0;
    for(bool automatic:{false,true})for(bool valid:{false,true})for(bool wide:{false,true})for(bool bloom:{false,true}){
        settings.autoExposure=automatic;settings.wideBloom=wide;settings.bloom=bloom?1:0;
        ok(d->BeginScene());ok(frame.prepareLegacy(d,encoded,nullptr,nullptr,W,H,0,1,settings));ok(d->EndScene());
        ok(d->BeginScene());ok(frame.finish(d,source,destination,settings,0,valid,true));ok(d->EndScene());const auto expected=pixels();
        marks.count=0;
        ok(d->BeginScene());ok(frame.finish(d,source,destination,settings,0,valid,true,.18f,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,Marks::mark,&marks));ok(d->EndScene());
        assert(marks.count==4&&pixels()==expected);++cases;
    }
    staging->Release();std::printf("HDR_PROFILE_ORACLE cases=%u stages=4 image=byte-exact realTimestamps=true\n",cases);return cases;
}
static unsigned filterOracle(IDirect3DDevice9* d){
    unsigned cases=0;float reduceError=0,bloomError=0;
    for(unsigned mode=0;mode<3;++mode)for(unsigned size=0;size<3;++size)for(unsigned pattern=0;pattern<7;++pattern){
        const bool reduction=mode==1,horizontal=mode==2;
        if(reduction&&size==2)continue;
        const unsigned w=reduction?(size?8:64):(size==0?1:size==1?17:32),h=reduction?w:(size==0?1:size==1?13:32);
        const unsigned ow=reduction?w/8:w,oh=reduction?h/8:h;
        Image input{w,h,D3DFMT_A32B32G32R32F,16,std::vector<unsigned char>(w*h*16)};
        for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x){
            const float v=pattern==0?.18f:pattern==1?float((x+y)&1)*32:pattern==2?(x==w/2&&y==h/2?64.f:0):pattern==3?float((x*17+y*31)%101)*.07f:pattern==4?float(y)/h:pattern==5?float(int(x)-int(y))*.125f:1+float(int(x%7)-3)*.00001f;
            const float pixel[]={v,v*.3f,v*.07f,1};std::memcpy(input.pixels.data()+(y*w+x)*16,pixel,16);
        }
        auto* source=texture(d,input);IDirect3DSurface9 *target=nullptr,*readback=nullptr;
        ok(d->CreateRenderTarget(ow,oh,D3DFMT_A32B32G32R32F,D3DMULTISAMPLE_NONE,0,FALSE,&target,nullptr));
        ok(d->CreateOffscreenPlainSurface(ow,oh,D3DFMT_A32B32G32R32F,D3DPOOL_SYSTEMMEM,&readback,nullptr));
        std::vector<float> reference(ow*oh*4);
        for(bool candidate:{false,true}){
            IDirect3DPixelShader9* shader=nullptr;
            const auto* code=reduction?(candidate?kHdrReduceLinear:kHdrReduce):(candidate?(horizontal?kHdrBloomHorizontal:kHdrBloomVertical):kHdrBloom);
            ok(d->CreatePixelShader(reinterpret_cast<const DWORD*>(code),&shader));ok(d->BeginScene());ok(NorthlightHdr::quadState(d,target,ow,oh));
            const float parameters[]={reduction||horizontal?1.f/w:0,horizontal?0:1.f/h,horizontal?0.f:1.f,0};ok(d->SetPixelShaderConstantF(2,parameters,1));
            ok(d->SetPixelShader(shader));ok(d->SetTexture(0,source));
            if(candidate&&!horizontal){ok(d->SetSamplerState(0,D3DSAMP_MINFILTER,D3DTEXF_LINEAR));ok(d->SetSamplerState(0,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR));}
            ok(NorthlightHdr::drawQuad(d,ow,oh));ok(d->EndScene());ok(d->GetRenderTargetData(target,readback));
            D3DLOCKED_RECT lock{};ok(readback->LockRect(&lock,nullptr,D3DLOCK_READONLY));
            for(unsigned y=0;y<oh;++y)for(unsigned x=0;x<ow*4;++x){
                const unsigned i=y*ow*4+x;const float value=reinterpret_cast<const float*>(static_cast<const char*>(lock.pBits)+y*lock.Pitch)[x];
                if(!candidate)reference[i]=value;else{
                    const float error=std::fabs(value-reference[i]);assert(std::isfinite(value));
                    if(reduction){reduceError=std::max(reduceError,error);assert(error<.00002f);}
                    else{bloomError=std::max(bloomError,error);assert(error<.00002f);}
                    if(x%4==3)assert(value==1);
                }
            }
            ok(readback->UnlockRect());shader->Release();
        }
        ok(d->SetTexture(0,nullptr));source->Release();target->Release();readback->Release();++cases;
    }
    std::printf("HDR_FILTER_ORACLE cases=%u reductionError=%g bloomError=%g kernels=constant/checker/impulse/noise/ramp/negative/threshold horizontal=1 vertical=1 edges=clamp\n",cases,reduceError,bloomError);return cases;
}
static unsigned uiStateOracle(IDirect3DDevice9* raw,IDirect3DSurface9* target,IDirect3DPixelShader9* constant){
    struct Meter:ForwardIDirect3DDevice9{
        unsigned blendReads=0,srgbWrites=0;bool failRead=false;
        explicit Meter(IDirect3DDevice9* d):ForwardIDirect3DDevice9(d){}
        HRESULT STDMETHODCALLTYPE GetRenderState(D3DRENDERSTATETYPE s,DWORD* v)override{
            if(failRead&&s==D3DRS_SRGBWRITEENABLE)return E_FAIL;
            if(s==D3DRS_SRCBLEND||s==D3DRS_DESTBLEND)++blendReads;return real->GetRenderState(s,v);
        }
        HRESULT STDMETHODCALLTYPE SetRenderState(D3DRENDERSTATETYPE s,DWORD v)override{srgbWrites+=s==D3DRS_SRGBWRITEENABLE;return real->SetRenderState(s,v);}
    } d(raw);
    NorthlightHdr::Color color;unsigned cases=0;
    for(bool fixed:{false,true})for(bool blend:{false,true})for(bool srgb:{false,true})for(bool failure:{false,true}){
        ok(NorthlightHdr::quadState(raw,target,W,H));ok(raw->SetPixelShader(fixed?nullptr:constant));
        ok(raw->SetRenderState(D3DRS_ALPHABLENDENABLE,blend));ok(raw->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA));ok(raw->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));
        ok(raw->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE));
        ok(raw->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1));ok(raw->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_DIFFUSE));
        ok(raw->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1));ok(raw->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_DIFFUSE));
        ok(raw->SetTextureStageState(0,D3DTSS_TEXCOORDINDEX,0));ok(raw->SetTextureStageState(0,D3DTSS_TEXTURETRANSFORMFLAGS,D3DTTFF_DISABLE));
        ok(raw->SetRenderState(D3DRS_SRGBWRITEENABLE,srgb));d.blendReads=d.srgbWrites=0;d.failRead=failure;
        unsigned submits=0;const HRESULT hr=color.draw(&d,160,[&]{
            DWORD active=1;ok(raw->GetRenderState(D3DRS_SRGBWRITEENABLE,&active));assert(active==FALSE);
            ++submits;return S_OK;
        });
        assert(failure?FAILED(hr):SUCCEEDED(hr));assert(submits==unsigned(!failure));
        // Programmable draws with sRGB already off now omit both redundant
        // setters. Enabled sRGB and fixed-function paths still restore state.
        assert(d.blendReads==(blend?2u:0u)&&d.srgbWrites==(failure?0u:srgb||fixed?2u:0u));
        DWORD restored=0;ok(raw->GetRenderState(D3DRS_SRGBWRITEENABLE,&restored));assert(restored==unsigned(srgb));++cases;
        IDirect3DPixelShader9* restoredShader=nullptr;ok(raw->GetPixelShader(&restoredShader));assert(restoredShader==(fixed?nullptr:constant));if(restoredShader)restoredShader->Release();
    }
    ok(raw->SetPixelShader(nullptr));ok(raw->SetRenderState(D3DRS_SRGBWRITEENABLE,FALSE));
    std::printf("HDR_UI_STATE_ORACLE cases=%u disabledBlendReads=0 srgbRestored=true failedReadSubmits=0\n",cases);return cases;
}
static unsigned layerPoolOracle(IDirect3DDevice9* raw,IDirect3DSurface9* target,IDirect3DSurface9* readback){
    struct Meter:ForwardIDirect3DDevice9{
        unsigned creates=0;explicit Meter(IDirect3DDevice9* d):ForwardIDirect3DDevice9(d){}
        HRESULT STDMETHODCALLTYPE CreateStateBlock(D3DSTATEBLOCKTYPE type,IDirect3DStateBlock9** out)override{++creates;return real->CreateStateBlock(type,out);}
    } d(raw);
    NorthlightStateBlockPool pool(&d);NorthlightHdr::Color color;unsigned cases=0;
    std::vector<std::uint16_t> reference(W*H*4);
    for(unsigned draw=0;draw<24;++draw){
        for(bool pooled:{false,true}){
            ok(NorthlightHdr::quadState(raw,target,W,H));ok(raw->Clear(0,nullptr,D3DCLEAR_TARGET,0xff5070a0,1,0));
            ok(raw->SetPixelShader(nullptr));ok(raw->SetTexture(0,nullptr));ok(raw->SetTexture(1,nullptr));
            // Unsupported ADD deliberately routes through the compatibility layer.
            ok(raw->SetFVF(D3DFVF_XYZRHW|D3DFVF_DIFFUSE));ok(raw->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_ADD));
            ok(raw->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_DIFFUSE));ok(raw->SetTextureStageState(0,D3DTSS_COLORARG2,D3DTA_DIFFUSE));
            ok(raw->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1));ok(raw->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_DIFFUSE));
            ok(raw->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE));
            ok(raw->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE));ok(raw->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA));ok(raw->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));
            const float bank[4]={float(draw),2,3,4};ok(raw->SetPixelShaderConstantF(0,bank,1));
            struct V{float x,y,z,w;DWORD c;};const DWORD c=D3DCOLOR_ARGB(32+draw*8,20+draw,50,80);const V q[]={{0,0,0,1,c},{W,0,0,1,c},{0,H,0,1,c},{W,H,0,1,c}};
            ok(raw->BeginScene());ok(color.draw(&d,160,[&]{return raw->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,q,sizeof(V));},0,pooled?&pool:nullptr));ok(raw->EndScene());
            float restored[4];ok(raw->GetPixelShaderConstantF(0,restored,1));assert(!std::memcmp(bank,restored,sizeof bank));
            DWORD op=0;ok(raw->GetTextureStageState(0,D3DTSS_COLOROP,&op));assert(op==D3DTOP_ADD);
            ok(raw->GetRenderTargetData(target,readback));D3DLOCKED_RECT lock{};ok(readback->LockRect(&lock,nullptr,D3DLOCK_READONLY));
            for(unsigned y=0;y<H;++y){const auto* pixels=reinterpret_cast<const std::uint16_t*>(static_cast<const char*>(lock.pBits)+y*lock.Pitch);if(!pooled)std::copy(pixels,pixels+W*4,reference.data()+y*W*4);else assert(!std::memcmp(pixels,reference.data()+y*W*4,W*8));}
            ok(readback->UnlockRect());
        }++cases;
    }
    assert(color.layers==48&&d.creates==25);pool.clear();
    std::printf("HDR_LAYER_POOL_ORACLE cases=%u rgba=exact freshCreates=24 pooledCreates=1 changedConstantsRestored=true\n",cases);return cases;
}
#if defined(_WIN32) && !defined(_WIN64)
static unsigned maskedBaseOracle(IDirect3DDevice9* d,IDirect3DSurface9* target,IDirect3DSurface9* staging,IDirect3DPixelShader9* constant){
    SavedState saved(d);assert(saved.ok);
    NorthlightStateBlockPool pool(d);NorthlightHdr::Frame hdr;
    ok(d->BeginScene());ok(hdr.ensure(d,W,H));ok(d->EndScene());
    ok(NorthlightHdr::quadState(d,target,W,H,3));
    using Pixel=std::array<std::uint16_t,4>;
    using Pixels=std::vector<Pixel>;
    const Pixel sentinel={0x3c00,0x3c00,0x3c00,0x3c00};
    Pixels base(W*H),reference;
    D3DLOCKED_RECT lock{};ok(staging->LockRect(&lock,nullptr,0));
    for(unsigned y=0;y<H;++y){
        for(unsigned x=0;x<W;++x)base[y*W+x]={std::uint16_t(0x4000+x),0x2400,std::uint16_t(0xb000+y),std::uint16_t(0x3800+(x^y))};
        std::memcpy(static_cast<char*>(lock.pBits)+y*lock.Pitch,base.data()+y*W,W*sizeof(Pixel));
    }
    ok(staging->UnlockRect());ok(d->UpdateSurface(staging,nullptr,hdr.surface(),nullptr));
    auto read=[&]{
        Pixels pixels(W*H);ok(d->GetRenderTargetData(target,staging));ok(staging->LockRect(&lock,nullptr,D3DLOCK_READONLY));
        for(unsigned y=0;y<H;++y)std::memcpy(pixels.data()+y*W,static_cast<char*>(lock.pBits)+y*lock.Pitch,W*sizeof(Pixel));
        ok(staging->UnlockRect());return pixels;
    };
    IDirect3DSurface9* mask=nullptr;
    ok(d->CreateDepthStencilSurface(W,H,D3DFMT_D24S8,D3DMULTISAMPLE_NONE,0,FALSE,&mask,nullptr));
    auto mark=[](unsigned x){return x==W-1?255u:x&&x<=8?1u<<(x-1):0u;};
    for(bool sparse:{false,true}){
        ok(d->SetDepthStencilSurface(mask));
        ok(d->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_STENCIL,0xffffffff,1,0));
        for(unsigned x=0;x<W;++x)if(mark(x)){
            D3DRECT stripe{LONG(x),0,LONG(x+1),LONG(H)};
            ok(d->Clear(1,&stripe,D3DCLEAR_STENCIL,0,1,mark(x)));
        }
        ok(d->SetDepthStencilSurface(nullptr));
        ok(d->SetRenderState(D3DRS_STENCILFUNC,D3DCMP_NEVER));ok(d->SetRenderState(D3DRS_STENCILWRITEMASK,0x55));
        ok(d->SetRenderState(D3DRS_STENCILPASS,D3DSTENCILOP_INVERT));ok(d->SetRenderState(D3DRS_STENCILENABLE,TRUE));
        ok(d->BeginScene());
        if(sparse)ok(hdr.copyBase(d,target,&pool,mask));else ok(hdr.copyBase(d,target,&pool));
        ok(d->EndScene());
        DWORD value=0;ok(d->GetRenderState(D3DRS_STENCILFUNC,&value));assert(value==D3DCMP_NEVER);
        ok(d->GetRenderState(D3DRS_STENCILWRITEMASK,&value));assert(value==0x55);
        ok(d->GetRenderState(D3DRS_STENCILPASS,&value));assert(value==D3DSTENCILOP_INVERT);
        ok(d->GetRenderState(D3DRS_STENCILENABLE,&value));assert(value);
        IDirect3DSurface9* bound=nullptr;const auto hr=d->GetDepthStencilSurface(&bound);
        assert((SUCCEEDED(hr)||hr==D3DERR_NOTFOUND)&&!bound);
        const auto seed=read();
        for(unsigned i=0;i<W*H;++i)assert(seed[i]==(!sparse||mark(i%W)?base[i]:sentinel));

        // A missing row must expose stale background. Full zero-stencil coverage must hide it.
        ok(NorthlightHdr::quadState(d,target,W,H));ok(d->SetDepthStencilSurface(mask));
        ok(d->SetRenderState(D3DRS_STENCILENABLE,TRUE));ok(d->SetRenderState(D3DRS_TWOSIDEDSTENCILMODE,FALSE));
        ok(d->SetRenderState(D3DRS_STENCILMASK,0xff));ok(d->SetRenderState(D3DRS_STENCILWRITEMASK,0));
        ok(d->SetRenderState(D3DRS_STENCILFUNC,D3DCMP_EQUAL));ok(d->SetRenderState(D3DRS_STENCILREF,0));
        const float black[4]={};ok(d->SetPixelShader(constant));ok(d->SetPixelShaderConstantF(0,black,1));
        RECT clip{0,1,LONG(W),LONG(H)};ok(d->SetScissorRect(&clip));
        for(bool gap:{true,false}){
            ok(d->SetRenderState(D3DRS_SCISSORTESTENABLE,gap));
            ok(d->BeginScene());ok(NorthlightHdr::drawQuad(d,W,H));ok(d->EndScene());
            const auto pixels=read();
            if(gap)assert(pixels[0]==(sparse?sentinel:base[0]));
            else if(!sparse)reference=pixels;
            else assert(reference==pixels);
            for(unsigned i=0;i<W*H;++i)assert(pixels[i]==(mark(i%W)||(gap&&i<W)?seed[i]:Pixel{}));
        }
    }
    // A changed nonzero bit can still pass a zero-only coverage check.
    ok(d->SetRenderState(D3DRS_SCISSORTESTENABLE,TRUE));ok(d->BeginScene());
    for(unsigned x=0;x<W;++x)if(mark(x)){
        RECT stripe{LONG(x),0,LONG(x+1),LONG(H)};ok(d->SetScissorRect(&stripe));
        ok(d->SetRenderState(D3DRS_STENCILREF,mark(x)));ok(NorthlightHdr::drawQuad(d,W,H));
    }
    ok(d->EndScene());assert(read()==Pixels(W*H));
    ok(d->SetDepthStencilSurface(nullptr));mask->Release();
    std::puts("HDR_MASKED_BASE_ORACLE fp16=exact stencil=8bits state=restored negativeControl=missingRow");
    return 2;
}
#endif
static unsigned gradeOracle(IDirect3DDevice9* d,IDirect3DSurface9* source,IDirect3DSurface9* target,IDirect3DSurface9* readback,IDirect3DPixelShader9* constant,IDirect3DTexture9* encoded){
    NorthlightHdr::Frame frame;NorthlightHdr::Settings settings;settings.autoExposure=false;settings.bloom=0;
    ok(d->BeginScene());ok(frame.prepareLegacy(d,encoded,nullptr,nullptr,W,H,0,1,settings));ok(d->EndScene());unsigned cases=0;
    for(float paper:{80.f,203.f,400.f})for(float v:{0.f,.125f,.5f,.99951171875f,1.f,1.0009765625f,4.f,32.f})for(float contrast:{.5f,.999f,1.f,1.001f,2.f})for(float ev:{-2.f,0.f,2.f})for(float nits:{80.f,203.f,203.0001f,400.f,1000.f,2000.f,10000.f}){
        const float input[]={v,v*.25f,v*.0625f,.75f};fill(d,source,constant,input);
        settings.paperWhite=paper;settings.contrast=contrast;settings.exposure=ev;settings.maxNits=nits;
        ok(d->BeginScene());ok(frame.finish(d,source,target,settings,0,true,false));ok(d->EndScene());float actual[4];sample(d,target,readback,actual);
        const double luminance=std::max(double(v)*(.2126+.25*.7152+.0625*.0722),.000001);
        const double white=std::min(paper,nits)/80.,peak=nits/80.;
        const double scale=std::pow(luminance/.18,contrast-1)*std::exp2(ev)*white;
        const double maximum=v*scale,span=peak-white;
        const double mapped=span>.000001?white+span*(1-std::exp(-std::max(maximum-white,0.)/span)):std::min(maximum,peak);
        for(unsigned c=0;c<3;++c){const double expected=input[c]*scale*(maximum>white?mapped/std::max(maximum,.000001):1);
            assert(std::isfinite(actual[c])&&std::fabs(actual[c]-expected)<std::max(.00003,std::fabs(expected)*.001));}
        assert(actual[3]==.75f);++cases;
    }
    std::printf("HDR_GRADE_ORACLE cases=%u contrast=0.5/0.999/1/1.001/2 peak=80/203/203.0001/400/1000/2000/10000 white=80/203/400 alpha=exact\n",cases);return cases;
}
static unsigned fixedUiOracle(IDirect3DDevice9* d,IDirect3DSurface9* destination,IDirect3DSurface9* staging,IDirect3DPixelShader9* constant){
    Image pattern{4,4,D3DFMT_A8R8G8B8,4,std::vector<unsigned char>(64)};
    for(unsigned i=0;i<16;++i){const DWORD pixel=D3DCOLOR_ARGB(128+i*8,70+i*10,220-i*8,120+i*5);std::memcpy(pattern.pixels.data()+i*4,&pixel,4);}
    auto* first=texture(d,pattern);std::reverse(pattern.pixels.begin(),pattern.pixels.end());auto* second=texture(d,pattern);
    struct V{float x,y,z,w;DWORD color;float u,v,u1,v1;};
    const DWORD ops[]={D3DTOP_SELECTARG1,D3DTOP_SELECTARG2,D3DTOP_MODULATE};
    unsigned cases=0;float maxError=0;
    for(auto samples:{D3DMULTISAMPLE_NONE,D3DMULTISAMPLE_4_SAMPLES}){
        IDirect3DSurface9* target=nullptr;ok(d->CreateRenderTarget(W,H,D3DFMT_A16B16G16R16F,samples,0,FALSE,&target,nullptr));
        for(unsigned coordinates=0;coordinates<2;++coordinates)for(DWORD rgb:ops)for(DWORD alpha:ops)for(unsigned opacity:{64u,160u,255u}){
            const V q[]={{-.5f,-.5f,0,1,D3DCOLOR_ARGB(opacity,200,180,240),0,0,1,0},{W-.5f,-.5f,0,1,D3DCOLOR_ARGB(opacity,200,180,240),1,0,0,0},
                         {-.5f,H-.5f,0,1,D3DCOLOR_ARGB(opacity,200,180,240),0,1,1,1},{W-.5f,H-.5f,0,1,D3DCOLOR_ARGB(opacity,200,180,240),1,1,0,1}};
            std::vector<std::uint16_t> reference(W*H*4);NorthlightHdr::Color transfer;
            for(bool direct:{false,true}){
                const float background[]={.3f,.7f,1.4f,.8f};fill(d,target,constant,background);
                ok(d->BeginScene());ok(NorthlightHdr::quadState(d,target,W,H));ok(d->SetPixelShader(nullptr));
                ok(d->SetFVF(D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_TEX2));
                for(unsigned stage=0;stage<2;++stage){
                    ok(d->SetTexture(stage,stage?second:first));
                    ok(d->SetTextureStageState(stage,D3DTSS_COLOROP,stage?rgb:D3DTOP_MODULATE));
                    ok(d->SetTextureStageState(stage,D3DTSS_ALPHAOP,stage?alpha:D3DTOP_MODULATE));
                    for(auto state:{D3DTSS_COLORARG1,D3DTSS_ALPHAARG1})ok(d->SetTextureStageState(stage,state,D3DTA_TEXTURE));
                    for(auto state:{D3DTSS_COLORARG2,D3DTSS_ALPHAARG2})ok(d->SetTextureStageState(stage,state,D3DTA_CURRENT));
                    ok(d->SetTextureStageState(stage,D3DTSS_TEXCOORDINDEX,stage?coordinates:0));
                    ok(d->SetTextureStageState(stage,D3DTSS_TEXTURETRANSFORMFLAGS,D3DTTFF_DISABLE));
                    ok(d->SetTextureStageState(stage,D3DTSS_RESULTARG,D3DTA_CURRENT));
                    ok(d->SetSamplerState(stage,D3DSAMP_MINFILTER,D3DTEXF_POINT));ok(d->SetSamplerState(stage,D3DSAMP_MAGFILTER,D3DTEXF_POINT));
                }
                ok(d->SetTextureStageState(2,D3DTSS_COLOROP,D3DTOP_DISABLE));
                ok(d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE));ok(d->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA));ok(d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));
                float constants[16],restored[16];for(unsigned i=0;i<16;++i)constants[i]=i*.125f;
                ok(d->SetPixelShaderConstantF(0,constants,4));
                auto draw=[&]{return d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,q,sizeof(V));};
                if(direct)ok(transfer.draw(d,160,draw));else ok(transfer.legacyLayer(d,160,draw));
                ok(d->GetPixelShaderConstantF(0,restored,4));assert(!std::memcmp(constants,restored,sizeof constants));
                IDirect3DPixelShader9* shader=nullptr;ok(d->GetPixelShader(&shader));assert(!shader);
                ok(d->EndScene());ok(d->StretchRect(target,nullptr,destination,nullptr,D3DTEXF_NONE));ok(d->GetRenderTargetData(destination,staging));
                D3DLOCKED_RECT lock{};ok(staging->LockRect(&lock,nullptr,D3DLOCK_READONLY));
                for(unsigned y=0;y<H;++y)for(unsigned x=0;x<W;++x){
                    const auto* pixel=reinterpret_cast<const std::uint16_t*>(static_cast<const char*>(lock.pBits)+y*lock.Pitch)+x*4;
                    for(unsigned channel=0;channel<3;++channel){const unsigned i=(y*W+x)*4+channel;if(!direct)reference[i]=pixel[channel];else{
                        const float error=std::fabs(half(reference[i])-half(pixel[channel]));maxError=std::max(maxError,error);assert(error<.025f);
                    }}
                }
                ok(staging->UnlockRect());
            }
            assert(transfer.layers==1&&transfer.multiTextureDirect==1);++cases;
        }
        target->Release();
    }
    // Unsupported stages must keep the original fixed-function shader path.
    const D3DTEXTURESTAGESTATETYPE unsupported[]={D3DTSS_COLOROP,D3DTSS_COLORARG1,D3DTSS_RESULTARG,D3DTSS_TEXTURETRANSFORMFLAGS,D3DTSS_TEXCOORDINDEX};
    const DWORD values[]={D3DTOP_ADD,D3DTA_TEXTURE|D3DTA_COMPLEMENT,D3DTA_TEMP,D3DTTFF_COUNT3|D3DTTFF_PROJECTED,2};
    const DWORD previous[]={D3DTOP_MODULATE,D3DTA_TEXTURE,D3DTA_CURRENT,D3DTTFF_DISABLE,1};
    for(unsigned i=0;i<5;++i){
        NorthlightHdr::Color transfer;const float background[]={.3f,.7f,1.4f,.8f};fill(d,destination,constant,background);
        ok(d->BeginScene());ok(d->SetPixelShader(nullptr));ok(d->SetTexture(0,first));ok(d->SetTexture(1,second));
        ok(d->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_MODULATE));ok(d->SetTextureStageState(1,unsupported[i],values[i]));
        unsigned submits=0;ok(transfer.draw(d,160,[&]{++submits;return NorthlightHdr::drawQuad(d,W,H);}));ok(d->EndScene());
        assert(submits==1&&transfer.layers==1&&transfer.multiTextureDirect==0);ok(d->SetTextureStageState(1,unsupported[i],previous[i]));++cases;
    }
    ok(d->SetTexture(0,nullptr));ok(d->SetTexture(1,nullptr));ok(d->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE));first->Release();second->Release();
    std::printf("HDR_FIXED_UI_ORACLE cases=%u rgbError=%g tolerance=0.025 reference=UNORM_compatibility_layer samples=1/4 uvSets=0/1\n",cases,maxError);return cases;
}
static unsigned legacyAlphaOracle(IDirect3DDevice9* d,IDirect3DSurface9* target,IDirect3DSurface9* staging,IDirect3DPixelShader9* constant){
    NorthlightHdr::Color transfer;unsigned cases=0,failures=0;float maximumError=0,minimumRgb=0;
    // The original UNORM target bounds source alpha before blending. FP16
    // replay must do so too, including shaders without an explicit _sat.
    for(unsigned major:{2u,3u}){
        std::vector<DWORD> code(kHdrCalibration,kHdrCalibration+sizeof(kHdrCalibration)/4);code[0]=0xffff0000u|(major<<8);
        IDirect3DPixelShader9* original=nullptr;ok(d->CreatePixelShader(code.data(),&original));
        for(unsigned mode=0;mode<3;++mode)for(float white:{80.f,160.f})for(float opacity:{-2.f,-.001f,0.f,.25f,1.f,1.001f,2.f}){
            const float background[]={.1f,.4f,.8f,1},source[]={.02f,.1f,.2f,opacity};
            fill(d,target,constant,background);ok(d->BeginScene());ok(NorthlightHdr::quadState(d,target,W,H));
            ok(d->SetPixelShader(original));ok(d->SetPixelShaderConstantF(0,source,1));
            ok(d->SetRenderState(D3DRS_ALPHABLENDENABLE,mode!=0));ok(d->SetRenderState(D3DRS_SRCBLEND,mode==2?D3DBLEND_ONE:D3DBLEND_SRCALPHA));ok(d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));
            ok(transfer.draw(d,white,[&]{return NorthlightHdr::drawQuad(d,W,H);}));ok(d->EndScene());
            float actual[4];sample(d,target,staging,actual,W/2,H/2);const double alpha=std::clamp(double(opacity),0.,1.);
            for(unsigned c=0;c<4;++c){
                double expected=alpha;
                if(c<3){const double encoded=std::clamp(double(source[c])/(mode==2?std::max(alpha,.000001):1),0.,1.);
                    const double linear=encoded<=.04045?encoded/12.92:std::pow((encoded+.055)/1.055,2.4);
                    expected=linear*(white/80)*(mode?alpha:1)+(mode?background[c]*(1-alpha):0);
                }else if(mode)expected=mode==2?1:alpha*alpha+1-alpha;
                const float error=float(std::fabs(actual[c]-expected));maximumError=std::max(maximumError,error);
                if(c<3)minimumRgb=std::min(minimumRgb,actual[c]);
                if(!std::isfinite(actual[c])||actual[c]<0||error>=.002f){if(failures++<6)std::fprintf(stderr,"legacy alpha SM%u mode=%u opacity=%g channel=%u actual=%g expected=%g\n",major,mode,opacity,c,actual[c],expected);}
            }
            ++cases;
        }
        transfer.forget(original);original->Release();
    }
    std::printf("HDR_LEGACY_ALPHA_ORACLE cases=%u failures=%u maxError=%g minRgb=%g shaders=SM2/SM3 blend=opaque/straight/premultiplied white=80/160 alpha=-2..2\n",cases,failures,maximumError,minimumRgb);std::fflush(stdout);assert(!failures);return cases;
}
static unsigned nativeUiOracle(IDirect3DDevice9* d,IDirect3DSurface9* source,IDirect3DSurface9* target,
                               IDirect3DSurface9* staging,IDirect3DPixelShader9* constant){
    NorthlightHdr::Frame frame;NorthlightHdr::Settings settings;NorthlightHdr::Color transfer;
    settings.autoExposure=false;settings.bloom=0;settings.paperWhite=settings.uiWhite=160;settings.maxNits=800;
    ok(d->BeginScene());ok(frame.ensure(d,W,H));ok(d->EndScene());
    auto grade=[&](bool nativeUi){
        ok(d->BeginScene());
        ok(frame.finish(d,source,target,settings,0,true,false,.18f,nullptr,nullptr,nullptr,nullptr,nullptr,
                        nullptr,nullptr,nullptr,nullptr,nativeUi));
        ok(d->EndScene());assert(frame.nativeUiActive()==nativeUi);
    };
    auto resolve=[&](float (&output)[4]){
        ok(d->BeginScene());ok(frame.resolveNativeUi(d,target,target));ok(d->EndScene());
        assert(!frame.nativeUiActive());sample(d,target,staging,output,W/2,H/2);
    };
    float actual[4],reference[4];
    fill(d,source,constant,{4,2,.25f,.75f});
    grade(false);sample(d,target,staging,reference,W/2,H/2);
    grade(true);resolve(actual);
    assert(actual[0]>2.f&&actual[3]==.75f);
    for(unsigned c=0;c<3;++c)assert(std::fabs(actual[c]-reference[c])<.003f*std::max(1.f,reference[c]));
    fill(d,source,constant,{1,1,1,1});
    unsigned cases=1;
    for(unsigned major:{2u,3u}){
        std::vector<DWORD> code(kHdrCalibration,kHdrCalibration+sizeof(kHdrCalibration)/4);code[0]=0xffff0000u|(major<<8);
        IDirect3DPixelShader9* original=nullptr;ok(d->CreatePixelShader(code.data(),&original));
        for(bool premultiplied:{false,true})for(float opacity:{-1.f,0.f,.25f,.5f,.75f,1.f,2.f}){
            grade(true);
            const float alpha=std::clamp(opacity,0.f,1.f),scale=premultiplied?alpha:1.f;
            const float ink[]={0,.25f*scale,.75f*scale,opacity};
            ok(d->BeginScene());ok(NorthlightHdr::quadState(d,target,W,H));ok(d->SetPixelShader(original));
            ok(d->SetPixelShaderConstantF(0,ink,1));ok(d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE));
            ok(d->SetRenderState(D3DRS_SRCBLEND,premultiplied?D3DBLEND_ONE:D3DBLEND_SRCALPHA));
            ok(d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));
            ok(transfer.drawNativeUi(d,[&]{return NorthlightHdr::drawQuad(d,W,H);}));
            ok(d->EndScene());resolve(actual);
            // Recover SDR with the original interface after a failed HDR Present.
            ok(d->BeginScene());ok(frame.mirrorLegacy(d,target,nullptr,true));ok(d->EndScene());
            float fallback[4];sample(d,target,staging,fallback,W/2,H/2);
            assert(std::fabs(fallback[3]-actual[3])<.002f);
            for(unsigned c=0;c<3;++c){
                const double v=(1-alpha)+ink[c]*(premultiplied?1.f:alpha);
                assert(std::fabs(fallback[c]-v)<.003);
                const double expected=2*(v<=.04045?v/12.92:std::pow((v+.055)/1.055,2.4));
                assert(std::fabs(actual[c]-expected)<.005);
            }
            assert(std::fabs(actual[3]-(premultiplied?1.f:alpha*alpha+1-alpha))<.002f);
            ++cases;
        }
        transfer.forget(original);original->Release();
    }
    std::printf("HDR native UI cases=%u straight=1 premultiplied=1 alphaBounds=1 headroom=1\n",cases);
    return cases;
}
static void checkHdrPipeline(){
    using namespace NorthlightHdrPipeline;
    CameraHistory camera;
    View view{"Kalimdor",1,2,3};
    assert(camera.cut(view));
    camera.accept(view);
    view.z+=40;assert(!camera.cut(view));
    view.z+=.01f;assert(camera.cut(view));
    view.z=3;view.map="Azeroth";assert(camera.cut(view));
    view.map="Kalimdor";view.x=NAN;assert(!view.valid()&&camera.cut(view));
    Controls controls;
    float timing[4],limits[4];
    assert(adaptation(controls,1.99f,.27f,true,false,timing,limits));
    assert(timing[0]==1.99f&&timing[3]==.27f&&limits[2]==0);
    for(float elapsed:{2.f,100.f,-.01f,NAN}){
        assert(!adaptation(controls,elapsed,NAN,true,false,timing,limits));
        assert(timing[0]==0&&timing[3]==ReferenceGrey&&limits[2]==1);
    }
    float row[4];
    for(bool encoded:{true,false}){
        unsigned calls=0;
        const bool ok=meterScene(row,encoded,[&](unsigned stage,unsigned side){
            assert(stage==calls++&&side==(stage==0?64:stage==1?8:1));
            assert(row[0]==(stage==0?0:stage==1?1.f/64:1.f/8)&&row[1]==row[0]);
            assert(row[2]==float(encoded)&&row[3]==0);
            return stage!=1||encoded;
        });
        assert(ok==encoded&&calls==(encoded?3:2));
    }
    const auto compact=NorthlightBloom::Layout::compact(639,1);
    assert(compact.width==319&&compact.height==1);
    compact.horizontal(row,639);assert(row[0]==2.f/639&&!row[1]&&!row[2]&&!row[3]);
    compact.vertical(row);assert(!row[0]&&row[1]==1&&row[2]==1&&!row[3]);
    adaptation(controls,1,.18f,false,false,timing,limits);
    assert(timing[0]==0&&limits[2]==1);
    adaptation(controls,1,.18f,true,true,timing,limits);
    assert(timing[0]==0&&limits[2]==1);
}
int main(int argc,char** argv){
    checkHdrPipeline();
    assert(argc==2||argc==3);HWND window=CreateWindowExW(0,L"STATIC",L"",WS_OVERLAPPED,0,0,128,128,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);assert(window);
    HMODULE module=LoadLibraryA(argv[1]);assert(module);
    auto create=reinterpret_cast<IDirect3D9*(WINAPI*)(UINT)>(reinterpret_cast<void*>(GetProcAddress(module,"Direct3DCreate9")));assert(create);
    IDirect3D9* api=create(D3D_SDK_VERSION);assert(api);
    D3DPRESENT_PARAMETERS pp{};pp.Windowed=TRUE;pp.hDeviceWindow=window;pp.BackBufferWidth=pp.BackBufferHeight=64;pp.BackBufferFormat=D3DFMT_X8R8G8B8;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;pp.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE;
    IDirect3DDevice9* device=nullptr;ok(api->CreateDevice(0,D3DDEVTYPE_HAL,window,D3DCREATE_HARDWARE_VERTEXPROCESSING|D3DCREATE_FPU_PRESERVE,&pp,&device));
    IDirect3DSurface9 *source=nullptr,*destination=nullptr,*readback=nullptr,*scalar=nullptr;IDirect3DPixelShader9* constant=nullptr;
    ok(device->CreateRenderTarget(W,H,D3DFMT_A16B16G16R16F,D3DMULTISAMPLE_NONE,0,FALSE,&source,nullptr));
    ok(device->CreateRenderTarget(W,H,D3DFMT_A16B16G16R16F,D3DMULTISAMPLE_NONE,0,FALSE,&destination,nullptr));
    ok(device->CreateOffscreenPlainSurface(W,H,D3DFMT_A16B16G16R16F,D3DPOOL_SYSTEMMEM,&readback,nullptr));
    ok(device->CreateOffscreenPlainSurface(1,1,D3DFMT_A16B16G16R16F,D3DPOOL_SYSTEMMEM,&scalar,nullptr));
    ok(device->CreatePixelShader(reinterpret_cast<const DWORD*>(kHdrCalibration),&constant));
    auto* white=legacy(device,false);auto* spot=legacy(device,true);
    NorthlightHdr::Frame frame;NorthlightHdr::Settings settings;settings.autoExposure=false;settings.bloom=0;
    auto prepare=[&](IDirect3DTexture9* input){ok(device->BeginScene());ok(frame.prepareLegacy(device,input,nullptr,nullptr,W,H,0,1,settings));ok(device->EndScene());};
    auto finish=[&](float dt=1.f/60,bool cut=false,bool validWorld=true){ok(device->BeginScene());ok(frame.finish(device,source,destination,settings,dt,validWorld,cut));ok(device->EndScene());};
    auto exposure=[&]{float value[4];sample(device,frame.exposureSurface(),scalar,value);return value[0];};
    prepare(white);unsigned cases=hdr10Oracle(device)+decodeOracle(device)+batchStateOracle(device,source,destination,white)+profileOracle(device,source,destination,white)+filterOracle(device)+uiStateOracle(device,destination,constant)+gradeOracle(device,source,destination,readback,constant,white);
    for(float bloom:{0.f,1.f})cases+=gradientOracle(device,destination,readback,bloom);
    cases+=gradientOracle(device,destination,readback,1.f,true);
    cases+=nativeUiOracle(device,source,destination,readback,constant);
#if defined(_WIN32) && !defined(_WIN64)
    cases+=maskedBaseOracle(device,destination,readback,constant);
#endif
    float actual[4],reference[4];
    const float ordinary[]={1,1,1,1};fill(device,source,constant,ordinary);finish();sample(device,destination,readback,actual,W/2,H/2);
    assert(std::fabs(actual[0]*80-203)<.406);++cases;
    const float grey[]={.18f,.18f,.18f,1};fill(device,source,constant,grey);finish();sample(device,destination,readback,reference,W/2,H/2);
    settings.maxNits=2000;finish();sample(device,destination,readback,actual,W/2,H/2);assert(actual[0]==reference[0]);++cases;
    settings.maxNits=1000;
    const float hdr[]={4,2,.5f,1};fill(device,source,constant,hdr);finish();sample(device,destination,readback,actual,W/2,H/2);
    assert(actual[0]*80>203&&actual[0]*80<1000&&std::fabs(actual[0]/actual[1]-2)<.004&&std::fabs(actual[0]/actual[2]-8)<.02);++cases;
    float lowerPeak=actual[0];settings.maxNits=2000;finish();sample(device,destination,readback,actual,W/2,H/2);assert(actual[0]>lowerPeak);++cases;settings.maxNits=1000;
    settings.legacyExpansion=2;prepare(white);sample(device,frame.surface(),readback,actual,W/2,H/2);assert(std::fabs(actual[0]-1)<.001);++cases;
    prepare(spot);sample(device,frame.surface(),readback,actual,W/2,H/2);assert(actual[0]>3.9f&&actual[0]<=4.01f);++cases;
    settings.maxNits=4000;prepare(spot);sample(device,frame.surface(),readback,reference,W/2,H/2);assert(reference[0]==actual[0]);++cases;
    // Encoded FP16 scenes already include local illumination in D3D11 and
    // linked Vulkan. The extra linear energy must survive at unit gain.
    for(float peak:{1.001f,1.5f,2.f}){
        auto* lamp=legacy(device,true,peak);prepare(lamp);
        sample(device,frame.surface(),readback,actual,W/2,H/2);
        const float linear=std::pow((peak+.055f)/1.055f,2.4f);
        assert(std::fabs(actual[0]-(linear+3))<.012f);
        lamp->Release();++cases;
    }
    Image edgeDepth{W,H,D3DFMT_R32F,4,std::vector<unsigned char>(W*H*4)};
    const auto setDepth=[&](unsigned x,unsigned y,float z){std::memcpy(edgeDepth.pixels.data()+(y*W+x)*4,&z,4);};
    for(unsigned y=0;y<H;++y)for(unsigned x=0;x<W;++x)setDepth(x,y,.5f);
    setDepth(W/2+1,H/2,1.f);
    auto* edgeTexture=texture(device,edgeDepth);
    ok(device->BeginScene());ok(frame.prepareLegacy(device,spot,edgeTexture,frame.surface(),W,H,0,1,settings));ok(device->EndScene());
    sample(device,frame.surface(),readback,reference,W/2,H/2);
    assert(std::fabs(reference[0]-1)<.001);++cases;
    edgeTexture->Release();
    settings.legacyExpansion=0;prepare(spot);sample(device,frame.surface(),readback,actual,W/2,H/2);assert(std::fabs(actual[0]-1)<.001);++cases;
    settings.maxNits=1000;settings.autoExposure=true;
    const float meteredDark[]={.045f,.045f,.045f,1};
    fill(device,source,constant,meteredDark);finish(1.f/60,true);
    assert(frame.hasExposure()&&exposure()>.9f);
    fill(device,source,constant,grey);finish(1.f/60,false,false);sample(device,destination,readback,actual,W/2,H/2);
    assert(!frame.hasExposure()&&std::fabs(actual[0]*80-.18f*203)<.15f);
    finish();assert(frame.hasExposure()&&std::fabs(exposure())<.01f);++cases;
    // A very bright lamp covering 1/16 of a grey frame used to pull the
    // exposure down by 0.4 EV. Keep a measurable but bounded response.
    const RECT lampArea{24,24,40,40};
    const float flare[]={16,16,16,1};
    ok(NorthlightHdr::quadState(device,source,W,H));
    ok(device->SetScissorRect(&lampArea));ok(device->SetRenderState(D3DRS_SCISSORTESTENABLE,TRUE));
    ok(device->SetPixelShader(constant));ok(device->SetPixelShaderConstantF(0,flare,1));
    ok(device->BeginScene());ok(NorthlightHdr::drawQuad(device,W,H));ok(device->EndScene());
    ok(device->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE));
    finish(1.f/60,true);assert(exposure()<-.035f&&exposure()>-.12f);++cases;
    for(unsigned fps:{2u,30u,60u,144u}){
        frame.invalidateExposure();fill(device,source,constant,grey);finish(1.f/fps,true);assert(std::fabs(exposure())<.01);
        const float dark[]={.09f,.09f,.09f,1};fill(device,source,constant,dark);
        for(unsigned i=0;i<2*fps;++i)finish(1.f/fps);
        assert(std::fabs(exposure()-.9f)<.03);++cases;
        fill(device,source,constant,grey);finish(1.f/fps,true);
        const float bright[]={.72f,.72f,.72f,1};fill(device,source,constant,bright);
        for(unsigned i=0;i<fps/2;++i)finish(1.f/fps);
        assert(std::fabs(exposure()+1.8f)<.03);++cases;
    }
    fill(device,source,constant,grey);finish(1.f/60,true);float neutral=exposure();
    settings.bloom=1;settings.maxNits=2000;settings.uiWhite=320;finish(1.f/60,true);assert(exposure()==neutral);++cases;
    const float black[]={0,0,0,1};fill(device,source,constant,black);finish(1.f/60,true);assert(exposure()==1);++cases;
    const float extreme[]={64,64,64,1};fill(device,source,constant,extreme);finish(1.f/60,true);assert(exposure()==-2);++cases;
    settings.autoExposure=false;settings.bloom=0;settings.exposure=1;fill(device,source,constant,grey);finish();sample(device,destination,readback,actual,W/2,H/2);
    assert(std::fabs(actual[0]*80-.36f*203)<.2);++cases;
    // Production world/material shaders must retain native Northlight energy above SDR white.
    auto* greySource=solid(device,.5f,.5f,.5f,1);auto* depth=solid(device,.5f,0,0,1);auto* light=solid(device,4,2,1,1);
    auto* baseline=solid(device,.5f,.5f,.5f,1);auto* neutralTexture=solid(device,0,0,0,1);auto* distance=solid(device,.1f*100/(100-.5f*(100-.1f)),0,0,1);
    settings.legacyExpansion=0;prepare(greySource);
    float bank[68][4]{};bank[0][0]=bank[0][1]=1.f/W;bank[0][2]=.1f;bank[0][3]=100;bank[1][0]=bank[1][1]=bank[1][2]=1;bank[2][0]=1;
    for(unsigned i=0;i<4;++i)bank[3+i][i]=1;bank[20][2]=bank[30][2]=1;bank[33][0]=W;bank[33][1]=H;bank[33][2]=W/2;bank[33][3]=H/2;
    IDirect3DTexture9* worldSource=greySource;
    auto worldPass=[&](const DWORD* code,IDirect3DTexture9* fog){
        IDirect3DPixelShader9* shader=nullptr;ok(device->CreatePixelShader(code,&shader));ok(device->BeginScene());ok(NorthlightHdr::quadState(device,source,W,H,16));
        for(unsigned i=0;i<16;++i)ok(device->SetTexture(i,neutralTexture));
        const unsigned slots[]={0,1,2,8,9,10,12,15};IDirect3DTexture9* values[]={worldSource,depth,frame.texture(),light,fog,neutralTexture,baseline,distance};
        for(unsigned i=0;i<8;++i)ok(device->SetTexture(slots[i],values[i]));
        ok(device->SetPixelShaderConstantF(0,bank[0],68));ok(device->SetPixelShader(shader));ok(NorthlightHdr::drawQuad(device,W,H));ok(device->EndScene());shader->Release();sample(device,source,readback,actual,W/2,H/2);
    };
    worldPass(kWorldCompositeHdrShader,neutralTexture);assert(actual[0]>1.8f&&actual[1]>.9f);++cases;
    worldPass(kWorldUnlitCompositeHdrShader,neutralTexture);assert(std::fabs(actual[0]-.214041f)<.001f);++cases;
    auto* brightFog=solid(device,4,2,1,1);worldPass(kWorldUnlitCompositeHdrShader,brightFog);assert(actual[0]>4&&actual[1]>2);++cases;
    // A clear pixel between branches may miss every depth texel in the
    // bilinear fog tent. The farther matching sample still sees the sky.
    auto* foregroundDepth=depth;
    setDepth(W/2+1,H/2,.5f);
    setDepth(W/2,H/2,1.f);
    setDepth(W/2+5,H/2+5,1.f);
    depth=texture(device,edgeDepth);
    Image fogGap{W/2,H/2,D3DFMT_A32B32G32R32F,16,std::vector<unsigned char>(W*H*4)};
    for(unsigned y=0;y<H/2;++y)for(unsigned x=0;x<W/2;++x){
        const float fog[]={0,0,0,x==W/4+2&&y==H/4+2?.25f:1.f};
        std::memcpy(fogGap.pixels.data()+(y*W/2+x)*16,fog,16);
    }
    auto* fogGapTexture=texture(device,fogGap);
    worldPass(kWorldUnlitCompositeHdrShader,fogGapTexture);
    assert(std::fabs(actual[0]-.214041f*.25f)<.001);++cases;
    fogGapTexture->Release();depth->Release();depth=foregroundDepth;
    baseline->Release();baseline=solid(device,2,2,2,1);worldSource=spot;settings.legacyExpansion=0;prepare(spot);worldPass(kWorldCompositeHdrShader,neutralTexture);const float unexpandedLit=actual[0];
    settings.legacyExpansion=2;prepare(spot);worldPass(kWorldCompositeHdrShader,neutralTexture);assert(std::fabs(actual[0]-unexpandedLit-3)<.02f);++cases;settings.legacyExpansion=0;worldSource=greySource;
    // Material detail disabled: an already composed FP16 signal is unchanged.
    IDirect3DPixelShader9* material=nullptr;ok(device->CreatePixelShader(kMaterialCompositeHdrShader,&material));
    IDirect3DTexture9* materialInput=solid(device,4,2,.5f,1);ok(device->BeginScene());ok(NorthlightHdr::quadState(device,source,W,H,16));
    ok(device->SetTexture(0,materialInput));ok(device->SetTexture(1,depth));ok(device->SetPixelShaderConstantF(0,bank[0],68));ok(device->SetPixelShader(material));ok(NorthlightHdr::drawQuad(device,W,H));ok(device->EndScene());sample(device,source,readback,actual,W/2,H/2);assert(actual[0]==4&&actual[1]==2);++cases;material->Release();materialInput->Release();
    // Common fixed-function UI shades its original geometry once, without a full-screen layer.
    NorthlightHdr::Color color;
    auto* worldVariant=color.replacement(device,constant,80,0);auto* uiVariant=color.replacement(device,constant,160,0);assert(worldVariant&&uiVariant);
    for(unsigned i=0;i<20;++i){assert(color.replacement(device,constant,80,0)==worldVariant);assert(color.replacement(device,constant,160,0)==uiVariant);}assert(color.patched==2);++cases;
    fill(device,destination,constant,grey);ok(device->BeginScene());ok(NorthlightHdr::quadState(device,destination,W,H));
    device->SetPixelShader(nullptr);device->SetTexture(0,white);device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1);device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_TEXTURE);device->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1);device->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE);device->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE);
    unsigned fixedSubmits=0;ok(color.draw(device,160,[&]{++fixedSubmits;return NorthlightHdr::drawQuad(device,W,H);}));
    assert(fixedSubmits==1&&color.payloadBytes()==0);IDirect3DPixelShader9* restored=nullptr;ok(device->GetPixelShader(&restored));assert(!restored);
    ok(device->EndScene());sample(device,destination,readback,actual,W/2,H/2);assert(std::fabs(actual[0]-2)<.005f);++cases;
    // WoW leaves MODULATE in stage 1 between UI draws. A null TEXTURE
    // COLORARG1 terminates that stage; bound textures/other arguments do not.
    for(unsigned scenario=0;scenario<3;++scenario){
        NorthlightHdr::Color fixedColor;fill(device,destination,constant,black);
        ok(device->BeginScene());ok(NorthlightHdr::quadState(device,destination,W,H));
        ok(device->SetPixelShader(nullptr));ok(device->SetTexture(0,white));ok(device->SetTexture(1,scenario==1?white:nullptr));
        for(unsigned stage=0;stage<2;++stage){
            ok(device->SetTextureStageState(stage,D3DTSS_COLOROP,D3DTOP_MODULATE));
            ok(device->SetTextureStageState(stage,D3DTSS_COLORARG1,stage==1&&scenario==2?D3DTA_DIFFUSE:D3DTA_TEXTURE));
            ok(device->SetTextureStageState(stage,D3DTSS_COLORARG2,D3DTA_CURRENT));
            ok(device->SetTextureStageState(stage,D3DTSS_ALPHAOP,D3DTOP_MODULATE));
            ok(device->SetTextureStageState(stage,D3DTSS_ALPHAARG1,D3DTA_TEXTURE));
            ok(device->SetTextureStageState(stage,D3DTSS_ALPHAARG2,D3DTA_CURRENT));
            ok(device->SetTextureStageState(stage,D3DTSS_TEXCOORDINDEX,0));
            ok(device->SetTextureStageState(stage,D3DTSS_TEXTURETRANSFORMFLAGS,D3DTTFF_DISABLE));
        }
        ok(device->SetTextureStageState(2,D3DTSS_COLOROP,D3DTOP_DISABLE));
        ok(fixedColor.draw(device,160,[&]{return NorthlightHdr::drawQuad(device,W,H);}));
        ok(device->EndScene());sample(device,destination,readback,actual,W/2,H/2);
        assert(std::fabs(actual[0]-2)<.005f&&fixedColor.layers==(scenario==2?1u:0u));
        if(!scenario)assert(fixedColor.payloadBytes()==0);++cases;
    }
    ok(device->SetTexture(1,nullptr));ok(device->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE));
    cases+=fixedUiOracle(device,destination,readback,constant);
    cases+=layerPoolOracle(device,destination,readback);
    fill(device,destination,constant,hdr);ok(device->BeginScene());ok(NorthlightHdr::quadState(device,destination,W,H));device->SetPixelShader(constant);device->SetPixelShaderConstantF(0,ordinary,1);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);device->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_INVDESTCOLOR);device->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_ONE);
    ok(color.draw(device,80,[&]{return NorthlightHdr::drawQuad(device,W,H);}));ok(device->EndScene());sample(device,destination,readback,actual,W/2,H/2);assert(std::fabs(actual[0]-5)<.01f&&actual[1]>2.9f&&color.payloadBytes()==0&&color.layers==0&&color.screenDirect==1);
    DWORD restoredBlend=0;ok(device->GetRenderState(D3DRS_SRCBLEND,&restoredBlend));assert(restoredBlend==D3DBLEND_INVDESTCOLOR);++cases;color.reset();
    // A legacy shader's result still has the original UNORM render-target
    // range, even when replayed directly into a floating-point destination.
    fill(device,destination,constant,black);ok(device->BeginScene());ok(NorthlightHdr::quadState(device,destination,W,H));
    device->SetPixelShader(constant);device->SetPixelShaderConstantF(0,hdr,1);
    ok(color.draw(device,80,[&]{return NorthlightHdr::drawQuad(device,W,H);}));ok(device->EndScene());sample(device,destination,readback,actual,W/2,H/2);
    assert(std::fabs(actual[0]-1)<.005f&&std::fabs(actual[1]-1)<.005f&&std::fabs(actual[2]-.214041f)<.005f);++cases;color.reset();
    cases+=legacyAlphaOracle(device,destination,readback,constant);
    for(auto* value:{greySource,depth,light,baseline,neutralTexture,distance,brightFog})value->Release();
    // A real game Reset's resource loss preserves the last adapted exposure.
    settings.autoExposure=true;fill(device,source,constant,grey);finish(1.f/60,true);const float beforeReset=exposure();
    frame.saveAndReset(device);prepare(white);finish(0);assert(std::fabs(exposure()-beforeReset)<.002f);++cases;
    // Presentation writes a compatible SDR image as a second MRT, including under MSAA.
    IDirect3DSurface9 *legacyTarget=nullptr,*legacyRead=nullptr,*multisampled=nullptr;
    ok(device->CreateRenderTarget(W,H,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,&legacyTarget,nullptr));ok(device->CreateOffscreenPlainSurface(W,H,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,&legacyRead,nullptr));
    settings.autoExposure=false;settings.exposure=0;settings.bloom=0;fill(device,source,constant,ordinary);
    ok(device->BeginScene());ok(frame.finish(device,source,destination,settings,0,true,false,.18f,nullptr,nullptr,nullptr,nullptr,nullptr,legacyTarget));ok(device->EndScene());
    ok(device->GetRenderTargetData(legacyTarget,legacyRead));D3DLOCKED_RECT bytes{};ok(legacyRead->LockRect(&bytes,nullptr,D3DLOCK_READONLY));assert(*static_cast<DWORD*>(bytes.pBits)==0xffffffff);ok(legacyRead->UnlockRect());++cases;
    legacyTarget->Release();
    ok(device->CreateRenderTarget(W,H,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_4_SAMPLES,0,FALSE,&legacyTarget,nullptr));ok(device->CreateRenderTarget(W,H,D3DFMT_A16B16G16R16F,D3DMULTISAMPLE_4_SAMPLES,0,FALSE,&multisampled,nullptr));
    ok(device->BeginScene());ok(frame.finish(device,source,multisampled,settings,0,true,false,.18f,nullptr,nullptr,nullptr,nullptr,nullptr,legacyTarget));ok(device->EndScene());
    ok(device->StretchRect(multisampled,nullptr,destination,nullptr,D3DTEXF_NONE));sample(device,destination,readback,actual,W/2,H/2);assert(std::fabs(actual[0]*80-203)<.406f);++cases;
    // Match the production sky bootstrap: resolve the current, nonblack
    // legacy framebuffer before replaying an alpha-blended sky layer.
    IDirect3DTexture9* skyCopy=nullptr;IDirect3DSurface9* skyCopySurface=nullptr;
    ok(device->CreateTexture(W,H,1,D3DUSAGE_RENDERTARGET,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&skyCopy,nullptr));ok(skyCopy->GetSurfaceLevel(0,&skyCopySurface));
    ok(device->ColorFill(legacyTarget,nullptr,0xff336699));NorthlightHdr::Color skyColor;
    ok(device->BeginScene());ok(skyColor.convertWorld(device,legacyTarget,multisampled,skyCopy,skyCopySurface,W,H,80,80));ok(device->EndScene());
    const float skyLayer[]={4,2,.5f,.25f};
    auto skyDraw=[&](IDirect3DPixelShader9* shader,bool patch){
        ok(device->BeginScene());ok(NorthlightHdr::quadState(device,multisampled,W,H));device->SetPixelShader(shader);device->SetPixelShaderConstantF(0,skyLayer,1);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);device->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);device->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);
        if(patch)ok(skyColor.draw(device,80,[&]{return NorthlightHdr::drawQuad(device,W,H);}));else ok(NorthlightHdr::drawQuad(device,W,H));
        ok(device->EndScene());ok(device->StretchRect(multisampled,nullptr,destination,nullptr,D3DTEXF_NONE));sample(device,destination,readback,actual,W/2,H/2);
    };
    if(argc==3){const auto previous=read(argv[2]);std::vector<std::uint32_t> patched;
        assert(NorthlightHdrUi::patch(kHdrCalibration,sizeof kHdrCalibration/4,reinterpret_cast<const std::uint32_t*>(previous.data()),previous.size()/4,80,false,patched));
        IDirect3DPixelShader9* before=nullptr;ok(device->CreatePixelShader(reinterpret_cast<const DWORD*>(patched.data()),&before));skyDraw(before,false);assert(actual[0]>6);
        std::printf("HDR_LEGACY_COUNTERFACTUAL red=%g UNORM_white=1 overshootReproduced=1\n",actual[0]);before->Release();
        ok(device->BeginScene());ok(skyColor.convertWorld(device,legacyTarget,multisampled,skyCopy,skyCopySurface,W,H,80,80));ok(device->EndScene());
    }
    skyDraw(constant,true);assert(std::fabs(actual[0]-(.25f+.75f*.0331048f))<.002f&&std::fabs(actual[1]-(.25f+.75f*.132868f))<.002f);++cases;
    Image splitDepth{W,H,D3DFMT_R32F,4,std::vector<unsigned char>(W*H*4)};
    for(unsigned y=0;y<H;++y)for(unsigned x=0;x<W;++x){float value=y<H/3?1.f:y<2*H/3?.9985f:.5f;std::memcpy(splitDepth.pixels.data()+(y*W+x)*4,&value,4);}
    auto* split=texture(device,splitDepth);const float skyRed=actual[0];
    ok(device->BeginScene());ok(frame.prepareLegacy(device,white,split,multisampled,W,H,0,.94f,settings));ok(device->EndScene());
    sample(device,frame.surface(),readback,actual,W/2,H/6);assert(std::fabs(actual[0]-skyRed)<.002f);
    // Actual captured horizon depth: beyond .94, but still opaque geometry.
    sample(device,frame.surface(),readback,actual,W/2,H/2);assert(std::fabs(actual[0]-1)<.002f);++cases;
    sample(device,frame.surface(),readback,actual,W/2,3*H/4);assert(std::fabs(actual[0]-1)<.002f);++cases;
    // Failed world composition can leave its output partially overwritten.
    // Recover from the retained sky resolve without copying that output again.
    ok(device->BeginScene());ok(frame.prepareLegacy(device,white,split,multisampled,W,H,0,.94f,settings,nullptr,false));ok(device->EndScene());
    ok(device->ColorFill(multisampled,nullptr,0));
    ok(device->BeginScene());ok(frame.prepareLegacy(device,white,split,frame.surface(),W,H,0,.94f,settings));ok(device->EndScene());
    sample(device,frame.surface(),readback,actual,W/2,H/6);assert(std::fabs(actual[0]-skyRed)<.002f);++cases;
    sample(device,frame.surface(),readback,actual,W/2,H/2);assert(std::fabs(actual[0]-1)<.002f);++cases;
    sample(device,frame.surface(),readback,actual,W/2,3*H/4);assert(std::fabs(actual[0]-1)<.002f);++cases;
    split->Release();skyCopySurface->Release();skyCopy->Release();skyColor.reset();
    // On-demand SDR copies match the former MRT mirror even with MSAA 4.
    fill(device,source,constant,grey);settings.exposure=2;settings.contrast=1.4f;settings.bloom=1;
    ok(device->BeginScene());ok(frame.finish(device,source,multisampled,settings,0,true,false));
    ok(frame.mirrorLegacy(device,legacyTarget));ok(device->EndScene());
    IDirect3DSurface9* legacyResolved=nullptr;ok(device->CreateRenderTarget(W,H,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,&legacyResolved,nullptr));
    ok(device->StretchRect(legacyTarget,nullptr,legacyResolved,nullptr,D3DTEXF_NONE));ok(device->GetRenderTargetData(legacyResolved,legacyRead));ok(legacyRead->LockRect(&bytes,nullptr,D3DLOCK_READONLY));
    const DWORD mirrored=*static_cast<DWORD*>(bytes.pBits);ok(legacyRead->UnlockRect());assert((mirrored&0xffffff)==0x767676);++cases;
    legacyResolved->Release();
    legacyTarget->Release();legacyRead->Release();multisampled->Release();
    frame.reset();white->Release();spot->Release();constant->Release();source->Release();destination->Release();readback->Release();scalar->Release();device->Release();api->Release();FreeLibrary(module);DestroyWindow(window);
    std::printf("HDR_FRAME_GPU_PASS cases=%u headroom=1 hue=1 diffuseStable=1 legacyExpansion=1 exposureT90=2/30/60/144fps exposureBounds=1 peakBloomUiIndependent=1 worldFogMaterialHeadroom=1 expansionDoesNotBoostLighting=1 fixedFunction=1\n",cases);
}
