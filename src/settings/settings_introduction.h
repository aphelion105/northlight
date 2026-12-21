#pragma once
#include <filesystem>
#include <fstream>
#include "settings_documents.h"

namespace NorthlightSettings {
// Installation-local acknowledgement, shared across hosts. Keep this outside
// the renderer documents so skipping setup cannot change a settings revision.
struct Introduction {
    static constexpr const char* marker="northlight-introduction.done";
    // A fresh install already has quality and regional templates. The installer
    // selects a backend and the first launch can write the entire HDR section.
    static bool hasPreviousSettings(const Document& quality,const Document& renderer){
        const auto overrides=[](const Document& saved,const Document& defaults){
            const auto factory=defaults.values();
            for(const auto& [section,fields]:saved.values()){
                const auto group=factory.find(section);
                for(const auto& [key,value]:fields){
                    // Backend is selected by the installer, even on a clean install.
                    if(key.empty()||value.empty()||(section=="renderer"&&key=="backend"))continue;
                    if(group==factory.end())return true;
                    const auto entry=group->second.find(key);
                    if(entry==group->second.end()||entry->second!=value)return true;
                }
            }
            return false;
        };
        if(overrides(quality,factoryQualityDocument()))return true;
        Document startup("[Renderer]\nDxvkEngineNameWorkaround=1\n");
        setStartupHdr(startup);
        return overrides(renderer,startup);
    }
    static bool seen(const std::filesystem::path& directory) noexcept {
        try {
            std::error_code ec;
            return std::filesystem::is_regular_file(directory/marker,ec);
        }catch(...){return false;}
    }
    static bool remember(const std::filesystem::path& directory) noexcept {
        try {
            // Existence alone is sufficient. Do not truncate an existing file.
            std::ofstream file(directory/marker,std::ios::binary|std::ios::app);
            file.close();
            return file.good();
        }catch(...){return false;}
    }
};
}
