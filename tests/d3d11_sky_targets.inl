// Included in testAngularSky after the native draw setup. Exercise the two
// hooks independently so a lost output in one cannot mask a failure in the other.
{
    SkyEmission emitter;
    check(emitter.init(dev,{}),"Sky output guard initialization");
    Texture color,extra;
    constexpr auto fmt=DXGI_FORMAT_R16G16B16A16_FLOAT;
    check(color.create(dev,16,16,fmt,fmt,{1,0},true) && extra.create(dev,16,16,fmt,fmt,{1,0},true),
          "Sky output guard render targets");
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width=desc.Height=16;desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
    desc.Format=DXGI_FORMAT_R32_UINT;desc.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
    ComPtr<ID3D11Texture2D> storage;
    ComPtr<ID3D11UnorderedAccessView> uav;
    check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&storage)) &&
          SUCCEEDED(dev->CreateUnorderedAccessView(storage.Get(),nullptr,&uav)),"Sky output guard UAV");

    const DrawCall triangle{3,1,0,0,0,false};
    PlanetGlare glare;
    check(glare.init(dev),"Sky glare output guard initialization");
    unsigned failed=0;
    for (unsigned slot:{0u,1u,2u,3u}) { // RTV0 only, MRT, sparse MRT, RTV0 + UAV1
        const bool single=slot==0,hasUav=slot==3;
        ID3D11RenderTargetView *targets[3]={color.rtv.Get()};
        if (!single && !hasUav) targets[slot]=extra.rtv.Get();
        const auto setup=[&] {
            bind();
            if (hasUav) ctx->OMSetRenderTargetsAndUnorderedAccessViews(1,targets,nullptr,1,1,uav.GetAddressOf(),nullptr);
            else ctx->OMSetRenderTargets(slot+1,targets,nullptr);
        };
        const auto intact=[&] {
            ID3D11RenderTargetView *actual[3]{};
            ctx->OMGetRenderTargets(3,actual,nullptr);
            const bool same=std::equal(std::begin(targets),std::end(targets),actual);
            for (auto *view:actual) if (view) view->Release();
            ComPtr<ID3D11UnorderedAccessView> bound;
            ctx->OMGetRenderTargetsAndUnorderedAccessViews(0,nullptr,nullptr,1,1,&bound);
            return same && bound.Get()==(hasUav?uav.Get():nullptr);
        };
        setup();check(intact(),"Sky angular fixture output setup");
        emitter.angular.nextFrame();
        emitter.angular.observe(dev,ctx,renderer,triangle,2,~0u,"fixture",style,projection,inverse);
        const bool angularIntact=intact();
        emitter.angular.finish(ctx,eye);
        const bool captured=emitter.angular.flashes.outputCount!=0;

        setup();check(intact(),"Sky emission fixture output setup");
        const bool replaced=emitter.render(dev,ctx,renderer,triangle,style,true,2);
        const bool emissionIntact=intact();
        if (!single) {
            setup();
            ctx->OMSetBlendState(nullptr,nullptr,~0u);
            glare.beginFrame();
            glare.captured=1; glare.skyTarget=color.rtv;
            glare.skyLayer(dev,ctx,triangle);
            if (!intact() || glare.layered || glare.valid) {
                std::printf("Sky glare outputs case %u: intact=%d layered=%d valid=%d\n",
                            slot,int(intact()),int(glare.layered),int(glare.valid));
                ++failed;
            }
        }
        if (!angularIntact || !emissionIntact || captured!=single || replaced!=single) {
            std::printf("Sky outputs case %u: angular intact=%d captured=%d, emission intact=%d replaced=%d\n",
                        slot,int(angularIntact),int(captured),int(emissionIntact),int(replaced));
            ++failed;
        }
    }
    ctx->ClearState();
    check(!failed,"Sky capture, glare and emission must leave MRT and OM UAV draws to the client");

    D3D11_QUERY_DESC query{D3D11_QUERY_OCCLUSION_PREDICATE,0};
    ComPtr<ID3D11Predicate> predicate;
    check(SUCCEEDED(dev->CreatePredicate(&query,&predicate)),"Sky predication query");
    ctx->Begin(predicate.Get());ctx->End(predicate.Get()); // No samples passed.
    const auto restored=[&] {
        ComPtr<ID3D11Predicate> current;BOOL value=TRUE;
        ctx->GetPredication(&current,&value);
        return current==predicate && value==FALSE;
    };
    // A native predicate can cancel the first copy used to identify a texture.
    // Retry the same view unconditionally and compare with an independent SRV.
    {
        std::array<uint32_t,16*16> pixels{};
        pixels.fill(0xff378af1u);
        D3D11_SUBRESOURCE_DATA data{pixels.data(),16*4,0};
        auto source=desc;
        source.Format=DXGI_FORMAT_R8G8B8A8_UNORM;source.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<ID3D11ShaderResourceView> first,reference;
        check(SUCCEEDED(dev->CreateTexture2D(&source,&data,&texture)) &&
              SUCCEEDED(dev->CreateShaderResourceView(texture.Get(),nullptr,&first)) &&
              SUCCEEDED(dev->CreateShaderResourceView(texture.Get(),nullptr,&reference)),"Predicated sky texture");
        ctx->SetPredication(predicate.Get(),FALSE);
        const auto skipped=emitter.identify(dev,ctx,first.Get());
        const bool kept=restored();
        ctx->SetPredication(nullptr,FALSE);
        const auto retry=emitter.identify(dev,ctx,first.Get());
        const auto expected=emitter.identify(dev,ctx,reference.Get());
        std::printf("Sky predicate identity deferred=%d retried=%d intact=%d\n",
                    int(!skipped.hash),int(retry.hash==expected.hash),int(kept));
        check(kept && !skipped.hash && expected.hash && retry.hash==expected.hash && retry.rgba==expected.rgba,
              "A predicated first use must leave the texture available for identification");
    }
    bind();ctx->OMSetRenderTargets(1,color.rtv.GetAddressOf(),nullptr);
    ctx->SetPredication(predicate.Get(),FALSE);
    emitter.angular.nextFrame();
    emitter.angular.observe(dev,ctx,renderer,triangle,2,~0u,"fixture",style,projection,inverse);
    const bool captured=emitter.angular.flashes.flashDraws!=0;
    const bool replaced=emitter.render(dev,ctx,renderer,triangle,style,true,2);
    const bool intact=restored();
    ctx->SetPredication(nullptr,FALSE);

    // A predicate for a later native draw must not cancel an internal
    // copy of a previously captured, unpredicated flash.
    unsigned missed=0;
    for(bool reduced:{false,true}) {
        AngularSky fresh;
        check(fresh.init(dev),"Predicated resolve setup");
        bind();
        fresh.observe(dev,ctx,renderer,triangle,2,~0u,"fixture",style,projection,inverse);
        ctx->SetPredication(predicate.Get(),FALSE);
        fresh.finish(ctx,eye,reduced?renderer.state.Get():nullptr);
        if(fresh.flashes.outputCount!=1 || !restored())++missed;
        ctx->SetPredication(nullptr,FALSE);
    }
    std::printf("Sky predicate captured=%d replaced=%d intact=%d missed=%u\n",int(captured),int(replaced),int(intact),missed);
    check(!captured && !replaced && intact && !missed,"Preserve client predicates and isolate sky copies");
}
