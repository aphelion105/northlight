#include <fstream>
#include "local_light_selection.h"

static void testArchivedGrizzlyLamp(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,const std::filesystem::path &root) {
    const float eye[]={3114.33f,-2049.f,87.f};
    NorthlightLocalLights::Cache cache((root/"lights").u8string());
    std::vector<NorthlightLocalLights::Light> lamps;
    check(cache.loadLights("Northrend",eye,224,lamps),"Grizzly archive lamps");
    const auto picked=NorthlightLocalLightSelection::select(lamps,eye,64);
    auto picks=NorthlightPointShadow::selectMany(picked.sources.data(),picked.count,eye,64);
    check(picks.count>0,"Select Grizzly archived lamps");
    const auto &nearest=picked.sources[picks.index[0]];
    StaticShadows shadows(root.u8string());
    check(shadows.init(dev,false) && shadows.initPoints(dev),"Grizzly archived map resources");
    StaticShadow::Request request;request.map="Northrend";request.center={eye[0],eye[1],eye[2]};
    request.active[0]=false;
    int bindings[128]{};unsigned submitted=0;
    for (unsigned attempt=0;attempt<1000 && !submitted;++attempt) {
        if (shadows.prepare(dev,request))
            shadows.renderPoints(dev,ctx,picked.sources.data(),picks,bindings,request,submitted);
        if (!submitted) Sleep(10);
    }
    printf("Archived Grizzly lamp: %u eligible lights, nearest (%.2f, %.2f, %.2f), %u point-transmission submissions\n",
        picks.count,nearest.position[0],nearest.position[1],nearest.position[2],submitted);
    check(submitted>0,"Read and submit archived Grizzly caster geometry");
    ctx->ClearState();
}

// Two copies of the same encoded panel. The ordinary cache places it outside
// the lamp. The point-only cache places it directly beneath the lamp.
static void writeTransmissionPanel(const std::filesystem::path &root,float x) {
    std::filesystem::create_directories(root/"models");
    std::filesystem::create_directories(root/"Fixture");
    std::ofstream model(root/"models"/(std::string(64,'1')+".fgs"),std::ios::binary);
    auto write=[](std::ofstream &out,const auto &data){out.write(reinterpret_cast<const char*>(&data),sizeof data);};
    model.write("FGS2",4);
    const uint32_t header[]={2,4,2,1};write(model,header);
    const float vertices[][8]={{-1,-1,0,0,0,1,0,0},{1,-1,0,0,0,1,1,0},{-1,1,0,0,0,1,0,1},{1,1,0,0,0,1,1,1}};
    const uint32_t triangles[]={0,1,2,0,2,1,3,0};
    write(model,vertices);write(model,triangles);
    const float color[]={1,1,1};const uint32_t size[]={2,1};const float cutoff=.5f;const uint32_t bytes=8;
    const uint8_t rgba[]={255,255,255,0,255,255,255,255};
    write(model,color);write(model,size);write(model,cutoff);write(model,bytes);write(model,rgba);
    std::ofstream tile(root/"Fixture"/"32_32.fg3",std::ios::binary);
    tile.write("FGS3",4);
    const uint32_t tileHeader[]={3,1};write(tile,tileHeader);
    tile.write(std::string(32,'\x11').data(),32);
    const uint64_t uid=1;const uint32_t category=1;
    const float placement[]={x-1,-1,0,x+1,1,0,1,0,0,0,1,0,0,0,1,x,0,0};
    write(tile,uid);write(tile,category);write(tile,placement);
    check(model.good() && tile.good(),"Write point-transmission cache fixture");
}

