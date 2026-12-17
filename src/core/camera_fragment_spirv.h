#pragma once
#include "actor_draw_policy.h"
#include <cstddef>
#include <cstdint>
#include <vector>

namespace NorthlightActorDraw {
// Only for known translated game programs. Preserve all texture reads,
// derivatives and alpha kills. Only the ordering of the depth test changes.
inline std::vector<uint32_t> earlyFragment(const uint32_t* words,size_t count){
    if(!words||count<6||words[0]!=0x07230203u)return {};
    uint32_t entry=0,readOnlyMember=0,readOnlyBlock=0,readOnlyPointer=0,bufferBlock=0;
    size_t insert=0;
    for(size_t i=5;i<count;){
        const unsigned n=words[i]>>16,op=words[i]&65535;
        if(!n||n>count-i)return {};
        const auto* p=words+i;
        switch(op){
        case 15: // OpEntryPoint, Fragment
            if(entry||n<4||p[1]!=4||!p[2])return {};
            entry=p[2];
            break;
        case 16: // Only OriginUpperLeft. Reject depth replacement and existing early tests.
            if(!entry||n!=3||p[1]!=entry||p[2]!=7||insert)return {};
            insert=i+n;
            break;
        case 30: // The translated DrawRecords block has a single NonWritable member.
            if(n==3&&p[1]==readOnlyMember)readOnlyBlock=p[1];
            break;
        case 32:
            if(n==4&&p[2]==12&&p[3]==readOnlyBlock)readOnlyPointer=p[1];
            break;
        case 59: // OpVariable, including read-only push constants and draw records
            if(n<4)return {};
            if(p[3]==12){
                if(!readOnlyPointer||p[1]!=readOnlyPointer)return {};
            }else if(p[3]>3&&p[3]!=6&&p[3]!=7&&p[3]!=9)return {};
            break;
        case 71: // BufferBlock or BuiltIn SampleMask / FragDepth / FragStencilRefEXT
            if(n<3||(p[2]==11&&(n<4||p[3]==20||p[3]==22||p[3]==5014)))return {};
            if(p[2]==3){
                if(bufferBlock)return {};
                bufferBlock=p[1];
            }
            break;
        case 72:
            if(n<4||p[3]==11)return {};
            if(p[2]==0&&p[3]==24)readOnlyMember=p[1];
            break;
        case 99: // OpImageWrite
        case 331: // OpExecutionModeId
            return {};
        default:
            if(op>=227&&op<=242)return {}; // atomics
        }
        i+=n;
    }
    if(!insert||(bufferBlock&&bufferBlock!=readOnlyBlock))return {};
    std::vector<uint32_t> result;
    result.reserve(count+3);
    result.insert(result.end(),words,words+insert);
    result.insert(result.end(),{(3u<<16)|16u,entry,9u}); // OpExecutionMode EarlyFragmentTests
    result.insert(result.end(),words+insert,words+count);
    return result;
}
}
