#pragma once
#include "x64_code_view.h"

namespace NorthlightTideglassX64::MaterialProof {
using namespace NorthlightX64World;

inline bool countReader(CodeView code,uintptr_t target){
    CodeCursor c{code.bytes,target-code.rva};
    return c.field(0x8b,false,0,1,4)&&c.byte(0xc3);
}

// A settings bank is a count and an array of pointers. A failed bounds
// check and a missing entry both take the allocation path for the named type.
inline bool settingsIndex(CodeCursor c,CodeView code,uintptr_t arrayLoad,uintptr_t bank,int key,uintptr_t allocate){
    ClientOperand op{};
    uintptr_t target=0;
    if(c.op(0x8d,true,op)){
        if(op.reg!=1||c.global(code.rva,op)!=bank||!c.call(code.rva,target)||!countReader(code,target)||
           !c.registers(0x3b,false,key,0))return false;
    }else if(!c.op(0x3b,false,op)||op.reg!=key||c.global(code.rva,op)!=bank+4)return false;
    return c.branch(3,code.rva,target)&&target==allocate&&c.at==arrayLoad;
}

inline uintptr_t allocationType(CodeCursor c,uintptr_t origin,int key){
    ClientOperand cache{},name{};
    int arg=0,dst=0,src=0;
    uint32_t sentinel=0;
    uintptr_t ready=0;
    if(c.op(0x8b,true,cache)){
        if(cache.base!=-1||!c.registers(0x85,true,cache.reg,cache.reg)||
           !c.branch(5,origin,ready)||ready<=origin+c.at)return 0;
    }
    if(!c.literal(arg,sentinel)||sentinel!=uint32_t(-2)||(arg!=8&&arg!=9))return 0;
    if(c.move(false,dst,src)&&(src!=key||!preservedRegister(dst)))return 0;
    if(!c.op(0x8d,true,name)||name.reg!=(arg==8?2:8))return 0;
    return c.global(origin,name);
}

template<class ReadOnlyString>
uintptr_t settingsBank(CodeView code,ImageRange data,ReadOnlyString named){
    uintptr_t found=0;
    unsigned matches=0;
    forPointerLoad(code,[&](CodeCursor c,int array,uintptr_t entries){
        if(entries<8||(entries&7)||!data.contains(entries-8,16))return;
        const auto start=c.at-7;
        ClientOperand entry{};
        int index=-1,key=-1,scaled=-1;
        uintptr_t present=0;
        if(!c.move(false,index,key)||!preservedRegister(key)||index==array||
           !c.op(0x8b,true,entry,0,&scaled,3)||entry.base!=array||scaled!=index||entry.displacement||
           !c.registers(0x85,true,entry.reg,entry.reg)||!c.branch(5,code.rva,present)||present<=code.rva+c.at)return;
        const auto type=allocationType(c,code.rva,key);
        if(!type||!named(type,".?AVCMaterialSettings@Liquid@@"))return;
        for(auto p=start>24?start-24:0;p<start;++p){
            if(settingsIndex({code.bytes,p},code,start,entries-8,key,code.rva+c.at)){
                found=entries-8;++matches;return;
            }
        }
    });
    return matches==1?found:0;
}

// Both arrays are initialized by the same constructor with six lists of
// three pointers each. Argument order is independent of the call contract.
struct ArrayInit { uintptr_t constructor=0,initialize=0; };
inline ArrayInit arrayInit(CodeCursor& c,uintptr_t origin){
    ArrayInit result;
    unsigned seen=0;
    for(int n=0;n<3;++n){
        ClientOperand op{};
        int reg=0;
        uint32_t value=0;
        if(c.op(0x8d,true,op)){
            if(op.reg!=9)return {};
            result.constructor=c.global(origin,op);
        }else if(c.literal(reg,value)){
            if(reg==2&&value==24)seen|=1;
            else if(reg==8&&value==6)seen|=2;
            else return {};
        }else return {};
    }
    if(seen!=3||!c.call(origin,result.initialize))return {};
    return result;
}

inline bool textureLists(CodeView code){
    unsigned matches=0;
    const ImageRange text{code.rva,code.bytes.size()};
    forOpcode(code,"\x81",[&](uintptr_t address){
        if(address==code.rva)return;
        CodeCursor c{code.bytes,address-code.rva-1};
        uint32_t offset=0;
        ClientOperand next{};
        if(!c.registers(0x81,true,0,1)||!c.dword(offset)||offset!=0x380+6*24)return;
        const auto first=arrayInit(c,code.rva);
        if(!text.contains(first.constructor,1)||!text.contains(first.initialize,1)||
           !c.op(0x8d,true,next)||next.registers||next.reg!=1||!preservedRegister(next.base)||next.displacement!=0x380)return;
        const auto second=arrayInit(c,code.rva);
        if(first.constructor==second.constructor&&first.initialize==second.initialize)++matches;
    });
    return matches==1;
}

// Verify the texture flags, atlas state and both ways to return a GX texture.
// A cached texture may take a direct return or run the lazy loading path.
inline bool atlas(CodeCursor c,uintptr_t origin,uintptr_t own){
    ClientOperand ptr{};
    uintptr_t empty=0,other=0;
    if(!c.op(0x8b,true,ptr)||ptr.registers||ptr.displacement!=0xa0||
       !c.registers(0x85,true,ptr.reg,ptr.reg)||!c.branch(4,origin,empty)||
       !c.field(0xf6,false,0,ptr.reg,2)||!c.byte(1))return false;
    if(c.branch(5,origin,other)){
        return ptr.base==1&&other==empty&&c.field(0x8b,true,0,ptr.reg,0x18)&&c.byte(0xc3)&&
            origin+c.at==own&&c.field(0x8b,true,0,ptr.base,0x80)&&c.byte(0xc3)&&origin+c.at==empty&&
            c.registers(0x33,false,0,0)&&c.byte(0xc3);
    }
    uintptr_t load=0,done=0;
    if(!preservedRegister(ptr.base)||empty!=own||!c.branch(4,origin,other)||!c.call(origin,load)||
       origin+c.at!=other||!c.field(0x8b,true,0,ptr.base,0xa0)||!c.field(0x8b,true,0,0,0x18)||
       !c.jump(origin,done)||origin+c.at!=own||done<=own||done-own>192)return false;
    for(size_t p=c.at;p<c.code.size()&&origin+p<done;++p){
        CodeCursor ret{c.code,p};
        if(ret.field(0x8b,true,0,ptr.base,0x80)&&origin+ret.at==done)return true;
    }
    return false;
}

inline bool textureAccess(CodeView code){
    unsigned direct=0,lazy=0;
    forOpcode(code,"\xf6",[&](uintptr_t at){
        CodeCursor c{code.bytes,at-code.rva};
        ClientOperand save{};
        uintptr_t own=0;
        if(!c.field(0xf6,false,0,1,0x48)||!c.byte(4))return;
        if(c.op(0x89,true,save)&&(save.registers||save.base!=4))return;
        if(!c.branch(4,code.rva,own)||own<=code.rva+c.at||own-code.rva-c.at>192)return;
        for(auto p=c.at;p<code.bytes.size()&&code.rva+p<own;++p){
            if(atlas({code.bytes,p},code.rva,own)){
                if(p==c.at)++direct;else ++lazy;
                return;
            }
        }
    });
    return direct==1||lazy==1;
}

// ISetTexture passes the device texture in R8 and reads the flags from
// the same GX texture afterwards. A virtual dispatch can replace the call.
inline bool deviceBinding(CodeView code){
    unsigned direct=0,wrapper=0,virtualCall=0;
    forOpcode(code,"\x8b",[&](uintptr_t at){
        if(at==code.rva)return;
        CodeCursor c{code.bytes,at-code.rva-1};
        ClientOperand texture{},table{};
        int dst=0,src=0;
        uintptr_t target=0;
        if(!c.op(0x8b,true,texture)||texture.registers||texture.reg!=8||!preservedRegister(texture.base)||
           texture.displacement!=0x40)return;
        const auto start=at-code.rva-1;
        if(c.move(false,dst,src)){
            if(dst!=2||!preservedRegister(src)||!c.move(true,dst,src)||dst!=1||!preservedRegister(src)||
               !c.call(code.rva,target)||!c.field(0x8b,false,0,texture.base,0x2c))return;
            if(start>=2&&CodeCursor{code.bytes,start-2}.field(0xff,false,2,0,0))++wrapper;
            else if(start>=5&&CodeCursor{code.bytes,start-5}.call(code.rva,target))++direct;
        }else if(c.op(0x8b,true,table)&&table.base==1&&!table.registers&&!table.displacement&&
                 c.field(0xff,false,2,table.reg,0x208)&&c.field(0x8b,false,0,texture.base,0x2c)){
            for(auto p=start>3?start-3:0;p<start;++p){
                CodeCursor arg{code.bytes,p};
                if(arg.move(false,dst,src)&&dst==2&&preservedRegister(src)&&arg.at==start){++virtualCall;break;}
            }
        }
    });
    return direct==1||wrapper==1||virtualCall==1;
}
// The exported water service returns both the settings pointer and its
// element count. The two output parameters must describe the same bank.
inline uintptr_t exportedSettings(CodeView code,ImageRange data){
    uintptr_t result=0;
    unsigned matches=0;
    forPointerLoad(code,[&](CodeCursor c,int array,uintptr_t entries){
        if(entries<8||(entries&7)||!data.contains(entries-8,16))return;
        int length=0,src=0;
        uintptr_t count=0;
        ClientOperand bank{};
        if(!c.move(true,length,src)||!preservedRegister(length)||src!=2||!c.field(0x89,true,array,1,0)||
           !c.op(0x8d,true,bank)||bank.reg!=1||c.global(code.rva,bank)!=entries-8||!c.call(code.rva,count)||
           !countReader(code,count)||!c.field(0x89,false,0,length,0))return;
        result=entries-8;++matches;
    });
    return matches==1?result:0;
}

// A settings entry exposes its lists by indexing the array at +0x380.
// The index is tripled before scaling it by the pointer width.
inline bool exportedList(CodeView code){
    unsigned matches=0;
    forOpcode(code,"\x8d",[&](uintptr_t address){
        if(address==code.rva)return;
        CodeCursor c{code.bytes,address-code.rva-1};
        ClientOperand array{},triple{},element{},save{};
        int copy=0,src=0,index=0,scaled=0;
        if(!c.op(0x8d,true,array)||array.registers||array.base!=1||array.displacement!=0x380||
           !c.move(true,copy,src)||src!=1||!preservedRegister(copy)||
           !c.op(0x8d,true,triple,0,&index,1)||triple.base!=-2||triple.displacement||
           !c.registers(0x03,true,triple.reg,index)||!c.op(0x8d,true,element,0,&scaled,3)||
           element.base!=array.reg||scaled!=triple.reg||element.displacement||!c.copy(true,1,element.reg)||
           !c.op(0x89,true,save)||save.reg!=element.reg||save.registers||save.base!=4||!c.byte(0xe8))return;
        ++matches;
    });
    return matches==1;
}
} // namespace NorthlightTideglassX64::MaterialProof
