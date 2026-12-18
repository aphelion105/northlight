#pragma once
#include "qa_trace_storage.h"
#include <tuple>
#include <string_view>

namespace NorthlightQaWriter {
// Fold expired frames into a device/resource checkpoint. Never retain their
// scenes, draws, presents, game snapshots or per-frame query results.
class Checkpoint {
    struct Call {
        unsigned order=0;
        Bytes bytes;
        Store::Ref blob;
    };
    using Handle=std::shared_ptr<Call>;
    using Calls=std::vector<Handle>;
    struct Resource {
        U64 parent=0,level=0;
        Calls creation,lock;
        std::map<std::pair<U64,U64>,Calls> buffer;
        std::pair<U64,U64> range;
        std::map<std::pair<U64,U64>,Calls> images;
        Handle issue;
        U64 region=0;
    };
    struct Binding {Handle call;U64 object;};
    using Key=std::tuple<std::string_view,U64,U64>;
    Store& store;
    Calls setup;
    std::map<Key,Binding> state;
    std::map<U64,Resource> resources;
    std::map<unsigned,Event> pending;
    Handle copy;
    U64 lastTexture=0;
    bool created=false;
    Handle save(Event& e,const Event& leave){
        auto h=std::make_shared<Call>();h->order=e.id;
        e.data.insert(e.data.end(),leave.data.begin(),leave.data.end());
        if(e.data.size()>8192)h->blob=store.put(e.data);
        else h->bytes=std::move(e.data);
        return h;
    }
    void fold(Event& e,const Event& out){
        const auto& name=*e.name;const auto* a=e.arg;
        const auto pos=name.find("::");
        const auto m=std::string_view(name).substr(pos==std::string::npos?0:pos+2);
        if(!created||name=="Direct3DCreate9"||name.compare(0,12,"IDirect3D9::")==0){
            if(name=="IDirect3D9::CreateDevice")created=true;
            if(m!="CheckDeviceMultiSampleType"||e.id<6)setup.push_back(save(e,out));
            return;
        }
        if(m=="Reset"){
            state.clear();for(auto& r:resources)r.second.issue.reset();
            setup.push_back(save(e,out));return;
        }
        if(m=="D3DPERF_SetMarker"){
            if(e.marker.compare(0,7,"NLTEX1;")==0&&lastTexture)resources.at(lastTexture).creation.push_back(save(e,out));
            return;
        }
        if(m=="memcpy"){
            require(!copy);copy=save(e,out);return;
        }
        if(m.compare(0,6,"Create")==0||m=="GetSurfaceLevel"||m=="GetCubeMapSurface"||
           m=="GetRenderTarget"||m=="GetDepthStencilSurface"||m=="GetBackBuffer"||m=="GetSwapChain"){
            if(out.result||!out.output)return;
            U64 id=out.arg[out.output];if(!id)return;
            auto& resource=resources[id];
            if(m=="GetSurfaceLevel"||m=="GetCubeMapSurface"){
                resource.parent=a[0];resource.level=a[1]+(m=="GetCubeMapSurface"?a[2]*8:0);
            }
            if(m=="CreateTexture"||m=="CreateCubeTexture"||m=="CreateVolumeTexture")lastTexture=id;
            resource.creation.push_back(save(e,out));return;
        }
        if(m=="Release"&&!out.result){
            auto it=resources.find(a[0]);if(it==resources.end())return;
            auto& r=it->second;
            if(r.parent&&resources.count(r.parent)&&!r.images.empty()){
                auto& parent=resources.at(r.parent);
                auto release=save(e,out);
                for(auto& image:r.images){
                    Calls retained=r.creation;
                    retained.insert(retained.end(),image.second.begin(),image.second.end());
                    retained.push_back(release);
                    parent.images[image.first]=std::move(retained);
                }
            }
            for(auto b=state.begin();b!=state.end();){
                if(b->second.object==a[0])b=state.erase(b);else ++b;
            }
            resources.erase(it);return;
        }
        if(m=="Lock"||m=="LockRect"||m=="LockBox"){
            if(out.result)return;
            auto& r=resources.at(a[0]);
            r.region=e.region;
            if(m=="Lock"){
                r.range={a[1],a[2]};
                // DISCARD invalidates the entire buffer. Otherwise preserve
                // writes only until their complete byte range is overwritten.
                if((a[4]&0x2000)||(!a[1]&&!a[2]))r.buffer.clear();
                else{
                    const U64 end=a[2]?a[1]+a[2]:~U64(0);
                    auto it=r.buffer.lower_bound({a[1],0});
                    while(it!=r.buffer.end()&&it->first.first<end){
                        const auto offset=it->first.first,size=it->first.second;
                        if((size?offset+size:~U64(0))<=end)it=r.buffer.erase(it);
                        else ++it;
                    }
                }
            }
            if(m=="LockRect"&&!r.parent&&name.find("Texture")!=std::string::npos)r.level=a[1];
            r.lock={save(e,out)};return;
        }
        if(m=="Unlock"||m=="UnlockRect"||m=="UnlockBox"){
            auto& r=resources.at(a[0]);if(r.lock.empty())return;
            if(copy)r.lock.push_back(std::move(copy));
            r.lock.push_back(save(e,out));
            if(m=="Unlock")r.buffer[r.range]=std::move(r.lock);
            else r.images[{r.level,r.region}]=std::move(r.lock);
            r.lock.clear();return;
        }
        if(m=="Issue"){resources.at(a[0]).issue=save(e,out);return;}
        if(m.compare(0,3,"Set")!=0&&m!="LightEnable")return;
        if(m=="SetCursorProperties"||m=="SetCursorPosition")return;
        U64 key=0,sub=0,object=0,count=1;
        if(m=="SetSamplerState"||m=="SetTextureStageState"){key=a[1];sub=a[2];}
        else if(m.find("ShaderConstant")!=std::string::npos){key=a[1];count=a[3];require(count<=256);}
        else if(m=="SetRenderState"||m=="SetTransform"||m=="SetLight"||m=="LightEnable"||
                m=="SetStreamSourceFreq"||m=="SetClipPlane")key=a[1];
        else if(m=="SetTexture"||m=="SetStreamSource"||m=="SetRenderTarget"){key=a[1];object=a[2];}
        else if(m=="SetIndices"||m=="SetVertexDeclaration"||m=="SetVertexShader"||
                m=="SetPixelShader"||m=="SetDepthStencilSurface")object=a[1];
        auto h=save(e,out);
        for(U64 k=0;k<count;++k)state[{m,key+k,sub}]={h,object};
    }
public:
    explicit Checkpoint(Store& s):store(s){}
    void expire(Reader& reader){
        while(reader.more()){
            Event e;reader.read(e);
            if(e.enter&&reader.leaveId()==e.id){
                Event out;reader.read(out);fold(e,out);
            }else if(e.enter)pending.emplace(e.id,std::move(e));
            else{
                auto it=pending.find(e.id);require(it!=pending.end());
                try{fold(it->second,e);}catch(...){
                    std::fprintf(stderr,"QA checkpoint call %u %s object %llx\n",e.id,it->second.name->c_str(),(unsigned long long)it->second.arg[0]);throw;
                }
                pending.erase(it);
            }
        }
        require(pending.empty());
    }
    template<class Emit>void emit(Emit emit){
        std::map<unsigned,Handle> ordered;
        auto add=[&](const Calls& calls){for(auto& h:calls)ordered[h->order]=h;};
        add(setup);
        for(auto& entry:resources){
            auto& r=entry.second;add(r.creation);add(r.lock);
            for(auto& range:r.buffer)add(range.second);
            for(auto& image:r.images)add(image.second);
            if(r.issue)ordered[r.issue->order]=r.issue;
        }
        for(auto& b:state){auto& h=b.second.call;ordered[h->order]=h;}
        for(auto& h:ordered){
            if(h.second->blob)emit(store.get(h.second->blob));
            else emit(h.second->bytes);
        }
    }
};
}
