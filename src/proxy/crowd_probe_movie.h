#pragma once
// Private diagnostic capture for the isolated x86 D3D9 gameplay fixture.
// Never read the client's mapped surfaces. The GPU downsamples the final
// frame and GetRenderTargetData copies into our own system-memory surface.
class NorthlightCrowdMovie {
    IDirect3DSurface9* target=nullptr;
    IDirect3DSurface9* system=nullptr;
    HANDLE output=INVALID_HANDLE_VALUE;
    unsigned count=0,start=0;
    const bool requested=std::getenv("NORTHLIGHT_CROWD_VIDEO")!=nullptr;
    bool stopped=false;
    static constexpr unsigned Width=1920,Height=1080,Frames=310;
    bool write(const void* bytes,DWORD size){
        DWORD done=0;return WriteFile(output,bytes,size,&done,nullptr)&&done==size;
    }
    void close(){
        if(output!=INVALID_HANDLE_VALUE){CloseHandle(output);output=INVALID_HANDLE_VALUE;}
        if(target)target->Release();target=nullptr;
        if(system)system->Release();system=nullptr;
        stopped=true;
    }
    bool open(IDirect3DDevice9* d,D3DFORMAT format){
        wchar_t path[1024]{};
        const auto size=GetEnvironmentVariableW(L"NORTHLIGHT_CROWD_VIDEO",path,1024);
        if(!size||size>=1024)return false;
        if(format!=D3DFMT_X8R8G8B8&&format!=D3DFMT_A8R8G8B8)return false;
        if(FAILED(d->CreateRenderTarget(Width,Height,format,D3DMULTISAMPLE_NONE,0,FALSE,&target,nullptr))||
           FAILED(d->CreateOffscreenPlainSurface(Width,Height,format,D3DPOOL_SYSTEMMEM,&system,nullptr)))return false;
        output=CreateFileW(path,GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        return output!=INVALID_HANDLE_VALUE;
    }
    bool copy(IDirect3DDevice9* d,unsigned frame){
        NorthlightDrawSnapshot::Ref<IDirect3DSurface9> back;
        if(FAILED(d->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,back.out()))||!back.p)return false;
        if(!count){
            D3DSURFACE_DESC desc;
            if(FAILED(back->GetDesc(&desc))||desc.Width!=3840||desc.Height!=2160||!open(d,desc.Format))return false;
        }
        if(FAILED(d->StretchRect(back.p,nullptr,target,nullptr,D3DTEXF_LINEAR))||
           FAILED(d->GetRenderTargetData(target,system)))return false;
        D3DLOCKED_RECT data{};
        if(FAILED(system->LockRect(&data,nullptr,D3DLOCK_READONLY)))return false;
        bool ok=data.pBits&&data.Pitch>=LONG(Width*4);
        if(ok&&data.Pitch==LONG(Width*4))ok=write(data.pBits,Width*Height*4);
        else if(ok)for(unsigned row=0;ok&&row<Height;++row)
            ok=write(static_cast<const unsigned char*>(data.pBits)+size_t(row)*data.Pitch,Width*4);
        return SUCCEEDED(system->UnlockRect())&&ok;
    }
public:
    ~NorthlightCrowdMovie(){close();}
    void reset(){if(start)close();}
    template<class Log> void record(IDirect3DDevice9* d,unsigned frame,bool dense,Log log){
        if(!requested||stopped)return;
        if(!start&&dense)start=frame+90;
        if(!start||frame<start)return;
        if(frame!=start+count||!copy(d,frame)){
            log("CROWD_VIDEO failed frame=%u recorded=%u",frame,count);close();return;
        }
        if(++count==Frames){
            log("CROWD_VIDEO first=%u last=%u count=%u width=%u height=%u",start,frame,count,Width,Height);
            close();
        }
    }
};
