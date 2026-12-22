#pragma once
#include <windows.h>
#include "x64_code_view.h"

namespace NorthlightX64World {
// A function may span multiple adjacent unwind entries when MSVC saves
// nonvolatile registers part way through a routine. Only extend a search
// past the primary entry if the next one explicitly chains back into it.
template<class Reader> struct ImageFunctions {
    uintptr_t base;
    ImageRange text,readOnly,table;
    Reader get;

    using Entry=IMAGE_RUNTIME_FUNCTION_ENTRY;
    bool find(uintptr_t rva,Entry& entry) const {
        if(!text.contains(rva,1)||table.size%sizeof(Entry))return false;
        size_t first=0,end=table.size/sizeof(Entry);
        while(first<end){
            const auto mid=first+(end-first)/2;
            if(!get(base+table.rva+mid*sizeof(Entry),&entry,sizeof entry))return false;
            if(rva<entry.BeginAddress)end=mid;
            else if(rva>=entry.EndAddress)first=mid+1;
            else return text.contains(entry.BeginAddress,entry.EndAddress-entry.BeginAddress);
        }
        return false;
    }
    ImageRange operator()(uintptr_t rva) const {
        Entry entry{};
        if(!find(rva,entry))return {};
        return {entry.BeginAddress,entry.EndAddress-entry.BeginAddress};
    }
    ImageRange body(uintptr_t start) const {
        auto result=(*this)(start);
        if(!start||start!=result.rva)return {};
        for(unsigned fragment=1;fragment<32;++fragment){
            const auto end=start+result.size;
            Entry next{},parent{},actual{};
            unsigned char header[4];
            if(!find(end,next)||next.BeginAddress!=end||
               !readOnly.contains(next.UnwindData,sizeof header)||
               !get(base+next.UnwindData,header,sizeof header)||header[0]!=0x21)break;
            // UNW_FLAG_CHAININFO, version 1. Unwind codes are padded to an even count.
            const uintptr_t chain=next.UnwindData+4+((header[2]+1u)&~1u)*2;
            if(!readOnly.contains(chain,sizeof parent)||!get(base+chain,&parent,sizeof parent)||
               parent.BeginAddress<start||parent.EndAddress>end||!find(parent.BeginAddress,actual)||
               std::memcmp(&actual,&parent,sizeof parent))break;
            result.size=next.EndAddress-start;
        }
        return result;
    }
};
} // namespace NorthlightX64World
