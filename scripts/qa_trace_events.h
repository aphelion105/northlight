#pragma once
// Private apitrace v6 stream. Signatures occur only on first use. Removing
// calls requires moving those definitions and renumbering nested leave IDs.
#include "trace_format.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace NorthlightQaWriter {
using Bytes=std::vector<unsigned char>;
using U64=std::uint64_t;
inline void require(bool ok){if(!ok)throw std::runtime_error("Invalid QA trace");}
inline void varint(Bytes& b,U64 x){
    while(x>=128){b.push_back(128|(x&127));x>>=7;}
    b.push_back(static_cast<unsigned char>(x));
}
struct Event {
    unsigned id=0;
    bool enter=false;
    const std::string* name=nullptr;
    U64 arg[16]={},result=0,region=0;
    unsigned output=0;
    std::string marker;
    Bytes data;
};
struct Dictionary {
    struct Def {Bytes bytes;std::string name;unsigned members=0;bool emitted=false;};
    std::map<unsigned,Def> signatures[4];
    unsigned next=0;
};
class Reader {
    Dictionary& dict;
    const unsigned char *p,*end,*start;
    bool exportMode,normalized;
    Event* event=nullptr;
    unsigned byte(){require(p<end);return *p++;}
    U64 number(){
        U64 value=0;
        for(unsigned shift=0;shift<64;shift+=7){
            const auto part=byte();value|=U64(part&127)<<shift;
            if(part<128)return value;
        }
        throw std::runtime_error("Overlong trace integer");
    }
    void skip(U64 n){require(n<=U64(end-p));p+=n;}
    std::string string(){auto n=number();skip(n);return std::string(reinterpret_cast<const char*>(p-n),size_t(n));}
    void flush(){
        auto& b=event->data;
        b.insert(b.end(),start,p);start=p;
    }
    Dictionary::Def& definition(unsigned group){
        auto id=number();require(id<65536);
        auto& def=dict.signatures[group][unsigned(id)];
        if(def.bytes.empty()){
            require(!normalized);
            flush();
            if(group<2)def.name=string();
            const auto count=number();require(count<65536);def.members=unsigned(count);
            for(unsigned k=0;k<count;++k){
                skip(number());
                if(group==2){const auto tag=byte();require(tag==trace::TYPE_UINT||tag==trace::TYPE_SINT);number();}
                if(group==3)number();
            }
            def.bytes.assign(start,p);start=p;
        }
        if(exportMode&&!def.emitted){
            flush();event->data.insert(event->data.end(),def.bytes.begin(),def.bytes.end());def.emitted=true;
        }
        return def;
    }
    U64 value(unsigned depth=0){
        using namespace trace;
        require(depth<32);
        const auto type=byte();
        switch(type){
        case TYPE_FALSE:case TYPE_NULL:return 0;
        case TYPE_TRUE:return 1;
        case TYPE_UINT:case TYPE_OPAQUE:return number();
        case TYPE_SINT:return 0-number();
        case TYPE_FLOAT:skip(4);return 0;
        case TYPE_DOUBLE:skip(8);return 0;
        case TYPE_BLOB:case TYPE_STRING:skip(number());return 0;
        case TYPE_WSTRING:{
            auto n=number();require(n<=U64(end-p));
            while(n--){auto c=number();if(event->marker.size()<319)event->marker+=char(c);}
            return 0;
        }
        case TYPE_ENUM:definition(2);return value(depth+1);
        case TYPE_BITMASK:definition(3);return number();
        case TYPE_REPR:value(depth+1);return value(depth+1);
        case TYPE_ARRAY:case TYPE_STRUCT:{
            auto n=type==TYPE_STRUCT?definition(1).members:number();require(n<=U64(end-p));
            U64 first=0;
            for(U64 i=0;i<n;++i){auto item=value(depth+1);if(!i)first=item;}
            return first;
        }
        default:throw std::runtime_error("Unknown trace type");
        }
    }
public:
    Reader(Dictionary& d,const Bytes& bytes,bool saving=false,bool compact=false):
        dict(d),p(bytes.data()),end(p+bytes.size()),start(p),exportMode(saving),normalized(compact){}
    bool more()const{return p<end;}
    // Preserve enter order even for markers nested inside Draw.
    void read(Event& e,unsigned newId=0){
        e=Event{};event=&e;
        const auto kind=byte();require(kind<=1);
        e.enter=kind==trace::EVENT_ENTER;
        if(e.enter){
            e.id=dict.next++;number();
            e.name=&definition(0).name;
        }else{
            e.id=unsigned(number());
            if(exportMode){e.data.push_back(trace::EVENT_LEAVE);varint(e.data,newId);start=p;}
        }
        for(;;){
            const auto detail=byte();if(detail==trace::CALL_END)break;
            if(detail==trace::CALL_ARG){
                auto index=number();const auto* begin=p;auto v=value();
                if(e.name&&(*e.name=="IDirect3DSurface9::LockRect"||*e.name=="IDirect3DTexture9::LockRect")&&index==(*e.name=="IDirect3DSurface9::LockRect"?2u:3u))
                    for(auto it=begin;it!=p;++it)e.region=e.region*131+*it;
                if(index<16){e.arg[index]=v;if(!e.enter&&index&&v)e.output=unsigned(index);}
            }else if(detail==trace::CALL_RET)e.result=value();
            else if(detail==trace::CALL_FLAGS||detail==trace::CALL_THREAD)number();
            else throw std::runtime_error("Unsupported QA trace detail");
        }
        flush();
    }
    unsigned leaveId(){
        if(!more()||*p!=trace::EVENT_LEAVE)return ~0u;
        auto at=p++;auto id=number();p=at;return unsigned(id);
    }
};
}
