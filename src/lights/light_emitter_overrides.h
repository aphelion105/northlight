#pragma once
// Runtime light emitter metadata (.fgm / FGM1) and persisted JSON overrides (northlight-light-overrides.json).
// Portable C++20; no Win32/Vulkan/ImGui dependencies.
#include "sha256_digest.h"
#include "utf8_path.h"
#include "world_local_lights.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace NorthlightLightOverrides {
inline constexpr uint32_t MetaVersion = 1;
inline constexpr uint32_t JsonVersion = 1;
inline constexpr uint32_t MaxTypes = 100000;
inline constexpr uint32_t MaxRecords = 1000000;
inline constexpr uint32_t MaxStringBytes = 1024;
inline constexpr float MinIntensity = 0.f;
inline constexpr float MaxIntensity = 50.f;
inline constexpr float MinDistance = 0.25f;
inline constexpr float MaxDistance = 200.f;

inline constexpr uint8_t CarriedCategory = 6; // runtime only, never in .fgm files

inline const char* categoryName(uint8_t category) {
    switch (category) {
    case 1: return "WMO light";
    case 2: return "WMO lamp";
    case 3: return "WMO window";
    case 4: return "M2 light";
    case 5: return "M2 emitter";
    case CarriedCategory: return "Carried light";
    default: return "Light";
    }
}

inline bool isM2Category(uint8_t category) {
    return category == 4 || category == 5;
}

inline std::string modelKeyForType(const std::string& typeId) {
    NorthlightDigest::Sha256 hash;
    const std::string tagged = "FGS3-v1:" + typeId;
    hash.update(tagged.data(), tagged.size());
    return hash.hex();
}

struct TypeEntry {
    std::string id;
    std::string name;
    uint8_t category = 0;
};

struct MetaRecord {
    uint64_t sourceId = 0;
    uint32_t typeIndex = 0;
    uint64_t placementUid = 0;
};

struct Metadata {
    std::vector<TypeEntry> types;
    std::vector<MetaRecord> records;

    void clear() {
        types.clear();
        records.clear();
    }
    bool empty() const { return records.empty(); }

    const TypeEntry* find(uint64_t sourceId, uint64_t* placementUid = nullptr) const {
        if (records.empty()) return nullptr;
        const auto it = std::lower_bound(records.begin(), records.end(), sourceId,
            [](const MetaRecord& r, uint64_t id) { return r.sourceId < id; });
        if (it == records.end() || it->sourceId != sourceId) return nullptr;
        if (placementUid) *placementUid = it->placementUid;
        return it->typeIndex < types.size() ? &types[it->typeIndex] : nullptr;
    }
};

inline bool readMetadata(const std::string& path, Metadata& out) {
    const uint32_t endian = 1;
    if (*reinterpret_cast<const unsigned char*>(&endian) != 1) return false;
    std::ifstream f(NorthlightFiles::pathFromUtf8(path), std::ios::binary);
    if (!f) return false;
    char magic[4] = {};
    uint32_t header[3] = {};
    f.read(magic, 4);
    f.read(reinterpret_cast<char*>(header), sizeof header);
    if (!f || std::memcmp(magic, "FGM1", 4) != 0 || header[0] != MetaVersion ||
        header[1] > MaxTypes || header[2] > MaxRecords)
        return false;
    Metadata candidate;
    candidate.types.resize(header[1]);
    for (uint32_t i = 0; i < header[1]; ++i) {
        uint32_t lengths[2] = {};
        uint8_t category = 0;
        f.read(reinterpret_cast<char*>(lengths), sizeof lengths);
        f.read(reinterpret_cast<char*>(&category), 1);
        if (!f || lengths[0] == 0 || lengths[0] > MaxStringBytes || lengths[1] > MaxStringBytes) return false;
        candidate.types[i].id.resize(lengths[0]);
        candidate.types[i].name.resize(lengths[1]);
        candidate.types[i].category = category;
        f.read(candidate.types[i].id.data(), lengths[0]);
        if (lengths[1]) f.read(candidate.types[i].name.data(), lengths[1]);
        if (!f) return false;
    }
    candidate.records.resize(header[2]);
    for (uint32_t i = 0; i < header[2]; ++i) {
        unsigned char raw[20] = {};
        f.read(reinterpret_cast<char*>(raw), sizeof raw);
        if (!f) return false;
        MetaRecord r{};
        std::memcpy(&r.sourceId, raw, 8);
        std::memcpy(&r.typeIndex, raw + 8, 4);
        std::memcpy(&r.placementUid, raw + 12, 8);
        if (r.typeIndex >= candidate.types.size()) return false;
        if (i && candidate.records[i - 1].sourceId >= r.sourceId) return false;
        candidate.records[i] = r;
    }
    out = std::move(candidate);
    return true;
}

