#pragma once
#include "native_more_light_shader.h"

// D3D9 native lighting. Admission by game family happens at registration.
// Follow only the diffuse RGB export. The original accumulator can also feed
// fog, auxiliary outputs or opacity, so compute the unbounded branch in an
// unused temporary rather than removing saturation from all its consumers.
namespace NorthlightNativeHdrLighting {
using namespace NorthlightNativeMoreLightShader;
enum class Surface {None,Model,Terrain,SelfLit};
inline bool transform(const Word* code,size_t count,bool terrain,std::vector<Word>& out,bool selfLit=false){
    if(!code||count<3||count>4096||code[count-1]!=0xffff||
       (code[0]!=0xfffe0300&&code[0]!=0xfffe0200))return false;
    const bool sm3=code[0]==0xfffe0300;
    const unsigned limit=sm3?32:12;
    std::array<bool,32> used{};
    std::vector<Instruction> ops;
    Word zero=0;
    unsigned color=sm3?~0u:0,slots=0;
    const auto mask=[](Word p){return (p>>16)&15;};
    const auto plain=[](Word p){return type(p)==0&&p==r(index(p));};
    const auto isColor=[&](Word p){return type(p)==(sm3?6u:5u)&&index(p)==color;};
    int last=-1;
    for(size_t at=1;at<count-1;){
        const Word token=code[at++];
        const unsigned op=token&65535,n=op==65534?(token>>16)&32767:(token>>24)&15;
        if(n>count-at-1||op==65535)return false;
        ops.push_back({token,{code+at,code+at+n}});at+=n;
        const auto& p=ops.back().p;
        if(op==65534)continue;
        if(op==31){
            if(sm3&&n==2&&type(p[1])==6&&(p[0]&0xf001f)==10)color=index(p[1]);
            continue;
        }
        if(op==81){
            if(n!=5||type(p[0])!=2)return false;
            for(unsigned k=0;k<4;++k)if(!p[k+1]&&!zero)zero=c(index(p[0]),k*0x55);
            continue;
        }
        // Reject branches, predication and unfamiliar instructions. The
        // origin of a temporary must be unique along the entire draw.
        // Shared displacement prefixes sample an explicit mip into the same
        // temporary as their UV. No other vertex texture form is admitted.
        const bool displacement=sm3&&token==0x0300005fu&&type(p[0])==0&&mask(p[0])==15&&
            p[1]==r(index(p[0]))&&type(p[2])==10&&index(p[2])<4&&!(p[2]&0x0f002000u);
        if(!n||(token&0x10000000)||!((op>=1&&op<=24)||(op>=32&&op<=37)||op==46||displacement))return false;
        slots+=op==32||op==36?3:op==20||op==22?4:op==21||op==23?3:op==24?2:op==37?8:1;
        for(auto w:p)if(type(w)==0&&index(w)<limit)used[index(w)]=true;
        if(isColor(p[0])&&(mask(p[0])&7)){
            if(last>=0||(mask(p[0])&7)!=7)return false;
            last=int(ops.size()-1);
        }
    }
    const unsigned scratch=unsigned(std::find(used.begin(),used.end(),false)-used.begin());
    if(last<0||!zero||scratch>=limit||slots+7>(sm3?512u:256u))return false;
    const auto producer=[&](int before,Word reg,unsigned lanes=7){
        if(!plain(reg))return -1;
        for(int i=before-1;i>=0;--i){
            const auto& a=ops[i];if(a.op()==31||a.op()==81||a.op()==65534)continue;
            const Word d=a.p[0];
            if(type(d)==0&&index(d)==index(reg)&&(mask(d)&lanes))
                return (mask(d)&lanes)==lanes?i:-1;
        }
        return -1;
    };
    const auto literal=[&](Word reg,Word bits){
        for(const auto& def:ops)if(def.op()==81)
            for(unsigned k=0;k<4;++k)
                if(def.p[k+1]==bits&&reg==c(index(def.p[0]),k*0x55))return true;
        return false;
    };
    const auto upper=[&](const Instruction& ins){
        return ins.op()==10&&ins.p.size()==3&&plain(ins.p[1])&&literal(ins.p[2],0x3f800000);
    };
    const auto& exportRgb=ops[last];
    int material=last,origin=-1,interpolate=-1;
    bool packed=false;
    if(selfLit){
        // An unlit M2 material can still carry authored radiance in the two
        // diffuse/emissive constants. Projected effects use a similar export.
        // Require an admitted model and the exact unmodified c28 + c29 path.
        if(terrain||!sm3||exportRgb.op()!=2||exportRgb.p.size()!=3||
           exportRgb.p[0]!=dst(6,color,15,true)||exportRgb.p[2]!=c(29))return false;
        const int source=producer(last,exportRgb.p[1]);
        if(source<0)return false;
        const auto& move=ops[source];
        if(move.op()!=1||move.p.size()!=2||move.p[0]!=dst(0,index(exportRgb.p[1]))||move.p[1]!=c(28))return false;
        for(const auto& op:ops){
            if(op.op()==81&&(index(op.p[0])==28||index(op.p[0])==29))return false;
            for(unsigned k=17;k<=27;++k)if(reads(op,k))return false;
        }
    }else if(terrain){
        if(exportRgb.op()!=5||exportRgb.p.size()!=3||mask(exportRgb.p[0])!=7)return false;
        // Some terrain permutations pack the light in yzw beside a scalar.
        const Word value=exportRgb.p[1];
        packed=value==r(index(value),0xf9); // yzww
        origin=packed?producer(last,r(index(value)),14):producer(last,value);
        if(origin<0||!upper(ops[origin])||(packed&&mask(ops[origin].p[0])!=14))return false;
    }else{
        // Some client variants spell a saturating MAD as MAD, MAX 0, MIN 1.
        if(upper(exportRgb)){
            material=producer(last,exportRgb.p[1]);
            if(material<0)return false;
            const auto& low=ops[material];
            if(low.op()!=11||low.p.size()!=3||!literal(low.p[2],0))return false;
            material=producer(material,low.p[1]);
        }
        if(material<0)return false;
        const auto& tint=ops[material];
        if(tint.op()!=4||tint.p.size()!=4||
           !(reads(tint,29)||type(tint.p[3])==1))return false;
        origin=producer(material,tint.p[2]);
        if(origin<0)return false;
        if(ops[origin].op()==2){
            // Vertex-alpha WMO interpolation: (tinted - vertex) * a + vertex.
            const auto& sub=ops[origin];const unsigned v=index(tint.p[3]);
            if(material!=last||tint.p[1]!=src(1,v,0xff)||tint.p[3]!=src(1,v)||sub.p.size()!=3||
               sub.p[2]!=src(1,v,0xe4,true)||(sub.p[0]&0x100000u))return false;
            interpolate=origin;
            material=producer(interpolate,sub.p[1]);
            if(material<0)return false;
            const auto& base=ops[material];
            if(base.op()!=4||base.p.size()!=4||base.p[1]!=src(1,v)||base.p[3]!=c(29)||(base.p[0]&0x100000u))return false;
            origin=producer(material,base.p[2]);
            if(origin<0)return false;
        }
        const auto& light=ops[origin];
        if(!upper(light)){
            if(light.op()!=4||light.p.size()!=4||!(light.p[0]&0x100000u)||
               !(reads(light,10)||reads(light,11)||reads(light,17)||reads(light,18)||
                 reads(light,19)||reads(light,20)||reads(light,239)))return false;
        }
    }
    std::vector<Word> result{code[0]};
    const Word temp=dst(0,scratch,7);
    for(int k=0;k<int(ops.size());++k){
        const auto& i=ops[k];
        if(k==origin){
            if(upper(i))emit(result,11,{temp,packed?r(index(i.p[1]),0xf9):i.p[1],zero});
            else{
                emit(result,4,{temp,i.p[1],i.p[2],i.p[3]});
                emit(result,11,{temp,r(scratch),zero});
            }
        }
        if(k==material&&!terrain){
            if(selfLit)emit(result,2,{temp,i.p[1],i.p[2]});
            else emit(result,4,{temp,i.p[1],r(scratch),i.p[3]});
        }
        if(k==interpolate)emit(result,2,{temp,r(scratch),i.p[2]});
        if(k==last){
            if(interpolate>=0)emit(result,4,{temp,i.p[1],r(scratch),i.p[3]});
            // Preserve the exact old W computation (including _sat).
            const Word rgb=dst(type(i.p[0]),index(i.p[0]),7);
            if(terrain)emit(result,5,{rgb,r(scratch),i.p[2]});
            else emit(result,11,{rgb,r(scratch),zero});
            if(!(mask(i.p[0])&8))continue;
            result.push_back(i.token);result.push_back(i.p[0]&~0x70000u);
            result.insert(result.end(),i.p.begin()+1,i.p.end());
            continue;
        }
        result.push_back(i.token);
        result.insert(result.end(),i.p.begin(),i.p.end());
    }
    result.push_back(0xffff);
    if(result.size()>4096)return false;
    out.swap(result);return true;
}
}
