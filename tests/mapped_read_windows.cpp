#include <windows.h>
#include "replay_mapped_read.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <vector>

// Every start and end alignment, against unmapped pages on both sides.
int main(){
    SYSTEM_INFO info{};GetSystemInfo(&info);
    const auto page=info.dwPageSize;
#if defined(__x86_64__)
    assert(!NorthlightMappedRead::available());   // the x64 renderer does not stream its DYNAMIC buffers
#endif
    for(auto flags:{PAGE_READWRITE,PAGE_READWRITE|PAGE_WRITECOMBINE}){
        auto* allocation=static_cast<unsigned char*>(VirtualAlloc(nullptr,page*3,MEM_RESERVE|MEM_COMMIT,flags));
        assert(allocation);
        assert(VirtualFree(allocation,page,MEM_DECOMMIT)&&VirtualFree(allocation+2*page,page,MEM_DECOMMIT));
        auto* data=allocation+page;
        std::vector<unsigned char> expected(page),copied(page+64);
        for(unsigned i=0;i<page;++i)data[i]=expected[i]=static_cast<unsigned char>((i>>5)^i^0xa3);
        for(unsigned start=0;start<64;++start)for(unsigned end=0;end<64;++end)for(auto size:{std::size_t(end),std::size_t(page-start-end)}){
            std::fill(copied.begin(),copied.end(),0x77);
            auto* destination=copied.data()+end;
            const auto* source=size==end?data+page-size:data+start;
            NorthlightMappedRead::copy(destination,source,size);
            assert(std::equal(source,source+size,destination));
            assert((!end||destination[-1]==0x77)&&destination[size]==0x77);
        }
        for(unsigned step:{1u,152u,700u}){   // back to front, with an overlap, a small gap and a large one
            std::vector<std::array<unsigned char,32>> small;
            std::vector<NorthlightMappedRead::Piece> pieces;
            small.reserve(page);
            for(unsigned at=page-32;at<page;at-=step){small.emplace_back();pieces.push_back({data+at,small.back().data()});}
            NorthlightMappedRead::gather<32>(pieces);
            for(unsigned i=0;i<small.size();++i)assert(std::equal(small[i].begin(),small[i].end(),&expected[page-32-i*step]));
        }
        assert(VirtualFree(allocation,0,MEM_RELEASE));
    }
    std::printf("PASS mapped copies, %u-bit, %s\n",unsigned(sizeof(void*)*8),NorthlightSimd::name(NorthlightSimd::support().selected));
}
