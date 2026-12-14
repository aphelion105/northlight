// Win32 SEH has a different ABI from i686 MinGW C++ exceptions. Compile just
// this leaf as MS-compatible COFF. No SDK, CRT initialization or C++ unwinding.
#if !defined(_M_IX86) || !defined(_MSC_VER)
#error Expected Win32 SEH
#endif
extern "C" void* __cdecl memcpy(void*, const void*, unsigned);
extern "C" void* __cdecl _exception_info();

namespace {
struct Fault {
    unsigned code,flags;
    void* nested;
    void* instruction;
    unsigned count;
    unsigned details[15];
};
struct FaultContext {const Fault* fault;};
int sourceFault(void* context,const void* source,unsigned size){
    const auto& fault=*static_cast<FaultContext*>(context)->fault;
    // Access violation, in-page error or guard transition during this read.
    // Never consume a fault from a write or an unrelated exception.
    return (fault.code==0xc0000005u||fault.code==0xc0000006u||fault.code==0x80000001u)&&
        fault.count>=2&&!fault.details[0]&&fault.details[1]-reinterpret_cast<unsigned>(source)<size;
}
}

extern "C" int __cdecl NorthlightCopyClientInput(void* output,const void* source,unsigned size){
    __try {memcpy(output,source,size);return 1;}
    __except(sourceFault(_exception_info(),source,size)){return 0;}
}