inline std::string formatSourceId(uint64_t id) {
    char buf[17] = {};
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(id));
    return buf;
}

inline bool parseSourceId(const std::string& text, uint64_t& out) {
    size_t start = 0;
    if (text.size() >= 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) start = 2;
    if (start >= text.size() || text.size() - start > 16) return false;
    uint64_t value = 0;
    for (size_t i = start; i < text.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        uint64_t digit = 0;
        if (c >= '0' && c <= '9') digit = c - '0';
        else if (c >= 'a' && c <= 'f') digit = 10 + (c - 'a');
        else if (c >= 'A' && c <= 'F') digit = 10 + (c - 'A');
        else return false;
        value = (value << 4) | digit;
    }
    out = value;
    return true;
}

inline float baseIntensity(const NorthlightLocalLights::Light& l) {
    return std::max({l.diffuse[0], l.diffuse[1], l.diffuse[2]});
}

inline float clampIntensity(float v) {
    if (!std::isfinite(v)) return 0.f;
    return std::clamp(v, MinIntensity, MaxIntensity);
}

inline float clampDistance(float v) {
    if (!std::isfinite(v)) return MinDistance;
    return std::clamp(v, MinDistance, MaxDistance);
}

struct Override {
    bool hasIntensity = false;
    float intensity = 0.f;
    bool hasDistance = false;
    float distance = 0.f;
    bool hasSkipOwnShadow = false;
    bool skipOwnShadow = false;

    bool empty() const { return !hasIntensity && !hasDistance && !hasSkipOwnShadow; }
    bool operator==(const Override& o) const {
        return hasIntensity == o.hasIntensity && (!hasIntensity || intensity == o.intensity) &&
               hasDistance == o.hasDistance && (!hasDistance || distance == o.distance) &&
               hasSkipOwnShadow == o.hasSkipOwnShadow && (!hasSkipOwnShadow || skipOwnShadow == o.skipOwnShadow);
    }
    bool operator!=(const Override& o) const { return !(*this == o); }
};

namespace detail {
inline std::string escapeJson(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[7];
                std::snprintf(buf, sizeof buf, "\\u%04x", unsigned(c));
                out += buf;
            } else out.push_back(char(c));
        }
    }
    return out;
}

struct JsonParser {
    const std::string& s;
    size_t pos = 0;

