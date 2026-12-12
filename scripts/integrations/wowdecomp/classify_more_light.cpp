#include "../../../src/lights/native_more_light_shader.h"
#include <cstdio>
#include <cstdint>
#include <vector>

// Input contains (terrain, word count, DX9 words) for each candidate vertex program.
int main() {
    FILE* input = std::fopen("classify.bin", "rb");
    if (!input) return 1;
    std::uint32_t header[2];
    for (;;) {
        const auto count = std::fread(header, 1, sizeof(header), input);
        if (!count && std::feof(input)) break;
        if (count != sizeof(header) || header[0] > 1) return 1;
        if (!header[1] || header[1] > 4096) return 1;
        std::vector<std::uint32_t> code(header[1]), transformed;
        if (std::fread(code.data(), sizeof(code.front()), code.size(), input) != code.size()) return 1;
        NorthlightNativeMoreLightShader::Kind kind;
        bool already = false;
        bool known = NorthlightNativeMoreLightShader::transform(
            code.data(), code.size(), header[0] != 0, transformed, kind, already);
        std::puts(known && already ? "MoreLight" : "native");
    }
    return std::ferror(input) || std::fclose(input);
}
