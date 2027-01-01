// GPU helpers are prepended by test_gi_residency_gpu.py.
#include "probe_texture_upload.h"
#include "world_probe_atlas.h"

// Sample every texel on the device after successive partial writes. A CPU
// read of managed storage alone cannot detect a missing dirty notification.
static void checkAtlasUploads(GPU& gpu,IDirect3DPixelShader9* copy,bool sparse){
    using namespace NorthlightGI;
    assert(configureProbeLayout({2,2,4}));
    const unsigned n=probeLayout().atlas,slots=n*n*n;
    const auto local=LocalProbeVisibility::atlas(n,2);
    std::vector<ProbeAtlasEntry> banks[2]={std::vector<ProbeAtlasEntry>(slots),std::vector<ProbeAtlasEntry>(slots)};
    NorthlightWorldProbeAtlas atlas;
    NorthlightProbeActivation activation[2];
    NorthlightProbeBlend::Mirror blend[2];
    auto create=[&]{assert(atlas.create(gpu.d,[](uint64_t){return true;},[](HRESULT hr,const char*){return SUCCEEDED(hr);},[](const char*,auto...){}));};
    create();
    auto visibility=std::make_shared<ProbeLocalVisibility>();
    visibility->setTexel(2,{0,0x3c00,0,ProbeLocalVisibility::Uniform});
    for(unsigned level=0;level<2;++level){
        auto& e=banks[level][slots-1-level];
        e.occupied=e.probe.valid=true;e.key={int(level)+1,-2,3};e.probe.localVisibility=visibility;
        e.probe.sh[1]={1,2,3};e.probe.moments[2]={2,4};
    }
    std::shared_ptr<const std::vector<ProbeAtlasEntry>> published;
    struct Publication {
        std::string map;
        uint64_t serial=0;
        std::vector<ProbeAtlasEntry> atlas;
        std::shared_ptr<const std::vector<ProbeAtlasEntry>> coarseAtlas;
    } prior;
    size_t checked=0;
    for(unsigned step=0;step<17;++step){
        auto& fine=banks[0].back();auto& coarse=banks[1][slots-2];
        if(step==1)fine.probe.localVisibility=std::make_shared<ProbeLocalVisibility>(*visibility);
        if(step==2){
            fine.probe.sh[0]={3,5,7};fine.probe.moments[5]={4,16};
            auto changed=std::make_shared<ProbeLocalVisibility>(*visibility);
            changed->planes[1][0]=0x3c00;
            changed->setUniform(ProbeLocalVisibility::Count-1,true);
            fine.probe.localVisibility=changed;
        }
        if(step==3){coarse.probe.sh[0]={6,4,2};coarse.probe.moments[0]={7,49};}
        if(step==4){fine.key.x+=int(n);fine.probe.localVisibility.reset();}
        if(step==5)coarse.probe.valid=false;
        if(step==6){fine.probe.moments[1]={5,25};}
        if(step==9||step==10||step==14)fine.probe.sh[1].y+=1;
        if(step==11){ // The worker published an intermediate value that was never uploaded.
            fine.probe.sh[0].x=41;prior.atlas=banks[0];++prior.serial;
        }
        if(step==12)for(auto& e:banks[0])e.probe.moments[3]={9,81};
        if(step==13){published.reset();banks[1].assign(slots,{});}
        // Change visibility without a distant bank, then
        // remove it on a metadata change. Both uploads must reach the GPU.
        if(step==14)fine.probe.localVisibility=visibility;
        if(step==16){fine.occupied=false;fine.key={-1,2,-3};banks[0][0].probe.sh[2]={6,7,8};}
        const char* map=step>=7?"second":"first";
        const float now=step*.125f;
        if(step==8){atlas.releaseTextures();create();}
        if(step==0||step==3||step==5)
            published=std::make_shared<const std::vector<ProbeAtlasEntry>>(banks[1]);
        Publication next{map,prior.serial+1,banks[0],published};
        ProbeAtlasDelta delta;
        if(sparse)delta.compare(prior,next);
        if(sparse&&(step==1||step==2||step==4||step==5||step==14||step==16)){
            assert(delta.sparseVisibility(slots)==&delta.visibilitySlots);
            assert(delta.visibilitySlots.size()==1);
            assert(delta.visibilitySlots[0]==(step==5?2*slots-2:slots-1));
        }
        if(sparse&&step==11)assert(delta.baseSerial&&delta.slots[0].empty());
        if(step==7||step==12||step==13)assert(!delta.baseSerial);
        if(step==6){
            NorthlightWorldProbeAtlas::UploadWork failed;
            assert(!atlas.upload(map,banks[0],published,now,failed,[](HRESULT hr,const char* stage){
                return SUCCEEDED(hr)&&std::strcmp(stage,"probe metadata dirty")&&std::strcmp(stage,"probe patch dirty");
            },true,next.serial,&delta));
        }
        NorthlightWorldProbeAtlas::UploadWork work;
        bool patched=false;
        assert(atlas.upload(map,banks[0],published,now,work,[&](HRESULT hr,const char* stage){
            patched|=!std::strcmp(stage,"probe patch upload");return SUCCEEDED(hr);
        },true,next.serial,&delta));
        assert(patched==(sparse&&(step==2||step==3||step==4||step==5||step==9||step==10||step==14||step==16)));
        prior=std::move(next);
        // Same immutable bank on 1, 2 and 4. Failure, map switch and
        // recreation on 6..8 must all force fresh coarse metadata.
        assert(work.coarseReused==(step==1||step==2||step==4||(step>=9&&step<=12)));
        if(step==1||step==15)assert(work.uploadBytes==0);
        if(step==2||step==14||step==16)assert(work.channelBytes[6]==9*9*8);
        if(step==2||step==3)assert(work.channelBytes[0]==(sparse?16:slots*16)&&work.channelBytes[4]==0);
        if(sparse&&step==10)assert(!work.channelBytes[0]&&work.channelBytes[1]==16&&!work.channelBytes[2]);
        for(unsigned l=0;l<2;++l){activation[l].begin(map);blend[l].begin(map);blend[l].publish(banks[l],now);}
        for(unsigned channel=0;channel<7;++channel){
            const unsigned width=channel==6?local.width:n*n*(channel==5?3:1);
            const unsigned rows=n*(channel==3?6:1),height=channel==6?local.height:rows*2;
            std::vector<float> expected(size_t(width)*height*4);
            if(channel==6){
                std::vector<uint16_t> packed(expected.size());
                NorthlightProbeUpload::LocalVisibilityMirror fresh;assert(fresh.prepare(slots*2));
                fresh.write(packed.data(),width*8,n,banks[0],2,banks[1]);
                std::transform(packed.begin(),packed.end(),expected.begin(),LocalProbeVisibility::scalar);
                gpu.bind(0,atlas.localVisibility());
            }else{
                for(unsigned l=0;l<2;++l){
                    auto* dest=expected.data()+size_t(l)*rows*width*4;
                    if(channel==5)NorthlightProbeUpload::previous(dest,width*16,n,blend[l]);
                    else NorthlightProbeUpload::write(channel,dest,width*16,n,banks[l],blend[l],activation[l],now,true);
                }
                gpu.bind(0,channel==5?atlas.previous():atlas.channel(channel));
            }
            auto actual=gpu.capture(copy,Constants{},width,height);
            assert(actual.size()==expected.size()&&!std::memcmp(actual.data(),expected.data(),actual.size()*sizeof(float)));
            checked+=actual.size()/4;
        }
    }
    gpu.bind(0,nullptr);
    std::printf("GI_ATLAS_UPLOAD_PASS texels=%zu publications=17 channels=7 sparse=%d\n",checked,int(sparse));
}

