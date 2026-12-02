// Offline conversion of legacy bytecode with wowdecomp's stock D3D11 shader translator.
#include "Engine/Source/Gx/CGxDeviceD3d11/ShaderTranslator.h"
#include "../../src/proxy/patch_terrain_shadow.h"
#include <cstdio>
#include <fstream>
#include <iterator>

int main(int argc,char **argv) {
    const bool terrain=argc==4 && !std::strcmp(argv[3],"--neutral-terrain");
    if (argc!=3 && !terrain) { std::fprintf(stderr,"Usage: translate_d3d11 input.bin output.hlsl [--neutral-terrain]\n"); return 2; }
    std::ifstream input(argv[1],std::ios::binary);
    if (!input) return 1;
    std::vector<uint8_t> code{std::istreambuf_iterator<char>(input),{}};
    if (terrain) {
        if (code.size()%4) return 3;
        std::vector<uint32_t> words(code.size()/4),neutral;
        std::memcpy(words.data(),code.data(),code.size());
        if (!NorthlightTerrainShadow::patch(words.data(),words.size(),neutral)) return 3;
        std::memcpy(code.data(),neutral.data(),code.size());
    }
    std::string source;
    D3d9ShaderInfo info;
    if (!D3d9ShaderToHlsl(code.data(),code.size(),source,info)) {
        std::fprintf(stderr,"Unsupported shader instruction %u in %s\n",info.m_failOp,argv[1]); return 1;
    }
    return std::ofstream(argv[2],std::ios::binary).write(source.data(),source.size()) ? 0 : 1;
}
