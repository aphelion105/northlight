#include "d3d11_spell_phase.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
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

static void checkClient(const char *path) {
    std::ifstream in(path,std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>(in),{}};
    using NorthlightX64World::operand;
    assert(bytes.size()>=sizeof(IMAGE_DOS_HEADER));
    const auto dos=operand<IMAGE_DOS_HEADER>(bytes,0);
    assert(dos.e_magic==IMAGE_DOS_SIGNATURE && dos.e_lfanew>=0 &&
           size_t(dos.e_lfanew)+sizeof(IMAGE_NT_HEADERS64)<=bytes.size());
    const auto nt=operand<IMAGE_NT_HEADERS64>(bytes,size_t(dos.e_lfanew));
    assert(nt.Signature==IMAGE_NT_SIGNATURE && nt.FileHeader.Machine==IMAGE_FILE_MACHINE_AMD64);
    auto offset=size_t(dos.e_lfanew)+sizeof nt;
    assert(offset+nt.FileHeader.NumberOfSections*sizeof(IMAGE_SECTION_HEADER)<=bytes.size());
    for (unsigned i=0;i<nt.FileHeader.NumberOfSections;++i,offset+=sizeof(IMAGE_SECTION_HEADER)) {
        const auto section=operand<IMAGE_SECTION_HEADER>(bytes,offset);
        if (std::memcmp(section.Name,".text\0\0",8)) continue;
        assert(size_t(section.PointerToRawData)+section.SizeOfRawData<=bytes.size());
        const auto phase=SpellPhase::resolve(std::string_view(bytes).substr(section.PointerToRawData,section.SizeOfRawData));
        assert(phase);
        std::printf("Verified PE phase RVAs submerged=0x%zx dry=0x%zx late=0x%zx\n",
            section.VirtualAddress+phase.submerged,section.VirtualAddress+phase.air,section.VirtualAddress+phase.afterLiquid);
        return;
    }
    std::abort();
}

int main(int argc,char **argv) {
    const auto code=codeFixture();
    const auto phase=SpellPhase::resolve(code);
    assert(phase.submerged==92 && phase.air==118 && phase.afterLiquid==143);
    assert(phase.early(92) && phase.early(118) && !phase.early(143) && !phase.early(20));
    assert(!SpellPhase::resolve(code+code));
    for (const size_t index:{70,88,104,161,166}) {
        auto wrong=code;
        wrong[index]^=1;
        assert(!SpellPhase::resolve(wrong));
    }
    for (int i=1;i<argc;++i) checkClient(argv[i]);
    std::puts("D3D11 SpellFog phase verified for early dry and submerged draws with conservative rejection");
}