static void checkDetail(GPU& gpu,IDirect3DPixelShader9* query){
    using namespace NorthlightGI;
    using Volume=DetailProbeVolume;
    NorthlightWorldProbeAtlas atlas;
    DetailProbeLayer layer;
    Constants c{};
    c[116]={0,0,1,1};c[117]={1,1,1,0};
    float radiance=1;
    bool blocked=false,solid=false;
    auto publish=[&](unsigned generation){
        return layer.run({},generation,"World",nullptr,[](Vec3 p){return p.x==0&&p.y==0&&p.z==0;},
            [&](ProbeGridKey,Vec3){
                Probe p;p.valid=!solid;
                auto planes=std::make_shared<ProbeLocalVisibility>();
                for(unsigned i=0;i<planes->Count;++i){
                    planes->setUniform(i,true);
                    if(blocked)planes->planes[i][2]=LocalProbeVisibility::half(-2);
                }
                p.localVisibility=planes;p.sh[0]=Vec3(radiance,.5f*radiance,0);
                return p;
            },[]{return false;});
    };
    auto permit=[](uint64_t bytes){assert(bytes==Volume::Bytes);return true;};
    auto sample=[&](float age,float value,float coverage){
        auto window=atlas.detailWindow();
        std::copy_n(window.data(),4,c[84].data());std::copy_n(window.data()+4,4,c[85].data());
        c[24][3]=window[3]+age;
        gpu.bind(9,atlas.detail());
        auto image=gpu.capture(query,c,2,2);
        const float sh=.28209479f*3.14159265f*value;
        const float expected[]={sh,sh*.5f,0,coverage};
        for(unsigned i=0;i<16;++i)assert(std::abs(image[i]-expected[i%4])<5e-5f);
    };
    auto a=publish(1);
    assert(!atlas.uploadDetail(gpu.d,a,5,[](uint64_t){return false;})&&!atlas.detail());
    assert(atlas.uploadDetail(gpu.d,a,5,permit)==Volume::Bytes);
    sample(0,1,0);sample(.225f,1,.5f);sample(1,1,1);
    assert(!atlas.uploadDetail(gpu.d,a,9,permit)&&atlas.detailWindow()[3]==5);
    radiance=2;
    assert(atlas.uploadDetail(gpu.d,publish(2),9,permit)==Volume::Bytes);
    sample(0,1,1);sample(.225f,1.5f,1);sample(1,2,1);
    c[117][0]=42;sample(1,0,0);c[117][0]=1;
    blocked=true;
    assert(atlas.uploadDetail(gpu.d,publish(3),10,permit)==Volume::Bytes);
    sample(1,0,1); // Blocked rays must not admit fallback sky.
    solid=true;
    assert(atlas.uploadDetail(gpu.d,publish(4),11,permit)==Volume::Bytes);
    sample(1,0,0); // With no valid probes the regular cascades take over.
    gpu.bind(9,nullptr);
    assert(!atlas.uploadDetail(gpu.d,nullptr,12,permit)&&!atlas.detail());
    std::puts("GI_DETAIL_PASS optional upload, activation, relight, visibility and fallback");
}

