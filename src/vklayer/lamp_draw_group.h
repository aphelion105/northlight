#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace nlvk::lamp_actors {
// One coherent buffer per owning frame. Fall back to the original
// ranges for any batch that would exceed the recording or device limit.
constexpr size_t UploadBytes=256*1024;
struct Group {uint32_t offset=0,count=0,saved=0;};

// Called only for a host-readable indirect upload, after validating its
// byte range. Strip stride padding, keep all arguments including firstInstance.
inline void snapshotDraws(std::vector<uint32_t>& out,const unsigned char* data,uint32_t count,
                          uint32_t stride,uint32_t bytes){
    const auto start=out.size();
    out.resize(start+size_t(count)*(bytes/4));
    if(stride==bytes)std::memcpy(out.data()+start,data,size_t(count)*bytes);
    else for(uint32_t i=0;i<count;++i)
        std::memcpy(out.data()+start+size_t(i)*(bytes/4),data+size_t(i)*stride,bytes);
}

// Never combine state changes or reorder draws. Only fragmented masks
// benefit. Contiguous ranges already use one draw without an upload.
struct Batch {uint32_t count=0;size_t first=0;};
inline Group groupDraws(const std::vector<uint32_t>& selected,bool indexed,uint32_t limit,
                        const std::vector<uint32_t>& source,Batch batch,std::vector<uint32_t>& dest,uint32_t base=0){
    const size_t count=selected.size();
    if(count<2||count>limit||selected.back()-selected.front()==count-1)return {};
    const unsigned width=indexed?5:4;
    if(batch.first>source.size()||batch.count>(source.size()-batch.first)/width||
       base>UploadBytes||base%4||dest.size()>(UploadBytes-base)/4||
       count>((UploadBytes-base)/4-dest.size())/width)return {};
    const auto start=dest.size();
    dest.resize(start+count*width);
    auto* out=dest.data()+start;
    uint32_t previous=0,saved=0;
    for(const auto i:selected){
        if(i>=batch.count){dest.resize(start);return {};}
        if(out!=dest.data()+start&&i!=previous+1)++saved;
        previous=i;
        const auto* src=source.data()+batch.first+size_t(i)*width;
        if(indexed)std::memcpy(out,src,20);
        else std::memcpy(out,src,16);
        out+=width;
    }
    return {base+uint32_t(start*4),uint32_t(count),saved};
}
}
