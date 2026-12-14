#pragma once
#include <d3d9.h>
#include "upload_lock.h"
#include "lock_meter_readback.h"
#include "replay_copies.h"
#include "replay_mapped_read.h"
#include <utility>
#ifdef NORTHLIGHT_REPLAY_STAND
#include "capture_work_audit.h"
#include <type_traits>
#endif
/* 0.3.192 (CS): the read side of replay_copies.h, a drop-in for the READONLY read-back Lock/Unlock pair of the capture sites. lock() returns the
   bytes of the buffer at the replay position without touching DXVK when the stream's CPU copy is valid; otherwise it makes one (a single
   whole-buffer read through the readBackLock() path, the copy then follows the replayed writes) or, when no copy is possible, takes exactly
   today's lock: Lock(off,size,&ptr,readBackLock()) + the LOCK METER read-back count. unlock() releases the pin or forwards Unlock. With the
   stream off (CommandStream=0) enabled is false: every call below is that lock and unlock, nothing else. The pointer is valid until unlock()
   or destruction of the reader. An explicit unlock returns the backend's status. */
namespace NorthlightReplayCopies {
template<class B> class Reader {
    struct BufferLock {
        B* b;
        bool held=false;

        ~BufferLock(){unlock();}

        HRESULT lock(UINT off,UINT size,void** out){
            const HRESULT hr=b->Lock(off,size,out,NorthlightUpload::readBackLock());
            held=SUCCEEDED(hr);
            return hr;
        }

        HRESULT unlock(){
            return std::exchange(held,false)?b->Unlock():D3D_OK;
        }
    } buffer;
    Slot* pinned=nullptr;
    std::vector<unsigned char> uploaded;
    std::shared_ptr<const unsigned char> leased;
    bool uploadHeld=false,mappedDynamic=false;
#ifdef NORTHLIGHT_REPLAY_STAND
    using Path=NorthlightCaptureWork::Route::ReadPath;
    void audit(Path path,UINT offset,UINT bytes,bool ok=true)const{
        NorthlightCaptureWork::BufferReads::record(buffer.b,std::is_same_v<B,IDirect3DIndexBuffer9>,path,offset,bytes,ok);
    }
#endif
public:
    explicit Reader(B* b):buffer{b}{}
    Reader(const Reader&)=delete;Reader& operator=(const Reader&)=delete;
    ~Reader(){if(pinned)unpin(*pinned);}
    bool streaming(std::size_t n)const{return buffer.held&&NorthlightMappedRead::use(mappedDynamic,n);}
    // For copy sites which compare data before deciding whether to keep it.
    void copyBytes(void* dst,const void* source,std::size_t n)const{
        if(streaming(n))
            NorthlightMappedRead::stream(static_cast<unsigned char*>(dst),static_cast<const unsigned char*>(source),n);
        else std::memcpy(dst,source,n);
    }
    // A caller that needs an owned contiguous copy can supply its final storage.
    // Upload gathers and native streaming loads can write that storage directly.
    HRESULT lock(UINT off,UINT size,void** out,std::vector<unsigned char>* destination=nullptr) try {
        B* const b=buffer.b;
        if(!b||!out||buffer.held||pinned||uploadHeld)return D3DERR_INVALIDCALL;
        mappedDynamic=false;
        if(enabled.load(std::memory_order_relaxed)){
            Slot* slot=nullptr;bool fill=false;
            if(const unsigned char* bytes=readOrBeginFill(b,off,size,slot,fill,destination?destination:&uploaded,&leased,destination!=nullptr)){
                pinned=slot;
                uploadHeld=!slot;
#ifdef NORTHLIGHT_REPLAY_STAND
                audit(Path::Copy,off,size);
#endif
                *out=const_cast<unsigned char*>(bytes);served(size);return D3D_OK;
            }
            mappedDynamic=slot&&slot->nativeDynamic;
            if(fill){
                struct PendingFill {
                    Slot* slot;
                    ~PendingFill(){if(slot)endFill(*slot,false);}
                } pending{slot};
                // Unlock the backend before rolling back the fill, which can release the last wrapper reference.
                BufferLock whole{b};
                void* all=nullptr;bool ok=false;
                const HRESULT hr=whole.lock(0,slot->size,&all);
#ifdef NORTHLIGHT_REPLAY_STAND
                audit(Path::Fill,0,slot->size,SUCCEEDED(hr));
#endif
                if(!FAILED(hr)){
                    NorthlightLockMeter::readBack(b,slot->size);
                    if(all){
                        const auto* bytes=static_cast<const unsigned char*>(all);
                        if(NorthlightMappedRead::use(mappedDynamic,slot->size)){
                            slot->data.resize(slot->size);
                            NorthlightMappedRead::stream(slot->data.data(),bytes,slot->size);
                        }else slot->data.assign(bytes,bytes+slot->size);
                        ok=true;
                    }
                    if(FAILED(whole.unlock()))ok=false;
                }
                if(endFill(*std::exchange(pending.slot,nullptr),ok)){
                    pinned=slot;
#ifdef NORTHLIGHT_REPLAY_STAND
                    audit(Path::Copy,off,size);
#endif
                    *out=slot->data.data()+off;served(size);return D3D_OK;
                }
            }
            fallback();
        }
        const HRESULT hr=buffer.lock(off,size,out);
#ifdef NORTHLIGHT_REPLAY_STAND
        audit(Path::Buffer,off,size,SUCCEEDED(hr));
#endif
        if(!FAILED(hr)){
            NorthlightLockMeter::readBack(b,size);
            if(destination&&*out&&NorthlightMappedRead::use(mappedDynamic,size)){
                destination->resize(size);
                NorthlightMappedRead::stream(destination->data(),static_cast<const unsigned char*>(*out),size);
                *out=destination->data();
            }
        }
        return hr;
    } catch(...){
        unlock();
        throw;
    }
    HRESULT unlock(){
        uploadHeld=false;
        leased.reset();
        uploaded.clear();
        if(auto* slot=std::exchange(pinned,nullptr)){unpin(*slot);return D3D_OK;}
        return buffer.unlock();
    }
};
}
