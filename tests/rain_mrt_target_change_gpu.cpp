// The rain mask's render target 1 (rainMrtBegin) is unbound before the game changes
// its targets. While it is bound, a game SetRenderTarget or SetDepthStencilSurface must
// not leave the mask attached to the new targets, and a render target 1 the game binds
// itself must survive the next draw's unbind.
#undef NDEBUG
#define NORTHLIGHT_WATER 1
#include "../src/proxy/renderer.cpp"
#include <cassert>
static void must(HRESULT hr){if(FAILED(hr))std::printf("HRESULT=%08lx\n",(unsigned long)hr);assert(SUCCEEDED(hr));}
struct PlainDevice:ForwardIDirect3DDevice9 {using ForwardIDirect3DDevice9::ForwardIDirect3DDevice9;};
struct PipelineOffTest {
 static bool retainedRain(Device& d){
  auto* ext=d.ext;
  IDirect3DTexture9 *color=nullptr,*rain=nullptr,*liquid=nullptr;
  IDirect3DSurface9 *target=nullptr,*read=nullptr;
  must(ext->CreateTexture(64,64,1,D3DUSAGE_RENDERTARGET,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&color,nullptr));
  must(ext->CreateTexture(64,64,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&rain,nullptr));
  must(ext->CreateTexture(64,64,1,0,D3DFMT_G32R32F,D3DPOOL_MANAGED,&liquid,nullptr));
  must(ext->CreateRenderTarget(64,64,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,&target,nullptr));
  must(ext->CreateOffscreenPlainSurface(64,64,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,&read,nullptr));
  IDirect3DSurface9* layer=nullptr;must(color->GetSurfaceLevel(0,&layer));
  must(ext->ColorFill(layer,nullptr,D3DCOLOR_ARGB(0,128,0,0)));layer->Release();
  D3DLOCKED_RECT coverage{},water{};
  must(rain->LockRect(0,&coverage,nullptr,0));must(liquid->LockRect(0,&water,nullptr,0));
  for(unsigned y=0;y<64;++y){
   auto* maskRow=reinterpret_cast<DWORD*>(static_cast<char*>(coverage.pBits)+y*coverage.Pitch);
   auto* liquidRow=reinterpret_cast<float*>(static_cast<char*>(water.pBits)+y*water.Pitch);
   for(unsigned x=0;x<64;++x){
    maskRow[x]=x<48?D3DCOLOR_ARGB(0,128,0,0):0;
    liquidRow[x*2]=x>=32&&x<48?0.f:12.f;
    liquidRow[x*2+1]=x<16?1.f:2.f;
   }
  }
  must(rain->UnlockRect(0));must(liquid->UnlockRect(0));
  d.width=d.height=64;
  bool pass=true;
  for(bool proceduralOnly:{false,true}){
   must(ext->ColorFill(target,nullptr,D3DCOLOR_ARGB(255,0,0,160)));
   must(ext->BeginScene());
   d.restoreTideglassRain(target,rain,liquid,color,false,0,proceduralOnly);
   must(ext->EndScene());must(ext->GetRenderTargetData(target,read));
   D3DLOCKED_RECT image{};must(read->LockRect(&image,nullptr,D3DLOCK_READONLY));
   const auto* row=reinterpret_cast<const DWORD*>(static_cast<const char*>(image.pBits)+32*image.Pitch);
   const auto blend=[](DWORD pixel){return ((pixel>>16)&255)==128&&std::abs(int(pixel&255)-80)<=1&&(pixel>>24)==255;};
   pass&=(proceduralOnly?row[8]==0xff0000a0:blend(row[8]))&&blend(row[24])&&row[40]==0xff0000a0&&row[56]==0xff0000a0;
   must(read->UnlockRect());
  }
  for(auto* t:{color,rain,liquid})t->Release();target->Release();read->Release();
  return pass;
 }
 static IDirect3DSurface9* boundTarget(Device& d,DWORD index){
  IDirect3DSurface9* s=nullptr;const HRESULT hr=d.ext->GetRenderTarget(index,&s);if(FAILED(hr))return nullptr;if(s)s->Release();return s; // identity only
 }
 // The state rainMrtBegin leaves: the mask on render target 1, rainMrtBound set.
 static void bindRainMask(Device& d,IDirect3DSurface9* mask){must(d.ext->SetRenderTarget(1,mask));d.rainMrtBound=true;assert(boundTarget(d,1)==mask);}
 static unsigned run(Device& d,unsigned renderTargets){
  auto* ext=d.ext;unsigned failures=0;
  auto check=[&](const char* name,bool ok){std::printf("%s %s\n",ok?"PASS":"FAIL",name);failures+=!ok;};
  IDirect3DSurface9* mask=nullptr;must(ext->CreateRenderTarget(64,64,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,&mask,nullptr));
  IDirect3DSurface9 *gameTarget=nullptr,*gameExtra=nullptr,*gameDepth=nullptr,*back=nullptr,*depth=nullptr; // the game's (wrapped) objects
  must(d.CreateRenderTarget(64,64,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,&gameTarget,nullptr));
  must(d.CreateRenderTarget(64,64,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,&gameExtra,nullptr));
  must(d.CreateDepthStencilSurface(64,64,D3DFMT_D24S8,D3DMULTISAMPLE_NONE,0,FALSE,&gameDepth,nullptr));
  must(d.GetRenderTarget(0,&back));must(d.GetDepthStencilSurface(&depth));
  // 1. The game switches render target 0 between two rain draws.
  bindRainMask(d,mask);must(d.SetRenderTarget(0,gameTarget));
  check("SetRenderTarget(0): the rain mask is no longer bound as render target 1",boundTarget(d,1)==nullptr);
  check("SetRenderTarget(0): rainMrtBound cleared",!d.rainMrtBound);
  d.rainMrtUnbind();must(d.SetRenderTarget(0,back));
  // 2. The game switches the depth stencil between two rain draws.
  bindRainMask(d,mask);must(d.SetDepthStencilSurface(gameDepth));
  check("SetDepthStencilSurface: the rain mask is no longer bound as render target 1",boundTarget(d,1)==nullptr);
  check("SetDepthStencilSurface: rainMrtBound cleared",!d.rainMrtBound);
  d.rainMrtUnbind();must(d.SetDepthStencilSurface(depth));
  // 3. The game binds its own render target 1; the next draw's unbind (drawHook: rainMrtBound && !rainBlend) must keep it.
  bindRainMask(d,mask);must(d.SetRenderTarget(1,gameExtra));d.rainMrtUnbind();
  check("SetRenderTarget(1): the game's render target 1 survives the next unbind",boundTarget(d,1)==d.mirrorResources.unwrap(gameExtra));
  must(d.SetRenderTarget(1,nullptr));
  // 4. Without the rain mask bound nothing changes: the game's own render target 1 stays across a render target 0 change.
  must(d.SetRenderTarget(1,gameExtra));must(d.SetRenderTarget(0,gameTarget));
  check("no mask bound: SetRenderTarget(0) keeps the game's render target 1",boundTarget(d,1)==d.mirrorResources.unwrap(gameExtra));
  must(d.SetRenderTarget(0,back));must(d.SetRenderTarget(1,nullptr));
  if(renderTargets>=3){
   IDirect3DSurface9* foreground=nullptr;
   must(ext->CreateRenderTarget(64,64,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,&foreground,nullptr));
   bindRainMask(d,mask);must(ext->SetRenderTarget(2,foreground));d.rainColorBound=true;
   must(d.SetRenderTarget(0,gameTarget));
   check("target change unbinds both rain attachments",boundTarget(d,1)==nullptr&&boundTarget(d,2)==nullptr&&!d.rainColorBound);
   must(d.SetRenderTarget(2,gameExtra));d.rainMrtUnbind();
   check("native slot 2 survives rain unbind",boundTarget(d,2)==d.mirrorResources.unwrap(gameExtra));
   must(d.SetRenderTarget(2,nullptr));foreground->Release();
  }
  check("premultiplied rain survives replaced water and leaves cleared coverage or opaque pixels alone",retainedRain(d));
  for(auto* s:{gameTarget,gameExtra,gameDepth,back,depth})s->Release();mask->Release();
  return failures;
 }
};
int main(int argc,char** argv){assert(argc==3);std::setvbuf(stdout,nullptr,_IONBF,0);assert(MultiByteToWideChar(CP_UTF8,0,argv[2],-1,rootPath,MAX_PATH));
 auto window=CreateWindowW(L"STATIC",L"",WS_POPUP,0,0,64,64,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);assert(window);
 auto module=LoadLibraryA(argv[1]);assert(module);auto create=reinterpret_cast<IDirect3D9*(WINAPI*)(UINT)>(reinterpret_cast<void*>(GetProcAddress(module,"Direct3DCreate9")));auto* api=create(D3D_SDK_VERSION);assert(api);
 D3DPRESENT_PARAMETERS pp{};pp.Windowed=TRUE;pp.hDeviceWindow=window;pp.BackBufferWidth=pp.BackBufferHeight=64;pp.BackBufferFormat=D3DFMT_X8R8G8B8;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;pp.EnableAutoDepthStencil=TRUE;pp.AutoDepthStencilFormat=D3DFMT_D24S8;
 auto created=pp;IDirect3DDevice9* raw=nullptr;must(api->CreateDevice(0,D3DDEVTYPE_HAL,window,D3DCREATE_HARDWARE_VERTEXPROCESSING|D3DCREATE_FPU_PRESERVE,&created,&raw));
 D3DCAPS9 caps{};must(raw->GetDeviceCaps(&caps));
 if(caps.NumSimultaneousRTs<2){std::printf("RAIN_MRT_TARGET_CHANGE_SKIP backend=%s simultaneousRTs=%lu\n",argv[1],(unsigned long)caps.NumSimultaneousRTs);raw->Release();api->Release();return 0;}
 PlainDevice plain(raw);NorthlightHdr::Presentation presentation;presentation.logical=pp;presentation.settings.requested=false;raw->AddRef();
 auto* proxy=new Device(&plain,api,presentation);const unsigned failures=PipelineOffTest::run(*proxy,caps.NumSimultaneousRTs);proxy->Release();raw->Release();
 api->Release();FreeLibrary(module);DestroyWindow(window);
 if(failures){std::printf("RAIN_MRT_TARGET_CHANGE_FAIL backend=%s failures=%u\n",argv[1],failures);return 1;}
 std::printf("RAIN_MRT_TARGET_CHANGE_PASS backend=%s\n",argv[1]);return 0;
}
