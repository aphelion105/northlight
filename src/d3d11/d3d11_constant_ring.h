#pragma once

#include <algorithm>
#include <cstring>
#include <wrl/implements.h>
#include <vector>

namespace nl11 {
inline constexpr GUID bufferRows={0x1afca730,0xb081,0x44e7,{0xac,0x77,0xeb,0x2d,0x58,0xb5,0xa0,0x4e}};
struct Rows { float c[31][4]; };

// Preserve the known prefix across partial updates to small constant buffers.
// A short upload alone cannot establish the remaining rows of a light bank.
inline void updateRows(ID3D11Buffer *buffer,const void *data,uint64_t offset,uint64_t bytes) {
    if (!bytes || offset>=sizeof(Rows)) return;
    if (!offset && bytes>=sizeof(Rows)) {
        buffer->SetPrivateData(bufferRows,sizeof(Rows),data);
        return;
    }
    Rows rows{};
    UINT size=sizeof rows;
    if (FAILED(buffer->GetPrivateData(bufferRows,&size,&rows))) return;
    std::memcpy(reinterpret_cast<unsigned char *>(&rows)+offset,data,std::min<uint64_t>(bytes,sizeof rows-offset));
    buffer->SetPrivateData(bufferRows,sizeof rows,&rows);
}

// D3D11.1 clients suballocate constant buffers. The map event has no written
// range for WRITE_NO_OVERWRITE. Watch CPU scratch pages instead of reading
// the driver's write-combined mapping or synchronizing a GPU readback.
class ConstantRing final : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,IUnknown> {
    static constexpr GUID id={0x4fe151be,0x7183,0x4f62,{0xb7,0xa2,0xb7,0x24,0xfb,0xa1,0x20,0x2d}};
    std::vector<unsigned char> uploaded;
    std::vector<void *> touched;
    std::vector<unsigned char> valid;
    std::vector<size_t> written;
    unsigned page=0;
    unsigned char *scratch=nullptr,*target=nullptr;

    void flush(size_t index) {
        const size_t start=index*page;
        const size_t end=std::min(start+page,uploaded.size());
        const bool fresh=!valid[index];
        // Do not touch unchanged constants between two independent writes.
        // Another draw may still be using that part of a NO_OVERWRITE page.
        const auto changed=[&](size_t i) {
            return fresh || std::memcmp(scratch+i,uploaded.data()+i,16)!=0;
        };
        size_t cursor=start;
        while (cursor<end) {
            while (cursor<end && !changed(cursor)) cursor+=16;
            if (cursor==end) break;
            const size_t first=cursor;
            do {cursor+=16;} while (cursor<end && changed(cursor));
            std::memcpy(target+first,scratch+first,cursor-first);
            std::memcpy(uploaded.data()+first,scratch+first,cursor-first);
        }
        if (fresh) {
            written.push_back(index);
            valid[index]=1;
        }
    }
public:
    ~ConstantRing() { if (scratch) VirtualFree(scratch,0,MEM_RELEASE); }
    static ComPtr<ConstantRing> find(ID3D11Buffer *buffer) {
        ComPtr<ConstantRing> ring;
        UINT bytes=sizeof(ConstantRing *);
        if (buffer) buffer->GetPrivateData(id,&bytes,ring.GetAddressOf());
        return ring;
    }
    static void map(ID3D11Buffer *buffer,void **data,bool discard) {
        auto ring=find(buffer);
        if (!ring && discard) {
            D3D11_BUFFER_DESC desc{};
            buffer->GetDesc(&desc);
            if (desc.BindFlags!=D3D11_BIND_CONSTANT_BUFFER || desc.Usage!=D3D11_USAGE_DYNAMIC) return;
            if (desc.ByteWidth<=D3D11_REQ_CONSTANT_BUFFER_ELEMENT_COUNT*16) {
                if (desc.ByteWidth==256*16 || desc.ByteWidth==1024*16) buffer->SetPrivateData(bufferRows,0,nullptr);
                return;
            }
            if (desc.ByteWidth>16*1024*1024) return;
            SYSTEM_INFO info{}; GetSystemInfo(&info);
            ring=Microsoft::WRL::Make<ConstantRing>();
            if (!ring) return;
            ring->page=info.dwPageSize;
            const size_t pages=(desc.ByteWidth+ring->page-1)/ring->page;
            ring->uploaded.resize(desc.ByteWidth);
            ring->touched.resize(pages);
            ring->valid.resize(pages);
            ring->written.reserve(pages);
            ring->scratch=static_cast<unsigned char *>(VirtualAlloc(nullptr,desc.ByteWidth,
                MEM_RESERVE|MEM_COMMIT|MEM_WRITE_WATCH,PAGE_READWRITE));
            if (!ring->scratch || FAILED(buffer->SetPrivateDataInterface(id,ring.Get()))) return;
        }
        if (!ring || ring->target) return;
        if (discard && !ring->written.empty()) {
            // Write watch reports whole pages. Reusing even one row on a page
            // must not republish a neighbouring torch from the previous map.
            for (size_t i:ring->written) {
                const size_t start=i*ring->page;
                std::memset(ring->scratch+start,0,std::min<size_t>(ring->page,ring->uploaded.size()-start));
                ring->valid[i]=0;
            }
            ring->written.clear();
            ResetWriteWatch(ring->scratch,ring->uploaded.size());
        }
        ring->target=static_cast<unsigned char *>(*data);
        *data=ring->scratch;
    }
    static void unmap(ID3D11Buffer *buffer) {
        auto ring=find(buffer);
        if (!ring || !ring->target) return;
        ULONG_PTR count=ring->touched.size();
        DWORD granularity=0;
        if (GetWriteWatch(WRITE_WATCH_FLAG_RESET,ring->scratch,ring->uploaded.size(),
                          ring->touched.data(),&count,&granularity)==0 && granularity==ring->page) {
            for (size_t i=0;i<count;++i)
                ring->flush((static_cast<unsigned char *>(ring->touched[i])-ring->scratch)/ring->page);
        } else {
            for (size_t i=0;i<ring->touched.size();++i) ring->flush(i);
        }
        ring->target=nullptr;
    }
    bool read(UINT first,UINT count,void *out,size_t bytes) const {
        const size_t offset=size_t(first)*16;
        if (!out || !bytes || target || !count || offset>=uploaded.size()) return false;
        bytes=std::min(bytes,size_t(count)*16);
        if (bytes>uploaded.size()-offset) return false;
        for (size_t i=offset/page;i<=(offset+bytes-1)/page;++i)
            if (!valid[i]) return false;
        std::memcpy(out,uploaded.data()+offset,bytes);
        return true;
    }
};

inline bool constantRows(ID3D11Buffer *buffer,UINT first,UINT count,Rows &rows) {
    if (!buffer || !count) return false;
    UINT size=sizeof rows;
    if (!first && SUCCEEDED(buffer->GetPrivateData(bufferRows,&size,&rows))) {
        if (count<std::size(rows.c)) std::memset(rows.c+count,0,sizeof rows-count*16);
        return true;
    }
    const auto ring=ConstantRing::find(buffer);
    return ring && ring->read(first,count,&rows,sizeof rows);
}
}
