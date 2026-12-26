#pragma once
#include "x64_code_view.h"

namespace NorthlightX64World {
inline constexpr unsigned SkyDirection=0x1c0, SkyDirect=0x1cc, SkyAmbient=0x1d0, SkySize=0x1d4;
inline constexpr unsigned SkyLightReference=0x24, SkyWeatherIntensity=0x4c, SkyVisible=SkyDirection+0x30;

struct Layout {
    uintptr_t worldFrame{}, mapName{}, mapLoaded{}, gxDevice{}, sky{};
    uintptr_t cameraField{}, cameraPose{}, cameraTransform{}, viewSlot{}, viewStack{};
    uintptr_t worldFrameVtable{}, cameraVtable{}, d3dVtable{}, d3dExVtable{}, vulkanVtable{}, d3d11Vtable{};
    uintptr_t renderOrigin{}, renderView{}, renderProjection{};
    uintptr_t weather{},weatherIntensity{},weatherEmitters{};
    uintptr_t shipVtable{},transportVtable{},liquidDbVtable{};
    uintptr_t liquidRecordVtable{},liquidRecordOffset{},zoneFunction{};
};

// A primary MSVC x64 vtable has a complete-object locator immediately before it.
// The locator describes its own RVA and points to a named type descriptor.
inline void resolveTypes(std::string_view ro,uintptr_t roRva,std::string_view initializedData,
                         uintptr_t dataRva,uintptr_t base,ImageRange text,Layout& out){
    struct Type {std::string_view name;uintptr_t& vtable;bool seen=false;};
    Type types[]={{".?AVCGWorldFrame@@",out.worldFrameVtable},{".?AVCGCamera@@",out.cameraVtable},
                  {".?AVCGxDeviceD3d@@",out.d3dVtable},{".?AVCGxDeviceD3d9Ex@@",out.d3dExVtable},
                  {".?AVCGxDeviceVulkan@@",out.vulkanVtable},{".?AVCGxDeviceD3d11@@",out.d3d11Vtable},
                  {".?AVCGGameObject_C_Type_MapObjTransport@@",out.shipVtable},
                  {".?AVCGGameObject_C_Type_Transport@@",out.transportVtable},
                  {".?AV?$WowClientDB@VLiquidTypeRec@@@@",out.liquidDbVtable}};
    // GetZonePVPInfo is registered as a name/function pair. The callable
    // and both AreaTable lookups are checked independently by Tideglass.
    constexpr char zoneApi[]="GetZonePVPInfo";
    const std::string_view key{zoneApi,sizeof zoneApi};
    const auto nameAt=ro.find(key);
    if(nameAt!=ro.npos&&ro.find(key,nameAt+1)==ro.npos){
        const auto address=base+roRva+nameAt;
        for(size_t p=0;p+16<=initializedData.size();p+=8){
            if(operand<uint64_t>(initializedData,p)!=address)continue;
            const auto code=operand<uint64_t>(initializedData,p+8)-base;
            if(!text.contains(code,1))continue;
            if(out.zoneFunction){out.zoneFunction=0;break;}
            out.zoneFunction=code;
        }
    }
    bool secondary=false;
    const ImageRange descriptors{dataRva,initializedData.size()};
    const ImageRange readOnly{roRva,ro.size()};
    for(size_t i=0;i+16<=ro.size();i+=8){
        const auto locator=operand<uint64_t>(ro,i)-base;
        if(!readOnly.contains(locator,24)||(locator&3))continue;
        const size_t at=locator-roRva;
        const auto offset=operand<uint32_t>(ro,at+4);
        if(operand<uint32_t>(ro,at)!=1||operand<uint32_t>(ro,at+8)!=0||
           operand<uint32_t>(ro,at+20)!=locator||!readOnly.contains(operand<uint32_t>(ro,at+16),16)||
           !text.contains(operand<uint64_t>(ro,i+8)-base,1))continue;
        const auto type=operand<uint32_t>(ro,at+12);
        for(auto& expected:types){
            if(!descriptors.contains(type,16+expected.name.size()+1))continue;
            const size_t name=type-dataRva+16;
            if(initializedData.substr(name,expected.name.size())!=expected.name||initializedData[name+expected.name.size()]!=0)continue;
            if(offset){
                if(&expected.vtable==&out.liquidDbVtable&&!(offset&7)&&offset<0x1000){
                    out.liquidRecordVtable=secondary?0:roRva+i+8;
                    out.liquidRecordOffset=secondary?0:offset;
                    secondary=true;
                }
                continue;
            }
            expected.vtable=expected.seen?0:roRva+i+8;
            expected.seen=true;
        }
    }
}

// GetCameraPosition copies the first eight bytes and the last four to its
// output. The frame, camera, temporary integer and XMM registers can all move.
inline bool positionGetter(CodeCursor c,int frame,int32_t& field,int32_t& position){
    ClientOperand cam{},xy{},store{},z{},tail{};
    if(frame==1||!c.op(0x8b,true,cam)||cam.registers||cam.base!=frame||cam.reg==1)return false;
    bool stored=false;
    if(c.op(0x0f10,false,xy,0xf2))stored=c.op(0x0f11,false,store,0xf2);
    else if(c.op(0x0f7e,false,xy,0xf3))stored=c.op(0x0fd6,false,store,0x66);
    else if(c.op(0x8b,true,xy)&&xy.reg!=cam.reg&&xy.reg!=1)stored=c.op(0x89,true,store);
    if(!stored||xy.registers||xy.base!=cam.reg||store.registers||store.base!=1||store.displacement||store.reg!=xy.reg||
       !c.op(0x8b,false,z)||z.registers||z.base!=cam.reg||z.reg==1||
       !c.op(0x89,false,tail)||tail.registers||tail.base!=1||tail.displacement!=8||tail.reg!=z.reg||
       !c.byte(0xc3))return false;
    field=cam.displacement;position=xy.displacement;
    return field>=8&&field<0x100000&&!(field&7)&&position>=8&&position<0x10000&&!(position&3)&&
           z.displacement==position+8;
}

// Each of the three basis getters tests the same attachment and loads three
// adjacent floats from this camera. Register saves and the order of the scalar
// loads are properties of the compiler, not of the camera.
inline bool cameraAxes(std::string_view code,Layout& layout){
    unsigned axes=0;
    for(size_t p=code.find('\x83',1);p!=code.npos;p=code.find('\x83',p+1)){
        CodeCursor c{code,p-1};ClientOperand test{};
        if(!c.op(0x83,true,test)||test.registers||test.base!=1||test.reg!=7||!c.byte(0)||
           test.displacement<int32_t(layout.cameraPose+48)||test.displacement>=0x100000||(test.displacement&7))continue;
        int fields[3]{},n=0;
        unsigned used=0;
        while(n<3&&c.at-p<96){
            ClientOperand v{};
            if(c.op(0x0f10,false,v,0xf3)){
                if(v.registers||v.base!=1||(used&(1u<<v.reg)))break;
                used|=1u<<v.reg;fields[n++]=v.displacement;
            }else if(c.op(0x0f29,false,v)||c.op(0x0f11,false,v,0xf3)){
                if(v.registers||v.base!=4)break;
            }else if(c.op(0x8b,true,v)){
                if(!v.registers||v.reg==1)break;
            }else if(!c.byte(0x90))break;
        }
        if(n!=3)continue;
        std::sort(fields,fields+3);
        const int64_t relative=int64_t(fields[0])-int64_t(layout.cameraPose);
        if(relative<12||relative>36||relative%12||fields[1]!=fields[0]+4||fields[2]!=fields[0]+8)continue;
        const unsigned bit=1u<<(relative/12-1);
        if((axes&bit)||(axes&&layout.cameraTransform!=uintptr_t(test.displacement)))return false;
        axes|=bit;layout.cameraTransform=uintptr_t(test.displacement);
    }
    return axes==7;
}

// The fifth argument to the WDT path formatter is the map name. Track the
// register stored in that outgoing argument back to its RIP-relative LEA.
inline size_t mapFromFormat(std::string_view code,uintptr_t textRva,ImageRange data,
                            std::string_view ro,uintptr_t roRva,uintptr_t& name){
    constexpr char format[]="%s\\%s.wdt";
    const std::string_view key(format,sizeof format);
    const auto offset=ro.find(key);
    if(offset==ro.npos)return code.size();
    if(ro.find(key,offset+1)!=ro.npos)return code.npos;
    size_t result=code.size();
    for(size_t p=code.find('\x8d',1);p!=code.npos;p=code.find('\x8d',p+1)){
        CodeCursor fmt{code,p-1};ClientOperand ref{};
        if(!fmt.op(0x8d,true,ref)||ref.base!=-1||ref.reg!=8||
           int64_t(textRva+fmt.at)+ref.displacement!=int64_t(roRva+offset))continue;
        const size_t start=p>96?p-96:0;
        // The compiler may place the fifth argument on either side of the
        // format load, in the same outgoing argument area.
        for(size_t s=start;s<std::min(code.size(),fmt.at+24);++s){
            CodeCursor c{code,s};ClientOperand arg{};
            if(!c.op(0x89,true,arg)||arg.registers||arg.base!=4||arg.displacement!=0x20)continue;
            for(size_t d=start;d<s;++d){
                CodeCursor source{code,d};ClientOperand value{};
                if(!source.op(0x8d,true,value)||value.base!=-1||value.reg!=arg.reg)continue;
                const auto address=int64_t(textRva+source.at)+value.displacement;
                if(address<=0||!data.contains(uintptr_t(address),64))continue;
                if(result!=code.size()&&(name!=uintptr_t(address)||result!=p-1)){name=0;return code.npos;}
                result=p-1;name=uintptr_t(address);
            }
        }
    }
    return result;
}
// GxXformView selects one of four 64-byte matrices. Check the index, scale,
// stack address and final copy together, allowing different register allocation.
inline bool viewGetter(CodeCursor c,int device,int32_t& slot,int32_t& stack){
    ClientOperand cond{},choose{},index{},address{},shift{},sum{},copy{};
    if(c.op(0x85,true,cond)){
        if(!cond.registers||cond.reg!=cond.base||!c.op(0x0f45,true,choose)||
           !choose.registers||choose.reg!=device||choose.base!=cond.reg)return false;
    }
    if(!c.op(0x8b,false,index)||index.registers||index.base!=device||index.reg==device)return false;
    int dst=device;
    if(c.op(0x8d,true,address)){
        if(address.registers||address.base!=device)return false;
        dst=address.reg;stack=address.displacement;
    }else{
        if(!c.op(0x81,true,address)||!address.registers||address.reg!=0||address.base!=device||
           c.code.size()-c.at<4)return false;
        stack=operand<int32_t>(c.code,c.at);c.at+=4;
    }
    slot=index.displacement;
    if(slot<8||slot>=0x100000||(slot&3)||stack<slot+4||stack>=0x100000||(stack&3)||dst==index.reg||
       !c.op(0xc1,true,shift)||!shift.registers||shift.reg!=4||shift.base!=index.reg||!c.byte(6)||
       !c.op(0x03,true,sum)||!sum.registers||sum.reg!=dst||sum.base!=index.reg)return false;
    if(c.byte(0xe9))return dst==2&&c.code.size()-c.at>=4; // matrix-copy source argument
    return c.op(0x3b,true,copy)&&copy.registers&&copy.reg==1&&copy.base==dst&&c.byte(0x74);
}

inline bool cameraAccessors(std::string_view code,uintptr_t textRva,ImageRange data,Layout& next){
    for(size_t p=code.find('\x8b',1);p!=code.npos;p=code.find('\x8b',p+1)){
        CodeCursor c{code,p-1};ClientOperand global{};
        if(!c.op(0x8b,true,global)||global.base!=-1)continue;
        const auto address=int64_t(textRva+c.at)+global.displacement;
        if(address<=0||(address&7)||!data.contains(uintptr_t(address),8))continue;
        int32_t field,pose,slot,stack;
        if(positionGetter(c,global.reg,field,pose)){
            if(next.worldFrame&&(next.worldFrame!=uintptr_t(address)||next.cameraField!=uintptr_t(field)||
               next.cameraPose!=uintptr_t(pose)))return false;
            next.worldFrame=uintptr_t(address);next.cameraField=uintptr_t(field);next.cameraPose=uintptr_t(pose);
        }else if(viewGetter(c,global.reg,slot,stack)){
            if(next.gxDevice&&(next.gxDevice!=uintptr_t(address)||next.viewSlot!=uintptr_t(slot)||
               next.viewStack!=uintptr_t(stack)))return false;
            next.gxDevice=uintptr_t(address);next.viewSlot=uintptr_t(slot);next.viewStack=uintptr_t(stack);
        }
    }
    return next.worldFrame&&next.gxDevice&&cameraAxes(code,next);
}


// CMap::Load sets the loaded flag, initializes its neighbouring word and sets
// a separate global flag. The middle store can use any 32-bit register.
inline uintptr_t mapLoadedFlag(std::string_view load,uintptr_t rva,ImageRange data){
    uintptr_t found=0;
    for(size_t p=load.find("\xc7\x05");p!=load.npos;p=load.find("\xc7\x05",p+1)){
        CodeCursor c{load,p};
        const auto immediateStore=[&](uint32_t value,uintptr_t& target){
            ClientOperand dest{};
            if(!c.op(0xc7,false,dest)||dest.reg!=0||dest.base!=-1||load.size()-c.at<4||
               operand<uint32_t>(load,c.at)!=value)return false;
            c.at+=4;
            target=rva+c.at+dest.displacement;
            return !(target&3)&&data.contains(target,4);
        };
        uintptr_t flag=0,neighbour=0,last=0;
        if(!immediateStore(1,flag))continue;
        ClientOperand store{};
        if(c.op(0x89,false,store)){
            if(store.base!=-1)continue;
            neighbour=rva+c.at+store.displacement;
        }else if(!immediateStore(0,neighbour))continue;
        if(neighbour!=flag+4||!data.contains(flag,8)||!immediateStore(1,last)||
           last==flag||last==neighbour)continue;
        if(found&&found!=flag)return 0;
        found=flag;
    }
    return found;
}

// The sky getter, direction writer and colour update must all address
// the same object. The lighting decoder consumes the validated member ABI.
inline bool skyDirection(CodeView code,uintptr_t sky){
    unsigned components=0,registers=0;
    uintptr_t first=0;
    bool conflict=false;
    forOpcode(code,"\xf3",[&](uintptr_t at){
        CodeCursor c{code.bytes,at-code.rva};
        ClientOperand store{};
        if(!c.op(0x0f11,false,store,0xf3))return;
        const auto offset=c.global(code.rva,store)-(sky+SkyDirection);
        if(offset>8||(offset&3))return;
        const unsigned component=1u<<(offset/4),reg=1u<<store.reg;
        if(!first)first=at;
        if(at-first>96||(components&component)||(registers&reg))conflict=true;
        components|=component;
        registers|=reg;
    });
    return !conflict&&components==7;
}

inline uintptr_t resolveSky(CodeView code,ImageRange data){
    uintptr_t result=0;
    unsigned candidates=0;
    bool duplicate=false;
    // The packed ambient colour is copied from a second object while the
    // adjacent direct colour is read. Independent arithmetic can move.
    forOpcode(code,"\x8b",[&](uintptr_t at){
        if(duplicate||candidates>16)return;
        CodeCursor c{code.bytes,at-code.rva};
        ClientOperand direct{},source{},ambient{};
        if(!c.op(0x8b,false,direct)||direct.base!=-1)return;
        const auto sky=c.global(code.rva,direct)-SkyDirect;
        if((sky&3)||!data.contains(sky,SkyVisible+sizeof(uint32_t)))return;
        int color=-1;
        bool multiplied=false;
        for(unsigned n=0;n<5;++n){
            ClientOperand scale{};
            if(c.byte(0x90))continue;
            if(!multiplied&&c.op(0x0f59,false,scale,0xf3)){
                if(!scale.registers)return;
                multiplied=true;
            }else if(color<0&&c.op(0x8b,false,source)){
                if(source.registers||source.base<0)return;
                color=source.reg;
            }else break;
        }
        if(!multiplied||color<0||!c.op(0x89,false,ambient)||ambient.reg!=color||
           c.global(code.rva,ambient)!=sky+SkyAmbient||++candidates>16)return;
        unsigned getters=0;
        forOpcode(code,"\x48\x8d\x05",[&](uintptr_t address){
            if(code.rip(address,3,7)==sky&&CodeCursor{code.bytes,address+7-code.rva}.byte(0xc3))++getters;
        });
        if(getters!=1||!skyDirection(code,sky))return;
        if(result)duplicate=true;
        result=sky;
    });
    return duplicate||candidates>16?0:result;
}

inline size_t nearbyMapLoadBytes(uintptr_t){return 256;}

template<class FunctionBytes=decltype(&nearbyMapLoadBytes)>
inline bool resolveLayout(std::string_view code,uintptr_t textRva,ImageRange data,Layout& out,
                          std::string_view ro,uintptr_t roRva,FunctionBytes functionBytes=nearbyMapLoadBytes){
    Layout next{};
    const auto map=mapFromFormat(code,textRva,data,ro,roRva,next.mapName);
    if(map>=code.size())return false;
    const auto mapRva=textRva+map;
    next.mapLoaded=mapLoadedFlag(code.substr(map,functionBytes(mapRva)),mapRva,data);
    if(!next.mapLoaded||!data.contains(next.mapName,64)||!cameraAccessors(code,textRva,data,next))return false;
    next.sky=resolveSky({code,textRva},data);
    out=next;
    return true;
}
} // namespace NorthlightX64World
