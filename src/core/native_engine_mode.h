#pragma once
// Startup policy for the 32-bit 12340 client. Read before the backend starts.
#if defined(_WIN32) && defined(__i386__) && !defined(NORTHLIGHT_REPLAY_STAND) && !defined(NORTHLIGHT_NATIVE_GX)
#include <windows.h>
#include <cwchar>
namespace NorthlightEngine {
enum class Mode { Off, Standard, Accelerated };
inline Mode mode=Mode::Standard;
// Opt in only on the dedicated geometry worker. Restore any outer
// budget on every exit, including cancellation or allocation failure.
inline thread_local unsigned geometrySahLanes=0;
struct GeometrySahScope {
    unsigned previous=geometrySahLanes;
    explicit GeometrySahScope(unsigned lanes){geometrySahLanes=lanes;}
    ~GeometrySahScope(){geometrySahLanes=previous;}
    GeometrySahScope(const GeometrySahScope&)=delete;
    GeometrySahScope& operator=(const GeometrySahScope&)=delete;
};
inline Mode parse(const wchar_t* value){
    if(!_wcsicmp(value,L"standard"))return Mode::Standard;
    if(!_wcsicmp(value,L"accelerated"))return Mode::Accelerated;
    return Mode::Off;
}
inline const char* configure(const wchar_t* config){
    wchar_t text[32]={};
    GetPrivateProfileStringW(L"Renderer",L"EngineMode",L"standard",text,32,config);
    mode=parse(text);
    return mode==Mode::Accelerated?"accelerated":mode==Mode::Standard?"standard":"off";
}
inline bool enabled(){return mode!=Mode::Off;}
inline bool accelerated(){return mode==Mode::Accelerated;}
} // namespace NorthlightEngine
#endif
