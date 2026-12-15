#pragma once
#include <cstdlib>
#include <cstring>

// Private x86 trial. In verify mode the unmodified path must independently
// reach the coverage fallback and the ordinary local-light submission once.
struct NorthlightModelPacketTrial {
    enum Mode {Off,Verify,Rotate,Submit};
    static Mode requested(){
        const char* mode=std::getenv("NORTHLIGHT_MODEL_PACKET");
        if(!mode||!std::getenv("NORTHLIGHT_TEST_PRIVATE_DESKTOP"))return Off;
        if(!std::strcmp(mode,"verify"))return Verify;
        if(!std::strcmp(mode,"rotate"))return Rotate;
        if(!std::strcmp(mode,"submit"))return Submit;
        return Off;
    }
    struct Draw {
        bool proposed=false,direct=false,coverageBypass=false;
        unsigned ordinary=0,submissions=0;
    };
    const Mode mode=requested();
    unsigned proposed=0,verified=0,direct=0,conflicts=0;
    bool active(unsigned frame)const{return mode==Submit||(mode==Rotate&&((frame/16)&1));}
    bool observing(unsigned frame)const{return mode==Verify||active(frame);}
    void finish(const Draw& draw,bool success){
        if(!draw.proposed)return;
        ++proposed;
        if(!success||draw.ordinary!=1||draw.submissions!=1||
           (mode==Verify?(!draw.coverageBypass||draw.direct):!draw.direct))++conflicts;
        else if(mode==Verify)++verified;
        else ++direct;
    }
    template<class Log> void report(unsigned frame,Log log){
        if(mode==Off)return;
        log("M2_PACKET frame=%u active=%u proposed=%u verified=%u direct=%u conflicts=%u",
            frame,unsigned(active(frame)),proposed,verified,direct,conflicts);
        proposed=verified=direct=conflicts=0;
    }
};
