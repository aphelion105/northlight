#pragma once

#include "world_gi.h"
#include <array>

namespace NorthlightPointTransmission {
constexpr unsigned UploadWidth = 1024;
constexpr size_t MaxTriangles = 65536;
constexpr size_t MaxMaskBytes = 4u * 1024u * 1024u;
using Texel = std::array<float, 4>;

struct Payload {
    std::vector<Texel> vertices;
    std::vector<uint8_t> masks;
    unsigned vertexCount = 0;
};

inline Payload pack(const NorthlightGI::WorldScene& scene, NorthlightGI::Vec3 origin) {
    if (scene.triangles.empty() || scene.triangles.size() > MaxTriangles) return {};
    Payload out;
    out.masks.push_back(255); // The default sample for a material without a texture.
    std::vector<Texel> masks;
    masks.reserve(scene.materials.size());
    for (const auto& material : scene.materials) {
        const auto texels = material.texels();
        if (texels.empty()) {
            masks.push_back({0, 0, 1, 1});
            continue;
        }
        const size_t count = size_t(material.width) * material.height;
        if (texels.size() != 4 * count || count > MaxMaskBytes - out.masks.size()) return {};
        masks.push_back({0, float(out.masks.size()), float(material.width), float(material.height)});
        const size_t first = out.masks.size();
        out.masks.resize(first + count);
        for (size_t i = 0; i < count; ++i)
            out.masks[first + i] = float(texels.data()[4 * i + 3]) / 255.f >= material.alphaCutoff ? 255 : 0;
    }

    out.vertexCount = static_cast<unsigned>(3 * scene.triangles.size());
    const auto padded = [](size_t size) { return (size + UploadWidth - 1) / UploadWidth * UploadWidth; };
    out.vertices.reserve(padded(2 * out.vertexCount));
    for (const auto& triangle : scene.triangles) {
        const auto& layout = masks[triangle.material];
        for (uint32_t index : {triangle.v0, triangle.v1, triangle.v2}) {
            const auto& vertex = scene.vertices[index];
            const auto position = vertex.position - origin;
            out.vertices.push_back({position.x, position.y, position.z, vertex.u});
            out.vertices.push_back({vertex.v, layout[1], layout[2], layout[3]});
        }
    }
    out.vertices.resize(padded(out.vertices.size()));
    out.masks.resize(padded(out.masks.size()));
    return out;
}
}