    void skipSpace() {
        while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\r' || s[pos] == '\n')) ++pos;
    }
    bool consume(char c) {
        skipSpace();
        if (pos >= s.size() || s[pos] != c) return false;
        ++pos;
        return true;
    }
    bool parseString(std::string& out) {
        skipSpace();
        if (pos >= s.size() || s[pos] != '"') return false;
        ++pos;
        out.clear();
        while (pos < s.size()) {
            const char c = s[pos++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos >= s.size()) return false;
                const char e = s[pos++];
                switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    if (pos + 4 > s.size()) return false;
                    uint32_t code = 0;
                    for (int i = 0; i < 4; ++i) {
                        const char h = s[pos++];
                        code <<= 4;
                        if (h >= '0' && h <= '9') code |= uint32_t(h - '0');
                        else if (h >= 'a' && h <= 'f') code |= uint32_t(10 + h - 'a');
                        else if (h >= 'A' && h <= 'F') code |= uint32_t(10 + h - 'A');
                        else return false;
                    }
                    if (code < 0x80) out.push_back(char(code));
                    else if (code < 0x800) {
                        out.push_back(char(0xc0 | (code >> 6)));
                        out.push_back(char(0x80 | (code & 0x3f)));
                    } else {
                        out.push_back(char(0xe0 | (code >> 12)));
                        out.push_back(char(0x80 | ((code >> 6) & 0x3f)));
                        out.push_back(char(0x80 | (code & 0x3f)));
                    }
                    break;
                }
                default: return false;
                }
            } else {
                if (static_cast<unsigned char>(c) < 0x20) return false;
                out.push_back(c);
            }
        }
        return false;
    }
    bool parseNumber(double& out) {
        skipSpace();
        if (pos >= s.size()) return false;
        const char* start = s.c_str() + pos;
        char* end = nullptr;
        const double v = std::strtod(start, &end);
        if (end == start || !std::isfinite(v)) return false;
        pos = size_t(end - s.c_str());
        out = v;
        return true;
    }
    bool skipValue(int depth = 0) {
        if (depth > 32) return false;
        skipSpace();
        if (pos >= s.size()) return false;
        const char c = s[pos];
        if (c == '"') { std::string tmp; return parseString(tmp); }
        if (c == '{') {
            ++pos;
            if (consume('}')) return true;
            for (;;) {
                std::string k;
                if (!parseString(k) || !consume(':') || !skipValue(depth + 1)) return false;
                if (consume('}')) return true;
                if (!consume(',')) return false;
            }
        }
        if (c == '[') {
            ++pos;
            if (consume(']')) return true;
            for (;;) {
                if (!skipValue(depth + 1)) return false;
                if (consume(']')) return true;
                if (!consume(',')) return false;
            }
        }
        if (s.compare(pos, 4, "true") == 0) { pos += 4; return true; }
        if (s.compare(pos, 5, "false") == 0) { pos += 5; return true; }
        if (s.compare(pos, 4, "null") == 0) { pos += 4; return true; }
        double num = 0;
        return parseNumber(num);
    }
    bool parseBool(bool& out) {
        skipSpace();
        if (s.compare(pos, 4, "true") == 0) { pos += 4; out = true; return true; }
        if (s.compare(pos, 5, "false") == 0) { pos += 5; out = false; return true; }
        return false;
    }
    bool parseOverride(Override& out) {
        out = {};
        if (!consume('{')) return false;
        if (consume('}')) return true;
        for (;;) {
            std::string key;
            if (!parseString(key) || !consume(':')) return false;
            if (key == "intensity") {
                double v = 0;
                if (!parseNumber(v)) return false;
                out.hasIntensity = true;
                out.intensity = clampIntensity(float(v));
            } else if (key == "distance") {
                double v = 0;
                if (!parseNumber(v)) return false;
                out.hasDistance = true;
                out.distance = clampDistance(float(v));
            } else if (key == "skip_own_shadow") {
                bool v = false;
                if (!parseBool(v)) return false;
                out.hasSkipOwnShadow = true;
                out.skipOwnShadow = v;
            } else {
                if (!skipValue()) return false;
            }
            if (consume('}')) return true;
            if (!consume(',')) return false;
        }
    }
};
} // namespace detail

struct Store {
    std::map<std::string, Override> byType;
    std::map<uint64_t, Override> byInstance;
    uint64_t revision = 0;

    void clear() {
        byType.clear();
        byInstance.clear();
        ++revision;
    }

    bool empty() const { return byType.empty() && byInstance.empty(); }

    void setType(const std::string& typeId, const Override& ov) {
        if (ov.empty()) {
            if (byType.erase(typeId)) ++revision;
            return;
        }
        auto it = byType.find(typeId);
        if (it != byType.end() && it->second == ov) return;
        byType[typeId] = ov;
        ++revision;
    }

    void setInstance(uint64_t sourceId, const Override& ov) {
        if (ov.empty()) {
            if (byInstance.erase(sourceId)) ++revision;
            return;
        }
        auto it = byInstance.find(sourceId);
        if (it != byInstance.end() && it->second == ov) return;
        byInstance[sourceId] = ov;
        ++revision;
    }

