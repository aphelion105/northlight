    IDirect3DTexture9* moonCloudAtlas(){
        if(moonCloudTexture)return moonCloudTexture;
        if(moonCloudTextureRefused)return nullptr;
        constexpr unsigned size=NorthlightMoonClouds::Size;
        if(FAILED(d->CreateTexture(size,size,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&moonCloudTexture,nullptr))){
            moonCloudTextureRefused=true;return nullptr;
        }
        D3DLOCKED_RECT lock{};
        if(FAILED(moonCloudTexture->LockRect(0,&lock,nullptr,0))){
            drop(moonCloudTexture);moonCloudTextureRefused=true;return nullptr;
        }
        const auto& pixel=NorthlightMoonClouds::atlas();
        for(unsigned y=0;y<size;++y){
            auto* row=reinterpret_cast<DWORD*>(static_cast<char*>(lock.pBits)+y*lock.Pitch);
            for(unsigned x=0;x<size;++x)row[x]=0xff000000u|0x010101u*pixel[y*size+x];
        }
        if(FAILED(moonCloudTexture->UnlockRect(0))){drop(moonCloudTexture);moonCloudTextureRefused=true;}
        return moonCloudTexture;
    }

    void updateMoonClouds(const char* map){
        moonClouds={};
        if(!celestialValid||menuDomain||(!quality.celestialEffects&&!NorthlightQuality::visibleSkyClouds(quality)))return;
        if(celestial.clockOnly)moonClouds.moon[3]=std::max(0.f,1.f-sourceWeights[0]-sourceWeights[1]);
        std::copy_n(celestial.moon.direction,3,moonClouds.moon);
        std::copy_n(celestial.sun.direction,3,moonClouds.sun);
        moonClouds.sun[3]=sourceWeights[0];
        if(!quality.skyCloudCoverage||!moonCloudAtlas())return;
        // Native storm clouds already contribute through the sky layer mask.
        const float cover=quality.skyCloudCoverage*.01f;
        const double seconds=visualAnimationSeconds(visualTime());
        moonClouds.layer[0]=cover;
        moonClouds.layer[1]=!std::strcmp(map,"Northrend")?1050.f:520.f;
        moonClouds.layer[2]=float(std::fmod(seconds*.0015,1.));
        moonClouds.layer[3]=float(std::fmod(seconds*.0007,1.));
    }

    void bindMoonCloudConstants(bool includeLayer=true){
        const float noClouds[4]={};
        d->SetPixelShaderConstantF(160,includeLayer?moonClouds.layer:noClouds,1);
        d->SetPixelShaderConstantF(161,moonClouds.moon,1);
        const float nativeOcclusion[]={1.f-nativeSkyVisibility[1].gain(),1.f-nativeSkyVisibility[0].gain(),0,0};
        d->SetPixelShaderConstantF(164,nativeOcclusion,1);
        d->SetPixelShaderConstantF(165,moonClouds.sun,1);
    }

    void sampleNativeSky(IDirect3DTexture9* layers,UINT width,UINT height,unsigned frame){
        if(!hasContext()||!celestialValid||menuDomain)return;
        const DWORD now=GetTickCount();
        for(unsigned source=0;source<2;++source){
            if(!sourceWeights[source])continue;
            const auto& body=source?celestial.moon:celestial.sun;
            NorthlightCelestialDisc::Disc disc;
            if(!NorthlightCelestialDisc::prepare(body.direction,body.tint,body.alpha,body.angularRadius,disc))continue;
            auto& visibility=nativeSkyVisibility[source];
            // Clock-only placement cannot prove that all native solar artwork
            // was removed from the mask, even after claiming the stock disc.
            visibility.observe(d,layers,disc,context.inverseView,projection,width,height,frame,now,
                               celestial.clockOnly&&source==0);
            const float gain=visibility.gain();
            if(NorthlightDiagnostics::enabled()&&(std::abs(gain-lastNativeSkyReport[source])>.08f||frame%120==0)){
                lastNativeSkyReport[source]=gain;
                logf("NATIVE_SKY_LIGHT frame=%u body=%s layers=%u measured=%u transmission=%.4f directRGB=%.4f,%.4f,%.4f skyRGB=%.4f,%.4f,%.4f",
                    frame,source?"moon":"sun",unsigned(layers!=nullptr),unsigned(visibility.valid()),gain,
                    sourceColors[source].x*gain,sourceColors[source].y*gain,sourceColors[source].z*gain,
                    context.ambient[0],context.ambient[1],context.ambient[2]);
            }
        }
    }

    void bindMoonCloudAtlas(unsigned slot){
        d->SetTexture(slot,moonCloudTexture);
        d->SetSamplerState(slot,D3DSAMP_ADDRESSU,D3DTADDRESS_WRAP);
        d->SetSamplerState(slot,D3DSAMP_ADDRESSV,D3DTADDRESS_WRAP);
        d->SetSamplerState(slot,D3DSAMP_MINFILTER,D3DTEXF_LINEAR);
        d->SetSamplerState(slot,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);
        d->SetSamplerState(slot,D3DSAMP_MIPFILTER,D3DTEXF_NONE);
        d->SetSamplerState(slot,D3DSAMP_SRGBTEXTURE,FALSE);
    }

    bool renderMoonCloudSky(IDirect3DSurface9* target,IDirect3DTexture9* depth,UINT width,UINT height,
                            float minZ,float maxZ,bool hdr,IDirect3DTexture9* moonArt,IDirect3DTexture9* nativeLayers){
        const bool showClouds=quality.skyClouds&&moonClouds.layer[0]>0;
        if((!showClouds&&!moonArt)||!target||!depth||maxZ<=minZ)return false;
        if(!moonCloudSky&&!moonCloudSkyRefused)
            moonCloudSkyRefused=FAILED(d->CreatePixelShader(kWorldMoonCloudSkyShader,&moonCloudSky));
        if(!moonCloudSky)return false;
        SavedState saved(d);
        if(!saved.ok)return false;
        d->SetDepthStencilSurface(nullptr);
        for(unsigned slot=1;slot<4;++slot)d->SetRenderTarget(slot,nullptr);
        if(FAILED(d->SetRenderTarget(0,target)))return false;
        D3DVIEWPORT9 vp={0,0,width,height,0,1};d->SetViewport(&vp);
        for(auto state:{D3DRS_ZENABLE,D3DRS_ZWRITEENABLE,D3DRS_ALPHATESTENABLE,D3DRS_FOGENABLE,
                        D3DRS_STENCILENABLE,D3DRS_SCISSORTESTENABLE,D3DRS_SEPARATEALPHABLENDENABLE,
                        D3DRS_SRGBWRITEENABLE,D3DRS_CLIPPLANEENABLE,D3DRS_WRAP0})d->SetRenderState(state,0);
        d->SetRenderState(D3DRS_FILLMODE,D3DFILL_SOLID);d->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
        d->SetRenderState(D3DRS_COLORWRITEENABLE,7);d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);
        d->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_ONE);d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_SRCALPHA);
        d->SetRenderState(D3DRS_BLENDOP,D3DBLENDOP_ADD);
        d->SetTextureStageState(0,D3DTSS_TEXCOORDINDEX,0);
        d->SetTextureStageState(0,D3DTSS_TEXTURETRANSFORMFLAGS,D3DTTFF_DISABLE);
        d->SetVertexShader(nullptr);d->SetStreamSourceFreq(0,1);d->SetFVF(D3DFVF_XYZRHW|D3DFVF_TEX1);
        d->SetPixelShader(moonCloudSky);
        bindMoonCloudAtlas(0);d->SetTexture(1,depth);
        d->SetTexture(2,moonArt);
        d->SetTexture(3,nativeLayers);
        d->SetSamplerState(3,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);d->SetSamplerState(3,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);
        d->SetSamplerState(3,D3DSAMP_MINFILTER,D3DTEXF_LINEAR);d->SetSamplerState(3,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);
        d->SetSamplerState(3,D3DSAMP_MIPFILTER,D3DTEXF_NONE);d->SetSamplerState(3,D3DSAMP_SRGBTEXTURE,FALSE);
        d->SetSamplerState(2,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);d->SetSamplerState(2,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);
        d->SetSamplerState(2,D3DSAMP_MINFILTER,D3DTEXF_LINEAR);d->SetSamplerState(2,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);
        d->SetSamplerState(2,D3DSAMP_MIPFILTER,D3DTEXF_LINEAR);d->SetSamplerState(2,D3DSAMP_SRGBTEXTURE,hdr);
        d->SetSamplerState(1,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);d->SetSamplerState(1,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);
        d->SetSamplerState(1,D3DSAMP_MINFILTER,D3DTEXF_POINT);d->SetSamplerState(1,D3DSAMP_MAGFILTER,D3DTEXF_POINT);
        d->SetSamplerState(1,D3DSAMP_MIPFILTER,D3DTEXF_NONE);d->SetSamplerState(1,D3DSAMP_SRGBTEXTURE,FALSE);
        const float screen[3][4]={{1.f/width,1.f/height,0,0},{projection[0],projection[1],projection[2],minZ},{1/(maxZ-minZ),0,0,0}};
        const auto& cloudLight=sourceColors[sourceWeights[0]>sourceWeights[1]?0:1];
        const float light[4]={cloudLight.x,cloudLight.y,cloudLight.z,hdr?1.f:0.f};
        const float disc[4]={std::tan(celestial.moon.angularRadius),moonArt?sourceWeights[1]:0.f,celestial.moon.emission,nativeLayers?1.f:0.f};
        d->SetPixelShaderConstantF(0,screen[0],3);d->SetPixelShaderConstantF(3,context.inverseView,4);
        d->SetPixelShaderConstantF(162,light,1);bindMoonCloudConstants(showClouds);
        d->SetPixelShaderConstantF(163,disc,1);
        return SUCCEEDED(NorthlightScreen::drawQuad(d,width,height));
    }
