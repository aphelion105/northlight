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
    const ImageRange descriptors{dataRva,initializedData.size()};
    const ImageRange readOnly{roRva,ro.size()};
    for(size_t i=0;i+16<=ro.size();i+=8){
        const auto locator=operand<uint64_t>(ro,i)-base;
        if(!readOnly.contains(locator,24)||(locator&3))continue;
        const size_t at=locator-roRva;
        if(operand<uint32_t>(ro,at)!=1||operand<uint64_t>(ro,at+4)!=0||
           operand<uint32_t>(ro,at+20)!=locator||!readOnly.contains(operand<uint32_t>(ro,at+16),16)||
           !text.contains(operand<uint64_t>(ro,i+8)-base,1))continue;
        const auto type=operand<uint32_t>(ro,at+12);
        for(auto& expected:types){
            if(!descriptors.contains(type,16+expected.name.size()+1))continue;
            const size_t name=type-dataRva+16;
            if(initializedData.substr(name,expected.name.size())!=expected.name||initializedData[name+expected.name.size()]!=0)continue;
            expected.vtable=expected.seen?0:roRva+i+8;
            expected.seen=true;
        }
    }
}

// Read only the x64 operand forms used in the camera accessors. Each candidate
// must establish the same registers from the first load to the returned value.
struct CameraOperand { int reg, base; int32_t displacement; bool registers; };
struct CameraInstructions {
    std::string_view code;
    size_t at;
    bool op(unsigned opcode, bool wide, CameraOperand& out, unsigned prefix=0){
        size_t i=at;
        auto take=[&](unsigned byte){if(i>=code.size()||uint8_t(code[i])!=byte)return false;++i;return true;};
        if(prefix&&!take(prefix))return false;
        unsigned rex=0;
        if(i<code.size()&&(uint8_t(code[i])&0xf0)==0x40)rex=uint8_t(code[i++]);
        if(bool(rex&8)!=wide||(opcode>255&&!take(opcode>>8))||!take(opcode&255)||i>=code.size())return false;
        unsigned m=uint8_t(code[i++]),mod=m>>6,rm=m&7;
        int base=int(rm+(rex&1)*8),reg=int(((m>>3)&7)+(rex&4)*2);
        if(mod!=3&&rm==4){
            if(!take(0x24)||(rex&2))return false; // unindexed stack address
        }
        int32_t d=0;
        if((mod==0&&rm==5)||mod==2){
            if(code.size()-i<4)return false;
            d=operand<int32_t>(code,i);i+=4;
            if(mod==0)base=-1; // RIP-relative
        }else if(mod==1){
            if(i==code.size())return false;
            d=int8_t(code[i++]);
        }
        at=i;out={reg,base,d,mod==3};return true;
    }
    bool byte(unsigned value){
        if(at>=code.size()||uint8_t(code[at])!=value)return false;
        ++at;return true;
    }
};

