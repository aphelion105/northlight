// Nearest alpha coverage in the shared packed caster arena. Directional
// depth and point-light cubes use the same UV addressing and bit order.
#ifdef NORTHLIGHT_GLSL
#define NL_CASTER_FLOAT uintBitsToFloat
#define NL_CASTER_FRAC fract
#else
#define NL_CASTER_FLOAT asfloat
#define NL_CASTER_FRAC frac
#endif
float casterAddress(float uv,uint mode){
    if(mode==3u)return clamp(uv,0.0,1.0);
    if(mode==2u)return 1.0-abs(NL_CASTER_FRAC(uv*0.5)*2.0-1.0);
    return NL_CASTER_FRAC(uv);
}

bool casterCovered(uint material,float u,float v){
    uint atlas=NL_CASTER_WORD(4u);
    if(atlas==0u)return true;
    uint base=NL_CASTER_WORD(3u)+material*11u;
    float cutoff=NL_CASTER_FLOAT(NL_CASTER_WORD(base+3u));
    if(cutoff<=0.0)return true;
    uint width=NL_CASTER_WORD(base+5u),height=NL_CASTER_WORD(base+6u);
    uint mode=NL_CASTER_WORD(base+7u);
    uint x=min(uint(casterAddress(u,mode&15u)*float(width)),width-1u);
    uint y=min(uint(casterAddress(v,mode>>4u)*float(height)),height-1u);
    uint texel=y*width+x;
    uint start=atlas+NL_CASTER_WORD(base+4u);
    uint version=NL_CASTER_WORD(7u);
    if(version==3u||version==4u)
        return (NL_CASTER_WORD(start+texel/32u)&(1u<<(texel%32u)))!=0u;
    return float(NL_CASTER_WORD(start+texel)>>24u)/255.0>=cutoff;
}
#undef NL_CASTER_FLOAT
#undef NL_CASTER_FRAC
#undef NL_CASTER_WORD
