// Shared by the D3D11 and Vulkan mirrors. The API-specific passes own the
// scene textures and cache traversal, including how a hit is encoded.
void reflectionRay(float2 pixel, LiquidSurface surface, out float3 origin, out float3 direction)
{
    origin = surface.world + .04 * surface.baseNormal;
    direction = reflect(-surface.toCamera, surface.baseNormal);
    if (!FlatReflectionSurface() && cReflectionOptions.z > .5)
    {
        float2 at = ReflectionLookupPixel(pixel, surface);
        float2 ray = ViewPosition(at, 1).xy;
        float3 incident = normalize(ray.x * cViewToWorld0.xyz + ray.y * cViewToWorld1.xyz + cViewToWorld2.xyz);
        direction = reflect(incident, float3(0, 0, 1));
    }
}

// Reuse the game's lighting and fog only for a matching opaque surface.
// Vulkan also distinguishes off-screen hits from occluded ones.
bool reflectionScenePixel(float3 world, out float2 pixel, out bool onScreen)
{
    float3 view = WorldToView(world);
    pixel = 0;
    onScreen = false;
    if (view.z <= 0) return false;
    pixel = ViewToPixel(view);
    onScreen = InsideViewport(pixel);
    if (!onScreen) return false;
    return !IsTrueSky(SampleRawDepth(sOpaqueDepth, pixel)) &&
           abs(SceneViewZ(pixel) - view.z) < max(.12, .002 * view.z);
}

float3 foggedReflection(float3 color, LiquidSurface surface, float travel)
{
    float fog = saturate((surface.distance + travel - cFogRange.x) / max(.01, cFogRange.y - cFogRange.x));
    return lerp(color, cFogColor.rgb, fog);
}

// Above water, discard samples behind the liquid. An underwater ray can see them.
bool visibleReflection(float3 origin,float3 direction,float3 normal,float reach,out float2 hitPixel,out float hitDistance,bool aboveWater) {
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
        if (IsTrueSky(raw) || BeyondFarClip(raw) || (aboveWater && SampleRawDepth(sDepth,pixel)<raw)) continue;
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