static void testDirectionalCasterBounds(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx) {
    const auto temp=std::filesystem::temp_directory_path()/("nl11-caster-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64()));
    check(std::filesystem::create_directory(temp),"Unique caster fixture");
    struct TempDirectory {std::filesystem::path path;~TempDirectory(){std::error_code error;std::filesystem::remove_all(path,error);}} cleanup{temp};
    writeTransmissionPanel(temp,120);
    StaticShadows shadows(temp.u8string());
    check(shadows.init(dev),"Directional test resources");
    StaticShadow::Request request;request.map="Fixture";
    request.directions[0]=shadows.selectDirection(0,"Fixture",{},{0,0,1},1000);
    bool ready=false;
    for(unsigned attempt=0;attempt<500&&!ready;++attempt){
        ready=shadows.prepare(dev,request);
        if(!ready)Sleep(5);
    }
    check(ready,"Directional panel ready");
    float rows[256][4]{};
    const D3D11_QUERY_DESC queryDesc{D3D11_QUERY_PIPELINE_STATISTICS,0};
    ComPtr<ID3D11Query> query;
    check(SUCCEEDED(dev->CreateQuery(&queryDesc,&query)),"Create caster query");
    auto depth=[&](unsigned level){
        ComPtr<ID3D11Resource> src;shadows.view(level)->GetResource(&src);
        ComPtr<ID3D11Texture2D> texture;src.As(&texture);
        D3D11_TEXTURE2D_DESC desc;texture->GetDesc(&desc);
        desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;desc.BindFlags=desc.MiscFlags=0;
        ComPtr<ID3D11Texture2D> stage;check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&stage)),"Cascade readback");
        ctx->CopyResource(stage.Get(),src.Get());
        D3D11_MAPPED_SUBRESOURCE read{};
        check(SUCCEEDED(ctx->Map(stage.Get(),0,D3D11_MAP_READ,0,&read)),"Map cascade");
        unsigned covered=0;
        for(UINT y=0;y<desc.Height;++y){
            const auto* row=reinterpret_cast<const float*>(static_cast<const uint8_t*>(read.pData)+y*read.RowPitch);
            for(UINT x=0;x<desc.Width;++x)covered+=row[x]<1.f;
        }
        ctx->Unmap(stage.Get(),0);return covered;
    };
    for(float center:{0.f,120.f}){
        request.center.x=center;
        ctx->Begin(query.Get());
        const bool ok=shadows.renderDirectional(dev,ctx,request,rows);
        ctx->End(query.Get());
        check(ok,"Directional cascade update");
        const auto nearPixels=depth(0),farPixels=depth(1);
        D3D11_QUERY_DATA_PIPELINE_STATISTICS stats{};
        check(ctx->GetData(query.Get(),&stats,sizeof stats,0)==S_OK,"Read cascade statistics");
        printf("Directional center %.0f, %llu input triangles, near %u far %u pixels\n",center,stats.IAPrimitives,nearPixels,farPixels);
        check((nearPixels!=0)==(center!=0)&&farPixels,"Panel coverage across light-space bounds");
        check(stats.IAPrimitives==(center==0?2u:4u),"Submit the panel only to intersecting cascades");
    }
}