    bool resolve(uint64_t sourceId, const Metadata* meta, Override& out) const {
        out = {};
        if (meta && !byType.empty()) {
            if (const TypeEntry* entry = meta->find(sourceId)) {
                const auto it = byType.find(entry->id);
                if (it != byType.end()) out = it->second;
            }
        }
        if (!byInstance.empty()) {
            const auto it = byInstance.find(sourceId);
            if (it != byInstance.end()) {
                if (it->second.hasIntensity) {
                    out.hasIntensity = true;
                    out.intensity = it->second.intensity;
                }
                if (it->second.hasDistance) {
                    out.hasDistance = true;
                    out.distance = it->second.distance;
                }
                if (it->second.hasSkipOwnShadow) {
                    out.hasSkipOwnShadow = true;
                    out.skipOwnShadow = it->second.skipOwnShadow;
                }
            }
        }
        return !out.empty();
    }

    static void applyOne(NorthlightLocalLights::Light& l, const Override& ov) {
        if (ov.hasIntensity) {
            const float target = clampIntensity(ov.intensity);
            const float peak = baseIntensity(l);
            const float scale = peak > 1e-6f ? (target / peak) : 0.f;
            for (float& c : l.diffuse) c *= scale;
        }
        if (ov.hasDistance) {
            const float target = clampDistance(ov.distance);
            const float oldEnd = l.attenuationEnd;
            l.attenuationEnd = target;
            if (oldEnd > 1e-6f) l.attenuationStart = std::clamp(l.attenuationStart * (target / oldEnd), 0.f, target * 0.95f);
            else l.attenuationStart = std::min(l.attenuationStart, target * 0.5f);
        }
    }

    void apply(const std::vector<NorthlightLocalLights::Light>& base, const Metadata* meta,
               std::vector<NorthlightLocalLights::Light>& out) const {
        out = base;
        if (empty()) return;
        for (auto& l : out) {
            Override ov;
            if (resolve(l.sourceId, meta, ov)) applyOne(l, ov);
        }
    }

    std::string toJson() const {
        std::ostringstream os;
        os << "{\n  \"version\": " << JsonVersion << ",\n  \"types\": {";
        bool first = true;
        for (const auto& [id, ov] : byType) {
            if (ov.empty()) continue;
            os << (first ? "\n" : ",\n") << "    \"" << detail::escapeJson(id) << "\": {";
            bool fieldFirst = true;
            if (ov.hasIntensity) {
                char buf[32];
                std::snprintf(buf, sizeof buf, "%.4g", double(ov.intensity));
                os << " \"intensity\": " << buf;
                fieldFirst = false;
            }
            if (ov.hasDistance) {
                char buf[32];
                std::snprintf(buf, sizeof buf, "%.4g", double(ov.distance));
                os << (fieldFirst ? " " : ", ") << "\"distance\": " << buf;
                fieldFirst = false;
            }
            if (ov.hasSkipOwnShadow) {
                os << (fieldFirst ? " " : ", ") << "\"skip_own_shadow\": " << (ov.skipOwnShadow ? "true" : "false");
            }
            os << " }";
            first = false;
        }
        os << (first ? "},\n" : "\n  },\n") << "  \"instances\": {";
        first = true;
        for (const auto& [id, ov] : byInstance) {
            if (ov.empty()) continue;
            os << (first ? "\n" : ",\n") << "    \"" << formatSourceId(id) << "\": {";
            bool fieldFirst = true;
            if (ov.hasIntensity) {
                char buf[32];
                std::snprintf(buf, sizeof buf, "%.4g", double(ov.intensity));
                os << " \"intensity\": " << buf;
                fieldFirst = false;
            }
            if (ov.hasDistance) {
                char buf[32];
                std::snprintf(buf, sizeof buf, "%.4g", double(ov.distance));
                os << (fieldFirst ? " " : ", ") << "\"distance\": " << buf;
                fieldFirst = false;
            }
            if (ov.hasSkipOwnShadow) {
                os << (fieldFirst ? " " : ", ") << "\"skip_own_shadow\": " << (ov.skipOwnShadow ? "true" : "false");
            }
            os << " }";
            first = false;
        }
        os << (first ? "}\n}\n" : "\n  }\n}\n");
        return os.str();
    }

