#pragma once
#include "frame_intervals.h"
#include <windows.h>
#include <cstdio>
#include <mutex>

// Opt-in benchmark trace for hosts without the D3D9 renderer log. Use the
// same QPC windows as the proxy. The submitting thread and world callback
// can differ (native Vulkan), so keep both the record and its write atomic.
namespace NorthlightBenchmark {
inline bool enabled(){
    static const bool active=[]{
        char flag[2]={};
        return GetEnvironmentVariableA("NORTHLIGHT_BENCHMARK_PRESENT",flag,2)==1&&flag[0]=='1';
    }();
    return active;
}
struct Profile {bool effects,gi,shadows,fog;};
struct Witness {bool gi,shadows,actors;};

class Trace {
    std::mutex lock;
    HANDLE file=INVALID_HANDLE_VALUE;
    NorthlightFrameIntervals::Window window;
    const void* owner=nullptr;
    unsigned device=0,frame=0;
    bool focused=true;
    Profile profile{};
    struct PointWork {
        unsigned long long faces=0,source=0,submitted=0,draws=0;
    } point;
    template<class... Args> void write(const char* fmt,Args... args){
        char line[NorthlightFrameIntervals::Capacity*21+320];
        const int length=std::snprintf(line,sizeof line,fmt,args...);
        if(length<=0||size_t(length)>=sizeof line)return;
        DWORD written=0;
        WriteFile(file,line,DWORD(length),&written,nullptr);
    }
public:
    Trace(){
        // The benchmark runs in a fresh stage. Never overwrite an existing trace.
        file=CreateFileW(L"northlight-present.log",GENERIC_WRITE,FILE_SHARE_READ,nullptr,
                         CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    }
    ~Trace(){if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);}
    void pointFace(unsigned vertices,unsigned emitted,unsigned calls){
        if(file==INVALID_HANDLE_VALUE)return;
        std::lock_guard<std::mutex> guard(lock);
        ++point.faces;
        point.source+=vertices/3;
        point.submitted+=emitted/3;
        point.draws+=calls;
    }
    void present(const void* source){
        if(file==INVALID_HANDLE_VALUE)return;
        std::lock_guard<std::mutex> guard(lock);
        if(!device||source!=owner){
            owner=source;
            ++device;
            window.reset();
            focused=true;
        }
        LARGE_INTEGER tick,hz;
        QueryPerformanceCounter(&tick);
        QueryPerformanceFrequency(&hz);
        DWORD process=0;
        GetWindowThreadProcessId(GetForegroundWindow(),&process);
        focused&=process==GetCurrentProcessId();
        NorthlightFrameIntervals::Report report;
        if(!window.sample(tick.QuadPart,hz.QuadPart,++frame,report))return;
        if(point.faces){
            write("STRESS_POINT device=%u frame=%u faces=%llu sourceTriangles=%llu submittedTriangles=%llu draws=%llu\n",
                  device,frame,point.faces,point.source,point.submitted,point.draws);
            point={};
        }
        const auto csv=report.csv();
        write("FRAME interval device=%u frame=%u tick=%lu enabled=%d samples=%u "
              "meanMs=%.3f p50Ms=%.3f p95Ms=%.3f maxMs=%.3f fps=%.2f gi=%d shadows=%d fog=%d focus=%d "
              "qpcHz=%lld lastPresent=%u lastQpc=%lld deltas=%s\n",device,frame,GetTickCount(),int(profile.effects),
              report.count,report.meanMs,report.p50Ms,report.p95Ms,report.maxMs,1000.0/report.meanMs,
              int(profile.gi),int(profile.shadows),int(profile.fog),int(focused),
              (long long)report.frequency,report.lastFrame,(long long)tick.QuadPart,csv.data());
        focused=true;
    }
    void world(const char* map,const float* eye,Profile settings,Witness applied){
        if(file==INVALID_HANDLE_VALUE||!map||!*map||!eye)return;
        std::lock_guard<std::mutex> guard(lock);
        if(settings.effects!=profile.effects||settings.gi!=profile.gi||
           settings.shadows!=profile.shadows||settings.fog!=profile.fog){
            window.reset();
            focused=true;
            profile=settings;
        }
        // Record each world pass. During streaming even a handful of frames
        // can span a checkpoint's entire recovery window.
        write("STRESS_RENDER frame=%u tick=%lu map=%s eye=%.2f,%.2f,%.2f gi=%d shadows=%d actors=%d\n",
              frame,GetTickCount(),map,eye[0],eye[1],eye[2],int(applied.gi),int(applied.shadows),int(applied.actors));
    }
};
inline Trace& trace(){static Trace value;return value;}
}
