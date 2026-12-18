#pragma once
// Compiled into the private x86 capture wrapper, never into the replay host.
#include "trace_ostream.hpp"
#include "qa_d3d9_checkpoint.h"
#include <atomic>
#include <condition_variable>
#include "qa_scene_capture.h"
#include <deque>
#include <mutex>
#include <thread>

namespace NorthlightQaWriter {
using Boundary=int (__cdecl *)(int,unsigned,unsigned,unsigned);
using Packet=int (__cdecl *)(unsigned,unsigned,unsigned,wchar_t*);
static HMODULE target=nullptr;
static Boundary boundary=nullptr;
static Packet packet=nullptr;

class Export {
    std::unique_ptr<trace::OutStream> file;
    Dictionary& dict;
    std::map<unsigned,unsigned> calls;
    unsigned next=0,frames=0,draws=0;
public:
    Export(const std::string& path,Dictionary& d):file(trace::createSnappyStream(path.c_str())),dict(d){
        require(bool(file));
        Bytes header{6,6,0};require(file->write(header.data(),header.size()));
    }
    void append(const Bytes& data,bool checkpoint){
        // Checkpoint calls are normalized pairs with definitions removed.
        // They do not consume IDs in the incoming, untrimmed call domain.
        unsigned old=dict.next;
        Reader reader(dict,data,true,checkpoint);
        while(reader.more()){
            const auto leave=reader.leaveId();
            Event e;
            if(leave!=~0u&&!checkpoint){
                auto it=calls.find(leave);require(it!=calls.end());
                reader.read(e,it->second);calls.erase(it);
            }else reader.read(e,next-1);
            if(e.enter){
                if(!checkpoint)calls.emplace(e.id,next);
                ++next;
                const auto& name=*e.name;
                if(name=="IDirect3DDevice9::Present")++frames;
                if(name.compare(0,22,"IDirect3DDevice9::Draw")==0)++draws;
                if(e.marker=="NLROLL2"){
                    require(!checkpoint&&name=="D3DPERF_SetMarker");
                    wchar_t text[320]={};
                    const int length=packet(frames,draws,e.arg[0],text);
                    require(length>0&&length<320);
                    // The placeholder is the final (ASCII wide-string) argument.
                    require(e.data.size()>10&&e.data[e.data.size()-10]==trace::TYPE_WSTRING);
                    e.data.resize(e.data.size()-9);
                    varint(e.data,length);
                    for(int i=0;i<length;++i)varint(e.data,text[i]);
                    e.data.push_back(trace::CALL_END);
                }
            }
            require(file->write(e.data.data(),e.data.size()));
        }
        if(checkpoint)dict.next=old;
        require(calls.empty());
    }
    void finish(unsigned count){require(frames==count&&draws);file->flush();file.reset();}
};

class Ring {
    struct Frame {Bytes data;unsigned first=0,index=0;bool save=false;};
    struct Stored {unsigned index;Store::Ref data;};
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<Frame> queue;
    std::vector<Bytes> reuse;
    NorthlightQaScene::History history;
    size_t queued=0;
    unsigned index=0;
    std::string path;
    std::atomic<bool> failed{false};
    static constexpr size_t MaxQueue=96u<<20;
    void run() noexcept try {
        Store store;
        Dictionary dict;
        Checkpoint checkpoint(store);
        std::deque<Stored> frames;
        unsigned first=0;
        auto expire=[&]{
            auto bytes=store.get(frames.front().data);
            Reader reader(dict,bytes);
            checkpoint.expire(reader);frames.pop_front();
        };
        for(;;){
            Frame f;
            {
                std::unique_lock<std::mutex> lock(mutex);
                const bool expired=!frames.empty()&&frames.front().index<first;
                if(!expired)wake.wait(lock,[&]{return failed.load()||!queue.empty();});
                if(failed)return;
                // Fold one expired packet at a time in the gaps between writes.
                // A single loading Present may contain hundreds of packets.
                if(expired&&queue.empty()){
                    lock.unlock();
                    expire();
                    continue;
                }
                f=std::move(queue.front());queue.pop_front();queued-=f.data.size();
                first=std::max(first,f.first);
            }
            if(!f.data.empty())frames.push_back({f.index,store.put(f.data)});
            if(f.data.capacity()<=(4u<<20)){
                std::lock_guard<std::mutex> lock(mutex);
                if(reuse.size()<6)reuse.push_back(std::move(f.data));
            }
            if(f.save){
                while(!frames.empty()&&frames.front().index<first)expire();
                Export out(path,dict);
                checkpoint.emit([&](const Bytes& bytes){out.append(bytes,true);});
                for(auto& frame:frames)out.append(store.get(frame.data),false);
                out.finish(f.index-f.first+1);
                boundary(1,0,0,0);
                return;
            }
        }
    }catch(const std::exception& e){
        std::fprintf(stderr,"QA rolling export failed: %s\n",e.what());
        failed=true;boundary(-1,0,0,0);
    }
public:
    explicit Ring(const char* file):path(file){}
    void start(){
        std::thread([this]{
            run();
            std::lock_guard<std::mutex> lock(mutex);
            queue.clear();reuse.clear();
        }).detach();
    }
    Bytes buffer;
    bool stopped=false;
    void fail(){
        if(!failed.exchange(true)){
            std::fprintf(stderr,"QA rolling buffer stopped at frame %u, frame bytes %zu\n",index,buffer.size());
            boundary(-1,0,0,0);
        }
        stopped=true;wake.notify_one();
    }
    void present(){
        if(stopped)return;
        if(failed){fail();return;}
        unsigned first=0;U64 duration=0;
        history.present(index,GetTickCount64(),true,first,duration);
        const int save=boundary(0,first,index,unsigned(duration));
        if(save<0){fail();return;}
        enqueue(first,save!=0);
        ++index;
    }
    void enqueue(unsigned first,bool save){
        {
            std::unique_lock<std::mutex> lock(mutex);
            // Never wait for compression or I/O on the game thread. An
            // incomplete D3D stream cannot be replayed, so fail explicitly.
            if(failed||queued+buffer.size()>MaxQueue){lock.unlock();fail();return;}
            queued+=buffer.size();
            queue.push_back({std::move(buffer),first,index,save});
            if(!reuse.empty()){buffer=std::move(reuse.back());reuse.pop_back();}
            buffer.clear();
        }
        if(save)stopped=true;
        wake.notify_one();
    }
};
// The wrapper stays loaded with the COM device. A process-lifetime control
// object avoids joining the worker under the loader lock at process detach.
static Ring* ring=nullptr;
struct Output final:trace::OutStream {
    bool write(const void* ptr,size_t n) override {
        if(!ring||ring->stopped||!n)return true;
        try{
            auto& data=ring->buffer;
            if(n>(96u<<20)-data.size()){ring->fail();return false;}
            const auto* p=static_cast<const unsigned char*>(ptr);
            if(n==1)data.push_back(*p);
            else data.insert(data.end(),p,p+n);
            return true;
        }catch(...){ring->fail();return false;}
    }
    void flush() override {}
};
}

