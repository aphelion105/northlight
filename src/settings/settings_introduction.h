#pragma once
#include <filesystem>
#include <fstream>

namespace NorthlightSettings {
// Installation-local acknowledgement, shared across hosts. Keep this outside
// the renderer documents so skipping setup cannot change a settings revision.
struct Introduction {
    static constexpr const char* marker="northlight-introduction.done";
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
