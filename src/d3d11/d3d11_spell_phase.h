#pragma once
#include "../world/world_context_x64_image.h"

namespace nl11 {
struct SpellPhase {
    size_t submerged=0,air=0,afterLiquid=0;
    explicit operator bool() const { return submerged && air && afterLiquid; }
    bool early(size_t pc) const { return pc && (pc==submerged || pc==air); }

    static SpellPhase resolve(std::string_view code) {
        using namespace std::string_view_literals;
        constexpr auto opaqueCursor="\xb9\x22\x01\x20\x00\xe8"sv,lateCursor="\xb9\x00\x00\x02\x00\xe8"sv;
        constexpr auto opaqueM2="\x33\xd2\x48\x8b\xcb\xe8"sv;
        constexpr auto passOne="\xba\x01\x00\x00\x00\x48\x8b\xcb\xe8"sv;
        constexpr auto passTwo="\xba\x02\x00\x00\x00\x48\x8b\xcb\xe8"sv;
        constexpr auto liquidStatus="\x33\xc9\xe8"sv;
        const auto call=[&](size_t pc) -> size_t {
            if (pc>=code.size() || code.size()-pc<5 || uint8_t(code[pc])!=0xe8) return code.size();
            const auto target=int64_t(pc)+5+NorthlightX64World::operand<int32_t>(code,pc+1);
            return target>=0 && uint64_t(target)<code.size()?size_t(target):code.size();
        };
        const auto jump=[&](size_t pc) { return int64_t(pc)+2+int8_t(code[pc+1]); };
        SpellPhase resolved;
        for (auto cursor=code.find(opaqueCursor);cursor!=code.npos;cursor=code.find(opaqueCursor,cursor+1)) {
            const auto earlier=code.rfind(opaqueM2,cursor);
            if (earlier==code.npos || cursor-earlier>96) continue;
            const auto draw=call(earlier+5),shadow=call(cursor+5);
            if (draw==code.size() || shadow==code.size() || draw==shadow) continue;
            const auto late=code.find(lateCursor,cursor+10);
            if (late==code.npos || late-cursor>768 || call(late+5)!=shadow) continue;

            // The liquid-status test jumps over the submerged path to the dry M2 pass.
            // Both branches call the same Draw function with their first transparent pass.
            for (auto at=code.find(liquidStatus,cursor+10);at!=code.npos && at+11<late;
                 at=code.find(liquidStatus,at+1)) {
                if (call(at+2)==code.size() || code.substr(at+7,3)!="\x85\xc0\x74"sv) continue;
                const auto dry=jump(at+9);
                if (dry<int64_t(at+18) || dry+13>=int64_t(late) || code.substr(size_t(dry),9)!=passTwo ||
                    call(size_t(dry)+8)!=draw) continue;
                const auto wet=code.find(passOne,at+11);
                const auto tail=code.find(passOne,size_t(dry)+13);
                if (wet==code.npos || wet+13>size_t(dry)-7 || tail==code.npos || tail+13>late ||
                    call(wet+8)!=draw || call(tail+8)!=draw ||
                    code.substr(size_t(dry)-7,6)!="\xba\x02\x00\x00\x00\xeb"sv ||
                    jump(size_t(dry)-2)!=int64_t(tail+5)) continue;
                if (resolved) return {};
                resolved={wet+13,size_t(dry)+13,tail+13};
            }
        }
        return resolved;
    }

    static bool currentEarlyDraw() {
        using namespace NorthlightX64World;
        static const auto witness=[] {
            const auto &image=verifiedImage();
            const auto base=image.world.base;
            if (!base || !image.text.size) return SpellPhase{};
            const auto start=base+image.text.rva;
            std::unique_ptr<char[]> code(new(std::nothrow) char[image.text.size]);
            if (!code || !read(start,code.get(),image.text.size)) return SpellPhase{};
            const auto relative=resolve({code.get(),image.text.size});
            if (!relative) return SpellPhase{};
            DWORD64 module=0;
            const auto function=RtlLookupFunctionEntry(start+relative.submerged-1,&module,nullptr);
            if (!function || module!=base ||
                RtlLookupFunctionEntry(start+relative.air-1,&module,nullptr)!=function ||
                RtlLookupFunctionEntry(start+relative.afterLiquid-1,&module,nullptr)!=function) return SpellPhase{};
            return SpellPhase{start+relative.submerged,start+relative.air,start+relative.afterLiquid};
        }();
        if (!witness) return false;
        void *pcs[32];
        const auto count=CaptureStackBackTrace(0,32,pcs,nullptr);
        for (unsigned i=0;i<count;++i)
            if (witness.early(reinterpret_cast<uintptr_t>(pcs[i]))) return true;
        return false;
    }
};
}