bool trace::LocalWriter::northlightOpen(const char* path){
    std::lock_guard<std::recursive_mutex> lock(mutex);
    if(m_file||acquired)return false;
    pid=os::getCurrentProcessId();
    NorthlightQaWriter::ring=new NorthlightQaWriter::Ring(path);
    NorthlightQaWriter::ring->start();
    northlightChunk=[]{
        auto& r=*NorthlightQaWriter::ring;
        if(!r.stopped&&r.buffer.size()>=(1u<<20)){
            try{r.enqueue(0,false);}catch(...){r.fail();}
        }
    };
    m_file=new NorthlightQaWriter::Output;
    return true;
}
void trace::LocalWriter::northlightPresent(){
    using namespace NorthlightQaWriter;
    std::lock_guard<std::recursive_mutex> lock(mutex);
    try{ring->present();}catch(...){ring->fail();boundary(-1,0,0,0);}
}
extern "C" int __cdecl NorthlightQaStart2(HMODULE module,const char* path,NorthlightQaWriter::Boundary cb,NorthlightQaWriter::Packet snap) try {
    using namespace NorthlightQaWriter;
    if(!module||!path||!cb||!snap||target)return 0;
    boundary=cb;packet=snap;
    if(!trace::localWriter.northlightOpen(path))return 0;
    target=module;return 1;
}catch(...){return 0;}
static void northlightQaPresent(){
    if(NorthlightQaWriter::ring)trace::localWriter.northlightPresent();
}
