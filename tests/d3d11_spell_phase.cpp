#include "d3d11_spell_phase.h"
#include "mapped_x64_client.h"
#include <cassert>
#include <cstdio>
#include <string>

using namespace std::string_view_literals;
using nl11::SpellPhase;

static std::string codeFixture() {
    std::string code(320,'\xcc');
    const auto put=[&](size_t at,std::string_view bytes) { code.replace(at,bytes.size(),bytes); };
    const auto call=[&](size_t at,std::string_view instructions,int32_t target) {
        put(at,instructions);
        const auto displacement=target-int32_t(at+instructions.size()+4);
        std::memcpy(code.data()+at+instructions.size(),&displacement,4);
    };
    const auto pass1="\xba\x01\x00\x00\x00\x48\x8b\xcb\xe8"sv;
    const auto pass2="\xba\x02\x00\x00\x00\x48\x8b\xcb\xe8"sv;
    call(10,"\x33\xd2\x48\x8b\xcb\xe8"sv,260);
    call(38,"\xb9\x22\x01\x20\x00\xe8"sv,280);
    call(60,"\x33\xc9\xe8"sv,300);
    put(67,"\x85\xc0\x74\x22"sv);
    call(79,pass1,260);
    put(98,"\xba\x02\x00\x00\x00\xeb\x1e"sv);
    call(105,pass2,260);
    call(130,pass1,260);
    call(160,"\xb9\x00\x00\x02\x00\xe8"sv,280);
    return code;
}

static void checkClient(const wchar_t* path) {
    using namespace NorthlightX64World;
    const MappedX64Client image(path);
    const auto base=image.base;
    assert(base);
    const auto get=[&](uintptr_t address,void* out,size_t n){return image.readBytes(address,out,n);};
    auto client=inspectImage(base,get);
    const auto phase=SpellPhase::inspect(client,get);
    assert(phase);
    std::printf("Verified PE phase RVAs %ls submerged=0x%zx dry=0x%zx late=0x%zx\n",
        path,phase.submerged-base,phase.air-base,phase.afterLiquid-base);
    const auto exceptions=client.exceptions;
    client.exceptions={};
    assert(!SpellPhase::inspect(client,get));
    client.exceptions=exceptions;
    client.world.layout.d3d11Vtable=0;
    assert(!SpellPhase::inspect(client,get));
}

static SpellPhase resolve(std::string_view code){
    return SpellPhase::resolve(code,[&](size_t start,size_t end){return start<end&&end<=code.size();});
}

int wmain(int argc,wchar_t **argv) {
    const auto code=codeFixture();
    const auto phase=resolve(code);
    assert(phase.submerged==92 && phase.air==118 && phase.afterLiquid==143);
    assert(phase.early(92) && phase.early(118) && !phase.early(143) && !phase.early(20));
    assert(!resolve(code+code));
    for (const size_t index:{70,88,104,161,166}) {
        auto wrong=code;
        wrong[index]^=1;
        assert(!resolve(wrong));
    }
    assert(!SpellPhase::resolve(code,[](size_t start,size_t end){return start>=10&&end<165;}));
    auto other=code;
    for(auto at:{12,84,110,135}){ // move r14 to rcx using the opposite MOV encoding
        other[at]='\x4c';other[at+1]='\x89';other[at+2]='\xf1';
    }
    other[69]='\x0f';other[70]='\x84'; // near branch to the same dry block
    const int32_t skip=105-75;
    std::memcpy(other.data()+71,&skip,4);
    assert(resolve(other).submerged==92);
    other[86]='\xf9';assert(!resolve(other)); // wet draw now uses a different scene
    for (int i=1;i<argc;++i) checkClient(argv[i]);
    std::puts("D3D11 SpellFog phase verified for early dry and submerged draws with conservative rejection");
}
