#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace NorthlightX64World {
struct ImageRange {
    uintptr_t rva=0, size=0;
    bool contains(uintptr_t at, uintptr_t count) const {
        return count<=size&&at>=rva&&at-rva<=size-count;
    }
};

template<size_t N>
size_t uniqueCode(std::string_view code,const char (&pattern)[N]) {
    // '?' masks variable instruction operands.
    static_assert(N>=2);
    if(code.size()<N-1)return code.size();
    const auto end=code.end()-(N-2);
    auto at=code.begin();
    size_t found=code.size();
    while((at=std::find(at,end,pattern[0]))!=end){
        if(std::equal(pattern,pattern+N-1,at,[](char expected,char actual){
            return expected=='?'||expected==actual;
        })){
            if(found!=code.size())return code.size();
            found=at-code.begin();
        }
        ++at;
    }
    return found;
}

template<class T>
inline T operand(std::string_view bytes,size_t at){
    T value;
    std::memcpy(&value,bytes.data()+at,sizeof value);
    return value;
}

struct CodeView {
    std::string_view bytes;
    uintptr_t rva=0;
    // Image-relative target of the rel32 operand at bytes[at+displacement] of an instruction this long.
    uintptr_t target(size_t at,unsigned displacement,unsigned length) const {
        if(at>=bytes.size()||length>bytes.size()-at||length<4||displacement>length-4)return 0;
        int32_t delta;
        std::memcpy(&delta,bytes.data()+at+displacement,sizeof delta);
        const int64_t result=int64_t(rva)+int64_t(at)+length+delta;
        return result>0?uintptr_t(result):0;
    }
    // Use image RVAs throughout a chain of references, including the first one.
    uintptr_t rip(uintptr_t address,unsigned displacement,unsigned length) const {
        return address>=rva?target(address-rva,displacement,length):0;
    }
    template<size_t N> uintptr_t unique(const char (&pattern)[N]) const {
        const auto at=uniqueCode(bytes,pattern);
        return at<bytes.size()?rva+at:0;
    }
    CodeView slice(ImageRange range) const {
        if(!ImageRange{rva,bytes.size()}.contains(range.rva,range.size))return {};
        return {bytes.substr(range.rva-rva,range.size),range.rva};
    }
    // Target of the call or jump (rel32) at an image-relative address.
    uintptr_t follow(uintptr_t address) const {return address>=rva?target(address-rva,1,5):0;}
    // Whether code at an image-relative address matches the pattern.
    template<size_t N> bool matches(uintptr_t address,const char (&pattern)[N]) const {
        if(address<rva||address-rva>bytes.size()||N-1>bytes.size()-(address-rva))return false;
        const auto* at=bytes.data()+(address-rva);
        return std::equal(pattern,pattern+N-1,at,[](char expected,char actual){return expected=='?'||expected==actual;});
    }
};
} // namespace NorthlightX64World
