#pragma once

#include <cstddef>
#include <cstring>

// Track the last upload in CPU memory. Equality includes the length because
// Native zeroes unused rows while the layer preserves the preceding suffix.
namespace NorthlightEffectRows {
template<std::size_t Rows> class LastUpload {
    unsigned char data[Rows*16];
    std::size_t count=Rows+1;
public:
    void reset(){count=Rows+1;}
    bool reuse(const void* rows,std::size_t n){
        if(n>Rows||(n&&!rows)){reset();return false;}
        if(n==count&&(!n||std::memcmp(data,rows,n*16)==0))return true;
        if(n)std::memcpy(data,rows,n*16);
        count=n;
        return false;
    }
};
}
