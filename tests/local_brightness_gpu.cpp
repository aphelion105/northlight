// Hidden-device production compositor check; no game or timing queries.
#define main northlight_unused_composite_replay
#include "composite_distance_gpu.cpp"
#undef main
#include <array>
#include <map>
static Image solid(float r,float g=0,float b=0,float a=0){
    Image im{1,1,D3DFMT_A32B32G32R32F,16,std::vector<unsigned char>(16)};
    const float p[]={r,g,b,a};std::memcpy(im.pixels.data(),p,16);return im;
}
int main(int argc,char** argv){
    assert(argc==3||argc==5);const bool archived=argc==5;constexpr unsigned N=4;
    WNDCLASSW wc{};wc.lpfnWndProc=DefWindowProcW;wc.lpszClassName=L"NorthlightBrightnessOracle";wc.hInstance=GetModuleHandleW(nullptr);assert(RegisterClassW(&wc));
    auto window=CreateWindowExW(0,wc.lpszClassName,L"",WS_OVERLAPPED,0,0,N,N,nullptr,nullptr,wc.hInstance,nullptr);assert(window);
    auto module=LoadLibraryA(argv[2]);assert(module);auto create=reinterpret_cast<IDirect3D9*(WINAPI*)(UINT)>(GetProcAddress(module,"Direct3DCreate9"));assert(create);auto api=create(D3D_SDK_VERSION);assert(api);
    D3DPRESENT_PARAMETERS pp{};pp.Windowed=TRUE;pp.hDeviceWindow=window;pp.BackBufferWidth=pp.BackBufferHeight=N;pp.BackBufferFormat=D3DFMT_X8R8G8B8;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;
    IDirect3DDevice9* d=nullptr;ok(api->CreateDevice(0,D3DDEVTYPE_HAL,window,D3DCREATE_HARDWARE_VERTEXPROCESSING|D3DCREATE_FPU_PRESERVE,&pp,&d));
    IDirect3DPixelShader9* shaders[5]{};
    for(unsigned i=0;i<(archived?3u:2u);++i){auto code=read(i==2?argv[3]:std::string(argv[1])+(i?"/WorldUnlitComposite.bin":"/WorldComposite.bin"));ok(d->CreatePixelShader(reinterpret_cast<const DWORD*>(code.data()),&shaders[i]));}
    if(archived){auto code=read(argv[4]);ok(d->CreatePixelShader(reinterpret_cast<const DWORD*>(code.data()),&shaders[4]));}
    {auto code=read(std::string(argv[1])+"/WorldPrelitComposite.bin");ok(d->CreatePixelShader(reinterpret_cast<const DWORD*>(code.data()),&shaders[3]));}
    for(unsigned s=0;s<16;++s){for(auto k:{D3DSAMP_MINFILTER,D3DSAMP_MAGFILTER})ok(d->SetSamplerState(s,k,D3DTEXF_POINT));ok(d->SetSamplerState(s,D3DSAMP_MIPFILTER,D3DTEXF_NONE));for(auto k:{D3DSAMP_ADDRESSU,D3DSAMP_ADDRESSV})ok(d->SetSamplerState(s,k,D3DTADDRESS_CLAMP));ok(d->SetSamplerState(s,D3DSAMP_SRGBTEXTURE,FALSE));}
    ok(d->SetDepthStencilSurface(nullptr));ok(d->SetVertexShader(nullptr));ok(d->SetFVF(D3DFVF_XYZRHW|D3DFVF_TEX1));
    for(auto k:{D3DRS_ZENABLE,D3DRS_ZWRITEENABLE,D3DRS_ALPHATESTENABLE,D3DRS_ALPHABLENDENABLE,D3DRS_FOGENABLE,D3DRS_SRGBWRITEENABLE,D3DRS_SCISSORTESTENABLE})ok(d->SetRenderState(k,FALSE));
    ok(d->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE));ok(d->SetRenderState(D3DRS_COLORWRITEENABLE,15));
    // Every original draw retains its 4x4 block and the same sampled pixel.
    // Pack the blocks below the minimum SM3 texture-size limit; read once.
    constexpr unsigned Rows=1512,RowsPerStrip=128,Columns=8;
    constexpr unsigned Width=N*Columns*((Rows+RowsPerStrip-1)/RowsPerStrip),Height=N*RowsPerStrip;
    IDirect3DSurface9 *target=nullptr,*staging=nullptr;ok(d->CreateRenderTarget(Width,Height,D3DFMT_A16B16G16R16F,D3DMULTISAMPLE_NONE,0,FALSE,&target,nullptr));ok(d->CreateOffscreenPlainSurface(Width,Height,D3DFMT_A16B16G16R16F,D3DPOOL_SYSTEMMEM,&staging,nullptr));ok(d->SetRenderTarget(0,target));
    std::map<std::vector<unsigned char>,IDirect3DTexture9*> owned;
    auto bind=[&](unsigned slot,Image im){auto& t=owned[im.pixels];if(!t)t=texture(d,im);ok(d->SetTexture(slot,t));};
    auto clearInputs=[&]{for(unsigned s=0;s<16;++s)ok(d->SetTexture(s,nullptr));};
    auto draw=[&](unsigned shader,unsigned row,unsigned column){const float x=float((row/RowsPerStrip*Columns+column)*N),y=float(row%RowsPerStrip*N);
        const Vertex quad[]={{x-.5f,y-.5f,0,1,0,0},{x+N-.5f,y-.5f,0,1,1,0},{x-.5f,y+N-.5f,0,1,0,1},{x+N-.5f,y+N-.5f,0,1,1,1}};
        ok(d->SetPixelShader(shaders[shader]));ok(d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,quad,sizeof(Vertex)));};
    struct Check {const float* surface;float power,correction;bool neutral,negative;float original[3],color[3],room[3],expected[3],prelitExpected[3];};
    std::vector<Check> checks;checks.reserve(Rows);ok(d->BeginScene());
    unsigned cases=0,negativeControls=0,neutralControls=0,prelitControls=0,prelitDarkControls=0,prelitLocalControls=0;float maxError=0;
    // Explicit authored receiver colours, not reconstructed screenshot geometry.
    const float surfaces[][3]={{0,0,0},{.08f,.04f,.01f},{.72f,.30f,.035f},{.84f,.41f,.05f},{.95f,.9f,.75f},{1,1,1}};
    for(const auto& surface:surfaces)for(float baseline:{.15f,.6f})for(float transmittance:{0.f,.35f,1.f})for(float ao:{.4f,1.f})for(float correction:{-.1f,0.f,.2f})for(float power:{0.f,.001f,.1f,1.f,4.f,32.f,512.f}){
        clearInputs();const float nearZ=.2f,farZ=1000,nd=farZ/(farZ-nearZ)*(1-nearZ/10);
        float c[82][4]{};c[0][0]=c[0][1]=1.f/N;c[0][2]=nearZ;c[0][3]=farZ;c[1][0]=c[1][1]=c[1][2]=c[2][0]=1;c[25][1]=transmittance;c[25][2]=c[25][3]=1;
        for(unsigned k=0;k<3;++k){c[26][k]=.1f;c[18][k]=baseline;}c[33][0]=c[33][1]=c[33][2]=c[33][3]=N;ok(d->SetPixelShaderConstantF(0,c[0],82));
        bind(0,solid(surface[0],surface[1],surface[2],.375f));bind(1,solid(nd));bind(2,solid(0));bind(3,solid(power,power*.65f,power*.08f));bind(8,solid(correction,correction,correction));bind(9,solid(0,0,0,1));bind(10,solid(0,0,0,ao));bind(11,solid(0));bind(12,solid(baseline,baseline,baseline));bind(13,solid(0));bind(14,solid(0));bind(15,solid(10));
        // Strip native fog before decoding. Compute common RGB headroom in linear
        // light, then encode both the relit and prelit expectations independently.
        auto decode=[](double x){return x<.04045?x/12.92:std::pow((x+.055)/1.055,2.4);};
        auto encode=[](double x){return x<.0031308?12.92*x:1.055*std::pow(x,1./2.4)-.055;};
        double diffuse[3],base[3],lit[3],room[3],lamp[3],peak=0;
        for(unsigned k=0;k<3;++k){
            const double clear=decode(std::max(0.,double(surface[k])-(1-transmittance)*.1));
            diffuse[k]=ao*clear;
            base[k]=decode(surface[k])-clear+diffuse[k];
            peak=std::max(peak,diffuse[k]);
        }
        double ratio=0,prelitRatio=0;
        const double divisor=std::max(double(baseline),peak/std::max(double(transmittance),1e-5));
        for(unsigned k=0;k<3;++k){
            const double albedo=transmittance>0?diffuse[k]/divisor:0;
            lit[k]=base[k]+std::max(albedo*correction,-.45*diffuse[k]);
            room[k]=std::max(1.-lit[k],0.);
            lamp[k]=albedo*power*(k==0?1.:k==1?.65:.08);
            ratio=std::max(ratio,lamp[k]/std::max(room[k],.00001));
            prelitRatio=std::max(prelitRatio,lamp[k]/std::max(1.-base[k],.00001));
        }
        const unsigned row=unsigned(checks.size());draw(0,row,0);draw(3,row,1);
        Check check{};check.surface=surface;check.power=power;check.correction=correction;
        for(unsigned k=0;k<3;++k){
            check.original[k]=encode(base[k]);check.color[k]=encode(lit[k]);check.room[k]=encode(lit[k]+room[k])-encode(lit[k]);
            check.expected[k]=encode(lit[k]+std::min(room[k],lamp[k]/(1+ratio)));
            check.prelitExpected[k]=encode(base[k]+std::min(1.-base[k],lamp[k]/(1+prelitRatio)));
        }
        check.neutral=power==0;
        check.negative=power==32&&surface[0]==.72f&&transmittance==1&&ao==1&&correction==0;
        if(archived&&(check.neutral||check.negative)){
            // Both historical shaders use the original encoded-lighting ABI.
            draw(2,row,2);draw(4,row,6);
        }
        if(check.neutral){
            // A disabled local-light pass must ignore even a saturated stale texture.
            c[80][1]=1;ok(d->SetPixelShaderConstantF(80,c[80],1));
            bind(3,solid(512,333,41));draw(0,row,7);
        }
        // The same extreme source must leave unlit, sky and water receivers alone.
        if(power==512&&correction==0){
            draw(1,row,3);
            bind(1,solid(1));draw(0,row,4);
            bind(1,solid(nd));bind(11,solid(5,1));c[30][0]=1;ok(d->SetPixelShaderConstantF(30,c[30],1));draw(0,row,5);
        }
        checks.push_back(check);
    }
    assert(checks.size()==Rows);ok(d->EndScene());ok(d->GetRenderTargetData(target,staging));D3DLOCKED_RECT lock{};ok(staging->LockRect(&lock,nullptr,D3DLOCK_READONLY));
    auto pixel=[&](unsigned row,unsigned column){const unsigned x=(row/RowsPerStrip*Columns+column)*N+1,y=row%RowsPerStrip*N+1;
        const auto* data=static_cast<const char*>(lock.pBits)+y*lock.Pitch+x*8;std::array<float,4> p{};
        for(unsigned k=0;k<4;++k){std::uint16_t h;std::memcpy(&h,data+k*2,2);p[k]=half(h);}return p;};
    auto equalBlock=[&](unsigned row,unsigned left,unsigned right){
        for(unsigned y=0;y<N;++y){
            const auto* strip=static_cast<const char*>(lock.pBits)+(row%RowsPerStrip*N+y)*lock.Pitch
                              +row/RowsPerStrip*Columns*N*8;
            assert(!std::memcmp(strip+left*N*8,strip+right*N*8,N*8));
        }
    };
    for(unsigned row=0;row<checks.size();++row){const auto& check=checks[row];const auto p=pixel(row,0),prelit=pixel(row,1);
        for(unsigned k=0;k<3;++k){const float expected=check.expected[k];maxError=std::max(maxError,std::fabs(p[k]-expected));assert(std::isfinite(p[k])&&std::fabs(p[k]-expected)<.0015f);assert(p[k]<=check.color[k]+check.room[k]+.001f&&p[k]>=check.color[k]-.001f);if(check.surface[k]==0)assert(p[k]==0);}
        assert(p[3]==.375f);++cases;
        for(unsigned k=0;k<3;++k){assert(std::fabs(prelit[k]-check.prelitExpected[k])<.0015f);
            if(check.power==0&&check.correction<0&&prelit[k]>p[k]+.005f)++prelitDarkControls;
            if(check.power>0&&prelit[k]>check.original[k]+.001f)++prelitLocalControls;}
        assert(prelit[3]==.375f);++prelitControls;
        if(check.neutral){
            equalBlock(row,0,7);
            if(archived)equalBlock(row,2,6);
            ++neutralControls;
        }
        if(check.negative){
            assert(p[0]>check.surface[0]&&p[0]<1);
            if(archived)assert(pixel(row,2)[0]>1&&pixel(row,6)[0]<.86f);
            ++negativeControls;
        }
        if(check.power==512&&check.correction==0){const auto unlit=pixel(row,3),sky=pixel(row,4),water=pixel(row,5);
            for(unsigned k=0;k<3;++k){assert(std::fabs(unlit[k]-check.surface[k])<.001f);assert(std::fabs(sky[k]-check.surface[k])<.001f);assert(std::fabs(water[k]-check.surface[k])<.001f);}}
    }ok(staging->UnlockRect());
    assert(negativeControls==2&&neutralControls==216);
    assert(prelitDarkControls&&prelitLocalControls&&prelitControls==cases);
    std::printf("PRELIT_WMO_PASS cases=%u oldDarkeningControls=%u shadowedLocalLightControls=%u AO_retained native_fog_retained no_global_exposure_floor\n",prelitControls,prelitDarkControls,prelitLocalControls);
    std::printf("LOCAL_BRIGHTNESS_PASS cases=%u maxError=%g headroomControls=%u exactNoLampControls=%u archived=%u gameLaunched=0 timingQueries=0\n",cases,maxError,negativeControls,neutralControls,unsigned(archived));
    clearInputs();for(auto& entry:owned)entry.second->Release();d->SetPixelShader(nullptr);for(auto shader:shaders)if(shader)shader->Release();staging->Release();target->Release();d->Release();api->Release();FreeLibrary(module);DestroyWindow(window);UnregisterClassW(wc.lpszClassName,wc.hInstance);
    return 0;
}