static void testPointTransmission(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx) {
    const auto temp=std::filesystem::temp_directory_path()/("nl11-point-transmission-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64()));
    check(std::filesystem::create_directory(temp),"Unique shadow cache directory");
    struct TempDirectory {std::filesystem::path path;~TempDirectory(){std::error_code error;std::filesystem::remove_all(path,error);}} cleanup{temp};
    writeTransmissionPanel(temp,20);writeTransmissionPanel(temp/"lights"/"point-transmission",0);
    StaticShadows shadows(temp.u8string());
    check(shadows.init(dev) && shadows.initPoints(dev),"Static shadow cache device resources");
    StaticShadow::Request request;request.map="Fixture";
    request.directions[0]=shadows.selectDirection(0,"Fixture",{},{0,0,1},1000);
    NorthlightLocalLights::Light lamp{};lamp.position[2]=2;lamp.attenuationEnd=8;
    NorthlightPointShadow::Picks picks{};picks.count=1;
    float rows[256][4]{};int bindings[128]{};unsigned submissions=0;
    for (unsigned attempt=0;attempt<500 && !submissions;++attempt) {
        if (shadows.prepare(dev,request) && shadows.renderDirectional(dev,ctx,request,rows))
            shadows.renderPoints(dev,ctx,&lamp,picks,bindings,request,submissions);
        if (!submissions) Sleep(5);
    }
    check(submissions && bindings[0]==1,"Stream point-only model and submit to selected lamp face");
    ctx->ClearState();
    auto read=[&](ID3D11ShaderResourceView *view,UINT face) {
        ComPtr<ID3D11Resource> src;view->GetResource(&src);ComPtr<ID3D11Texture2D> texture;src.As(&texture);
        D3D11_TEXTURE2D_DESC desc;texture->GetDesc(&desc);
        desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;desc.BindFlags=desc.MiscFlags=0;desc.ArraySize=1;
        ComPtr<ID3D11Texture2D> stage;check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&stage)),"Transmission readback");
        ctx->CopySubresourceRegion(stage.Get(),0,0,0,0,texture.Get(),face,nullptr);
        D3D11_MAPPED_SUBRESOURCE read{};check(SUCCEEDED(ctx->Map(stage.Get(),0,D3D11_MAP_READ,0,&read)),"Map shadow face");
        unsigned centerDepth=0;
        const UINT radius=desc.Format==DXGI_FORMAT_R16_TYPELESS?32:2;
        for (UINT y=desc.Height/2-radius;y<desc.Height/2+radius;++y) for (UINT x=desc.Width/2-radius;x<desc.Width/2+radius;++x) {
            const auto *row=static_cast<const uint8_t*>(read.pData)+y*read.RowPitch;
            centerDepth+=desc.Format==DXGI_FORMAT_R16_TYPELESS?reinterpret_cast<const uint16_t*>(row)[x]<65535:reinterpret_cast<const float*>(row)[x]<1;
        }
        ctx->Unmap(stage.Get(),0);return centerDepth;
    };
    const auto point=read(shadows.points(),5);
    // The base panel is 20 world units away from the central directional samples.
    const auto directional=read(shadows.view(0),0);
    printf("Point-only transmission: %u submissions, %u of 4096 lamp samples blocked, %u directional samples blocked\n",submissions,point,directional);
    check(point==2048 && directional==0,"Cutout splits lamp face while the directional map excludes transmission");
    {
        StaticShadows local(temp.u8string());
        check(local.init(dev,false) && local.initPoints(dev) && !local.view(0) && !local.view(1),"Only local maps allocated");
        auto lampsOnly=request; lampsOnly.active[0]=false;
        unsigned draws=0;
        for (unsigned attempt=0;attempt<500 && !draws;++attempt) {
            if (local.prepare(dev,lampsOnly)) local.renderPoints(dev,ctx,&lamp,picks,bindings,lampsOnly,draws);
            if (!draws) Sleep(5);
        }
        ctx->ClearState();
        check(draws && local.points() && read(local.points(),5)==point,"Lamp transmission without directional shadows");
    }
    unsigned repeated=99;check(shadows.renderPoints(dev,ctx,&lamp,picks,bindings,request,repeated)==1 && !repeated,"Reuse completed transmission cube");
    ctx->ClearState();
    NorthlightLocalLights::Light pair[]={lamp,lamp};
    pair[1].position[0]=4;
    picks.count=2;picks.index[1]=1;
    check(shadows.renderPoints(dev,ctx,pair,picks,bindings,request,submissions)==2 && submissions,
          "Populate two distinct physical cubes");
    ctx->ClearState();
    const auto second=read(shadows.points(),11);
    check(read(shadows.points(),5)==point && second!=point,"Distinguishable lamp depth images");
    std::swap(picks.index[0],picks.index[1]);
    bindings[0]=bindings[1]=0;
    check(shadows.renderPoints(dev,ctx,pair,picks,bindings,request,repeated)==2 && !repeated &&
          bindings[0]==1 && bindings[1]==2,"Lamp reorder keeps physical indices without replay");
    ctx->ClearState();
    check(read(shadows.points(),5)==point && read(shadows.points(),11)==second,"Reordered lamp depths preserved");
    printf("Point cube reorder: %u initial transmission submissions, %u after reordering\n",submissions,repeated);
    picks.count=1;
    check(shadows.renderPoints(dev,ctx,pair,picks,bindings,request,repeated)==1 && !repeated &&
          bindings[1]==2,"Retain a high cube slot after shrinking the selection");
    pair[1].position[0]=0;
    pair[1].position[2]=3;
    check(shadows.renderPoints(dev,ctx,pair,picks,bindings,request,repeated)==1 && repeated,
          "Moving a lamp invalidates its cube");
    ctx->ClearState();
    float oldMatrix[16],oldDirection[4]{},toPrevious[16];
    auto *previousNear=shadows.view(0),*previousFar=shadows.view(1);
    const auto choose=[&](float x,uint32_t now) {
        request.directions[0]=shadows.selectDirection(0,"Fixture",{},{x,0,1},now);
        check(shadows.prepare(dev,request) && shadows.renderDirectional(dev,ctx,request,rows),"Refresh directional step fixture");
    };
    choose(.001f,1100);
    check(shadows.history(0,0,oldMatrix,oldDirection)==previousNear && oldDirection[3]==1 &&
          shadows.history(0,1,oldMatrix,oldDirection,toPrevious)==previousFar && oldDirection[3]==1,
          "Successful direction step retains both exact static depth targets");
    const auto selected=request.directions[0];
    choose(.00145f,1600);
    oldDirection[3]=0;
    check(shadows.history(0,1,oldMatrix,oldDirection)==previousFar && oldDirection[3]==.5f &&
          request.directions[0].x==selected.x,"Further direction changes queue while both map epochs are resident");
    choose(.00145f,2100);
    check(request.directions[0].x!=selected.x && shadows.history(0,1,oldMatrix,oldDirection)!=previousFar && oldDirection[3]==1,
          "Queued lattice direction advances after one second");
    choose(.1f,2200);
    check(!shadows.history(0,1,oldMatrix,oldDirection),"Large light jumps discard directional history");
    ctx->ClearState();
}
