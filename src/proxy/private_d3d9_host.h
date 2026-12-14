#pragma once

// Profiling fixture only. The stock client and its input stay on the inactive
// benchmark desktop. Legacy D3D9 needs a display desktop for HAL creation, so
// a separate thread owns a never-shown window there. No desktop switch, input
// attachment, display-mode change or Ex/translation fallback.
class NorthlightPrivateD3D9Host {
    using Create=IDirect3D9*(WINAPI*)(UINT);
    Create factory=nullptr;
    UINT sdk=0;
    IDirect3D9* api=nullptr;
    HANDLE request=nullptr,finished=nullptr,thread=nullptr;
    HWND target=nullptr;
    UINT adapter=0;
    DWORD flags=0;
    D3DPRESENT_PARAMETERS params{};
    IDirect3DDevice9* device=nullptr;
    HRESULT result=E_FAIL;
    std::mutex submission;
    bool stop=false;
    HDESK desktop=nullptr;
    static DWORD WINAPI run(void* self){
        auto& host=*static_cast<NorthlightPrivateD3D9Host*>(self);
        host.desktop=OpenDesktopW(L"Default",0,FALSE,DESKTOP_READOBJECTS|DESKTOP_CREATEWINDOW|DESKTOP_WRITEOBJECTS);
        if(!host.desktop||!SetThreadDesktop(host.desktop))return 1;
        host.target=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"Northlight offscreen",
            WS_POPUP,-32000,-32000,32,32,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(!host.target)return 1;
        host.api=host.factory(host.sdk);
        SetEvent(host.finished);
        for(;;){
            const auto event=MsgWaitForMultipleObjects(1,&host.request,FALSE,INFINITE,QS_ALLINPUT);
            if(event==WAIT_OBJECT_0){
                if(host.stop)break;
                host.params.hDeviceWindow=host.target;
                host.result=host.api->CreateDevice(host.adapter,D3DDEVTYPE_HAL,host.target,
                    host.flags|D3DCREATE_MULTITHREADED,&host.params,&host.device);
                SetEvent(host.finished);
            }else if(event==WAIT_OBJECT_0+1){
                MSG message;
                while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE))DispatchMessageW(&message);
            }else break;
        }
        DestroyWindow(host.target);
        return 0;
    }
    bool wait(){
        const HANDLE events[]={finished,thread};
        return WaitForMultipleObjects(2,events,FALSE,INFINITE)==WAIT_OBJECT_0;
    }
public:
    static bool requested(){
        wchar_t flag[2]{},name[128]{};DWORD bytes=0;
        return GetEnvironmentVariableW(L"NORTHLIGHT_TEST_PRIVATE_DESKTOP",flag,2)==1&&flag[0]==L'1'&&
            GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,name,sizeof name,&bytes)&&
            !wcsncmp(name,L"NorthlightM2",12);
    }
    IDirect3D9* start(Create create,UINT version){
        factory=create;sdk=version;
        request=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        finished=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        if(!request||!finished)return nullptr;
        thread=CreateThread(nullptr,0,run,this,0,nullptr);
        return thread&&wait()?api:nullptr;
    }
    HRESULT create(UINT ordinal,D3DDEVTYPE type,DWORD options,D3DPRESENT_PARAMETERS* pp,IDirect3DDevice9** out){
        std::lock_guard<std::mutex> guard(submission);
        if(!pp||!pp->Windowed||!out||type!=D3DDEVTYPE_HAL||IsWindowVisible(target))return D3DERR_INVALIDCALL;
        adapter=ordinal;flags=options;params=*pp;device=nullptr;
        if(!SetEvent(request)||!wait())return E_FAIL;
        *out=device;
        if(SUCCEEDED(result)){
            params.hDeviceWindow=pp->hDeviceWindow;
            *pp=params;
        }
        return result;
    }
    ~NorthlightPrivateD3D9Host(){
        if(thread){stop=true;SetEvent(request);WaitForSingleObject(thread,INFINITE);CloseHandle(thread);}
        if(finished)CloseHandle(finished);
        if(request)CloseHandle(request);
        if(desktop)CloseDesktop(desktop);
    }
};
