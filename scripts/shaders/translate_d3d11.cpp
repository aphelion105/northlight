// Offline conversion of legacy bytecode with wowdecomp's stock D3D11 shader translator.
#include "Engine/Source/Gx/CGxDeviceD3d11/ShaderTranslator.h"
#include "../../src/proxy/patch_terrain_shadow.h"
#include "../../src/proxy/model_normal_mrt_patch.h"
#include "native_hdr_lighting.h"
#include <cstdio>
#include <cwchar>
#include <d3dcompiler.h>
#include <wrl/client.h>
#pragma comment(lib, "d3dcompiler.lib")
#include <fstream>
#include <iterator>

// The player installer uses the Windows shader compiler without requiring the SDK's fxc.exe.
static int compile(const wchar_t* stage,const wchar_t* source,const wchar_t* output) {
    const char* profile=!std::wcscmp(stage,L"ps") ? "ps_5_0" : !std::wcscmp(stage,L"vs") ? "vs_5_0" : nullptr;
    if (!profile) return 2;
    Microsoft::WRL::ComPtr<ID3DBlob> code,errors;
    const auto hr=D3DCompileFromFile(source,nullptr,D3D_COMPILE_STANDARD_FILE_INCLUDE,"main",profile,
                                     D3DCOMPILE_OPTIMIZATION_LEVEL1,0,&code,&errors);
    if (FAILED(hr)) {
        if (errors) std::fwrite(errors->GetBufferPointer(),1,errors->GetBufferSize(),stderr);
        return 1;
    }
    return std::ofstream(output,std::ios::binary).write(static_cast<const char*>(code->GetBufferPointer()),
                                                       code->GetBufferSize()) ? 0 : 1;
}

int wmain(int argc,wchar_t **argv) {
    if (argc==5 && !std::wcscmp(argv[1],L"--compile")) return compile(argv[2],argv[3],argv[4]);
    const bool terrain=argc==4 && !std::wcscmp(argv[3],L"--neutral-terrain");
    const bool hdrTerrain=argc>=4 && !std::wcscmp(argv[3],L"--hdr-terrain");
    const bool hdrModel=argc>=4 && !std::wcscmp(argv[3],L"--hdr-model");
    const bool hdrEmitter=argc==4 && !std::wcscmp(argv[3],L"--hdr-emissive");
    const bool hdrWorld=hdrEmitter || hdrTerrain || hdrModel || (argc>=4 && !std::wcscmp(argv[3],L"--hdr-wmo"));
    const bool hdrNormal=hdrWorld && argc==5 && !std::wcscmp(argv[4],L"--normal");
    const bool terrainNormal=(argc==4 && !std::wcscmp(argv[3],L"--normal-terrain")) || (hdrNormal && hdrTerrain);
    const bool modelNormal=(argc==4 && !std::wcscmp(argv[3],L"--normal-model")) || (hdrNormal && !hdrTerrain);
    if (argc!=3 && !terrain && !terrainNormal && !modelNormal && !(hdrWorld && argc==4)) {
        std::fprintf(stderr,"Usage: translate_d3d11 input.bin output.hlsl [--neutral-terrain|--normal-terrain|--normal-model|--hdr-{terrain,model,wmo,emissive} [--normal]]\n"); return 2;
    }
    std::ifstream input(argv[1],std::ios::binary);
    if (!input) return 1;
    std::vector<uint8_t> code{std::istreambuf_iterator<char>(input),{}};
    unsigned semantic=0;
    if (terrain || terrainNormal || modelNormal || hdrWorld) {
        if (code.size()%4) return 3;
        std::vector<uint32_t> words(code.size()/4),neutral;
        std::memcpy(words.data(),code.data(),code.size());
        if (hdrWorld) {
            // Use the exact same RGB-only derivation as D3D9. The original
            // program, including W, is still used for all non-HDR draws.
            if (words.empty() || words[0]!=0xfffe0300u ||
                !NorthlightNativeHdrLighting::transform(words.data(),words.size(),hdrTerrain,neutral,hdrEmitter)) return 3;
            words.swap(neutral);
            neutral.clear();
        }
        // The extra varying will receive its own semantic after translation.
        // An empty valid SM3 pixel signature therefore reserves no texcoords.
        constexpr unsigned noInputs[]={0xffff0300u,0x02000001u,0x800f0800u,0xa0e40000u,65535u};
        if (terrain) {
            if (!NorthlightTerrainShadow::patch(words.data(),words.size(),neutral)) return 3;
        } else if (terrainNormal || modelNormal) {
            if (!NorthlightModelNormalMrt::vertex(words.data(),words.size(),noInputs,std::size(noInputs),neutral,semantic,terrainNormal)) return 3;
        } else neutral.swap(words);
        code.resize(neutral.size()*sizeof(uint32_t));
        std::memcpy(code.data(),neutral.data(),code.size());
    }
    std::string source;
    D3d9ShaderInfo info;
    if (!D3d9ShaderToHlsl(code.data(),code.size(),source,info)) {
        std::fprintf(stderr,"Unsupported shader instruction %u in %ls\n",info.m_failOp,argv[1]); return 1;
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