// GetCameraPosition copies the first eight bytes and the last four to its
// output. The frame, camera, temporary integer and XMM registers can all move.
inline bool positionGetter(CameraInstructions c,int frame,int32_t& field,int32_t& position){
    CameraOperand cam{},xy{},store{},z{},tail{};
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
        CameraInstructions c{code,p-1};CameraOperand test{};
        if(!c.op(0x83,true,test)||test.registers||test.base!=1||test.reg!=7||!c.byte(0)||
           test.displacement<int32_t(layout.cameraPose+48)||test.displacement>=0x100000||(test.displacement&7))continue;
        int fields[3]{},n=0;
        unsigned used=0;
        while(n<3&&c.at-p<96){
            CameraOperand v{};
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
        CameraInstructions fmt{code,p-1};CameraOperand ref{};
        if(!fmt.op(0x8d,true,ref)||ref.base!=-1||ref.reg!=8||
           int64_t(textRva+fmt.at)+ref.displacement!=int64_t(roRva+offset))continue;
        const size_t start=p>96?p-96:0;
        // The compiler may place the fifth argument on either side of the
        // format load, in the same outgoing argument area.
        for(size_t s=start;s<std::min(code.size(),fmt.at+24);++s){
            CameraInstructions c{code,s};CameraOperand arg{};
            if(!c.op(0x89,true,arg)||arg.registers||arg.base!=4||arg.displacement!=0x20)continue;
            for(size_t d=start;d<s;++d){
                CameraInstructions source{code,d};CameraOperand value{};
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
inline bool viewGetter(CameraInstructions c,int device,int32_t& slot,int32_t& stack){
    CameraOperand cond{},choose{},index{},address{},shift{},sum{},copy{};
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
        CameraInstructions c{code,p-1};CameraOperand global{};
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
        CameraInstructions c{load,p};
        const auto immediateStore=[&](uint32_t value,uintptr_t& target){
            CameraOperand dest{};
            if(!c.op(0xc7,false,dest)||dest.reg!=0||dest.base!=-1||load.size()-c.at<4||
               operand<uint32_t>(load,c.at)!=value)return false;
            c.at+=4;
            target=rva+c.at+dest.displacement;
            return !(target&3)&&data.contains(target,4);
        };
        uintptr_t flag=0,neighbour=0,last=0;
        if(!immediateStore(1,flag))continue;
        CameraOperand store{};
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

inline void resolveWeather(CodeView view,CodeView ro,ImageRange data,Layout& out){
    // Optional weather layout. The sky's density * fog and the weather update's
    // wind vector must read the same slot. Check GetType and the storm remap
    // independently so an unfamiliar client can still use native draw detection.
    const auto density=view.unique("\x48\x8b\x05????\x48\x8b\x5c\x24\x60\x0f\x28\x74\x24\x40\x0f\x28\x7c\x24\x30\xf3\x0f\x10\x40\x28\xf3\x0f\x59\x40\x14\xf3\x0f\x11\x47\x4c");
    const auto alternate=view.unique("\x48\x8b\x05????\x48\x8b\x5c\x24\x70\x48\x8b\x74\x24\x78\x0f\x28\x74\x24\x50\xf3\x0f\x10\x40\x28\xf3\x0f\x59\x40\x14\x0f\x28\x7c\x24\x40\xf3\x0f\x11\x47\x4c");
    const auto wind=view.unique("\x48\x8b\x05????\xf3\x0f\x10\x80\x9c\x01\x00\x00\xf3\x0f\x10\x90\xa0\x01\x00\x00\xf3\x0f\x10\x88\xa4\x01\x00\x00");
    const auto type=view.unique("\x48\x83\xb9????\x00\x74\x06\xb8\x01\x00\x00\x00\xc3"
                                "\x48\x83\xb9????\x00\x74\x06\xb8\x02\x00\x00\x00\xc3"
                                "\x48\x8b\x81????\x48\xf7\xd8\x1b\xc0\x83\xe0\x03\xc3");
    // Optimized clients inline GetType in the weather transition. The compare
    // against the rain pointer must feed the branch that selects 1, followed
    // by the same snow and sand tests as the standalone getter.
    const auto inlineType=view.unique(
        "\x48\x83\xb9????\x00\x48\x89\x68\x08\x48\x89\x70\x10\xbe\x01\x00\x00\x00"
        "\x4c\x89\x60\x18\x4c\x89\x68\xe0\x44\x0f\xb6\xac\x24\xa0\x00\x00\x00\x4c\x89\x70\xd8"
        "\x41\xb6\x01\x44\x88\x69\x25\x0f\x29\x70\xc8\x74\x04\x8b\xc6\xeb\x20"
        "\x48\x83\xb9????\x00\x74\x07\xb8\x02\x00\x00\x00\xeb\x0f"
        "\x48\x8b\x81????\x48\xf7\xd8\x1b\xc0\x83\xe0\x03\x3b\xc7");
    const auto storm=view.unique("\xf3\x0f\x11\x43?\xf3\x0f\x5c\x05????\xf3\x0f\x59\x05????\xf3\x0f\x5f?");
    const auto reset=view.unique("\xf3\x0f\x11\x73?\xf3\x0f\x11?\x2c\xf3\x0f\x11?\x28\xc6\x43\x24\x01");
    if(bool(density)==bool(alternate)||!wind||(!type&&!inlineType)||!storm||!reset)return;
    const auto slot=view.rip(density?density:alternate,3,7);
    const auto constant=[&](uintptr_t at,uint32_t bits){
        return ImageRange{ro.rva,ro.bytes.size()}.contains(at,4)&&operand<uint32_t>(ro.bytes,at-ro.rva)==bits;
    };
    if(!slot||(slot&7)||!data.contains(slot,8)||slot!=view.rip(wind,3,7)||
       !constant(view.rip(storm+5,4,8),0x3e800000)||!constant(view.rip(storm+13,4,8),0x3faaaaab))return;

    // The transition and the intensity remap must address the same members.
    // The compiler either inlines the snow update or calls all three emitters.
    const bool inlineSnow=
        view.matches(storm-19,"\x48\x8b\x8b????\xf3\x0f\x59\xc7\x0f\x57\xff\xf3\x41\x0f\x58\xc1")&&
        view.matches(storm+24,"\xf8\x48\x85\xc9\x74\x10\x0f\x28\xcf\xe8????\x66\x0f\x6f\x25????\x48\x8b\x83????\x48\x85\xc0");
    const bool calledSnow=
        view.matches(storm-19,"\x48\x8b\x8b????\xf3\x0f\x59\xc6\x0f\x57\xf6\xf3\x41\x0f\x58\xc2")&&
        view.matches(storm+24,"\xf0\x48\x85\xc9\x74\x10\x0f\x28\xce\xe8????\x66\x0f\x6f\x0d????\x48\x8b\x8b????\x48\x85\xc9");
    if(!inlineSnow&&!calledSnow)return;
    const auto field=[&](uintptr_t address){return operand<uint32_t>(view.bytes,address-view.rva+3);};
    const auto rain=field(storm-19);
    if(rain<0x30||rain>=0x10000||(rain&7)||field(storm+46)!=rain+8||
       (type&&(field(type)!=rain||field(type+16)!=rain+8||field(type+32)!=rain+16))||
       (inlineType&&(field(inlineType)!=rain||field(inlineType+59)!=rain+8||field(inlineType+76)!=rain+16)))return;
    const auto intensity=uint8_t(view.bytes[storm-view.rva+4]);
    if(!intensity||intensity>=0x14||(intensity&3)||uint8_t(view.bytes[reset-view.rva+4])!=intensity||
       (!view.matches(reset+5,"\xf3\x0f\x11\x4b\x2c\xf3\x0f\x11\x4b\x28")&&
        !view.matches(reset+5,"\xf3\x0f\x11\x43\x2c\xf3\x0f\x11\x43\x28")))return;
    out.weather=slot;
    out.weatherIntensity=intensity;
    out.weatherEmitters=rain;
}

inline size_t nearbyMapLoadBytes(uintptr_t){return 256;}

template<class FunctionBytes=decltype(&nearbyMapLoadBytes)>
inline bool resolveLayout(std::string_view code,uintptr_t textRva,ImageRange data,Layout& out,
                          std::string_view ro={},uintptr_t roRva=0,FunctionBytes functionBytes=nearbyMapLoadBytes){
    const CodeView view{code,textRva};
    const auto rip=[&](size_t at,unsigned disp,unsigned length){return view.target(at,disp,length);};
    Layout next{};
    // CMap::Load copies the map name and passes it to the WDT filename formatter.
    auto map=mapFromFormat(code,textRva,data,ro,roRva,next.mapName);
    if(map==code.npos)return false;
    if(map==code.size()){
        map=uniqueCode(code,"\x4c\x8d\x3d????\x41\xb8\xff\xff\xff\x7f\x49\x8b\xcf\x48\x8b\xd3\xe8????");
        if(map==code.size())map=uniqueCode(code,"\x4c\x8d\x35????\x41\xb8\xff\xff\xff\x7f\x49\x8b\xce\x48\x8b\xd3\xe8????");
        if(map!=code.size())next.mapName=rip(map,3,7);
    }
    if(map==code.size())return false;
    const auto mapRva=textRva+map;
    next.mapLoaded=mapLoadedFlag(code.substr(map,functionBytes(mapRva)),mapRva,data);

    if(!next.mapLoaded||!data.contains(next.mapName,64)||
       !cameraAccessors(code,textRva,data,next))return false;

    // Sky lighting is optional. Verify the block and the fields its decoder reads.
    const auto sky=uniqueCode(code,"\x48\x8d\x3d????\x90\x48\x63\xd3\xf3\x0f\x10\x84\x97\x38\x02\x00\x00\xf3\x0f\x11\x44\x24\x20");
    const auto block=rip(sky,3,7);
    const auto direction=uniqueCode(code,"\xf3\x0f\x11\x35????\x0f\x28\x74\x24\x70\xf3\x44\x0f\x11\x0d????\x45\x0f\x28\x4b\xc0\xf3\x0f\x11\x3d????");
    const auto colors=uniqueCode(code,"\x8b\x15????\xf3\x41\x0f\x59\xf8\x8b\x08\x89\x0d????\x48\x8d\x4c\x24\x20");
    if(direction<code.size()&&colors<code.size()){
        const auto x=rip(direction,4,8);
        const auto candidate=x-SkyDirection;
        if(x>=SkyDirection&&data.contains(candidate,SkySize)&&rip(direction+13,5,9)==x+4&&
           rip(direction+27,4,8)==x+8&&rip(colors,2,6)==candidate+SkyDirect&&
           rip(colors+13,2,6)==candidate+SkyAmbient){
            // Some compilers remove the indexed sky loop. The standalone sky
            // getter must return the same block as the direction and RGB banks.
            if(block==candidate)next.sky=candidate;
            else if(!block){
                for(size_t p=code.find("\x48\x8d\x05");p!=code.npos;p=code.find("\x48\x8d\x05",p+1)){
                    if(code.size()-p>=8&&uint8_t(code[p+7])==0xc3&&rip(p,3,7)==candidate){next.sky=candidate;break;}
                }
            }
        }
    }
    if(!next.sky&&data.contains(block,SkySize)){
        const auto banks=uniqueCode(code,"\x4c\x8d\x3d????\x41\x8b\xde\x4c\x8d\x25????\x0f\x1f\x84\x00\x00\x00\x00\x00\x83\xfb\x03");
        const auto light=uniqueCode(code,"\x48\x8d\x8f\xec\x01\x00\x00\xe8????\xf3\x0f\x10\x0d????\x48\x8d\x97\xc0\x01\x00\x00\xf3\x0f\x5c\xce\xf3\x0f\x59\x0d????\xf3\x0f\x2d\xc1\x0f\xb6\xc8\x0f\xb6\x87\xd2\x01\x00\x00");
        if(rip(banks,3,7)==block&&light<code.size())next.sky=block;
    }
    resolveWeather(view,{ro,roRva},data,next);
    out=next;
    return true;
}
} // namespace NorthlightX64World
