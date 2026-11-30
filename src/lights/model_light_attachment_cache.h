#pragma once
#include "utf8_path.h"
#include <filesystem>
#include "world_local_lights.h"
#include <array>
#include <memory>

namespace NorthlightLightAttachments {
inline constexpr uint32_t NativeSource=1;
struct Attachment {
    uint64_t sourceId=0;uint32_t bone=0,reference=0;
    std::array<float,9> witness{};
    float point[3]{},offset[3]{},placement[12]{};uint32_t flags=0;
};
static_assert(sizeof(Attachment)==128,"FGA1 record layout");
using Records=std::vector<Attachment>;

inline bool normalizeLegacyNativePlacement(Attachment& attachment){
    // FGA1 v2 used B^T for native positions. Recover the local vector with
    // inverse(B^T), then apply the same row-major B as the FGL1 builder.
    const double a=attachment.placement[0],b=attachment.placement[1],c=attachment.placement[2];
    const double d=attachment.placement[3],e=attachment.placement[4],f=attachment.placement[5];
    const double g=attachment.placement[6],h=attachment.placement[7],i=attachment.placement[8];
    const double cofactor[3][3]={{e*i-f*h,f*g-d*i,d*h-e*g},{c*h-b*i,a*i-c*g,b*g-a*h},{b*f-c*e,c*d-a*f,a*e-b*d}};
    const double det=a*cofactor[0][0]+b*cofactor[0][1]+c*cofactor[0][2];
    if(!std::isfinite(det)||det==0.0)return false;
    const auto convert=[&](float (&point)[3],bool translate){
        double world[3],local[3];
        for(unsigned axis=0;axis<3;++axis)world[axis]=double(point[axis])-(translate?attachment.placement[9+axis]:0.f);
        for(unsigned axis=0;axis<3;++axis)
            local[axis]=(cofactor[axis][0]*world[0]+cofactor[axis][1]*world[1]+cofactor[axis][2]*world[2])/det;
        for(unsigned axis=0;axis<3;++axis){
            const float* row=attachment.placement+3*axis;
            const double value=row[0]*local[0]+row[1]*local[1]+row[2]*local[2]+(translate?attachment.placement[9+axis]:0.f);
            if(!std::isfinite(value)||std::fabs(value)>=100000)return false;
            point[axis]=float(value);
        }
        return true;
    };
    return convert(attachment.offset,true)&&convert(attachment.point,false);
}

inline bool readFile(const std::string& path,Records& output){
    std::ifstream file(NorthlightFiles::pathFromUtf8(path),std::ios::binary|std::ios::ate);if(!file)return false;
    const auto length=file.tellg();if(length<16)return false;file.seekg(0);
    char magic[4];uint32_t header[3];file.read(magic,4);file.read(reinterpret_cast<char*>(header),12);
    if(!file||std::memcmp(magic,"FGA1",4)||header[0]<1||header[0]>3||header[1]!=sizeof(Attachment)||header[2]>1000000||
       uint64_t(length)!=16+uint64_t(header[2])*sizeof(Attachment))return false;
    Records records(header[2]);if(!records.empty())file.read(reinterpret_cast<char*>(records.data()),records.size()*sizeof(Attachment));
    if(!file)return false;
    for(size_t i=0;i<records.size();++i){auto& a=records[i];if((a.flags&~NativeSource)||(header[0]==1&&a.flags)||
            (a.flags&NativeSource?(a.bone>=64||a.reference):a.bone>=75||a.reference>=75))return false;
        for(float v:a.witness)if(!std::isfinite(v)||std::fabs(v)>=100000)return false;
        for(const auto* values:{a.point,a.offset,a.placement}){const unsigned count=values==a.placement?12:3;
            for(unsigned k=0;k<count;++k)if(!std::isfinite(values[k])||std::fabs(values[k])>=100000)return false;}
        if(i&&a.witness<records[i-1].witness)return false;
        if(header[0]==2&&(a.flags&NativeSource)&&!normalizeLegacyNativePlacement(a))return false;
    }
    output.swap(records);return true;
}
class Cache {
    std::string root_,map_;std::shared_ptr<const Records> records_;
public:
    explicit Cache(std::string root):root_(std::move(root)){}
    std::shared_ptr<const Records> load(const std::string& map){
        if(!NorthlightLocalLights::safeMap(map))return {};
        if(map!=map_){Records candidate;readFile(root_+"/"+map+".fga",candidate);
            records_=std::make_shared<const Records>(std::move(candidate));map_=map;}
        return records_;
    }
};
} // namespace NorthlightLightAttachments
