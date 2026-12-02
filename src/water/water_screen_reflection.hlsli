// Search the current opaque image for the native color of visible scenery and moving models.
bool visibleReflection(float3 origin,float3 direction,float3 normal,float reach,out float2 hitPixel,out float hitDistance) {
    hitPixel=0; hitDistance=0;
    float3 a=WorldToView(origin);
    float3 d=direction.x*cWorldToView0.xyz+direction.y*cWorldToView1.xyz+direction.z*cWorldToView2.xyz;
    if (a.z<=.01) return false;
    if (d.z<0) reach=min(reach,(.01-a.z)/d.z);
    if (reach<=.05) return false;
    float2 start=ViewToPixel(a),delta=ViewToPixel(a+d*reach)-start;
    float2 border=cViewportPx.xy+float2(delta.x>=0?cViewportPx.z-1:0,delta.y>=0?cViewportPx.w-1:0);
    float2 limit=float2(abs(delta.x)>.001?(border.x-start.x)/delta.x:1,
                        abs(delta.y)>.001?(border.y-start.y)/delta.y:1);
    delta*=saturate(min(limit.x,limit.y));
    float span=max(abs(delta.x),abs(delta.y));
    int steps=clamp(int(ceil(span)),1,64);
    [loop] for (int i=1;i<=steps;++i) {
        float2 pixel=floor(start+delta*(float(i)/steps)+.5);
        float raw=SampleRawDepth(sOpaqueDepth,pixel);
        if (IsTrueSky(raw) || BeyondFarClip(raw) || SampleRawDepth(sDepth,pixel)<raw) continue;
        float z=ViewZ(raw);
        float3 offset=WorldPosition(ViewPosition(pixel,z))-origin;
        float travel=dot(offset,direction);
        float footprint=max(.025,1.5*z*max(cTexelGrid.x/abs(cViewToNdc.x),cTexelGrid.y/abs(cViewToNdc.y)));
        float3 separation=offset-direction*travel;
        if (travel>.04 && travel<reach && dot(offset,normal)>0 && dot(separation,separation)<=footprint*footprint) {
            hitPixel=pixel; hitDistance=travel; return true;
        }
    }
    return false;
}
