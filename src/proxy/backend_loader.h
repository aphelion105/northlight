#pragma once
// Guarded loading of the real D3D9 runtime behind the game-folder d3d9.dll
// proxy. Platform access goes through a Sys adapter (Win32 in renderer.cpp,
// fakes in tests). Never writes files or process memory.
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include "backend_policy.h"
#include "../core/sha256_digest.h"
namespace NorthlightBackendLoader {
using NorthlightDigest::Sha256;
struct Inspection { bool read=false,ours=false,dxvk=false,dxvkConfigEnv=false; std::string dxvkVersion,sha256; };
inline size_t find(const unsigned char* d,size_t n,const void* s,size_t m,size_t from=0){
    if(!m||m>n)return SIZE_MAX;
    for(size_t i=from;i+m<=n;++i)if(d[i]==*static_cast<const unsigned char*>(s)&&!std::memcmp(d+i,s,m))return i;
    return SIZE_MAX;
}
// Byte scan of the candidate file (no code runs). Every build of ours logs
// "Northlight renderer <version>;", and every proxy build also carries its
// historical PROXY format below as a binary marker for installers. Keep it
// when changing the actual startup log. DXVK logs "DXVK: \0v<version>" and names itself
// in the version resource; DXVK_CONFIG (env) exists from DXVK 2.x, not in 1.10.x.
inline Inspection inspect(const unsigned char* d,size_t n){
    Inspection r;r.read=true;
    // Our builds also carry these DXVK needles: they are never reported as DXVK.
    static const char banner[]="Northlight renderer ",proxy[]="PROXY module=%ls root=%ls";
    if((r.ours=find(d,n,banner,sizeof banner-1)!=SIZE_MAX||find(d,n,proxy,sizeof proxy-1)!=SIZE_MAX))return r;
    for(size_t at=find(d,n,"DXVK: \0",7);at!=SIZE_MAX&&r.dxvkVersion.empty();at=find(d,n,"DXVK: \0",7,at+1)){
        size_t v=at+7;while(v<n&&v<at+16&&!d[v])++v;
        if(v<n&&d[v]=='v')for(;v<n&&d[v]>=0x20&&d[v]<0x7f&&r.dxvkVersion.size()<64;++v)r.dxvkVersion+=char(d[v]);
    }
    static const char product[]="P\0r\0o\0d\0u\0c\0t\0N\0a\0m\0e\0\0\0",dxvk[]="D\0X\0V\0K\0\0\0";
    for(size_t at=find(d,n,product,sizeof product-1);at!=SIZE_MAX&&!r.dxvk;at=find(d,n,product,sizeof product-1,at+1)){
        const size_t v=at+sizeof product-1,e=v+16<n?v+16:n;   // value follows 32-bit padding
        r.dxvk=v<e&&find(d+v,e-v,dxvk,sizeof dxvk-1)!=SIZE_MAX;
    }
    r.dxvk=r.dxvk||!r.dxvkVersion.empty();
    r.dxvkConfigEnv=r.dxvk&&find(d,n,"DXVK_CONFIG\0",12)!=SIZE_MAX;
    return r;
}
enum class Outcome { Loaded, Missing, SelfPath, SelfFile, OwnBuild, LoadFailed, SelfModule, NoFactory, FactoryInSelf, D3d9Name };
inline const char* name(Outcome o){
    switch(o){case Outcome::Loaded:return "loaded";case Outcome::Missing:return "missing";
    case Outcome::SelfPath:return "refused-self-path";case Outcome::SelfFile:return "refused-self-file";
    case Outcome::OwnBuild:return "refused-own-build";case Outcome::LoadFailed:return "load-failed";
    case Outcome::SelfModule:return "refused-self-module";case Outcome::NoFactory:return "no-Direct3DCreate9";
    case Outcome::D3d9Name:return "refused-second-d3d9.dll-name";
    default:return "refused-factory-in-self";}
}
// Loading this refusal again can only recurse into the proxy: use the system runtime.
inline bool selfRelated(Outcome o){
    return o==Outcome::SelfPath||o==Outcome::SelfFile||o==Outcome::OwnBuild||o==Outcome::SelfModule||o==Outcome::FactoryInSelf;
}
struct Attempt { std::wstring path; Outcome outcome=Outcome::LoadFailed; unsigned long error=0; Inspection info; };
template<class Module> struct Result { Module module{}; std::vector<Attempt> attempts; bool fallback=false; };
// Sys: self() full path of this module; full(path) ("" = error); identity(path,error)
// -1 missing/unopenable, 1 same file as self (hard link, 8.3, junction), 0 other;
// read(path,bytes); beforeLoad(path,info); load(path,error); isSelf(m);
// proc(m,name); ownedBySelf(address) (forwarded export into the proxy); release(m).
// A backend named d3d9.dll besides the proxy is refused (fail loudly): only the
// system runtime (Backend=native or the fallback) may use that name.
template<class Sys> typename Sys::Module attempt(Sys& sys,const std::wstring& path,Attempt& a,bool allowD3d9Name=true){
    a=Attempt{};a.path=sys.full(path);
    if(a.path.empty()){a.path=path;a.outcome=Outcome::LoadFailed;return {};}
    if(NorthlightBackend::samePath(a.path,sys.self())){a.outcome=Outcome::SelfPath;return {};}
    if(!allowD3d9Name&&NorthlightBackend::d3d9Name(a.path)){a.outcome=Outcome::D3d9Name;return {};}
    const int id=sys.identity(a.path,a.error);
    if(id<0){a.outcome=Outcome::Missing;return {};}
    if(id>0){a.outcome=Outcome::SelfFile;return {};}
    std::vector<unsigned char> bytes;
    if(sys.read(a.path,bytes)){a.info=inspect(bytes.data(),bytes.size());Sha256 h;h.update(bytes.data(),bytes.size());a.info.sha256=h.hex();}
    if(a.info.ours){a.outcome=Outcome::OwnBuild;return {};}
    sys.beforeLoad(a.path,a.info);
    auto m=sys.load(a.path,a.error);
    if(!m){a.outcome=Outcome::LoadFailed;return {};}
    a.error=0;
    if(sys.isSelf(m)){sys.release(m);a.outcome=Outcome::SelfModule;return {};}
    void* factory=sys.proc(m,"Direct3DCreate9");
    if(!factory){sys.release(m);a.outcome=Outcome::NoFactory;return {};}
    if(sys.ownedBySelf(factory)){sys.release(m);a.outcome=Outcome::FactoryInSelf;return {};}
    a.outcome=Outcome::Loaded;return m;
}
// Missing candidates advance to the next one. A missing or broken configured
// backend is an error (no silent quality change); only a candidate that would
// be this proxy falls back, once, to the system runtime.
template<class Sys> Result<typename Sys::Module> load(Sys& sys,const std::vector<std::wstring>& candidates,const std::wstring& systemPath){
    Result<typename Sys::Module> r;bool self=false;
    for(size_t i=0;i<candidates.size();++i){
        const bool system=!systemPath.empty()&&NorthlightBackend::samePath(sys.full(candidates[i]),sys.full(systemPath));
        Attempt a;auto m=attempt(sys,candidates[i],a,system);r.attempts.push_back(a);
        if(m){r.module=m;return r;}
        if(a.outcome==Outcome::Missing&&i+1<candidates.size())continue;
        self=selfRelated(a.outcome);break;
    }
    if(!self||systemPath.empty())return r;
    for(const auto& a:r.attempts)if(NorthlightBackend::samePath(a.path,sys.full(systemPath)))return r;
    r.fallback=true;Attempt a;r.module=attempt(sys,systemPath,a);r.attempts.push_back(a);
    return r;
}
// Per-thread export nesting. Depth > 1 means the backend (a proxy that
// resolved "d3d9.dll" by name) called back into this module.
struct ExportScope {
    static int& depth(){static thread_local int value=0;return value;}
    ExportScope(){++depth();}
    ~ExportScope(){--depth();}
    ExportScope(const ExportScope&)=delete;ExportScope& operator=(const ExportScope&)=delete;
    static bool reentered(){return depth()>1;}
};
}
