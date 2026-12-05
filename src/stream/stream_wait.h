#pragma once
// 0.3.192 (CS): waits of the game thread. Win32: an event waited with MsgWaitForMultipleObjectsEx(QS_SENDMESSAGE) and a
// PeekMessage(PM_NOREMOVE|PM_QS_SENDMESSAGE) pump, so a cross-thread SendMessage that DXVK's replay-thread SetWindowPos
// (Reset, fullscreen) triggers is dispatched here instead of deadlocking. Elsewhere (host tests): a condvar, with an
// optional pumpHook standing in for message dispatch. Every wait returns its elapsed nanoseconds for the diagnostics.
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#ifndef PM_QS_SENDMESSAGE
#define PM_QS_SENDMESSAGE 0x00400000   // QS_SENDMESSAGE<<16; older MinGW headers lack it
#endif
#endif

namespace NorthlightStream {
constexpr std::uint32_t kWaitInfinite=0xFFFFFFFFu;
inline std::uint64_t nowNs(){
#ifdef _WIN32
    // libc++'s Windows steady clock uses the same QPC epoch. An integral
    // conversion (100 ns per tick on the usual 10 MHz clock) avoids x86
    // 64-bit division on every render and query-poll timestamp.
    static const unsigned nsPerTick=[]{
        LARGE_INTEGER frequency{};
        constexpr std::uint64_t nsPerSecond=1000000000;
        if(!QueryPerformanceFrequency(&frequency)||frequency.QuadPart<=0||
           nsPerSecond%std::uint64_t(frequency.QuadPart))return 0u;
        return unsigned(nsPerSecond/std::uint64_t(frequency.QuadPart));
    }();
    LARGE_INTEGER count{};
    if(nsPerTick&&QueryPerformanceCounter(&count))return std::uint64_t(count.QuadPart)*nsPerTick;
#endif
    return std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

// True while this thread is inside waitPumped(): a recorder entry made from there (a message handler that DXVK's pump
// dispatched) is nested and must never block on the replay thread (see runSync in command_stream.inl).
inline thread_local bool inPumpedWait=false;
// Test seam, non-Win32 only: called by waitPumped() between 1 ms slices, where Win32 would dispatch sent messages.
inline void (*pumpHook)()=nullptr;

struct WaitResult {bool signaled;std::uint64_t ns;};
struct PumpScope {bool saved;PumpScope():saved(inPumpedWait){inPumpedWait=true;}~PumpScope(){inPumpedWait=saved;}PumpScope(const PumpScope&)=delete;PumpScope& operator=(const PumpScope&)=delete;};

// A scheduler yield can hand a short GPU poll to unrelated CPU work for a
// quantum. Keep short waits on the replay thread; yield longer waits as before.
// A single-CPU process must yield so the backend's command thread can progress.
class QueryPollPause {
#ifdef _WIN32
    bool checked_=false,spin_=false;
#endif
public:
    void operator()(std::uint64_t remainingNs,std::uint64_t elapsedNs){
#ifdef _WIN32
        if(!checked_){
            checked_=true;DWORD_PTR process=0,system=0;
            spin_=GetProcessAffinityMask(GetCurrentProcess(),&process,&system)&&(process&(process-1));
        }
        if(spin_&&elapsedNs<2000000){
            // Amortize clock reads and pause diagnostics while the next poll
            // is still several microseconds away. Sample singly at the edge.
            const unsigned batch=remainingNs>=2000?8:1;
            for(unsigned i=0;i<batch;++i)YieldProcessor();
            return;
        }
#else
        (void)remainingNs;(void)elapsedNs;
#endif
        std::this_thread::yield();
    }
};

// After the short spin window, or on a generation that exhausted a trip, the
// query poller sleeps between real reads instead of burning a core.
class QueryLongPause {
#ifdef _WIN32
    HANDLE timer_=nullptr;bool tried_=false;std::uint64_t previous_=UINT64_MAX;
#endif
public:
    QueryLongPause()=default;
    QueryLongPause(const QueryLongPause&)=delete;QueryLongPause& operator=(const QueryLongPause&)=delete;
    ~QueryLongPause(){
#ifdef _WIN32
        if(timer_)CloseHandle(timer_);
#endif
    }
    void begin(){
#ifdef _WIN32
        previous_=UINT64_MAX;
#endif
    }
    void operator()(std::uint64_t remainingNs,std::uint64_t elapsedNs){
#ifdef _WIN32
        const bool advancing=elapsedNs!=previous_;previous_=elapsedNs;
        // A stopped clock must not turn the poller's bounded spin guard into
        // thousands of kernel waits. One pause is enough to detect no progress.
        if(advancing){
            if(!tried_){tried_=true;timer_=CreateWaitableTimerExW(nullptr,nullptr,0x2,TIMER_MODIFY_STATE|SYNCHRONIZE);} // HIGH_RESOLUTION; optional
            if(timer_){LARGE_INTEGER due;due.QuadPart=-LONGLONG((remainingNs+99)/100);
                if(SetWaitableTimer(timer_,&due,0,nullptr,nullptr,FALSE)&&WaitForSingleObject(timer_,INFINITE)==WAIT_OBJECT_0)return;
                CloseHandle(timer_);timer_=nullptr;
            }
        }
#else
        (void)remainingNs;(void)elapsedNs;
#endif
        std::this_thread::yield();
    }
};

#ifdef _WIN32
class Event {
    HANDLE h_;
public:
    explicit Event(bool manualReset=false):h_(CreateEventW(nullptr,manualReset?TRUE:FALSE,FALSE,nullptr)){}
    ~Event(){if(h_)CloseHandle(h_);}
    Event(const Event&)=delete;Event& operator=(const Event&)=delete;
    bool valid()const{return h_!=nullptr;}
    void set(){if(h_)SetEvent(h_);}
    void reset(){if(h_)ResetEvent(h_);}
    WaitResult wait(std::uint32_t ms=kWaitInfinite){
        const auto t0=nowNs();
        if(!h_){Sleep(1);return {false,nowNs()-t0};}   // no event object: degrade to polling, callers re-check their condition
        const bool ok=WaitForSingleObject(h_,ms)==WAIT_OBJECT_0;
        return {ok,nowNs()-t0};
    }
    WaitResult waitPumped(std::uint32_t ms=kWaitInfinite){
        const auto t0=nowNs();
        if(!h_){Sleep(1);return {false,nowNs()-t0};}
        PumpScope scope;bool ok=false;
        for(;;){
            std::uint32_t left=ms;
            if(ms!=kWaitInfinite){const auto spent=(nowNs()-t0)/1000000u;if(spent>=ms)break;left=(std::uint32_t)(ms-spent);}
            // Queue inspection can mark an undispatched SendMessage as old; it must still wake this wait.
            const DWORD r=MsgWaitForMultipleObjectsEx(1,&h_,left,QS_SENDMESSAGE,MWMO_INPUTAVAILABLE);
            if(r==WAIT_OBJECT_0){ok=true;break;}
            if(r==WAIT_OBJECT_0+1){MSG m;PeekMessageW(&m,nullptr,0,0,PM_NOREMOVE|PM_QS_SENDMESSAGE);continue;}   // dispatches sent messages only
            break;   // timeout or failure
        }
        return {ok,nowNs()-t0};
    }
};
#else
class Event {
    std::mutex m_;std::condition_variable cv_;bool flag_=false;const bool manual_;
    bool take(){if(!flag_)return false;if(!manual_)flag_=false;return true;}
public:
    explicit Event(bool manualReset=false):manual_(manualReset){}
    bool valid()const{return true;}
    Event(const Event&)=delete;Event& operator=(const Event&)=delete;
    void set(){{std::lock_guard<std::mutex> l(m_);flag_=true;}cv_.notify_all();}
    void reset(){std::lock_guard<std::mutex> l(m_);flag_=false;}
    WaitResult wait(std::uint32_t ms=kWaitInfinite){
        const auto t0=nowNs();std::unique_lock<std::mutex> l(m_);bool ok;
        if(ms==kWaitInfinite){cv_.wait(l,[&]{return flag_;});ok=take();}
        else{cv_.wait_for(l,std::chrono::milliseconds(ms),[&]{return flag_;});ok=take();}
        return {ok,nowNs()-t0};
    }
    WaitResult waitPumped(std::uint32_t ms=kWaitInfinite){
        const auto t0=nowNs();PumpScope scope;bool ok=false;
        for(;;){
            {std::unique_lock<std::mutex> l(m_);cv_.wait_for(l,std::chrono::milliseconds(1),[&]{return flag_;});if(take()){ok=true;break;}}
            if(pumpHook)pumpHook();
            if(ms!=kWaitInfinite&&(nowNs()-t0)/1000000u>=ms)break;
        }
        return {ok,nowNs()-t0};
    }
};
#endif
}
