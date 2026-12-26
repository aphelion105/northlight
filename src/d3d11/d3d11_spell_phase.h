#pragma once
#include "../world/world_context_x64_image.h"

namespace nl11 {
struct SpellPhase {
    size_t submerged=0,air=0,afterLiquid=0;
    explicit operator bool() const { return submerged && air && afterLiquid; }
    bool early(size_t pc) const { return pc && (pc==submerged || pc==air); }

private:
    using Cursor=NorthlightX64World::CodeCursor;
    struct Draw {
        size_t start=0,sceneArg=0,after=0,target=0;
        int scene=-1;
    };

    static bool argument(Cursor& c,int reg,unsigned value){
        if(!value&&(c.registers(0x33,false,reg,reg)||c.registers(0x31,false,reg,reg)))return true;
        int dst=0;
        uint32_t immediate=0;
        auto next=c;
        if(!next.literal(dst,immediate)||dst!=reg||immediate!=value)return false;
        c=next;return true;
    }

    static bool call(Cursor& c,size_t& target){
        return c.call(0,target)&&target&&target<c.code.size();
    }

    // Follow the same CM2Scene instance through the opaque and transparent
    // calls. Track the argument register and pass index independently.
    static Draw drawAt(std::string_view code,size_t start,unsigned pass){
        Cursor c{code,start};
        int dst=0,scene=0;
        const bool passFirst=argument(c,2,pass);
        if(passFirst)c.padding();
        const auto sceneArg=c.at;
        if(!c.move(true,dst,scene)||dst!=1||!NorthlightX64World::preservedRegister(scene))return {};
        c.padding();
        if(!passFirst&&!argument(c,2,pass))return {};
        size_t target=0;
        if(!call(c,target))return {};
        return {start,sceneArg,c.at,target,scene};
    }

    static Draw findDraw(std::string_view code,size_t begin,size_t end,unsigned pass,const Draw& opaque){
        Draw result;
        for(auto p=begin;p<end;++p){
            const auto draw=drawAt(code,p,pass);
            if(!draw.target||draw.after>end)continue;
            if(opaque.target&&(draw.target!=opaque.target||draw.scene!=opaque.scene))continue;
            if(result.target)return {};
            result=draw;
        }
        return result;
    }

    static bool marker(Cursor& c,unsigned mask,size_t& target){
        return argument(c,1,mask)&&call(c,target);
    }

    // After the first submerged draw the client sets pass 2 and jumps over
    // the dry path, joining it at the common scene argument for the last draw.
    static bool joinsTail(std::string_view code,size_t begin,size_t dry,size_t sceneArg){
        for(auto p=begin;p<dry;++p){
            Cursor c{code,p};
            size_t target=0;
            if(argument(c,2,2)&&c.jump(0,target)&&c.at==dry&&target==sceneArg)return true;
        }
        return false;
    }

public:
    template<class SameFunction>
    static SpellPhase resolve(std::string_view code,SameFunction sameFunction) {
        // Scene flags passed to the same dispatcher bracket the liquid split.
        constexpr unsigned opaqueMask=0x200122,lateMask=0x20000;
        SpellPhase resolved;
        for(auto cursor=code.find('\xb9');cursor!=code.npos;cursor=code.find('\xb9',cursor+1)){
            Cursor first{code,cursor};
            size_t dispatch=0;
            if(!marker(first,opaqueMask,dispatch))continue;
            const auto opaque=findDraw(code,cursor>96?cursor-96:0,cursor,0,{});
            if(!opaque.target||opaque.target==dispatch)continue;
            const auto limit=(std::min)(code.size(),cursor+768);
            for(auto late=first.at;late<limit;++late){
                Cursor last{code,late};
                size_t again=0;
                if(!marker(last,lateMask,again)||again!=dispatch)continue;
                if(!sameFunction(opaque.start,last.at))continue;
                for(auto at=first.at;at<late;++at){
                    Cursor test{code,at};
                    size_t status=0,dry=0;
                    if(!argument(test,1,0)||!call(test,status)||status==dispatch||status==opaque.target||
                       !test.registers(0x85,false,0,0)||!test.branch(4,0,dry)||dry<=test.at||dry>=late)continue;
                    const auto air=drawAt(code,dry,2);
                    if(air.target!=opaque.target||air.scene!=opaque.scene||air.after>=late)continue;
                    const auto wet=findDraw(code,test.at,dry,1,opaque);
                    const auto tail=findDraw(code,air.after,late,1,opaque);
                    if(!wet.target||!tail.target||tail.sceneArg==tail.start||
                       !joinsTail(code,wet.after,dry,tail.sceneArg))continue;
                    if(resolved)return {};
                    resolved={wet.after,air.after,tail.after};
                }
            }
        }
        return resolved;
    }

    template<class Reader>
    static SpellPhase inspect(const NorthlightX64World::VerifiedImage& image,Reader get){
        using namespace NorthlightX64World;
        const auto base=image.world.base;
        if(!base||!image.text.size||!image.world.layout.d3d11Vtable)return {};
        const auto start=base+image.text.rva;
        std::unique_ptr<char[]> code(new(std::nothrow) char[image.text.size]);
        if(!code||!get(start,code.get(),image.text.size))return {};
        const ImageFunctions<Reader> functions{base,image.text,image.readOnly,image.exceptions,get};
        const auto relative=resolve({code.get(),image.text.size},[&](size_t begin,size_t end){
            const auto entry=image.text.rva+begin;
            return functions.body(functions(entry).rva).contains(entry,end-begin);
        });
        if(!relative)return {};
        return {start+relative.submerged,start+relative.air,start+relative.afterLiquid};
    }

    static const SpellPhase& verified(){
        using namespace NorthlightX64World;
        static const auto result=inspect(verifiedImage(),static_cast<bool(*)(uintptr_t,void*,size_t)>(read));
        return result;
    }

    static bool currentEarlyDraw() {
        const auto& witness=verified();
        if (!witness) return false;
        void *pcs[32];
        const auto count=CaptureStackBackTrace(0,32,pcs,nullptr);
        for (unsigned i=0;i<count;++i)
            if (witness.early(reinterpret_cast<uintptr_t>(pcs[i]))) return true;
        return false;
    }
};
}
