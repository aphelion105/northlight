// Offline conversion of legacy bytecode with wowdecomp's stock D3D11 shader translator.
#include "Engine/Source/Gx/CGxDeviceD3d11/ShaderTranslator.h"
#include "../../src/proxy/patch_terrain_shadow.h"
#include "../../src/proxy/model_normal_mrt_patch.h"
#include <cstdio>
#include <fstream>
#include <iterator>

int main(int argc,char **argv) {
    const bool terrain=argc==4 && !std::strcmp(argv[3],"--neutral-terrain");
    const bool terrainNormal=argc==4 && !std::strcmp(argv[3],"--normal-terrain");
    const bool modelNormal=argc==4 && !std::strcmp(argv[3],"--normal-model");
    if (argc!=3 && !terrain && !terrainNormal && !modelNormal) {
        std::fprintf(stderr,"Usage: translate_d3d11 input.bin output.hlsl [--neutral-terrain|--normal-terrain|--normal-model]\n"); return 2;
    }
    std::ifstream input(argv[1],std::ios::binary);
    if (!input) return 1;
    std::vector<uint8_t> code{std::istreambuf_iterator<char>(input),{}};
    unsigned semantic=0;
    if (terrain || terrainNormal || modelNormal) {
        if (code.size()%4) return 3;
        std::vector<uint32_t> words(code.size()/4),neutral;
        std::memcpy(words.data(),code.data(),code.size());
        // The extra varying will receive its own semantic after translation.
        // An empty valid SM3 pixel signature therefore reserves no texcoords.
        constexpr unsigned noInputs[]={0xffff0300u,0x02000001u,0x800f0800u,0xa0e40000u,65535u};
        if (terrain ? !NorthlightTerrainShadow::patch(words.data(),words.size(),neutral) :
                      !NorthlightModelNormalMrt::vertex(words.data(),words.size(),noInputs,std::size(noInputs),neutral,semantic,terrainNormal)) return 3;
        code.resize(neutral.size()*sizeof(uint32_t));
        std::memcpy(code.data(),neutral.data(),code.size());
    }
    std::string source;
    D3d9ShaderInfo info;
    if (!D3d9ShaderToHlsl(code.data(),code.size(),source,info)) {
        std::fprintf(stderr,"Unsupported shader instruction %u in %s\n",info.m_failOp,argv[1]); return 1;
    }
    if (terrainNormal || modelNormal) {
        const auto output="  OUT.gx_i"+std::to_string(semantic+2)+" = ";
        const auto statement=source.find(output);
        const auto end=source.find(';',statement);
        const auto declaration=source.find("struct VSOut {");
        if (statement==std::string::npos || end==std::string::npos || declaration==std::string::npos) return 3;
        const auto temporary=source.substr(statement+output.size(),end-statement-output.size());
        source.replace(statement,end-statement,"  OUT.nlReceiverNormal = "+temporary);
        // Pixel inputs end after the fixed COLOR/TEXCOORD/FOG register bank.
        // Put the matching varying before the rasterizer-only clip outputs.
        const auto clip=source.find("  float4 gx_cd0",declaration);
        if (clip==std::string::npos) return 3;
        source.insert(clip,"  float4 nlReceiverNormal : NLRECEIVERNORMAL0;\n");
    }
    return std::ofstream(argv[2],std::ios::binary).write(source.data(),source.size()) ? 0 : 1;
}
