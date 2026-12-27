#include "forever_atmosphere.h"
#include <cassert>
#include <cstdio>
#include <limits>
using namespace NorthlightForever;
int main(int argc,char** argv){
    // SpellFog's in-scatter colour is the volume's ambient fill: the authored layer colour (linear), weighted by layer density, not a neutral grey.
    {   Frame green;green.layer[0].flag[3]=1;green.layer[0].p[1]=3;
        const float fill[3]={.47f,.79f,.33f};for(unsigned c=0;c<3;++c)green.layer[0].color[1][c]=fill[c];
        float bank[38][4],s[3];constants(green,bank,128,0);
        assert(ambientScatter(bank,s));
        for(unsigned c=0;c<3;++c)assert(std::fabs(s[c]-bank[15][c])<1e-6f);
        assert(s[1]>s[0]&&s[0]>s[2]);
        green.layer[1].flag[3]=1;green.layer[1].p[1]=1;for(float& v:green.layer[1].color[1])v=1;
        constants(green,bank,128,0);assert(ambientScatter(bank,s));
        for(unsigned c=0;c<3;++c)assert(std::fabs(s[c]-(bank[15][c]*.75f+.25f))<1e-5f);
        Frame empty;constants(empty,bank,128,0);assert(!ambientScatter(bank,s));
        // The LDR composite writes worldHdrEncode(linear) (world_effects_composite.hlsl): the replayed draws need the fill in that space.
        assert(std::fabs(displayEncode(.002f)-.002f*12.92f)<1e-6f);
        assert(std::fabs(displayEncode(.216f)-(1.055f*std::pow(.216f,1/2.4f)-.055f))<1e-5f);
        assert(displayEncode(-1.f)==0.f);
        for(float v:{.1f,.47f,.9f}){constants(green,bank,128,0);green.layer[0].color[1][0]=v;green.layer[1].flag[3]=0;constants(green,bank,128,0);assert(std::fabs(displayEncode(bank[15][0])-v)<1e-4f);}
    }
    // Clear air at the Ironforge gate has a raw +27 distance ramp. Keep
    // the near density and weather endpoint, without erasing the horizon.
    {
        Table weather;Key key;key.param=1;key.time=1200;
        auto& air=key.layer[0];air.flag[0]=air.flag[3]=1;
        air.p[1]=.1f;air.p[18]=27;air.p[19]=1;
        key.layer[1]=air;key.layer[1].flag[2]=1;
        weather.keys.push_back(key);key.param=2;weather.keys.push_back(key);
        Light region;region.params[0]=1;region.params[2]=2;
        const auto clear=weather.condition(region,1200,0);
        const auto rain=weather.condition(region,1200,1);
        const auto blend=weather.condition(region,1200,.5f);
        assert(clear.layer[1].p[18]==27&&rain.layer[0].p[18]==27);
        assert(sigma(clear.layer[0],0,0,0)==sigma(rain.layer[0],0,0,0));
        const float farClear=sigma(clear.layer[0],1000,0,0);
        assert(farClear>.001f&&farClear<.002f);
        assert(std::fabs(sigma(blend.layer[0],1000,0,0)-.5f*(farClear+.028f))<1e-6f);
        Frame mixed=clear;mixed.layer[1].flag[1]=1;
        for(float coverage:{0.f,.5f,1.f})
            assert(std::fabs(sigma(mixed,0,0,0,coverage)-.001f*(1+coverage))<1e-7f);
    }
    // Both Elwynn weather keys contain fog, but only the storm supplies noise.
    // A changing wavelength sweeps the texture over a stationary forest.
    {
        Table weather;Key dry,wet;dry.param=1;wet.param=2;
        auto& a=dry.layer[2];auto& b=wet.layer[2];
        a.flag[3]=b.flag[3]=b.flag[2]=1;a.p[1]=.1f;b.p[1]=1;
        b.p[11]=1;b.p[14]=-1;b.p[20]=5;b.p[21]=6;b.p[22]=.5f;b.p[23]=1;
        weather.keys={dry,wet};
        Light region;region.params[0]=1;region.params[2]=2;
        float eye[3]={-9438.78f,70.97f,57.81f};
        Transition transition;
        for(unsigned i=0;i<=480;++i){
            const float storm=float(i<=240?i:480-i)/240;
            const auto target=weather.condition(region,900,storm);
            assert(std::fabs(target.layer[2].flag[2]-storm)<1e-6f);
            assert(std::fabs(target.layer[2].p[1]-(.1f+.9f*storm))<1e-6f);
            const auto f=transition.update(target,"Azeroth",eye,i/60.);
            if(!i)continue;
            float c[38][4];constants(f,c,128,1);
            assert(c[34][2]>0&&c[34][2]<=1);
            assert(c[24][2]==1.f/500&&c[31][2]==1.f/600);
            assert(f.layer[2].p[11]==1&&f.layer[2].p[14]==-1);
            assert(std::fabs(c[32][2]-1.f/3)<1e-6f&&std::fabs(c[33][2]-2.f/3)<1e-6f);
        }
        // Weighted spatial blends must account for the noise already present
        // in each incoming weather mix, independently of accumulation order.
        auto faint=weather.condition(region,900,.25f),full=weather.condition(region,900,1);
        full.layer[2].p[20]=10;
        Frame ab,ba;add(ab,faint,.5f);add(ab,full,.5f);add(ba,full,.5f);add(ba,faint,.5f);
        assert(ab.layer[2].p[20]==9&&ba.layer[2].p[20]==9);
    }
    // Absent and zero-density layers cannot shorten the shared empty prefix.
    Frame prefix;float packed[38][4];constants(prefix,packed,128,1);assert(packed[34][3]==128);
    prefix.layer[0].flag[3]=1;prefix.layer[0].p[0]=12;
    constants(prefix,packed,128,1);assert(packed[34][3]==128);
    prefix.layer[1].flag[3]=1;prefix.layer[1].p[0]=64;prefix.layer[1].p[1]=1;
    constants(prefix,packed,128,1);assert(packed[34][3]==64);
    prefix.layer[2].flag[3]=1;prefix.layer[2].p[0]=32;prefix.layer[2].p[1]=1;
    constants(prefix,packed,128,1);assert(packed[34][3]==32);
    prefix.layer[2].p[0]=-1;constants(prefix,packed,128,1);assert(packed[34][3]==0);
    Table t;Key a,b;a.param=b.param=7;a.time=120;b.time=2760;
    a.layer[0].p[1]=1;b.layer[0].p[1]=3;a.layer[0].flag[3]=b.layer[0].flag[3]=1;t.keys={a,b};
    assert(std::fabs(t.at(7,0).layer[0].p[1]-2)<1e-6);assert(!t.at(8,0).valid);
    t.skies.resize(2);t.skies[0].color[0][0]=.2f;t.skies[1].color[0][0]=.8f;
    assert(t.at(7,0).skyValid&&std::fabs(t.at(7,0).sky.color[0][0]-.5f)<1e-6);
    Frame absent,half;absent.valid=true;auto full=t.at(7,120);add(half,absent,.5f);add(half,full,.5f);
    assert(std::fabs(sigma(half,100,0,0)-.005f)<1e-7);
    auto f=t.at(7,120);assert(std::fabs(sigma(f,100,0,0)-.01f)<1e-7);
    f.layer[0].p[3]=1;assert(std::fabs(sigma(f,100,100,0)-.01f/std::exp(1.f))<1e-7);
    f.layer[0].flag[1]=1;assert(std::fabs(sigma(f,100,150,50)-.01f/std::exp(1.f))<1e-7);
    f.layer[0].p[0]=101;assert(sigma(f,100,0,0)==0);
    Light l;l.params[0]=l.params[2]=7;t.lights.push_back(l);float p[3]={};
    Frame steady=full;
    steady.direct[0]=.633675f;steady.ambient[0]=.1002f;steady.ambient[1]=.132868f;
    steady.layer[0].flag[3]=.37f;steady.layer[0].p[1]=.057f;steady.layer[0].p[4]=.089f;
    Transition settled;
    for(unsigned i=0;i<1000;++i){
        const auto current=settled.update(steady,"Northrend",p,double(i)*.017);
        assert(current.direct[0]==steady.direct[0]&&current.ambient[0]==steady.ambient[0]&&current.ambient[1]==steady.ambient[1]);
        assert(current.layer[0].p[1]==steady.layer[0].p[1]&&current.layer[0].p[4]==steady.layer[0].p[4]);
        assert(current.sky.color[0][0]==steady.sky.color[0][0]);
    }
    auto changed=steady;changed.ambient[0]=.68f;
    const auto first=settled.update(changed,"Northrend",p,17.);
    assert(first.ambient[0]>steady.ambient[0]&&first.ambient[0]<changed.ambient[0]);
    assert(settled.update(changed,"Northrend",p,17.).ambient[0]==first.ambient[0]);
    assert(settled.update(changed,"Azeroth",p,17.).ambient[0]==changed.ambient[0]);
    assert(t.sample("Azeroth",p,0,0).valid);assert(!t.sample("Northrend",p,0,0).valid);
    assert(!t.sample("Azeroth",p,-1,0).valid);assert(!t.sample("Azeroth",p,std::numeric_limits<float>::quiet_NaN(),0).valid);
    assert(!t.load("missing-forever-atmosphere.bin"));assert(t.keys.size()==2);
    if(argc==2){
        assert(t.load(argv[1]));assert(t.lights.size()==216&&t.keys.size()==2374&&t.zones.size()==17);
        const auto hills=t.at(7245,2184);assert(hills.valid);
        // Exact local DB2 keys 70349 (18:00) and 70350 (19:30), not an artistic density gain.
        assert(std::fabs(hills.layer[2].p[1]-(.14f+(.15f-.14f)*24/180))<1e-6);
        assert(std::fabs(hills.layer[0].p[10]-(.9f+(.6f-.9f)*24/180))<1e-6);
        const auto tirisfal=t.at(7858,2168);assert(tirisfal.valid);
        assert(std::fabs(tirisfal.layer[2].p[1]-(.65f+(.6f-.65f)*8/180))<1e-6);
        for(const auto& k:t.keys){auto v=t.at(k.param,float(k.time));assert(v.valid);
            for(unsigned i=0;i<3;++i)assert(std::fabs(v.layer[i].p[1]-(k.layer[i].flag[3]>0?k.layer[i].p[1]:0))<1e-6);}
        float pos[3]={2274,240,45};auto v=t.sample("Azeroth",pos,1084.f/1440,0);assert(v.valid);
        std::printf("Tirisfal camera density %.8f layers %.4f %.4f %.4f\n",sigma(v,100,45,43),v.layer[0].p[1],v.layer[1].p[1],v.layer[2].p[1]);
        // All weather endpoints and intermediate times must stay finite.
        for(const auto& light:t.lights)for(float time:{0.f,.25f,.5f,.7555556f,.9999f})for(float storm:{0.f,.5f,1.f}){
            auto v=t.condition(light,time*2880,storm);float c[38][4];constants(v,c,1277,1);
            for(const auto& row:c)for(float value:row)assert(std::isfinite(value));
            for(float height:{-100.f,0.f,45.f,500.f})assert(std::isfinite(sigma(v,100,height,40)));}
    }
    std::puts("PASS Forever import, DB2 key fidelity, cyclic time, weather blending, height and extinction");
}
