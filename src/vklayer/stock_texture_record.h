#ifndef NORTHLIGHT_STOCK_TEXTURE_RECORD_H
#define NORTHLIGHT_STOCK_TEXTURE_RECORD_H

// Stock SampleTex and SampleTexLod pack stages 0..3 into the lower halves
// and 4..7 into the upper halves. Zero always falls back to set 0.
#ifdef __cplusplus
inline constexpr unsigned nlStockTextureIndex(unsigned pair,unsigned flags,unsigned stage)
#else
uint nlStockTextureIndex(uint pair,uint flags,uint stage)
#endif
{
    if (stage>=8u || (flags&5u)==0u) return 0u;
    return stage<4u ? pair&65535u : pair>>16u;
}
#endif
