namespace detail {
// Only normal-to-normal IEEE neighbors avoid the CRT's exceptional cases.
template<bool Upper> inline float outwardNormal(float value){
    if constexpr(sizeof(float)==4&&std::numeric_limits<float>::is_iec559&&std::numeric_limits<float>::radix==2&&std::numeric_limits<float>::digits==24&&std::numeric_limits<float>::max_exponent==128){
        std::uint32_t bits;std::memcpy(&bits,&value,4);const auto magnitude=bits&0x7fffffffu;
        if(magnitude>0x00800000u&&magnitude<0x7f7fffffu){
            if(bool(bits>>31)==Upper)--bits;else ++bits;
            std::memcpy(&value,&bits,4);return value;
        }
    }
    return std::nextafter(value,Upper?std::numeric_limits<float>::infinity():-std::numeric_limits<float>::infinity());
}
}
// Exact template specialization for the client's explicit four-weight palette
// blend. This is a bound on the ORIGINAL geometry; no shadow mesh is simplified.
// All other programs retain the general interval evaluator.
struct SkinEnvelope {
    struct Bone {
        float low[3]={},high[3]={};bool used=false;
#ifdef NORTHLIGHT_REPLAY_WEIGHT_SUPPORT
        bool validationOnly=false;
#endif
    };
#ifdef NORTHLIGHT_REPLAY_WEIGHT_SUPPORT
    bool cameraSupport=false;
#endif
    Bone bones[75];unsigned usedBones=0,paletteEnd=0;unsigned char order[75]={}; /* used bones in first-use order */double sumLow=INFINITY,sumHigh=-INFINITY,maxPosition[4]={0,0,0,1};
    static bool supports(const NorthlightActorDeformation::Program& p){
        if((p.major!=2&&p.major!=3)||p.positionRegister>1||p.textureCoordinates||p.operations.size()!=18||p.inputs.size()!=3)return false;
        bool inputs[3]={};for(const auto& i:p.inputs){if(i.reg>=3||i.usage!=i.reg||i.index)return false;inputs[i.reg]=true;}if(!inputs[0]||!inputs[1]||!inputs[2])return false;
        bool def=false;for(const auto& d:p.definitions)if(d.reg==0){if(d.value[0]!=3||d.value[1]!=1)return false;def=true;}if(!def)return false;
        // Stock body shaders use r0 or r1 for position. The independent w=1
        // write can precede or follow the XYZ skinning without changing it.
        const unsigned position=p.positionRegister,temporary=1-position;
        const NorthlightActorDeformation::Operation* ops[17];size_t count=0;bool w=false;
        for(const auto& o:p.operations){
            if(o.code==1&&o.destination==(0x80080000u|position)&&o.source[0].token==0xa0550000&&!o.source[0].address&&
               !o.source[1].token&&!o.source[1].address&&!o.source[2].token&&!o.source[2].address){if(w)return false;w=true;}
            else{if(count==17)return false;ops[count++]=&o;}}
        if(!w||count!=17)return false;
        size_t at=0;
        const auto match=[&](unsigned code,std::uint32_t dst,std::uint32_t a,std::uint32_t b=0,std::uint32_t c=0,std::uint32_t aa=0,std::uint32_t ba=0){
            if(at>=count)return false;const auto& o=*ops[at++];
            return o.code==code&&o.destination==dst&&o.source[0].token==a&&o.source[0].address==aa&&o.source[1].token==b&&o.source[1].address==ba&&o.source[2].token==c&&o.source[2].address==0;
        };
        const bool commuted=ops[0]->source[0].token==0x90e40002;
        if(!match(5,0x800f0000u|temporary,commuted?0x90e40002:0xa0000000,commuted?0xa0000000:0x90e40002)||!match(46,0xb00f0000,0x80e40000u|temporary))return false;
        for(unsigned row=0;row<3;++row){const unsigned r=row?2:temporary;const std::uint32_t dst=0x800f0000|r,src=0x80e40000|r,matrix=0xa0e4201f+row;
            if(!match(5,dst,0x90550001,matrix,0,0,0xb0550000)||
               !match(4,dst,matrix,0x90000001,src,0xb0000000)||
               !match(4,dst,matrix,0x90aa0001,src,0xb0aa0000)||
               !match(4,dst,matrix,0x90ff0001,src,0xb0ff0000)||
               !match(9,0x80000000u|position|(1u<<(16+row)),src,0x90e40000))return false;
        }
        return at==count;
    }
    template<bool TypedSource=false,bool NormalizedWeights=false> bool add(const NorthlightActorDeformation::Four inputs[3]){
        static_assert(!NormalizedWeights||TypedSource);
        const auto& position=inputs[0];const auto& weights=inputs[1];const auto& indices=inputs[2];
        // The typed decoder already checks finite values, supplies FLOAT3 w=1
        // and generates exact byte indices (and optional normalized weights).
        if(!TypedSource&&position[3]!=1)return false;for(float f:position)if((!TypedSource&&!std::isfinite(f))||(f!=0&&std::fabs(f)<std::numeric_limits<float>::min()))return false;
        double sumLo=0,sumHi=0;
        for(unsigned slot=0;slot<4;++slot){if((!NormalizedWeights&&((!TypedSource&&!std::isfinite(weights[slot]))||weights[slot]<0||(weights[slot]!=0&&weights[slot]<std::numeric_limits<float>::min())))||(!TypedSource&&!std::isfinite(indices[slot]))||(!TypedSource&&indices[slot]<0)||indices[slot]>74||(!TypedSource&&std::floor(indices[slot])!=indices[slot]))return false;
            if(sumHi+weights[slot]>0){
                if constexpr(sizeof(double)==8&&std::numeric_limits<double>::is_iec559&&std::numeric_limits<double>::radix==2&&
                             std::numeric_limits<double>::digits==53&&std::numeric_limits<double>::max_exponent==1024){
                    // Four nonnegative normal float weights keep both double
                    // sums positive and normal, far from either double limit.
                    // Their exact outward neighbors need no general nextafter.
                    double low=sumLo+double(weights[slot]),high=sumHi+double(weights[slot]);std::uint64_t lo,hi;
                    std::memcpy(&lo,&low,8);std::memcpy(&hi,&high,8);--lo;++hi;
                    std::memcpy(&sumLo,&lo,8);std::memcpy(&sumHi,&hi,8);
                }else{sumLo=std::nextafter(sumLo+double(weights[slot]),-INFINITY);sumHi=std::nextafter(sumHi+double(weights[slot]),INFINITY);}}}
        if(!std::isfinite(sumHi)||sumHi>16)return false; // Pathological inputs stay on the general evaluator.
        sumLow=std::min(sumLow,std::max(0.,sumLo));sumHigh=std::max(sumHigh,sumHi);
        for(unsigned axis=0;axis<3;++axis)maxPosition[axis]=std::max(maxPosition[axis],std::fabs(double(position[axis])));
        for(unsigned slot=0;slot<4;++slot){const auto index=unsigned(indices[slot]);auto& b=bones[index];
            bool first=!b.used;
            if(first){order[usedBones++]=static_cast<unsigned char>(index);paletteEnd=std::max(paletteEnd,index+1);b.used=true;}
#ifdef NORTHLIGHT_REPLAY_WEIGHT_SUPPORT
            // A zero coefficient still reads the palette. Keep its membership,
            // literal checks and arithmetic error bound, but it cannot enlarge
            // the positive-weight convex hull of this vertex.
            if(cameraSupport&&weights[slot]==0){
                if(first)b.validationOnly=true;
                continue;
            }
            if(b.validationOnly){first=true;b.validationOnly=false;}
#endif
            for(unsigned axis=0;axis<3;++axis){if(first)b.low[axis]=b.high[axis]=position[axis];else{b.low[axis]=std::min(b.low[axis],position[axis]);b.high[axis]=std::max(b.high[axis],position[axis]);}}
        }return true;
    }
    // supports() proves this kernel reads POSITION0, BLENDWEIGHT0 and
    // BLENDINDICES0 in v0..v2. Resolve each input once for the entire mesh.
    bool addMesh(const NorthlightActorDeformation::Program& program,const NorthlightDrawSnapshot::Mesh& mesh,
                 const D3DVERTEXELEMENT9* elements,size_t count){
        if(!elements||!count||count>MAXD3DDECLLENGTH+1||!mesh.vertexCount)return false;
        const D3DVERTEXELEMENT9* inputs[3]{};
        for(const auto& input:program.inputs){
            if(input.reg>=3)return false;
            inputs[input.reg]=NorthlightActorDeformation::sampledInput(input,mesh,elements,count,mesh.vertexCount-1);
        }
        if(!inputs[0]||!inputs[1]||!inputs[2])return false;
#if defined(_WIN32) && defined(__i386__)
        // The last-vertex check above covers every read, including split streams.
        // Specialize the common material layout just as the replay builder does.
        if(inputs[0]->Type==D3DDECLTYPE_FLOAT3&&inputs[2]->Type==D3DDECLTYPE_UBYTE4&&
           (inputs[1]->Type==D3DDECLTYPE_FLOAT4||inputs[1]->Type==D3DDECLTYPE_UBYTE4N)){
            const std::uint8_t* first[3];size_t stride[3];
            for(unsigned i=0;i<3;++i){
                const auto& stream=mesh.streams[inputs[i]->Stream];
                first[i]=stream.bytes.data()+inputs[i]->Offset;stride[i]=stream.stride;
            }
            const auto scan=[&](auto normalized){
                constexpr bool bytes=decltype(normalized)::value;
                for(unsigned vertex=0;vertex<mesh.vertexCount;++vertex){
                    NorthlightActorDeformation::Four values[3];
                    std::memcpy(values[0].data(),first[0]+vertex*stride[0],12);values[0][3]=1;
                    const auto* weights=first[1]+vertex*stride[1];
                    if constexpr(bytes)for(unsigned j=0;j<4;++j)values[1][j]=weights[j]*(1.f/255.f);
                    else std::memcpy(values[1].data(),weights,16);
                    const auto* indices=first[2]+vertex*stride[2];
                    for(unsigned j=0;j<4;++j)values[2][j]=float(indices[j]);
                    for(unsigned i=0;i<(bytes?1u:2u);++i)for(float f:values[i])if(!std::isfinite(f))return false;
                    if(!add<true,bytes>(values))return false;
                }
                return true;
            };
            return inputs[1]->Type==D3DDECLTYPE_UBYTE4N?scan(std::true_type{}):scan(std::false_type{});
        }
#endif
        for(unsigned vertex=0;vertex<mesh.vertexCount;++vertex){
            NorthlightActorDeformation::Four values[3];
            for(unsigned r=0;r<3;++r){
                const auto& e=*inputs[r];const auto& stream=mesh.streams[e.Stream];
                if(!NorthlightActorDeformation::decodeElement(stream.bytes.data()+size_t(vertex)*stream.stride+e.Offset,e.Type,values[r]))return false;
            }
            if(!add(values))return false;
        }
        return true;
    }
    // View-space intermediates, before either consumer rounds a box to float.
    // A zero span means no result. Never transform a rounded material AABB
    // back to world space as a substitute for the replay calculation.
    struct ReplayView {
        detail::Vector axes{};
        unsigned paletteEnd=0,paletteFirst=0,paletteSpan=0;
        void reset(){paletteEnd=paletteFirst=paletteSpan=0;}
        bool ready()const{return paletteEnd||paletteSpan;}
        bool project(const float* inverse,Bounds& output)const{
            output={};
            return ready()&&paletteEnd<=75&&paletteSpan<=75&&(!paletteSpan||(!paletteEnd&&paletteFirst<paletteSpan))&&
                axes[3].value==1&&axes[3].error==0&&validBasis(inverse)&&projectView(axes,inverse,output);
        }
    };
    bool evaluate(const float* constants,const float* inverse,Bounds& output,bool(*shouldStop)(void*)=nullptr,void* stopContext=nullptr,bool aligned=false,ReplayView* replay=nullptr)const{
#if defined(NORTHLIGHT_PROFILE_BUILD) && !defined(_WIN64)
        if(replay){
            replay->reset();
            constexpr float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
            if(aligned&&FastReady&&inverse&&!std::memcmp(identity,inverse,sizeof identity))
                return evaluateImpl<true,true>(constants,inverse,output,shouldStop,stopContext,replay);
        }
#else
        (void)replay;
#endif
        return aligned?evaluateImpl<true>(constants,inverse,output,shouldStop,stopContext):evaluateImpl<false>(constants,inverse,output,shouldStop,stopContext);
    }
#ifdef _WIN32
    // A point caster can reuse the aligned evaluator's rounding proof, but
    // zero-weight-only rows contribute to validation and error, not extrema.
    bool pointWorld(const float* constants,const float* inverse,Bounds& output)const{
        return evaluateImpl<true,false,false,true>(constants,inverse,output,nullptr,nullptr);
    }
#endif
#if defined(_WIN32) && defined(__i386__) && defined(NORTHLIGHT_X86_VARIANTS)
    // Material-only aligned evaluation. XYZ are separate double lanes. Keep
    // both summation orders, including +0 and the first endpoint on ties.
    bool evaluatePacked(const float* constants,const float* inverse,Bounds& output)const{
        if(inverse&&NorthlightSimd::use(NorthlightSimd::Level::Avx)){
            bool identity=false;
            for(unsigned axis=0;axis<3;++axis)identity|=inverse[axis]==float(axis==0)&&inverse[4+axis]==float(axis==1)&&inverse[8+axis]==float(axis==2);
            if(!identity)return evaluateImpl<true,false,true>(constants,inverse,output,nullptr,nullptr);
        }
        return evaluate(constants,inverse,output,nullptr,nullptr,true);
    }
private:
    struct PackedBounds {double low[4],high[4],scale[4];};
    NORTHLIGHT_SIMD_KERNEL("avx,no-fma")
    void packedExtrema(const float* constants,const float* inverse,PackedBounds& result)const{
        auto lo=_mm256_set1_pd(INFINITY),hi=_mm256_set1_pd(-INFINITY),scale=_mm256_setzero_pd();
        const auto sign=_mm256_set1_pd(-0.);
        const auto epsilon=_mm256_set1_pd(16*std::numeric_limits<double>::epsilon());
        const __m256d axis[]={_mm256_cvtps_pd(_mm_loadu_ps(inverse)),_mm256_cvtps_pd(_mm_loadu_ps(inverse+4)),_mm256_cvtps_pd(_mm_loadu_ps(inverse+8))};
        for(unsigned n=0;n<usedBones;++n){
            const auto& bone=bones[order[n]];
            const auto* rows=constants+4*(31+3*order[n]);
            __m256d coefficient[4],rounding=_mm256_setzero_pd();
            for(unsigned k=0;k<4;++k){
                auto sum=_mm256_setzero_pd(),products=_mm256_setzero_pd();
                for(unsigned j=0;j<3;++j){
                    const auto term=_mm256_mul_pd(axis[j],_mm256_set1_pd(rows[4*j+k]));
                    sum=_mm256_add_pd(sum,term);
                    products=_mm256_add_pd(products,_mm256_andnot_pd(sign,term));
                }
                coefficient[k]=sum;
                rounding=_mm256_add_pd(rounding,_mm256_mul_pd(_mm256_mul_pd(products,_mm256_set1_pd(maxPosition[k])),epsilon));
            }
            auto a=coefficient[3],b=a;
            for(unsigned k=0;k<3;++k){
                const auto x=_mm256_mul_pd(coefficient[k],_mm256_set1_pd(bone.low[k]));
                const auto y=_mm256_mul_pd(coefficient[k],_mm256_set1_pd(bone.high[k]));
                a=_mm256_add_pd(a,_mm256_min_pd(y,x));
                b=_mm256_add_pd(b,_mm256_max_pd(y,x));
            }
            lo=_mm256_min_pd(_mm256_sub_pd(a,rounding),lo);
            hi=_mm256_max_pd(_mm256_add_pd(b,rounding),hi);
            const auto extent=_mm256_max_pd(_mm256_andnot_pd(sign,b),_mm256_andnot_pd(sign,a));
            scale=_mm256_max_pd(_mm256_add_pd(extent,rounding),scale);
        }
        _mm256_storeu_pd(result.low,lo);
        _mm256_storeu_pd(result.high,hi);
        _mm256_storeu_pd(result.scale,scale);
    }
#endif
private:
    static bool validBasis(const float* inverse){
        if(!inverse)return false;
        for(unsigned i=0;i<16;++i)if(!std::isfinite(inverse[i])||(inverse[i]!=0&&std::fabs(inverse[i])<std::numeric_limits<float>::min()))return false;
        return inverse[3]==0&&inverse[7]==0&&inverse[11]==0&&inverse[15]==1;
    }
    detail::Value interval(double low,double high,double error)const{
        const double values[]={low*sumLow,low*sumHigh,high*sumLow,high*sumHigh};
        const double lo=*std::min_element(values,values+4)-error,hi=*std::max_element(values,values+4)+error;
        const float mid=float((lo+hi)*.5);
        return {mid,std::max(double(mid)-lo,hi-double(mid))};
    }
    template<bool Aligned,bool Export=false,bool Packed=false,bool Point=false> bool evaluateImpl(const float* constants,const float* inverse,Bounds& output,bool(*shouldStop)(void*),void* stopContext,ReplayView* replay=nullptr)const{
        static_assert(!Point||(Aligned&&!Export&&!Packed));
        output={};if(!constants||!validBasis(inverse))return false;
#ifdef NORTHLIGHT_REPLAY_WEIGHT_SUPPORT
        // The aligned material path must keep every lane, including zero weights.
        if(cameraSupport&&((Aligned&&!Point)||!(sumHigh>0)))return false;
#endif
        if(!std::isfinite(sumLow)||!std::isfinite(sumHigh)||sumLow<0||sumHigh<sumLow||sumHigh>16)return false;
        double low[3]={INFINITY,INFINITY,INFINITY},high[3]={-INFINITY,-INFINITY,-INFINITY},magnitude[3]={};
        double largest[3][4]={};bool any=false;unsigned checkedBones=0;
        if(FastReady){
            /* Same values in fewer branches: visit only used bones, validate the
               12 row floats with bit tests, keep |row| maxima in float (fabs and
               max are exact). Per-axis low/high use the unchanged double sums,
               and min/max over bones is order-independent: identical bits. */
            float largestF[12]={};std::uint32_t bad=0;double lo[3]={low[0],low[1],low[2]},hi[3]={high[0],high[1],high[2]};
#if defined(__SSE2__)
            __m128 largestV[3]={_mm_setzero_ps(),_mm_setzero_ps(),_mm_setzero_ps()};
            const auto sign=_mm_set1_epi32(0x7fffffff),finite=_mm_set1_epi32(0x7f7fffff),normal=_mm_set1_epi32(0x00800000),zero=_mm_setzero_si128();
#endif
            for(unsigned n=0;n<usedBones;++n){const unsigned bone=order[n];const auto& b=bones[bone];
                if(n&&(n&31u)==0&&shouldStop&&shouldStop(stopContext))return false;any=true;
                const float* rows=constants+4*(31+3*bone);
#if defined(__SSE2__)
                auto invalid=_mm_setzero_si128();
                for(unsigned axis=0;axis<3;++axis){const auto u=_mm_and_si128(_mm_castps_si128(_mm_loadu_ps(rows+4*axis)),sign);
                    invalid=_mm_or_si128(invalid,_mm_or_si128(_mm_cmpgt_epi32(u,finite),_mm_and_si128(_mm_cmpgt_epi32(u,zero),_mm_cmpgt_epi32(normal,u))));
                    largestV[axis]=_mm_max_ps(largestV[axis],_mm_castsi128_ps(u));}
                bad|=unsigned(_mm_movemask_epi8(invalid));
#else
                std::uint32_t bits[12];std::memcpy(bits,rows,48);
                for(unsigned k=0;k<12;++k){const std::uint32_t u=bits[k]&0x7fffffffu;bad|=std::uint32_t(u>=0x7f800000u)|std::uint32_t(u-1u<0x007fffffu);largestF[k]=std::max(largestF[k],std::fabs(rows[k]));}
#endif
                // Aligned bounds below compose the camera basis before extrema.
                // Their view-axis box was discarded; keep only validation/maxima.
                if constexpr(!Aligned){
#ifdef NORTHLIGHT_REPLAY_WEIGHT_SUPPORT
                    if(b.validationOnly)continue;
#endif
#if defined(__SSE2__)
                    // Pair X/Y with the same sum order. SSE min/max's second
                    // operand wins ties, as std::min/max's first operand does.
                    const auto row0=_mm_loadu_ps(rows),row1=_mm_loadu_ps(rows+4);
                    const auto xy=_mm_unpacklo_ps(row0,row1),zw=_mm_unpackhi_ps(row0,row1);
                    const __m128d coefficients[]={_mm_cvtps_pd(xy),_mm_cvtps_pd(_mm_movehl_ps(xy,xy)),_mm_cvtps_pd(zw)};
                    auto a01=_mm_cvtps_pd(_mm_movehl_ps(zw,zw)),c01=a01;
                    for(unsigned j=0;j<3;++j){const auto x=_mm_mul_pd(coefficients[j],_mm_set1_pd(b.low[j])),y=_mm_mul_pd(coefficients[j],_mm_set1_pd(b.high[j]));
                        a01=_mm_add_pd(a01,_mm_min_pd(y,x));c01=_mm_add_pd(c01,_mm_max_pd(y,x));}
                    _mm_storeu_pd(lo,_mm_min_pd(a01,_mm_loadu_pd(lo)));_mm_storeu_pd(hi,_mm_max_pd(c01,_mm_loadu_pd(hi)));

                    // Pair lower and upper endpoints for Z, preserving the
                    // first-product tie rule for both endpoints.
                    const auto row2=_mm_loadu_ps(rows+8);
                    auto z=_mm_cvtps_pd(_mm_shuffle_ps(row2,row2,_MM_SHUFFLE(3,3,3,3)));
                    const __m128d zCoefficients[]={
                        _mm_cvtps_pd(_mm_shuffle_ps(row2,row2,_MM_SHUFFLE(0,0,0,0))),
                        _mm_cvtps_pd(_mm_shuffle_ps(row2,row2,_MM_SHUFFLE(1,1,1,1))),
                        _mm_cvtps_pd(_mm_shuffle_ps(row2,row2,_MM_SHUFFLE(2,2,2,2)))};
                    for(unsigned j=0;j<3;++j){
                        const auto ends=_mm_mul_pd(zCoefficients[j],_mm_set_pd(b.high[j],b.low[j]));
                        const auto reversed=_mm_shuffle_pd(ends,ends,1);
                        z=_mm_add_pd(z,_mm_unpacklo_pd(_mm_min_pd(reversed,ends),_mm_max_pd(reversed,ends)));
                    }
                    const auto old=_mm_set_pd(hi[2],lo[2]);
                    const auto ends=_mm_shuffle_pd(_mm_min_pd(z,old),_mm_max_pd(z,old),2);
                    _mm_storel_pd(lo+2,ends);_mm_storeh_pd(hi+2,ends);
#else
                    const double l0=b.low[0],l1=b.low[1],l2=b.low[2],h0=b.high[0],h1=b.high[1],h2=b.high[2];
                    for(unsigned axis=0;axis<3;++axis){const float* row=rows+4*axis;const double r0=row[0],r1=row[1],r2=row[2];
                        const double x0=r0*l0,y0=r0*h0,x1=r1*l1,y1=r1*h1,x2=r2*l2,y2=r2*h2;
                        const double a=((double(row[3])+std::min(x0,y0))+std::min(x1,y1))+std::min(x2,y2);
                        const double c=((double(row[3])+std::max(x0,y0))+std::max(x1,y1))+std::max(x2,y2);
                        lo[axis]=std::min(lo[axis],a);hi[axis]=std::max(hi[axis],c);
                    }
#endif
                }
            }
            if constexpr(!Aligned)for(unsigned axis=0;axis<3;++axis){low[axis]=lo[axis];high[axis]=hi[axis];}
            if(bad)return false;
#if defined(__SSE2__)
            for(unsigned axis=0;axis<3;++axis)_mm_storeu_ps(largestF+4*axis,largestV[axis]);
#endif
            for(unsigned axis=0;axis<3;++axis)for(unsigned j=0;j<4;++j)largest[axis][j]=largestF[4*axis+j];
        }else
        for(unsigned bone=0;bone<75;++bone){const auto& b=bones[bone];if(!b.used)continue;
            if((checkedBones++&7u)==0&&shouldStop&&shouldStop(stopContext))return false;any=true;
            for(unsigned axis=0;axis<3;++axis){const float* row=constants+4*(31+3*bone+axis);double lo=row[3],hi=row[3];
                for(unsigned j=0;j<4;++j){if(!std::isfinite(row[j])||(row[j]!=0&&std::fabs(row[j])<std::numeric_limits<float>::min()))return false;largest[axis][j]=std::max(largest[axis][j],std::fabs(double(row[j])));}
#ifdef NORTHLIGHT_REPLAY_WEIGHT_SUPPORT
                if(b.validationOnly)continue;
#endif
                if constexpr(!Aligned){for(unsigned j=0;j<3;++j){double x=double(row[j])*b.low[j],y=double(row[j])*b.high[j];lo+=std::min(x,y);hi+=std::max(x,y);}
                    low[axis]=std::min(low[axis],lo);high[axis]=std::max(high[axis],hi);}
            }
        }
        if(!any)return false;detail::Vector view={};view[3]={1,0};
        for(unsigned axis=0;axis<3;++axis){
            // w_s >= 0 proves convex-hull enclosure after division by S=sum(w).
            // S is retained as an interval, not assumed to equal one. S=0 is safe.
            double positionScale=1;for(unsigned j=0;j<4;++j){
                if(largest[axis][j]*sumHigh>double(std::numeric_limits<float>::max())/32)return false;
                magnitude[axis]+=largest[axis][j]*maxPosition[j];positionScale+=maxPosition[j];
            }magnitude[axis]*=sumHigh;
            // A term traverses <=8 float roundings (4-term MUL/MAD row blend,
            // followed by DP4). 64*epsilon exceeds gamma_16 with ample room for
            // dot reassociation, host-double summation and FTZ at each step.
            // The absolute-product sum bounds cancellation independently of pose.
            const double error=64*std::numeric_limits<float>::epsilon()*magnitude[axis]+1024*std::numeric_limits<float>::min()*positionScale;
            if(!std::isfinite(magnitude[axis])||magnitude[axis]>double(std::numeric_limits<float>::max())/32)return false;
            if constexpr(!Aligned)view[axis]=interval(low[axis],high[axis],error);
            if constexpr(Export)view[axis].error=error;
        }
        if constexpr(Aligned){
#if defined(_WIN32) && defined(__i386__) && defined(NORTHLIGHT_X86_VARIANTS)
            PackedBounds packed;
            if constexpr(Packed)packedExtrema(constants,inverse,packed);
#endif
            // Compose before taking extrema. Transforming a view-axis AABB loses
            // axis correlation and changes the displacement fade as the camera turns.
            for(unsigned axis=0;axis<3;++axis){double lo=INFINITY,hi=-INFINITY,scale=0,error=0;
                const bool identityAxis=inverse[axis]==float(axis==0)&&inverse[4+axis]==float(axis==1)&&inverse[8+axis]==float(axis==2);
                for(unsigned j=0;j<3;++j)error+=std::fabs(double(inverse[4*j+axis]))*(64*std::numeric_limits<float>::epsilon()*magnitude[j]+1024*std::numeric_limits<float>::min()*(1+maxPosition[0]+maxPosition[1]+maxPosition[2]+maxPosition[3]));
#if defined(_WIN32) && defined(__i386__) && defined(NORTHLIGHT_X86_VARIANTS)
                if constexpr(Packed){lo=packed.low[axis];hi=packed.high[axis];scale=packed.scale[axis];}
                else
#endif
                for(unsigned n=0;n<usedBones;++n){if(n&&(n&7u)==0&&shouldStop&&shouldStop(stopContext))return false;
                    const auto& bone=bones[order[n]];const float* rows=constants+4*(31+3*order[n]);double coefficient[4]={},rounding=0;
#ifdef _WIN32
                    if constexpr(Point)if(bone.validationOnly)continue;
#endif
                    // View-depth requests use the identity basis. Read its one
                    // contributing row instead of composing all three rows.
                    if(identityAxis){for(unsigned k=0;k<4;++k){coefficient[k]=rows[4*axis+k];rounding+=std::fabs(coefficient[k])*maxPosition[k]*16*std::numeric_limits<double>::epsilon();}}
                    else {
#if defined(__SSE2__)
                    // Pair coefficients, retaining the scalar J/K sum order and
                    // error enclosure. Eight-byte loads also cover bone 74 at
                    // the end of the palette without reading past c255.
                    const __m128d basis[]={_mm_set1_pd(inverse[axis]),_mm_set1_pd(inverse[4+axis]),_mm_set1_pd(inverse[8+axis])};
                    const auto sign=_mm_set1_pd(-0.0);
                    for(unsigned k=0;k<4;k+=2){auto sum=_mm_setzero_pd(),products=_mm_setzero_pd();
                        for(unsigned j=0;j<3;++j){const auto pair=_mm_castsi128_ps(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(rows+4*j+k)));
                            const auto term=_mm_mul_pd(basis[j],_mm_cvtps_pd(pair));sum=_mm_add_pd(sum,term);products=_mm_add_pd(products,_mm_andnot_pd(sign,term));}
                        _mm_storeu_pd(coefficient+k,sum);double absolute[2];_mm_storeu_pd(absolute,products);
                        for(unsigned lane=0;lane<2;++lane)rounding+=absolute[lane]*maxPosition[k+lane]*16*std::numeric_limits<double>::epsilon();}
#else
                    for(unsigned k=0;k<4;++k){double products=0;for(unsigned j=0;j<3;++j){const double term=double(inverse[4*j+axis])*rows[4*j+k];coefficient[k]+=term;products+=std::fabs(term);}rounding+=products*maxPosition[k]*16*std::numeric_limits<double>::epsilon();}
#endif
                    }
                    double a,b;
#if defined(__SSE2__)
                    // Pair low/high with the same K sum order and first-operand
                    // tie rule as the scalar interval (including signed zero).
                    auto interval=_mm_set1_pd(coefficient[3]);
                    for(unsigned k=0;k<3;++k){const auto ends=_mm_mul_pd(_mm_set1_pd(coefficient[k]),_mm_set_pd(bone.high[k],bone.low[k]));
                        const auto reversed=_mm_shuffle_pd(ends,ends,1);
                        interval=_mm_add_pd(interval,_mm_unpacklo_pd(_mm_min_pd(reversed,ends),_mm_max_pd(reversed,ends)));}
                    double limits[2];_mm_storeu_pd(limits,interval);a=limits[0];b=limits[1];
#else
                    a=b=coefficient[3];for(unsigned k=0;k<3;++k){const double x=coefficient[k]*bone.low[k],y=coefficient[k]*bone.high[k];a+=std::min(x,y);b+=std::max(x,y);}
#endif
                    if constexpr(Export){low[axis]=std::min(low[axis],a);high[axis]=std::max(high[axis],b);}
                    lo=std::min(lo,a-rounding);hi=std::max(hi,b+rounding);scale=std::max(scale,std::max(std::fabs(a),std::fabs(b))+rounding);
                }
                if constexpr(Export)replay->axes[axis]=interval(low[axis],high[axis],view[axis].error);
                const double values[]={lo*sumLow,lo*sumHigh,hi*sumLow,hi*sumHigh};lo=*std::min_element(values,values+4)+inverse[12+axis];hi=*std::max_element(values,values+4)+inverse[12+axis];
                error+=detail::roundError(scale*sumHigh+std::fabs(double(inverse[12+axis])))*8+.001;
                if(!std::isfinite(lo)||!std::isfinite(hi)||!std::isfinite(error)||std::max(std::fabs(lo),std::fabs(hi))+error>1000000)return false;
                output.low[axis]=detail::outwardNormal<false>(float(lo-error));output.high[axis]=detail::outwardNormal<true>(float(hi+error));
            }
            if constexpr(Export){replay->axes[3]={1,0};replay->paletteEnd=paletteEnd;}
            output.valid=true;return true;
        }
        return projectView(view,inverse,output);
    }
    static bool projectView(const detail::Vector& view,const float* inverse,Bounds& output){
#if defined(__SSE2__)
        detail::IntervalPair worldXY{_mm_cvtps_pd(_mm_loadu_ps(inverse+12)),_mm_setzero_pd()};
        auto scaleXY=detail::pairAbs(worldXY.value);
        for(unsigned j=0;j<3;++j){
            const auto term=detail::pairMul(_mm_cvtps_pd(_mm_loadu_ps(inverse+4*j)),view[j]);
            scaleXY=_mm_add_pd(scaleXY,_mm_add_pd(detail::pairAbs(term.value),term.error));
            worldXY=detail::pairAdd(worldXY,term);
        }
        worldXY.error=_mm_add_pd(worldXY.error,_mm_add_pd(_mm_mul_pd(detail::pairRoundError(scaleXY),_mm_set1_pd(8)),_mm_set1_pd(.001)));
        double values[2],errors[2];_mm_storeu_pd(values,worldXY.value);_mm_storeu_pd(errors,worldXY.error);
        for(unsigned axis=0;axis<2;++axis){
            if(!std::isfinite(values[axis])||!std::isfinite(errors[axis])||std::fabs(values[axis])+errors[axis]>1000000)return false;
            output.low[axis]=detail::outwardNormal<false>(float(values[axis]-errors[axis]));
            output.high[axis]=detail::outwardNormal<true>(float(values[axis]+errors[axis]));
        }
        constexpr unsigned scalarAxis=2;
#else
        constexpr unsigned scalarAxis=0;
#endif
        for(unsigned axis=scalarAxis;axis<3;++axis){detail::Value world={inverse[12+axis],0};double scale=std::fabs(world.value);
            for(unsigned j=0;j<3;++j){auto term=detail::mul(view[j],{inverse[4*j+axis],0});scale+=std::fabs(term.value)+term.error;world=detail::add(world,term);}
            world.error+=detail::roundError(scale)*8+.001;
            if(!std::isfinite(world.value)||!std::isfinite(world.error)||std::fabs(world.value)+world.error>1000000)return false;
            output.low[axis]=detail::outwardNormal<false>(float(double(world.value)-world.error));
            output.high[axis]=detail::outwardNormal<true>(float(double(world.value)+world.error));
        }output.valid=true;return true;
    }
};
