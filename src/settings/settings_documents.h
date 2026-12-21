#pragma once
#include <iomanip>
#include "settings_store.h"
#include "settings_defaults.h"
#include "hdr_settings_contract.h"

namespace NorthlightSettings {
using Images=std::array<FileImage,FileCount>;
using Documents=std::array<Document,FileCount>;
inline Documents documents(const Images& a){Documents d;for(unsigned i=0;i<FileCount;++i)d[i]=Document(a[i].raw);return d;}
inline Document factoryQualityDocument(){return Document("[Quality]\nLocalLightLimitsVersion=2\nPreset=Quality\n");}
inline Documents factoryDocuments(){return {factoryQualityDocument(),Document("[Renderer]\nBackend=dxvk\n"),Document(kSettingsFactoryCelestial),Document(kSettingsFactoryShadowRange),Document(kSettingsFactoryWater),Document(kSettingsFactoryWaterHost)};}
inline std::string number(float f){std::ostringstream s;s<<std::setprecision(6)<<f;return s.str();}

// Startup migration and first-run detection must agree on every generated value.
inline void setStartupHdr(Document& renderer){
    for(const auto& key:NorthlightHdrSettingsContract::Keys){
        const auto value=NorthlightHdrSettingsContract::mode(key)?"Auto":number(key.value);
        renderer.set("Renderer",key.name,&value);
    }
    const std::string version="2";
    renderer.set("Renderer","HDRPipelineVersion",&version);
}
}
