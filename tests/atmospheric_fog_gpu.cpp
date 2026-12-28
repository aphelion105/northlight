// Hidden D3D9 device, production bytecode, homogeneous-medium analytic oracle.
#define main water_endpoint_unused_main
#include "water_fog_endpoint_gpu.cpp"
#undef main
#include <array>
#include "forever_atmosphere.h"

static Image rgba(float r,float g,float b,float a){
    Image v{1,1,D3DFMT_A32B32G32R32F,16,std::vector<unsigned char>(16)};
    const float p[]={r,g,b,a};std::memcpy(v.pixels.data(),p,16);return v;
}
int main(int argc,char** argv){
    assert(argc==3);constexpr unsigned size=8;
    WNDCLASSW wc{};wc.lpfnWndProc=DefWindowProcW;wc.lpszClassName=L"NorthlightAtmosphericFogOracle";wc.hInstance=GetModuleHandleW(nullptr);assert(RegisterClassW(&wc));
    HWND window=CreateWindowExW(0,wc.lpszClassName,L"",WS_OVERLAPPED,0,0,64,64,nullptr,nullptr,wc.hInstance,nullptr);assert(window);
    HMODULE module=LoadLibraryA(argv[2]);assert(module);
    auto create=reinterpret_cast<IDirect3D9*(WINAPI*)(UINT)>(reinterpret_cast<void*>(GetProcAddress(module,"Direct3DCreate9")));assert(create);
    auto api=create(D3D_SDK_VERSION);assert(api);
    D3DPRESENT_PARAMETERS pp{};pp.Windowed=TRUE;pp.hDeviceWindow=window;pp.BackBufferWidth=pp.BackBufferHeight=64;pp.BackBufferFormat=D3DFMT_X8R8G8B8;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;
    IDirect3DDevice9* d=nullptr;ok(api->CreateDevice(0,D3DDEVTYPE_HAL,window,D3DCREATE_HARDWARE_VERTEXPROCESSING|D3DCREATE_FPU_PRESERVE,&pp,&d));
    IDirect3DSurface9 *target=nullptr,*staging=nullptr;
    ok(d->CreateRenderTarget(size,size,D3DFMT_A32B32G32R32F,D3DMULTISAMPLE_NONE,0,FALSE,&target,nullptr));
    ok(d->CreateOffscreenPlainSurface(size,size,D3DFMT_A32B32G32R32F,D3DPOOL_SYSTEMMEM,&staging,nullptr));
    ok(d->SetRenderTarget(0,target));ok(d->SetDepthStencilSurface(nullptr));ok(d->SetFVF(D3DFVF_XYZRHW|D3DFVF_TEX1));
    ok(d->SetRenderState(D3DRS_ZENABLE,FALSE));ok(d->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE));ok(d->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE));
    D3DVIEWPORT9 vp={0,0,size,size,0,1};ok(d->SetViewport(&vp));
    Vertex quad[]={{-.5f,-.5f,0,1,0,0},{size-.5f,-.5f,0,1,1,0},{-.5f,size-.5f,0,1,0,1},{size-.5f,size-.5f,0,1,1,1}};
    std::array<IDirect3DTexture9*,16> textures{};
    auto bind=[&](unsigned slot,const Image& im){ok(d->SetTexture(slot,nullptr));if(textures[slot])textures[slot]->Release();textures[slot]=texture(d,im);ok(d->SetTexture(slot,textures[slot]));};
    for(unsigned s=0;s<16;++s){
        bind(s,rgba(1,1,1,1));
        for(auto state:{D3DSAMP_MINFILTER,D3DSAMP_MAGFILTER})ok(d->SetSamplerState(s,state,D3DTEXF_POINT));
        ok(d->SetSamplerState(s,D3DSAMP_MIPFILTER,D3DTEXF_NONE));ok(d->SetSamplerState(s,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP));ok(d->SetSamplerState(s,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP));
    }
    IDirect3DVolumeTexture9* volume=nullptr;ok(d->CreateVolumeTexture(1,1,1,1,0,D3DFMT_L8,D3DPOOL_MANAGED,&volume,nullptr));
    D3DLOCKED_BOX vb{};ok(volume->LockBox(0,&vb,nullptr,0));*static_cast<unsigned char*>(vb.pBits)=255;ok(volume->UnlockBox(0));
    unsigned cases=0;double maximum=0;
    for(const char* entry:{"ForeverFog","ForeverFogActor","ForeverFogTransition","ForeverFogActorTransition","WorldFog","WorldFogActor","WorldFogActorTiled","MoonFloorFog","MoonFloorFogActor","MoonFloorFogActorTiled"}){
        const auto code=read(std::string(argv[1])+"/"+entry+".bin");IDirect3DPixelShader9* shader=nullptr;
        ok(d->CreatePixelShader(reinterpret_cast<const DWORD*>(code.data()),&shader));ok(d->SetPixelShader(shader));
        const bool floor=std::string(entry).find("MoonFloor")==0;
        const bool imported=std::string(entry).find("Forever")==0;
        ok(d->SetTexture(14,imported?static_cast<IDirect3DBaseTexture9*>(volume):textures[14]));
        if(imported){
            // A phase function redistributes unit incident energy over 4*pi sr.
            // Integrate the production shader, independently of its HG formula.
            constexpr double pi=3.14159265358979323846;
            constexpr unsigned samples=96;
            float c[116][4]{};c[89][0]=c[89][1]=1;
            c[0][0]=c[0][1]=1.f/size;c[0][2]=.5f;c[0][3]=1000;
            c[1][0]=c[1][1]=1e12f;c[1][2]=1;c[2][0]=1;
            c[3][1]=c[4][2]=c[5][0]=1;c[6][3]=1;c[15][2]=20;
            c[14][2]=.5f;c[14][3]=1;c[21][0]=1;c[27][0]=1;
            c[31][0]=c[31][1]=-256;c[31][2]=1.f/512;
            bind(1,rgba(1000.f/999.5f*(1-.5f/100),0,0,0));
            bind(3,rgba(1,0,0,0));bind(13,rgba(0,0,0,1.25f));
            for(float g:{-.9f,-.5f,0.f,.5f,.9f}){
                NorthlightForever::Frame f;auto& l=f.layer[0];
                l.p[1]=.52f;l.flag[3]=1;l.p[9]=1;l.p[10]=g;
                for(float& color:l.color[0])color=1;
                float bank[38][4];NorthlightForever::constants(f,bank,128,1);
                ok(d->SetPixelShaderConstantF(116,bank[0],38));
                double energy=0;
                for(unsigned i=0;i<samples;++i){
                    // Gauss-Legendre quadrature resolves the narrow forward lobe.
                    double mu=std::cos(pi*(i+.75)/(samples+.5)),derivative=0;
                    for(unsigned iteration=0;iteration<16;++iteration){
                        double p=1,previous=0;
                        for(unsigned n=1;n<=samples;++n){const double next=((2*n-1)*mu*p-(n-1)*previous)/n;previous=p;p=next;}
                        derivative=samples*(mu*p-previous)/(mu*mu-1);
                        const double step=p/derivative;mu-=step;if(std::abs(step)<1e-14)break;
                    }
                    const double weight=2/((1-mu*mu)*derivative*derivative);
                    c[16][0]=float(mu);c[16][1]=float(std::sqrt(1-mu*mu));
                    ok(d->SetPixelShaderConstantF(0,c[0],116));
                    ok(d->BeginScene());ok(d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,quad,sizeof(Vertex)));ok(d->EndScene());
                    ok(d->GetRenderTargetData(target,staging));D3DLOCKED_RECT lock{};
                    ok(staging->LockRect(&lock,nullptr,D3DLOCK_READONLY));float value[4];std::memcpy(value,lock.pBits,16);ok(staging->UnlockRect());
                    if(!std::isfinite(value[0])||std::abs(value[3]-std::exp(-.52))>4e-4){std::fprintf(stderr,"FAIL %s energy probe extinction\n",entry);return 1;}
                    energy+=2*pi*weight*value[0]/(1-value[3]);
                }
                if(!std::isfinite(energy)||std::abs(energy-1)>4e-4){std::fprintf(stderr,"FAIL %s phase integral g=%g actual=%.9g expected=1\n",entry,g,energy);return 1;}
                ++cases;
            }
        }
        for(float g:{0.f,.9f,-.5f})for(float cosine:{-1.f,0.f,1.f})for(float height:{-1.f,2.f,20.f,160.f})for(float density:{0.f,1.f,1.3f,1.8f})for(float distance:{2.f,40.f,100.f})for(bool blocked:{false,true})for(bool moon:{false,true}){
            if(!imported&&(g!=0||cosine!=1))continue;
            if(floor&&!moon)continue; // The host selects the floor pass only for moonlight.
            const float clipNear=.5f,clipFar=1000,top=144;
            float c[116][4]{};c[89][0]=c[89][1]=1;
            c[0][0]=c[0][1]=1.f/size;c[0][2]=clipNear;c[0][3]=clipFar;
            c[1][0]=c[1][1]=1e12f;c[1][2]=1;c[2][0]=1;c[2][2]=192;c[2][3]=1.f/1024;
            c[3][1]=c[4][2]=c[5][0]=1;c[6][3]=1;c[15][2]=height;
            c[14][2]=.5f;c[14][3]=1;c[16][0]=imported?cosine:1;c[16][1]=imported?std::sqrt(1-cosine*cosine):0;c[16][3]=moon?1.f:0.f;
            const float direct[]={.7f,.9f,.35f},ambient[]={.2f,.25f,.15f};std::memcpy(c[17],direct,12);std::memcpy(c[18],ambient,12);
            c[21][0]=1;c[21][1]=5.16f;c[21][2]=64;c[21][3]=128;c[22][0]=c[22][1]=c[22][2]=1;c[22][3]=.0035f*density;c[27][0]=1;
            c[31][0]=c[31][1]=-256;c[31][2]=1.f/512;c[32][2]=c[32][3]=top;
            c[33][0]=c[33][1]=size;c[33][2]=c[33][3]=size;c[58][0]=3.5f;c[58][1]=1e6f;c[59][3]=.0017f*density;
            bind(1,rgba(clipFar/(clipFar-clipNear)*(1-clipNear/distance),0,0,0));
            bind(3,rgba(blocked?0.f:1.f,0,0,0));bind(13,rgba(0,0,0,1.25f));
            ok(d->SetPixelShaderConstantF(0,c[0],116));
            if(imported){NorthlightForever::Frame f;for(unsigned layer=0;layer<3;++layer){auto& l=f.layer[layer];l.p[1]=(.52f/3)*density;l.flag[3]=1;l.flag[0]=1;l.p[9]=1;l.p[10]=g;
                for(unsigned k=0;k<3;++k){l.color[0][k]=.5f;l.color[1][k]=.25f;l.color[2][k]=.25f;}}
                float bank[38][4];NorthlightForever::constants(f,bank,128,1);ok(d->SetPixelShaderConstantF(116,bank[0],38));}

            ok(d->BeginScene());ok(d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,quad,sizeof(Vertex)));ok(d->EndScene());ok(d->GetRenderTargetData(target,staging));
            // World-plane intervals use midpoint near fading, independently enumerate
            // their covered path here; the homogeneous extinction then has a closed form.
            double path=0;for(unsigned i=0;i<49;++i){double a=i*128./48,b=std::min((i+1)*128./48,double(distance));if(a>=distance)break;if((a+b)*.5>3.5)path+=b-a;}
            const double vertical=std::clamp(1-double(height)/top,0.,1.);
            const double sigma=height>=0?.0052*density*vertical*vertical:0;
            const double transmission=std::exp(-sigma*path),phase=.03*.2775/std::pow(.0225,1.5)+.253;
            const double fade=std::clamp(double(height)/12,0.,1.);
            const double weight=blocked?0:(1-transmission)*(moon?fade*fade*(3-2*fade):1);
            const double cap=64/(64+direct[1]*5.16*phase*weight);
            D3DLOCKED_RECT lock{};ok(staging->LockRect(&lock,nullptr,D3DLOCK_READONLY));
            for(unsigned y=0;y<size;++y)for(unsigned x=0;x<size;++x){float value[4];std::memcpy(value,static_cast<char*>(lock.pBits)+y*lock.Pitch+x*16,16);
                for(unsigned k=0;k<4;++k){const double legacyExpected=k==3?transmission:ambient[k]*.35*(1-transmission)+direct[k]*5.16*phase*weight*cap;
                    // An authored homogeneous layer continues below the top terrain/WMO envelope.
                    const double it=std::exp(-.0052*density*distance);
                    const double il=std::pow((.5+.055)/1.055,2.4),ia=std::pow((.25+.055)/1.055,2.4);
                    const double expected=imported?(k==3?it:(ia+(blocked?0:il*(1-double(g)*g)/(4*3.14159265358979323846*std::pow(1+double(g)*g-2*double(g)*cosine,1.5))))*(1-it)):legacyExpected;
                    double error=std::abs(value[k]-expected);maximum=std::max(maximum,error);
                    if(!std::isfinite(value[k])||error>4e-4*std::max(1.,std::abs(expected))){std::fprintf(stderr,"FAIL %s height=%g density=%g distance=%g blocked=%d moon=%d channel=%u actual=%g expected=%g\n",entry,height,density,distance,int(blocked),int(moon),k,value[k],expected);return 1;}
                }
            }
            ok(staging->UnlockRect());++cases;
        }
        ok(d->SetPixelShader(nullptr));shader->Release();
    }
    // The same linear fog must transport the same radiance in SDR and HDR.
    // Both regional and imported fog use linear radiance, including over the sky.
    auto decode=[](double v){return v<=.04045?v/12.92:std::pow((v+.055)/1.055,2.4);};
    auto encode=[](double v){return v<=.0031308?v*12.92:1.055*std::pow(v,1/2.4)-.055;};
    unsigned compositeCases=0;
    for(const char* entry:{"WorldComposite","WorldUnlitComposite","WorldPrelitComposite","WorldCompositeHdr","WorldUnlitCompositeHdr","WorldPrelitCompositeHdr"}){
        const auto code=read(std::string(argv[1])+"/"+entry+".bin");IDirect3DPixelShader9* shader=nullptr;
        ok(d->CreatePixelShader(reinterpret_cast<const DWORD*>(code.data()),&shader));ok(d->SetPixelShader(shader));
        const bool hdr=std::string(entry).find("Hdr")!=std::string::npos;
        for(float background:{0.f,.2f,.8f})for(float strength:{0.f,.04f,1.8f})for(float transmission:{0.f,.7f,1.f})for(float depth:{.5f,1.f})for(bool rain:{false,true})for(bool imported:{false,true}){
            float c[116][4]{};c[0][0]=c[0][1]=1.f/size;c[0][2]=.2f;c[0][3]=1000;
            c[1][0]=c[1][1]=c[1][2]=c[2][0]=1;c[25][1]=c[25][2]=1;
            c[33][0]=c[33][1]=c[33][2]=c[33][3]=size;c[78][3]=imported?1.f:0.f;
            for(unsigned s=0;s<16;++s)bind(s,rgba(0,0,0,0));
            const float source[]={background,background*.6f,background*.3f},fog[]={strength,strength*.5f,strength*.2f};
            bind(0,rgba(source[0],source[1],source[2],1));bind(1,rgba(depth,0,0,0));
            if(hdr)bind(2,rgba(float(decode(source[0])),float(decode(source[1])),float(decode(source[2])),1));
            bind(9,rgba(fog[0],fog[1],fog[2],transmission));bind(10,rgba(0,0,0,1));
            bind(12,rgba(1,1,1,1));bind(7,rgba(rain?1.f:0.f,0,0,0));c[79][0]=1; // Native coverage mask.
            ok(d->SetPixelShaderConstantF(0,c[0],116));
            ok(d->BeginScene());ok(d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,quad,sizeof(Vertex)));ok(d->EndScene());
            ok(d->GetRenderTargetData(target,staging));D3DLOCKED_RECT lock{};ok(staging->LockRect(&lock,nullptr,D3DLOCK_READONLY));
            for(unsigned y=0;y<size;++y)for(unsigned x=0;x<size;++x){float value[4];std::memcpy(value,static_cast<char*>(lock.pBits)+y*lock.Pitch+x*16,16);
                for(unsigned k=0;k<3;++k){
                    const double radiance=decode(source[k])*transmission+fog[k];
                    const double expected=rain?(hdr?decode(source[k]):source[k]):hdr?radiance:encode(radiance);
                    if(!std::isfinite(value[k])||std::abs(value[k]-expected)>4e-4*std::max(1.,expected)){
                        std::fprintf(stderr,"FAIL %s fog transfer background=%g scatter=%g T=%g depth=%g rain=%d imported=%d channel=%u actual=%g expected=%g\n",entry,background,strength,transmission,depth,int(rain),int(imported),k,value[k],expected);return 1;}
                }
            }
            ok(staging->UnlockRect());++compositeCases;
        }
        ok(d->SetPixelShader(nullptr));shader->Release();
    }
    std::printf("PASS atmospheric fog GPU: %u transport + %u SDR/HDR composition cases, max error %.9g; unit phase integral, ground sunlight, blocked rays, density, finite height, near fade, moon response\n",cases,compositeCases,maximum);
    for(unsigned s=0;s<16;++s){d->SetTexture(s,nullptr);textures[s]->Release();}
    volume->Release();
    staging->Release();target->Release();d->Release();api->Release();FreeLibrary(module);DestroyWindow(window);UnregisterClassW(wc.lpszClassName,wc.hInstance);
}
