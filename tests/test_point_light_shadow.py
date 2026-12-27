#!/usr/bin/env python3
# northlight-test: requires=cxx
"""Offline point-shadow math and SM3 artifact gates; no graphics device."""
import sys; from pathlib import Path; sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # repo root
import northlight_paths as fp
import hashlib,json,math,pathlib,struct,subprocess,tempfile,unittest
HERE=pathlib.Path(__file__).resolve().parent

def dot(a,b):return sum(x*y for x,y in zip(a,b))
def stored_depth(ray,plane_normal,plane_distance,near=.1,far=30):
    """Analytic opaque plane rendered into the selected cube ray."""
    denom=dot(ray,plane_normal)
    if denom<=0:return 1
    hit=plane_distance/denom
    major=max(abs(x) for x in ray)*hit
    if major<near or major>far:return 1
    return far/(far-near)*(1-near/major)

class PointReferenceTests(unittest.TestCase):
    def test_geometry_occludes_across_faces_and_seams(self):
        cases=0
        for x in (-1,0,1):
            for y in (-1,0,1):
                for z in (-1,0,1):
                    if x==y==z==0:continue
                    ray=(x,y,z);length=math.sqrt(dot(ray,ray));normal=tuple(v/length for v in ray)
                    # Ray meets an opaque plane 4 world units from the source;
                    # receivers at 2 and 8 units establish opposite outcomes.
                    stored=stored_depth(ray,normal,4)
                    for distance,blocked in ((2,False),(8,True)):
                        major=max(abs(v) for v in ray)*distance/length
                        receiver=30/29.9*(1-.1/major)
                        self.assertEqual(receiver>stored+.000002,blocked);cases+=1
                    # No caster (alpha hole/cleared face) is always illuminated.
                    self.assertLess(receiver,1)
        self.assertEqual(cases,52)
    def test_water_coherence_and_correction_bounds(self):
        visible=lambda water,alpha,opaque:water>.1 and water<=opaque+max(.012,water*.0007) and alpha>.003
        self.assertTrue(visible(10,.5,20));self.assertFalse(visible(20,.5,10))
        self.assertFalse(visible(0,0,20));self.assertFalse(visible(10,0,20))
        # Subtraction cannot exceed the source contribution already added by LocalDirect.
        for distance in (0,1,4,7,10,20):
            attenuation=max(0,min(1,(10-distance)/6))
            for intensity in (0,.2,1,10000):
                for facing in (0,.3,1):
                    for gain in (0,.5,2):
                        contribution=intensity*attenuation*attenuation*facing*gain
                        for visibility in (0,.25,1):
                            for relevance in (0,.4,1):
                                correction=-contribution*(1-visibility)*relevance
                                self.assertTrue(math.isfinite(correction))
                                self.assertGreaterEqual(correction,-contribution);self.assertLessEqual(correction,0)
                                if distance>=10 or visibility==1:self.assertEqual(correction,0)
    def test_point_correction_energy_bound(self):
        src=fp.src('local_light_effects.hlsl').read_text()
        self.assertLess(src.index('pointCorrectionBelowThreshold(atten)'),src.index('n=autoBumpNormal('))
        self.assertIn('smoothstep(PointRelevanceStart,.01,energy)',src)
        # Compare float32 products around both the early cutoff and the
        # original fade. Every rejected sample must already have zero weight.
        def f(x):return struct.unpack('f',struct.pack('f',x))[0]
        for color in (.001,.02,1,1.15,10,10000):
            for gain in (0,.05,.81,1,4):
                for energy in (.0019,.001949999,.00195,.001950001,.00199,.002,.0020001,.01):
                    a=f(min(1,math.sqrt(energy/max(1e-10,color*gain))))
                    peak=f(f(color)*f(f(f(gain)*a)*a))
                    for facing in (0,.9,1):
                        for cut in (0,.7):
                            actual=f(f(color)*f(f(f(f(a*a)*f(facing))*f(gain))*f(1-cut)))
                            if peak<f(.002*.975):self.assertLessEqual(actual,f(.002))
                            self.assertLessEqual(actual,peak*(1+1e-6))
    def test_point_tap_order_and_edges(self):
        # Include clamped atlas endpoints, exact boundaries and cube corners.
        for x in (-1.125,-1,-.875,0,.875,1):
            for y in (-1.125,-1,-.875,0,.875,1):
                for dx,dy in ((.25,.25),(0,.25),(.25,0),(0,0)):
                    endpoints=(x,y,x+dx,y+dy)
                    horizontal=(x,x+dx,x,x+dx)
                    vertical=(y,y,y+dy,y+dy)
                    for i in range(4):
                        u,v=endpoints[0],endpoints[3 if i>=2 else 1]
                        self.assertEqual((u,v),(x+(i%2)*dx,y+(i//2)*dy))
                        a,b=abs(horizontal[i]),abs(vertical[i])
                        self.assertEqual(max(a,b)>1,abs(u)>1 or abs(v)>1)
                        self.assertEqual(min(a,b)>1,abs(u)>1 and abs(v)>1)
                        endpoints=(endpoints[2],endpoints[1],endpoints[0],endpoints[3])
    def test_backfacing_skips_pcf(self):
        # Backfacing geometry gives full visibility even when the bump normal
        # faces the light. The glint and resolved paths still need their inputs.
        src=fp.src('local_light_effects.hlsl').read_text()
        visibility=fp.src('point_shadow_filter.hlsli').read_text().split('float pointShadowVisibility(')[1]
        self.assertLess(visibility.index('if(checkFacing&&dot(normal,delta)>=0)return 1;'),
                        visibility.index('float3 direction='))
        self.assertIn('if(distance<=LocalShadow.x||distance>=LocalShadow.y)return 1;',src)
        correction=src[src.index('float4 localLightingValue('):src.index('float4 LocalLighting(')]
        self.assertLess(correction.index('distance>=LocalColor.w'),correction.index('tex2Dlod(LocalWater'))
        self.assertLess(correction.index('if(!glint&&filter!=1&&dot(n,delta-LocalShadowOffset.xyz)>=0)return 0;'),
                        correction.index('n=autoBumpNormal('))
        self.assertIn('float3 ray=delta-LocalShadowOffset.xyz;',correction)
        self.assertIn('visibility=localVisibilityInRange(ray,geometricNormal,length(ray),filter==2,glint);',correction)
        self.assertIn('if(filter==1)visibility=tex2Dlod(LocalResolved,float4(screen,0,0)).r;',src)
        self.assertIn('float occlusion=1-visibility;',src)
        self.assertIn('float3 contribution=LocalColor.rgb*(atten*atten*facing*LocalGain.x*(1-LocalGain.y*sunlit));',src)
        self.assertIn('float3 corrected=-contribution*(occlusion*relevance*LocalDepthInfo.z);',correction)
        self.assertLess(correction.index('if(submerged&&(!glint||LocalDepthInfo.y>.5))return 0;'),
                        correction.index('if(glint&&!submerged)'))
        self.assertLess(correction.index('if(glint&&!submerged)'),correction.index('corrected+='))
        glint=correction.split('if(glint&&!submerged){',1)[1].split('}',1)[0]
        self.assertIn('materialLampResponse(',glint)
        self.assertIn('corrected+=',glint)
        self.assertEqual(correction.count('corrected+='),1)
        self.assertIn('return float4(corrected,0);',correction)
        import random
        rng=random.Random(43);skipped=kept=0
        for _ in range(20000):
            n=[rng.uniform(-1,1) for _ in range(3)];ln=math.sqrt(dot(n,n)) or 1;n=[v/ln for v in n]
            delta=[rng.uniform(-9,9) for _ in range(3)];d=math.sqrt(dot(delta,delta))
            if d<=.0001:continue
            facing=max(0,min(1,dot(n,[-v/d for v in delta])))
            if dot(n,delta)>=0:
                skipped+=1;self.assertEqual(facing,0)
                for visibility in (0,.25,1):self.assertEqual(-min(1.5*facing,.35)*(1-visibility),0)
            else:kept+=1;self.assertGreater(facing,0)
        self.assertGreater(skipped,5000);self.assertGreater(kept,5000)
    def test_blocker_inverse_distances(self):
        # The shader compares axial depth. In a cube corner the corresponding
        # ray is sqrt(3) times longer than along the centre of the face.
        near=.1
        for far in (.12,1,8,26.8515,48,128,1000):
            a=far/(far-near)
            for ray_length in (1,math.sqrt(2),math.sqrt(3)):
                for stored in (0,.25,.5,.9,.99,.99999):
                    for fraction in (1e-8,.01,.5,.95,.9999999):
                        delta_depth=(a-stored)*fraction
                        if stored>=a-delta_depth-.000002:continue
                        receiver=a*near*ray_length/delta_depth
                        blocker=a*near*ray_length/(a-stored)
                        self.assertGreater(blocker*receiver,.0001)
                        reference=.08*(receiver-blocker)/(blocker*receiver)
                        cone=(a-stored-delta_depth)/ray_length*(.08/(a*near))
                        self.assertAlmostEqual(cone,reference,places=14)
    def test_blocker_search_saturation(self):
        # A late row can dilute a large early blocker. Fill every remaining
        # tap with a zero contribution to test the worst possible dilution.
        shader=fp.src('point_shadow_filter.hlsli').read_text()
        self.assertIn('y<4&&cone<=angular*33',shader)
        self.assertIn('x<4;++x',shader)
        for size in (128,256,512):
            angular=2/size
            for count in (4,8,12):
                for cone in (0, 31*angular, 32*angular, 33*angular,
                             math.nextafter(33*angular,math.inf), 64*angular):
                    for hits in range(1,count+1):
                        for late in range(17-count):
                            full=max(0,min(2*cone/(hits+late),angular*4)-angular)
                            visited=hits if cone>33*angular else hits+late
                            bounded=max(0,min(2*cone/visited,angular*4)-angular)
                            self.assertEqual(full,bounded)
        # Stopping when the current average reaches the clamp would be wrong.
        self.assertLess(2*(31*angular)/16,4*angular)
        self.assertGreater(2*(31*angular)/4,4*angular)
    def test_blocker_texel_centers(self):
        # The blocker search clamps the integer index before reconstructing
        # its direction. Compare both orders at and around all face edges.
        def f32(x):return struct.unpack('f',struct.pack('f',x))[0]
        for side in (128,256,512):
            texel=1/side
            for i in range(-1,side+2):
                for offset in (-2**-23,-2**-25,0,2**-25,2**-23):
                    ray=f32(2*i/side-1+offset)
                    old=math.floor(f32(ray+1)*(.5/texel))
                    expected=max(-1+texel,min(1-texel,(old+.5)*(2*texel)-1))
                    index=math.floor(f32(ray*(.5/texel)+.5/texel))
                    actual=max(0,min(side-1,index))*(2*texel)+(texel-1)
                    self.assertEqual(actual,expected)
                    # The PCF footprint must still cross the face boundary.
                    first=math.floor(f32(f32(ray+1)*(.5/texel)-.5))
                    self.assertEqual(first*(2*texel)+(texel-1),(first+.5)*(2*texel)-1)
    def test_cube_interior_and_seam_rays(self):
        # Compare the original major-axis selection for every tap against
        # snapping the face once and reselecting only for border taps.
        for size in (128,256,512):
            limit=1-1/size
            centers=[(2*i+1)/size-1 for i in (-1,0,1,size//2,size-2,size-1,size)]
            def remap(ray):
                major=max(range(3),key=lambda i:abs(ray[i]))
                return [math.copysign(1,v) if i==major else min(limit,max(-limit,v)) for i,v in enumerate(ray)]
            for axis in range(3):
                for sign in (-1,1):
                    for x in centers:
                        for y in centers:
                            ray=[x,y]
                            ray.insert(axis,sign*(1-2**-23))
                            expected=remap(ray)
                            ray[axis]=sign
                            self.assertEqual(remap(ray) if max(abs(x),abs(y))>1 else ray,expected)
    def test_compiled_artifacts(self):
        manifest=json.loads(fp.src('local-light-shader-build.json').read_text())
        self.assertEqual(manifest['source_sha256'],hashlib.sha256(fp.src('local_light_effects.hlsl').read_bytes()).hexdigest())
        self.assertFalse(manifest['game_launched']);self.assertFalse(manifest['device_created'])
        for entry,info in manifest['shaders'].items():
            data=fp.src(entry+'.bin').read_bytes()
            self.assertEqual(info['sha256'],hashlib.sha256(data).hexdigest())
            limit=512
            if entry=='LocalLightingGlintPcss':
                # This optional variant already requires an explicit device cap check.
                self.assertIn('caps.MaxPixelShader30InstructionSlots>=kLocalLightingGlintPcssShaderSlots',
                              fp.src('world_point_lighting.h').read_text())
                limit=768
            self.assertLessEqual(info['static_instruction_slots'],limit)
            self.assertLessEqual(info['temporary_registers'],32)
        self.assertEqual(manifest['shaders']['LocalLighting']['cube_instruction_extra_slots'],3)
        for entry in ('LocalLighting','LocalLightingSoft','LocalLightingGlint',
                      'LocalLightingPcss','LocalLightingGlintPcss','LocalShadowResolve'):
            asm=fp.src(entry+'.bin.asm').read_text()
            self.assertEqual('texkill ' in asm,entry.endswith('Pcss'),entry)

if __name__=='__main__':
    result=unittest.TextTestRunner().run(unittest.defaultTestLoader.loadTestsFromTestCase(PointReferenceTests))
    if not result.wasSuccessful():raise SystemExit(1)
    with tempfile.TemporaryDirectory(prefix='northlight-point-shadow-') as tmp:
        binary=str(pathlib.Path(tmp)/'test')
        subprocess.run(['c++','-std=c++17','-O1','-g','-fsanitize=address,undefined','-fno-omit-frame-pointer',*fp.test_include_flags(),str(HERE/'test_point_light_shadow.cpp'),'-o',binary],check=True)
        native=subprocess.check_output([binary],text=True).strip();print(native)
    report={'status':'pass','python_tests':result.testsRun,'native_sanitizers':['address','undefined'],'native_result':native,'gpu_test':False,
            'source_sha256':{name:hashlib.sha256(fp.tracked(name).read_bytes()).hexdigest() for name in ['point_light_shadow.h','point_shadow_clip.h','point_shadow_reuse.h','point_shadow_filter.hlsli','point_shadow_taps.hlsli','local_light_effects.hlsl','local_light_compiled_shaders.h','compile_local_light_shaders.py','test_point_light_shadow.cpp','test_point_light_shadow.py']}}
    (fp.output_dir()/'point-light-shadow-validation.json').write_text(json.dumps(report,indent=2)+'\n')