int main(int argc,char** argv){
    assert(argc==3);GPU gpu(argv[1]);const std::string dir=argv[2];
    auto current=gpu.shader(dir+"/current.bin"),negative=gpu.shader(dir+"/negative.bin");
    Constants c{};c[18]={.2f,.3f,.4f,0};c[19][3]=8;c[20]={2,1,1,1};c[24][3]=5;c[66]={1,0,0,0};
    c[82]={3,1.f/27,1.f/27,1.f/3};c[117]={.25f,4,4,7.5f};
    auto solid=[&](float x,float y=0,float z=0,float w=0){return gpu.tex(rgbaImage(1,1,[&](unsigned,unsigned){return std::array<float,4>{x,y,z,w};}));};
    gpu.bind(13,solid(0,0,0,1));
    for(unsigned slot:{4u,5u,6u})gpu.bind(slot,solid(.1f/.28209479f));
    unsigned cases=0,negativeCoverage=0,negativeSeams=0;float maxError=0;
    // 0 missing, 1 all valid, 2 half inside solid, 3 all inside solid,
    // 4 half absent, 5 wrapped collision, 6 first residency half-faded.
    for(unsigned mode=0;mode<7;++mode){
        std::vector<NorthlightGI::ProbeAtlasEntry> atlas(8);
        for(unsigned i=0;i<8;++i){auto& e=atlas[i];e.key={int(i%2),int(i/2%2),int(i/4)};
            e.occupied=mode!=0&&(mode!=4||i%2);e.probe.valid=mode!=3&&(mode!=2||i%2);
            if(mode==5)e.key.x+=2;
        }
        NorthlightProbeActivation activation;activation.begin("fixture");
        NorthlightProbeBlend::Mirror blend;blend.begin("fixture");
        for(unsigned channel:{3u,4u}){
            auto im=rgbaImage(4,channel==3?12:2,[](unsigned,unsigned){return std::array<float,4>{};});
            NorthlightProbeUpload::write(channel,im.pixels.data(),64,2,atlas,blend,activation,mode==6?4.775f:0.f,false);
            gpu.bind(channel==3?7:10,gpu.tex(im));
        }
        for(float nz:{0.f,.5f,1.f})for(float confidence:{0.f,1.f})for(float brightness:{-1.f,0.f}){
            c[116]={0,std::sqrt(1-nz*nz),nz,confidence};c[66][1]=brightness;
            auto pixels=gpu.capture(current,c,32,2),old=gpu.capture(negative,c,32,2);
            for(unsigned y=0;y<2;++y)for(unsigned x=0;x<32;++x){
                float coverage=mode==0||mode==3||mode==5?0.f:mode==4?(.25f+(x+.5f)/32*7.5f)/8:mode==6?.5f:1.f;
                const float sky=.5f+.5f*nz,radiance=mode==3?0.f:.1f*(1+brightness);
                for(unsigned ch=0;ch<3;++ch){
                    const float expected=(1-coverage)*c[18][ch]*sky+coverage*radiance-c[18][ch];
                    const unsigned at=(y*32+x)*4+ch;const float error=std::fabs(pixels[at]-expected);
                    maxError=std::max(maxError,error);
                    if(error>4e-5f)std::fprintf(stderr,"mode=%u nz=%g confidence=%g brightness=%g x=%u actual=%g expected=%g\n",mode,nz,confidence,brightness,x,pixels[at],expected);
                    assert(std::isfinite(pixels[at])&&error<4e-5f);
                    negativeCoverage+=(mode==2||mode==3)&&std::fabs(old[at]-expected)>.01f;
                    negativeSeams+=mode==0&&confidence==0&&std::fabs(old[at]-expected)>.01f;
                }
            }++cases;
        }
    }
    assert(negativeCoverage&&negativeSeams);
    // Two packed layers use independent keys, activation and visibility. A
    // dark resident near cell must never acquire radiance from the coarse grid.
    c[83][3]=1;c[116]={0,0,1,1};c[66][1]=0;
    unsigned cascadeChecks=0;
    for(unsigned mode=0;mode<8;++mode){
        c[117][0]=mode==7?64.25f:.25f;
        std::vector<NorthlightGI::ProbeAtlasEntry> layers[2];
        for(unsigned level=0;level<2;++level){layers[level].resize(8);
            for(unsigned i=0;i<8;++i){auto& e=layers[level][i];e.key={int(i%2),int(i/2%2),int(i/4)};
                e.occupied=level||mode!=0;e.probe.valid=!(level==0&&mode==2)&&!(level==1&&mode==3);
                if(!level&&mode==1&&i%2==0)e.occupied=false;
                if(level&&(mode==4||mode==7))e.key.x+=2;
                auto local=std::make_shared<NorthlightGI::ProbeLocalVisibility>();
                for(unsigned j=0;j<local->Count;++j)local->setTexel(j,{0,0,uint16_t(level&&mode==6?(i/4?0xbc00:0x3c00):0),NorthlightGI::ProbeLocalVisibility::Uniform});e.probe.localVisibility=local;
                for(auto& sh:e.probe.sh)sh={};e.probe.sh[0]=NorthlightGI::Vec3(level?.3f:.1f,level?.3f:.1f,level?.3f:.1f)/.28209479f;
            }
        }
        if(mode>=3)for(auto& e:layers[0])e.occupied=false;
        NorthlightProbeActivation activations[2];NorthlightProbeBlend::Mirror blends[2];
        for(auto& a:activations)a.begin("cascade");for(auto& b:blends)b.begin("cascade");
        for(unsigned channel=0;channel<5;++channel){
            unsigned rows=channel==3?12:2;
            auto im=rgbaImage(4,rows*2,[](unsigned,unsigned){return std::array<float,4>{};});
            for(unsigned level=0;level<2;++level)NorthlightProbeUpload::write(channel,im.pixels.data()+size_t(level)*rows*64,64,2,layers[level],blends[level],activations[level],mode==5?4.775f:0.f,false);
            gpu.bind(channel<3?channel+4:channel==3?7:10,gpu.tex(im));
        }
        auto combined=layers[0];combined.insert(combined.end(),layers[1].begin(),layers[1].end());
        auto layout=NorthlightGI::LocalProbeVisibility::atlas(2,2);
        Image localImage{layout.width,layout.height,D3DFMT_A16B16G16R16F,8,std::vector<unsigned char>(layout.width*layout.height*8)};
        NorthlightProbeUpload::LocalVisibilityMirror mirror;assert(mirror.prepare(combined.size()));
        mirror.write(localImage.pixels.data(),layout.width*8,2,combined,2);gpu.bind(13,gpu.tex(localImage));
        c[82]={float(layout.columns),1.f/layout.width,1.f/layout.height,1.f/layout.columns};
        auto pixels=gpu.capture(current,c,32,2);
        for(unsigned y=0;y<2;++y)for(unsigned x=0;x<32;++x){
            float fineCoverage=mode==1?(.25f+(x+.5f)/32*7.5f)/8:0.f;
            float coarseCoverage=mode==3||mode==4?0.f:mode==5?.5f:1.f;
            float value=fineCoverage*(mode==2?0:.1f)+(1-fineCoverage)*coarseCoverage*(mode==3||mode==6?0:.3f);
            for(unsigned ch=0;ch<3;++ch){float expected=value+(1-fineCoverage)*(1-coarseCoverage)*c[18][ch]-c[18][ch];
                if(std::fabs(pixels[(y*32+x)*4+ch]-expected)>=4e-5f)std::fprintf(stderr,"CASCADE mode=%u x=%u ch=%u actual=%g expected=%g\n",mode,x,ch,pixels[(y*32+x)*4+ch],expected);
                assert(std::fabs(pixels[(y*32+x)*4+ch]-expected)<4e-5f);++cascadeChecks;}
        }
    }
    std::printf("GI_CASCADE_PASS checks=%u nearBlockersPreserved=1 missingFarFallback=1 independentActivation=1\n",cascadeChecks);
    std::printf("GI_RESIDENCY_PASS cases=%u maxError=%g oldCoverageFailures=%u oldSeamFailures=%u uploader=production\n",cases,maxError,negativeCoverage,negativeSeams);
    auto copy=gpu.shader(dir+"/copy.bin");
    checkAtlasUploads(gpu,copy,false);
    checkAtlasUploads(gpu,copy,true);
    checkDetail(gpu,gpu.shader(dir+"/covered.bin"));
}