    bool parseJson(const std::string& text, std::string* error = nullptr) {
        detail::JsonParser p{text, 0};
        if (!p.consume('{')) {
            if (error) *error = "Expected JSON object";
            return false;
        }
        std::map<std::string, Override> nextTypes;
        std::map<uint64_t, Override> nextInstances;
        int version = -1;
        if (!p.consume('}')) {
            for (;;) {
                std::string key;
                if (!p.parseString(key) || !p.consume(':')) {
                    if (error) *error = "Malformed JSON key";
                    return false;
                }
                if (key == "version") {
                    double v = 0;
                    if (!p.parseNumber(v)) {
                        if (error) *error = "Invalid version";
                        return false;
                    }
                    version = int(v);
                } else if (key == "types") {
                    if (!p.consume('{')) {
                        if (error) *error = "Expected object for types";
                        return false;
                    }
                    if (!p.consume('}')) {
                        for (;;) {
                            std::string typeId;
                            Override ov;
                            if (!p.parseString(typeId) || !p.consume(':') || !p.parseOverride(ov)) {
                                if (error) *error = "Malformed types entry";
                                return false;
                            }
                            if (!typeId.empty() && !ov.empty()) nextTypes[typeId] = ov;
                            if (p.consume('}')) break;
                            if (!p.consume(',')) {
                                if (error) *error = "Expected comma in types";
                                return false;
                            }
                        }
                    }
                } else if (key == "instances") {
                    if (!p.consume('{')) {
                        if (error) *error = "Expected object for instances";
                        return false;
                    }
                    if (!p.consume('}')) {
                        for (;;) {
                            std::string idText;
                            Override ov;
                            if (!p.parseString(idText) || !p.consume(':') || !p.parseOverride(ov)) {
                                if (error) *error = "Malformed instances entry";
                                return false;
                            }
                            uint64_t id = 0;
                            if (parseSourceId(idText, id) && !ov.empty()) nextInstances[id] = ov;
                            if (p.consume('}')) break;
                            if (!p.consume(',')) {
                                if (error) *error = "Expected comma in instances";
                                return false;
                            }
                        }
                    }
                } else {
                    if (!p.skipValue()) {
                        if (error) *error = "Invalid JSON value";
                        return false;
                    }
                }
                if (p.consume('}')) break;
                if (!p.consume(',')) {
                    if (error) *error = "Expected comma in root object";
                    return false;
                }
            }
        }
        p.skipSpace();
        if (p.pos != text.size()) {
            if (error) *error = "Trailing characters after JSON object";
            return false;
        }
        if (version != int(JsonVersion)) {
            if (error) *error = "Unsupported overrides version";
            return false;
        }
        byType = std::move(nextTypes);
        byInstance = std::move(nextInstances);
        ++revision;
        return true;
    }

    bool loadJson(const std::filesystem::path& path, std::string* error = nullptr) {
        std::error_code ec;
        if (!std::filesystem::exists(path, ec)) {
            byType.clear();
            byInstance.clear();
            ++revision;
            return true;
        }
        std::ifstream f(path, std::ios::binary);
        if (!f) {
            if (error) *error = "Could not open light overrides file";
            return false;
        }
        std::ostringstream ss;
        ss << f.rdbuf();
        return parseJson(ss.str(), error);
    }

    bool saveJson(const std::filesystem::path& path, std::string* error = nullptr) const {
        const std::string payload = toJson();
        std::filesystem::path tmp = path;
        tmp += ".tmp";
        {
            std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
            if (!f) {
                if (error) *error = "Could not create temporary light overrides file";
                return false;
            }
            f.write(payload.data(), std::streamsize(payload.size()));
            f.flush();
            if (!f) {
                if (error) *error = "Could not write light overrides file";
                return false;
            }
        }
        std::error_code ec;
        std::filesystem::rename(tmp, path, ec);
        if (ec) {
            std::error_code rmEc;
            std::filesystem::remove(path, rmEc);
            ec.clear();
            std::filesystem::rename(tmp, path, ec);
            if (ec) {
                std::filesystem::remove(tmp, rmEc);
                if (error) *error = "Could not replace light overrides file";
                return false;
            }
        }
        return true;
    }
};
} // namespace NorthlightLightOverrides
