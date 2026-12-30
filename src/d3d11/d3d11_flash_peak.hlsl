// One group per side/top face of the 64x64 lightning capture. Keep the
// earliest row-major texel on a tie, including across different lanes.
Texture2DArray<float4> sky : register(t0);
RWStructuredBuffer<uint4> winners : register(u0);
groupshared uint best;

uint3 flashChannels(uint i,uint face) {
    // Positive finite binary16 encodings rank in unsigned order.
    uint3 h=f32tof16(sky.Load(int4(i&63,i>>6,face,0)).rgb);
    return uint3(h.x<0x7c00?h.x:0,h.y<0x7c00?h.y:0,h.z<0x7c00?h.z:0);
}

[numthreads(256,1,1)]
void SkyFlashPeak(uint lane:SV_GroupIndex,uint3 group:SV_GroupID) {
    if(!lane)best=0;
    GroupMemoryBarrierWithGroupSync();
    uint key=0,face=group.x;
    for(uint i=lane;i<4096;i+=256) {
        uint x=i&63,y=i>>6;
        // The z component of direction() is -u, u, -v, v or 1.
        if((face==0 && x>=32)||(face==1 && x<32)||(face==2 && y<32)||(face==3 && y>=32))continue;
        uint3 rgb=flashChannels(i,face);
        uint peak=max(rgb.r,max(rgb.g,rgb.b));
        if(peak)key=max(key,(peak<<12)|(4095-i));
    }
    if(key)InterlockedMax(best,key);
    GroupMemoryBarrierWithGroupSync();
    if(!lane) {
        uint winner=4095-(best&4095);
        winners[face]=best?uint4(flashChannels(winner,face),winner):uint4(0,0,0,0);
    }
}
