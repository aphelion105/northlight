#include "Engine/Source/Retail/RetailShader.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    const std::filesystem::path source = argv[1], destination = argv[2];
    for (const auto& entry : std::filesystem::directory_iterator(source)) {
        std::ifstream input(entry.path(), std::ios::binary);
        const std::vector<uint8_t> original{std::istreambuf_iterator<char>(input), {}};
        std::vector<uint8_t> patched;
        std::string error;
        if (!Retail::AddGlowLayer(original, patched, error)) {
            std::fprintf(stderr, "%s: %s\n", entry.path().filename().string().c_str(), error.c_str());
            return 1;
        }
        std::ofstream output(destination / entry.path().filename(), std::ios::binary);
        if (!output.write(reinterpret_cast<const char*>(patched.data()), patched.size())) return 1;
    }
}
