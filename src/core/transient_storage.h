#pragma once
#include <atomic>
#include <cstddef>
#include <memory>
#include <vector>
#if defined(_WIN32) && !defined(_WIN64)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

// Keep large, independently retired payloads out of long-lived CRT segments.
// Small objects stay on the CRT to avoid a 64 KiB reservation per object.
namespace NorthlightTransient {
#if defined(_WIN32) && !defined(_WIN64)
inline std::atomic<unsigned> liveBytes{0},liveBlocks{0};
constexpr size_t Minimum=64u<<10;
inline void* reserve(size_t bytes){
    void* p=VirtualAlloc(nullptr,bytes,MEM_RESERVE|MEM_COMMIT|MEM_TOP_DOWN,PAGE_READWRITE);
    if(!p)throw std::bad_alloc();
    liveBytes.fetch_add(bytes,std::memory_order_relaxed);liveBlocks.fetch_add(1,std::memory_order_relaxed);
    return p;
}
inline void release(void* p,size_t bytes)noexcept{
    VirtualFree(p,0,MEM_RELEASE);
    liveBytes.fetch_sub(bytes,std::memory_order_relaxed);liveBlocks.fetch_sub(1,std::memory_order_relaxed);
}
template<class T> struct Allocator {
    using value_type=T;
    Allocator()=default;
    template<class U> Allocator(const Allocator<U>&)noexcept{}
    template<class U> bool operator==(const Allocator<U>&)const noexcept{return true;}
    template<class U> bool operator!=(const Allocator<U>&)const noexcept{return false;}
    T* allocate(size_t n){
        if(n>SIZE_MAX/sizeof(T))throw std::bad_alloc();
        return n*sizeof(T)>=Minimum?static_cast<T*>(reserve(n*sizeof(T))):std::allocator<T>{}.allocate(n);
    }
    void deallocate(T* p,size_t n)noexcept{
        if(n*sizeof(T)>=Minimum)release(p,n*sizeof(T));else std::allocator<T>{}.deallocate(p,n);
    }
};
template<class T> using Vector=std::vector<T,Allocator<T>>;
#else
template<class T> using Vector=std::vector<T>;
#endif
}
