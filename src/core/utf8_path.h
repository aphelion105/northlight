#pragma once
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>

// Renderer narrow paths are UTF-8; Windows CRT narrow file APIs use the system code page.
namespace NorthlightFiles {
template<class Char> inline std::string utf8Bytes(const std::basic_string<Char>& value){
    static_assert(sizeof(Char)==1);
    return std::string(reinterpret_cast<const char*>(value.data()),value.size());
}
inline std::string pathUtf8(const std::filesystem::path& path){
    return utf8Bytes(path.u8string());
}

inline std::filesystem::path pathFromUtf8(std::string_view value){
#ifdef __cpp_char8_t
    return std::filesystem::path(std::u8string(value.begin(),value.end()));
#else
    return std::filesystem::u8path(value);
#endif
}

inline FILE* open(const std::filesystem::path& path,const char* mode){
#ifdef _WIN32
    const std::wstring wideMode(mode,mode+std::strlen(mode));
    return _wfopen(path.c_str(),wideMode.c_str());
#else
    return std::fopen(path.c_str(),mode);
#endif
}

inline FILE* open(const char* path,const char* mode){
#ifdef _WIN32
    return open(pathFromUtf8(path),mode);
#else
    return std::fopen(path,mode);
#endif
}
}
