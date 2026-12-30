// Hidden device and texture helpers come from shadow_transition_gpu.cpp.
#include "host_api.h"

int main(int argc,char** argv){
    assert(argc==6);
    GPU gpu(argv[1]);
    auto* d=gpu.d;
    HMODULE core=LoadLibraryA(argv[2]);assert(core);
    auto get=reinterpret_cast<WaterHostGetAPIFn>(GetProcAddress(core,"WaterHostGetAPI"));assert(get);
    auto* api=get(kWaterHostABI,sizeof(WaterHostAPI));assert(api);
    auto* context=api->create(d,argv[3]);assert(context);
    constexpr unsigned size=64;
    constexpr DWORD stock=0x53908010;
    using F=std::array<float,4>;
    auto solid=[&](F value){return gpu.tex(rgbaImage(1,1,[&](unsigned,unsigned){return value;}));};
    IDirect3DSurface9 *target{},*staging{},*z{};
    ok(d->CreateRenderTarget(size,size,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,&target,nullptr));
    ok(d->CreateOffscreenPlainSurface(size,size,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,&staging,nullptr));
    ok(d->CreateDepthStencilSurface(size,size,D3DFMT_D24S8,D3DMULTISAMPLE_NONE,0,FALSE,&z,nullptr));
    ok(d->SetRenderTarget(0,target));ok(d->SetDepthStencilSurface(z));
    WaterFrameValues input{};
    input.cameraRelativeView[0]=input.cameraRelativeView[5]=input.cameraRelativeView[15]=1;
    input.cameraRelativeView[10]=-1;input.cameraPosition[2]=4;
    // A wide field of view includes glancing angles where the blue sky
    // reflection outweighs the darkening of wet ground.
    input.glProjection[0]=input.glProjection[5]=.25f;input.glProjection[11]=1;
    input.glProjection[10]=1.002f;input.glProjection[14]=-.2f;
    input.toLight[2]=input.daylight=1;input.fogEnd=100;
    input.fogColor=0xff2030ff;input.sunColor=input.directColor=0xffffffff;
    input.viewport={0,0,size,size,0,1};
    WaterHostPuddleResources r{};
    r.base={sizeof(r),solid({.976f,0,0,0}),z};
    r.origin[0]=r.origin[1]=-76.8f;
    r.bed=solid({0,1,0,0});
    auto* mask=solid({1,1,1,1});
    DWORD wall=0;
    auto check=[&](bool draw,bool changed){
        unsigned innerRed=0;
        auto* frame=api->copy_frame(&input,sizeof(input));assert(frame);
        WaterHostStamp stamp{};
        assert(api->begin_frame(context,frame,&stamp));api->release_frame(frame);
        ok(d->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_STENCIL,stock,1,0x80));
        if(wall){
            D3DRECT sides[]={{0,0,10,64},{54,0,64,64},{10,0,54,10},{10,54,54,64}};
            ok(d->Clear(4,sides,D3DCLEAR_TARGET,wall,1,0));
        }
        ok(d->BeginScene());
        const bool drawn=api->draw(context,stamp,WaterHostPuddles,&r.base,1)!=0;
        ok(d->EndScene());assert(drawn==draw);
        assert(api->end_frame(context));
        DWORD bits=0;ok(d->GetRenderState(D3DRS_COLORWRITEENABLE,&bits));assert(bits==15);
        ok(d->GetRenderTargetData(target,staging));
        D3DLOCKED_RECT lock{};ok(staging->LockRect(&lock,nullptr,D3DLOCK_READONLY));
        unsigned count=0,reflected=0;
        for(unsigned y=0;y<size;++y){
            const auto* row=reinterpret_cast<const DWORD*>(static_cast<const char*>(lock.pBits)+y*lock.Pitch);
            for(unsigned x=0;x<size;++x){
                assert((row[x]>>24)==(stock>>24));
                if(x>=13&&y>=13&&x<51&&y<51)innerRed+=(row[x]>>16)&255;
                count+=row[x]!=stock;
                reflected+=(row[x]&255)>(stock&255)+2;
            }
        }
        ok(staging->UnlockRect());
        std::printf("wet=%.2f changed=%u reflected=%u\n",r.wetness,count,reflected);std::fflush(stdout);
        assert(changed ? count>size && reflected>0 : count==0);
        return innerRed;
    };
    check(false,false);
    r.wetness=1;check(true,true);
    // Keep the receiver colour fixed. The same wall at view depth 3 changes
    // only its red channel. Only a reflected hit can carry it into the interior.
    auto* flat=r.base.depth;
    r.base.depth=gpu.tex(rgbaImage(size,size,[](unsigned x,unsigned y){
        const bool wall=x<10||x>=54||y<10||y>=54;
        return F{wall?1.001f-.1f/3:.976f,0,0,0};
    }));
    wall=0x530000ff;const auto dark=check(true,true);
    wall=0x53ff00ff;const auto bright=check(true,true);
    std::printf("Reflected red change %d\n",int(bright)-int(dark));
    assert(bright>dark+50);
    r.base.depth=flat;wall=0;
    for(auto** slot:{&r.actors,&r.base.nativeWater,&r.effects,&r.rainMask}){
        *slot=mask;check(true,false);*slot=nullptr;
    }
    r.emission=1;r.effects=solid({0,0,1,0});check(true,false);
    r.effects=solid({0,0,0,1});check(true,false);r.effects=nullptr;r.emission=0;
    r.nameStencil=0x80;check(true,false);r.nameStencil=0;
    input.cameraInWater=1;check(false,false);input.cameraInWater=0;
    input.cameraInSlime=1;check(false,false);input.cameraInSlime=0;
    r.bed=solid({0,0,0,0});check(true,false);
    r.bed=solid({0,1,2,1});check(true,false);
    r.bed=solid({5,1,0,0});check(true,false);
    r.bed=nullptr;check(false,false);
    // Look up at the underside of a pier. Its water lies behind the camera.
    WaterHostWorldFrame scene{};
    input.cameraRelativeView[10]=1;
    input.glProjection[0]=input.glProjection[5]=1;
    input.fogEnd=1000;
    scene.values=input;
    constexpr unsigned cells=256;
    std::vector<float> bed(cells*cells*4),shore(cells*cells*2),water(cells*cells,3.8f);
    for(unsigned i=0;i<water.size();++i){
        bed[4*i+2]=water[i];bed[4*i+3]=1;shore[2*i]=10;shore[2*i+1]=12; // Regular water, far from lava.
    }
    auto &field=scene.ground;
    field.revision=1;field.side=cells;field.nearby=3.8f;
    field.bed=bed.data();field.shore=shore.data();field.liquid=water.data();
    field.origin[0]=field.origin[1]=-76.8f;
    WaterHostCausticResources bounce{};
    bounce.base={sizeof(bounce),flat,z};bounce.target=target;
    bounce.nearMap=mask;
    bounce.projection[0][0]=bounce.projection[1][1]=.02f;
    bounce.projection[2][2]=.001f;bounce.projection[2][3]=.5f;
    auto caustics=[&](bool blockLight=false){
        auto* frame=api->copy_frame(&scene.values,sizeof(scene));assert(frame);
        WaterHostStamp stamp{};
        assert(api->begin_frame(context,frame,&stamp));api->release_frame(frame);
        ok(d->Clear(0,nullptr,D3DCLEAR_TARGET,stock,1,0));
        ok(d->BeginScene());
        if(blockLight){
            WaterHostCausticLightResources light{};
            light.base.size=sizeof(light.base);
            assert(!api->draw(context,stamp,WaterHostCausticLight,&light.base,1));
            light.base.size=sizeof(light);
            assert(api->draw(context,stamp,WaterHostCausticLight,&light.base,1));
        }
        assert(api->draw(context,stamp,WaterHostCausticBounce,&bounce.base,1));
        ok(d->EndScene());assert(api->end_frame(context));
        ok(d->GetRenderTargetData(target,staging));
        D3DLOCKED_RECT lock{};ok(staging->LockRect(&lock,nullptr,D3DLOCK_READONLY));
        unsigned brighter=0;
        for(unsigned y=0;y<size;++y){
            const auto* row=reinterpret_cast<const DWORD*>(static_cast<const char*>(lock.pBits)+y*lock.Pitch);
            for(unsigned x=0;x<size;++x){
                assert((row[x]>>24)==(stock>>24));
                brighter+=row[x]>stock;
            }
        }
        ok(staging->UnlockRect());
        std::printf("Caustic bounce illuminated %u pixels\n",brighter);
        return brighter;
    };
    assert(!caustics(true));
    assert(caustics()>size); // A frame without the optional input gets full light again.
    bounce.effects=mask;assert(!caustics());bounce.effects=nullptr;
    bounce.base.nativeWater=mask;assert(!caustics());bounce.base.nativeWater=nullptr;
    auto* blocked=solid({0,0,0,0});
    bounce.nearMap=blocked;assert(!caustics());
    bounce.nearMap=mask;
    std::memcpy(bounce.actorProjection,bounce.projection,sizeof(bounce.actorProjection));
    bounce.actorMap=blocked;assert(!caustics());
    bounce.base.size=offsetof(WaterHostCausticResources,actorMap);
    assert(caustics()>size); // An older host has no fine map.
    bounce.base.size=sizeof(bounce);
    bounce.actorMap=nullptr;
    std::vector<uint8_t> nonWater(water.size(),1);
    scene.nonWater=nonWater.data();++field.revision;assert(!caustics());
    scene.nonWater=nullptr;++field.revision;assert(caustics()>size);
    for(unsigned i=0;i<water.size();++i) bed[4*i+3]=0; // Extrapolated levels on dry ground.
    ++field.revision;assert(!caustics());

    assert(api->destroy(context));
    context=api->create(d,argv[4]);assert(context);
    // Looking through a surface, an actor in the fine map must darken
    // the same bed as the near cascade, without affecting the surface.
    auto plane=[&](float raw){
        return gpu.tex(rgbaImage(size,size,[&](unsigned,unsigned){return F{raw,0,0,0};}));
    };
    auto* opaque=plane(.976f);
    auto* surface=plane(.951f);
    for(unsigned i=0;i<water.size();++i)bed[4*i+3]=1;
    ++field.revision;
    scene.values.cameraRelativeView[10]=-1;
    scene.values.cameraPosition[2]=5.8f;
    constexpr DWORD foregroundColor=0x531d4abe;
    auto receiverBrightness=[&](bool preserveForeground=false){
        ok(d->GetRenderTargetData(target,staging));
        D3DLOCKED_RECT lock{};ok(staging->LockRect(&lock,nullptr,D3DLOCK_READONLY));
        unsigned total=0;
        for(unsigned y=0;y<size;++y){
            const auto* row=reinterpret_cast<const DWORD*>(static_cast<const char*>(lock.pBits)+y*lock.Pitch);
            for(unsigned x=0;x<size;++x){
                assert((row[x]>>24)==(stock>>24));
                if(preserveForeground)assert(row[x]==foregroundColor);
                total+=(row[x]&255)+((row[x]>>8)&255)+((row[x]>>16)&255);
            }
        }
        ok(staging->UnlockRect());
        return total;
    };
    auto above=[&](IDirect3DTexture9* nearMap,IDirect3DTexture9* actor,const WaterHostShoreMasks* foreground=nullptr,
                   bool puddles=false,IDirect3DTexture9* earlier=nullptr,bool lateColor=false){
        auto* frame=api->copy_frame(&scene.values,sizeof(scene));assert(frame);
        WaterHostStamp stamp{};
        assert(api->begin_frame(context,frame,&stamp));api->release_frame(frame);
        WaterHostResources plain{sizeof(plain),earlier?earlier:opaque,z};
        assert(api->draw(context,stamp,WaterHostHasCausticDetail,&plain,1));
        ok(d->Clear(0,nullptr,D3DCLEAR_TARGET,stock,1,0));
        ok(d->BeginScene());
        assert(api->draw(context,stamp,WaterHostBeforeLiquid,&plain,1));
        if(puddles){
            WaterHostPuddleResources rain{};
            rain.base={sizeof(rain),opaque,z};
            rain.wetness=1;
            assert(api->draw(context,stamp,WaterHostPuddles,&rain.base,1));
        }
        if(lateColor)ok(d->Clear(0,nullptr,D3DCLEAR_TARGET,foregroundColor,1,0));
        bounce.nearMap=nearMap;bounce.actorMap=actor;
        WaterHostShoreSurface shorePass{};
        auto& receiver=shorePass.receiver;
        receiver.lighting.surface.opaqueDepth=opaque;
        receiver.shadows=&bounce;
        auto& base=receiver.lighting.surface.terrain.base;
        base={sizeof(receiver),surface,z,mask};
        if(foreground){
            assert(api->draw(context,stamp,WaterHostHasShoreMasks,&plain,1));
            shorePass.masks=*foreground;
            base.size=sizeof(shorePass);
        }
        assert(api->draw(context,stamp,WaterHostCompositeWater,&base,1));
        ok(d->EndScene());assert(api->end_frame(context));
        const auto total=receiverBrightness(lateColor);
        std::printf("Surface receiver RGB sum %u\n",total);std::fflush(stdout);
        return total;
    };
    const unsigned sunlit=above(mask,nullptr),occluded=above(blocked,nullptr);
    assert(sunlit>occluded+size);
    assert(above(mask,blocked)==occluded);
    assert(above(mask,nullptr)==sunlit);
    // Flat sand just above and below a 3.8-yard water plane. The dry half
    // has no depth change. The original, paired terrain depth drives both.
    auto* deep=opaque;
    auto* waterPlane=surface;
    std::vector<float> swash(4*water.size());
    WaterHostShoreMasks foreground{};
    for(bool wet:{false,true}){
        const float h=wet?3.79f:3.81f;
        const float raw=1.001f-.1f/(5.8f-h);
        opaque=plane(raw);
        surface=wet?waterPlane:plane(raw);
        for(unsigned i=0;i<water.size();++i){
            bed[4*i]=h;bed[4*i+1]=1;
            swash[4*i+2]=wet?0.f:.6f;swash[4*i+3]=3.8f;
        }
        ++field.revision;
        const unsigned base=above(mask,nullptr);
        scene.swash=swash.data(); // same revision, newly available shoreline
        const unsigned active=above(mask,nullptr,&foreground);
        assert(active!=base);
        // With no actor texture a late depth writer inside the 0.1-yard
        // terrain tolerance still owns its pixels, even after rain.
        auto* earlier=plane(1.001f-.1f/(5.8f-h+.04f));
        assert(above(mask,nullptr,&foreground,false,earlier)==base);
        if(!wet){
            assert(above(mask,nullptr,&foreground,true)==active); // unchanged terrain under puddles
            above(mask,nullptr,&foreground,true,earlier,true);
            above(mask,nullptr,&foreground,false,nullptr,true); // colour-only foreground, unchanged depth
        }
        for(auto** slot:{&foreground.actors,&foreground.effects,&foreground.rainMask}){
            *slot=mask;assert(above(mask,nullptr,&foreground)==base);*slot=nullptr;
        }
        foreground.effects=solid({0,0,1,0});foreground.emission=1;
        assert(above(mask,nullptr,&foreground)==base);
        foreground={};
        for(unsigned i=0;i<water.size();++i)swash[4*i+2]=-1;
        ++field.revision;
        assert(above(mask,nullptr,&foreground)==base);
        if(!wet)assert(above(mask,nullptr,&foreground,true)!=base); // inland puddles still draw
        scene.swash=nullptr;
    }
    opaque=deep;
    surface=waterPlane;
    for(unsigned i=0;i<water.size();++i)bed[4*i]=bed[4*i+1]=0;
    ++field.revision;
    assert(api->destroy(context));
    context=api->create(d,argv[4]);assert(context);
    bounce.base.depth=opaque;
    // Look down from just below the surface. Alternate the two cascades and
    // finish with a legacy draw to catch shadow data leaking across frames.
    scene.values.cameraPosition[2]=2.8f;
    scene.values.cameraInWater=scene.values.cameraWaterHeightKnown=1;
    scene.values.cameraWaterHeight=3.8f;
    std::memcpy(bounce.projection+3,bounce.projection,3*sizeof(bounce.projection[0]));
    auto submerged=[&](IDirect3DTexture9* nearMap,IDirect3DTexture9* farMap){
        bounce.nearMap=nearMap;bounce.farMap=farMap;
        WaterHostResources plain{sizeof(plain),opaque,z};
        auto* frame=api->copy_frame(&scene.values,sizeof(scene));assert(frame);
        WaterHostStamp stamp{};
        assert(api->begin_frame(context,frame,&stamp));api->release_frame(frame);
        assert(api->draw(context,stamp,WaterHostWantsUnderwaterShadows,&plain,1));
        ok(d->Clear(0,nullptr,D3DCLEAR_TARGET,stock,1,0));
        ok(d->BeginScene());
        assert(api->draw(context,stamp,WaterHostWorldDone,nearMap?&bounce.base:&plain,1));
        ok(d->EndScene());assert(api->end_frame(context));
        const auto total=receiverBrightness();
        std::printf("Submerged receiver RGB sum %u\n",total);std::fflush(stdout);
        return total;
    };
    const unsigned lit=submerged(mask,blocked),shade=submerged(blocked,mask);
    assert(lit>shade+size);
    bounce.actorMap=blocked;
    assert(submerged(mask,nullptr)==shade);
    bounce.actorMap=mask;
    assert(submerged(mask,nullptr)==lit);
    bounce.actorMap=nullptr;
    bounce.projection[0][3]=2; // The receiver lies outside the near map.
    assert(submerged(blocked,mask)==lit);
    assert(submerged(mask,blocked)==shade);
    assert(submerged(blocked,nullptr)==lit);
    assert(submerged(nullptr,nullptr)==lit);
    // The single-pass program exceeds the SM3 limit on 4096-slot devices.
    // They must still draw the bottom with the older settings file.
    assert(api->destroy(context));
    context=api->create(d,argv[5]);assert(context);
    bounce.projection[0][3]=0;
    const unsigned legacyLit=submerged(mask,nullptr);
    assert(legacyLit>submerged(blocked,nullptr)+size);
    ok(d->SetDepthStencilSurface(nullptr));z->Release();target->Release();staging->Release();
    assert(api->destroy(context));assert(api->can_unload());FreeLibrary(core);
    std::printf("PUDDLES_PASS %s\n",argv[1]);
}
