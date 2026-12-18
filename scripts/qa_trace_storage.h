#pragma once
#include "qa_trace_events.h"
#include <snappy.h>
#include <memory>

namespace NorthlightQaWriter {
// Compressed, reusable pagefile-backed blocks. Map at most four segments
// (32 MiB) into the x86 address space. Closing the process releases all
// segments even when the session ends without a save.
class Store {
    static constexpr unsigned Block=16384,Segment=8u<<20,PerSegment=Segment/Block;
    unsigned next=0;
    std::vector<unsigned> freeBlocks;
    std::vector<HANDLE> pages;
    struct View {
        unsigned index=~0u;
        unsigned char* ptr=nullptr;
        ~View(){if(ptr)UnmapViewOfFile(ptr);}
    } views[4];
    unsigned cursor=0;
    Bytes packed;
    unsigned char* page(unsigned index){
        for(auto& view:views)if(view.index==index)return view.ptr;
        if(index==pages.size()){
            MEMORYSTATUSEX stats{sizeof(stats)};
            require(GlobalMemoryStatusEx(&stats)&&stats.ullAvailPageFile>(2ull<<30));
            auto handle=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,Segment,nullptr);
            require(handle!=nullptr);
            pages.push_back(handle);
        }
        auto& nextView=views[cursor++%4];
        if(nextView.ptr)UnmapViewOfFile(nextView.ptr);
        nextView.ptr=static_cast<unsigned char*>(MapViewOfFile(pages.at(index),FILE_MAP_WRITE,0,0,Segment));
        require(nextView.ptr!=nullptr);
        nextView.index=index;
        return nextView.ptr;
    }
public:
    struct Chunk {
        Store* store;
        size_t size=0,compressed=0;
        std::vector<unsigned> blocks;
        explicit Chunk(Store* s):store(s){}
        ~Chunk(){auto& list=store->freeBlocks;list.insert(list.end(),blocks.rbegin(),blocks.rend());}
    };
    using Ref=std::shared_ptr<Chunk>;
    Store(){pages.reserve(4096/8);}
    ~Store(){for(auto handle:pages)CloseHandle(handle);}
    void io(const Ref& c,bool writing){
        size_t offset=0;
        for(auto i:c->blocks){
            auto* p=page(i/PerSegment)+(i%PerSegment)*Block;
            auto* data=packed.data()+offset;
            const size_t size=std::min<size_t>(Block,c->compressed-offset);
            if(writing)std::memcpy(p,data,size);
            else std::memcpy(data,p,size);
            offset+=size;
        }
    }
    Ref put(const Bytes& data){
        auto c=std::make_shared<Chunk>(this);
        c->size=data.size();require(c->size&&c->size<=(256u<<20));
        packed.resize(snappy::MaxCompressedLength(c->size));
        snappy::RawCompress(reinterpret_cast<const char*>(data.data()),c->size,reinterpret_cast<char*>(packed.data()),&c->compressed);
        for(size_t offset=0;offset<c->compressed;offset+=Block){
            if(freeBlocks.empty()){
                require(next<(4ull<<30)/Block);
                if(freeBlocks.capacity()<=next)freeBlocks.reserve(std::max<size_t>(1024,2*next));
                freeBlocks.push_back(next++);
            }
            unsigned i=freeBlocks.back();freeBlocks.pop_back();
            c->blocks.push_back(i);
        }
        io(c,true);
        return c;
    }
    Bytes get(const Ref& c){
        packed.resize(c->compressed);
        io(c,false);
        Bytes raw(c->size);
        require(snappy::RawUncompress(reinterpret_cast<const char*>(packed.data()),c->compressed,reinterpret_cast<char*>(raw.data())));
        return raw;
    }
};
}
