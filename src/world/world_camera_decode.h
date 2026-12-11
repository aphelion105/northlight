#pragma once
// The main world camera from the client's camera pose and view-stack matrix: pure maths, shared by the
// D3D9 proxy (world_camera.h) and the Vulkan layer (src/vklayer). No memory reads, no backend code.
#include <cmath>
#include <cstdint>
#include <cstring>
namespace NorthlightWorldCamera {
struct Camera {float view[16]={},inverseView[16]={},camera[3]={};};
enum class Reject {None,Client,Read,CameraType,AttachedCamera,DeviceType,Stack,
    Matrix,Basis,Position,Changed};
struct Diagnostics {Reject reason=Reject::None;};
inline const char* rejectName(Reject r){switch(r){
#define FC_NAME(n) case Reject::n:return #n;
FC_NAME(None) FC_NAME(Client) FC_NAME(Read) FC_NAME(CameraType)
FC_NAME(AttachedCamera) FC_NAME(DeviceType) FC_NAME(Stack) FC_NAME(Matrix)
FC_NAME(Basis) FC_NAME(Position) FC_NAME(Changed)
#undef FC_NAME
}return "Unknown";}
inline bool fail(Diagnostics* d,Reject r){if(d)d->reason=r;return false;}
// cameraData is the contiguous position, forward, side, up at camera+8.
// deviceView is the exact matrix submitted by the engine's current view stack.
// The main world camera submits rotation only; world position is subtracted
// separately by the game (0x4F9453..0x4F94B0). Recreate that affine operation.
inline bool decode(const float* cameraData,const float* deviceView,float projectionSign,
                   Camera& out,Diagnostics* diagnostic=nullptr){
    if(diagnostic)*diagnostic={};
    if(!std::isfinite(projectionSign)||std::fabs(std::fabs(projectionSign)-1.f)>.001f)return fail(diagnostic,Reject::Basis);
    for(unsigned i=0;i<12;++i)if(!std::isfinite(cameraData[i]))return fail(diagnostic,Reject::Basis);
    for(unsigned i=0;i<16;++i)if(!std::isfinite(deviceView[i]))return fail(diagnostic,Reject::Matrix);
    for(unsigned i=0;i<3;++i)if(std::fabs(cameraData[i])>100000.f)return fail(diagnostic,Reject::Position);
    if(std::fabs(deviceView[3])>.0001f||std::fabs(deviceView[7])>.0001f||std::fabs(deviceView[11])>.0001f||
       std::fabs(deviceView[15]-1.f)>.0001f||std::fabs(deviceView[12])>.0001f||std::fabs(deviceView[13])>.0001f||std::fabs(deviceView[14])>.0001f)return fail(diagnostic,Reject::Matrix);
    for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j){
        float basisDot=0,viewDot=0;
        for(unsigned k=0;k<3;++k){basisDot+=cameraData[3+3*i+k]*cameraData[3+3*j+k];viewDot+=deviceView[4*i+k]*deviceView[4*j+k];}
        if(std::fabs(basisDot-(i==j?1.f:0.f))>.004f)return fail(diagnostic,Reject::Basis);
        if(std::fabs(viewDot-(i==j?1.f:0.f))>.004f)return fail(diagnostic,Reject::Matrix);
    }
    // Reject UI/reflection/model-local view state even if it happens to be affine.
    // Do not guess a previous frame's camera basis when the current one disagrees.
    float forwardDot=0,upDot=0;
    for(unsigned k=0;k<3;++k){forwardDot+=deviceView[4*k+2]*projectionSign*cameraData[3+k];upDot+=deviceView[4*k+1]*cameraData[9+k];}
    if(forwardDot<.999f||upDot<.999f)return fail(diagnostic,Reject::Basis);
    Camera c;std::memcpy(c.view,deviceView,sizeof c.view);c.inverseView[15]=1;
    for(unsigned i=0;i<3;++i){c.camera[i]=cameraData[i];c.inverseView[12+i]=cameraData[i];
        for(unsigned k=0;k<3;++k){c.view[12+i]-=cameraData[k]*deviceView[4*k+i];c.inverseView[4*i+k]=deviceView[4*k+i];}}
    out=c;return true;
}
inline bool agreesWithTerrain(const Camera& camera,const float* terrainView,float rotationTolerance=.002f,float translationTolerance=.1f){
    for(unsigned i=0;i<16;++i)if(!std::isfinite(terrainView[i])||std::fabs(terrainView[i]-camera.view[i])>(i>=12&&i<15?translationTolerance:rotationTolerance))return false;
    return true;
}
// CWorldScene stores an affine world view and the logical -1..1 projection.
// Match the draw's native D3D9 projection (0..1 depth) before pairing the view
// with that draw's depth. The pose independently checks its axes and origin.
inline bool decodeWorldRender(const float (&pose)[12],const float (&origin)[3],const float (&view)[16],
                              const float (&logicalProjection)[16],const float* drawProjection,Camera& out){
    const float w=logicalProjection[11];
    if(!std::isfinite(w)||std::fabs(w-1.f)>.001f)return false;
    for(unsigned i=0;i<16;++i){
        float expected=logicalProjection[i]/w;
        if(i==10)expected=(expected+1.f)*.5f;
        if(i==14)expected*=.5f;
        if(!std::isfinite(expected)||!std::isfinite(drawProjection[i])||
           std::fabs(drawProjection[i]-expected)>2e-5f*std::fmax(1.f,std::fabs(expected)))return false;
    }
    float currentPose[12],rotation[16];
    std::memcpy(currentPose,pose,sizeof currentPose);
    std::memcpy(rotation,view,sizeof rotation);
    for(unsigned i=0;i<3;++i){
        if(!std::isfinite(origin[i])||!std::isfinite(pose[i])||std::fabs(origin[i]-pose[i])>.02f)return false;
        currentPose[i]=origin[i];rotation[12+i]=0;
    }
    Camera candidate;
    if(!decode(currentPose,rotation,drawProjection[11],candidate)||!agreesWithTerrain(candidate,view,.002f,.02f))return false;
    std::memcpy(candidate.view,view,sizeof candidate.view);
    out=candidate;return true;
}
// decode() never compares the view's first column with the camera's side
// vector (only forward/up are checked), so the engine's handedness for that
// column is learned from a successful view-stack read and reused here.
inline float& sideColumnSign(){static float sign=0;return sign;}
inline void learnSideColumn(const float* cameraData,const float* view){
    float dot=0;
    for(unsigned k=0;k<3;++k)dot+=view[4*k]*cameraData[6+k];
    if(std::fabs(std::fabs(dot)-1.f)<.01f)sideColumnSign()=dot<0?-1.f:1.f;
}
inline bool decodeBasis(const float* cameraData,float projectionSign,Camera& out,Diagnostics* diagnostic){
    const float sideSign=sideColumnSign();
    if(!std::isfinite(projectionSign)||sideSign==0)return fail(diagnostic,Reject::Basis);
    float view[16]={};view[15]=1;
    for(unsigned k=0;k<3;++k){
        view[k*4]=cameraData[6+k]*sideSign;
        view[k*4+1]=cameraData[9+k];
        view[k*4+2]=cameraData[3+k]*projectionSign;
    }
    return decode(cameraData,view,projectionSign,out,diagnostic);
}
} // namespace NorthlightWorldCamera
