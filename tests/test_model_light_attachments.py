#!/usr/bin/env python3
# northlight-test: requires=zig,windows-exe,client
"""Actual client lamp skin/bone anchors plus executable live-pose regression."""
import collections
import math
import os
from pathlib import Path
import struct
import subprocess
import sys
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
fp.use_source_modules()
import light_attachments as attachments
from world_scene_builder import Assets
from world_lights_builder import extract_m2,static_bone_offset
from outdoor_light_profiles import fallback, load

out=fp.output_dir()/'model-light-attachments';out.mkdir(parents=True,exist_ok=True)
witness=(0.,0.,0.,1.,0.,0.,0.,1.,0.)
records=[]
for source,x in ((42,10.),(43,100.)):
    records.append((source,1,0,*witness,1.,2.,3.,0.,0.,0.,1.,0.,0.,0.,1.,0.,0.,0.,1.,x,20.,30.))
path=out/'fixture.fga';attachments.write(path,records)
assert len(path.read_bytes())==16+2*128
exe=out/'attachments.exe'
command=[fp.zig(),'c++','-target','x86-windows-gnu','-O2','-std=c++17',*fp.test_include_flags(),
         fp.TESTS/'test_model_light_attachments.cpp','-o',exe]
subprocess.run(list(map(str,command)),env=fp.zig_env(),check=True,timeout=120)
subprocess.run([str(exe),str(path)],check=True,timeout=30)
rotation=(0.,-2.,0.,2.,0.,0.,0.,0.,2.,10.,20.,30.)
placement=(b'x'*32,17,1,*([0.]*6),*rotation)
native=attachments.placed_native([(0,(1.,2.,3.),(.5,-.25,.75))],placement,[(0,(0,)*8+(44,))])
assert native[0][12:18]==(.5,1.,1.5,6.,22.,36.)
canonical_path=out/'canonical-native.fga'
attachments.write(canonical_path,native)
assert struct.unpack_from('<I',canonical_path.read_bytes(),4)==(3,)
legacy_path=out/'legacy-native.fga'
row=native[0][:12]+(-.5,-1.,1.5,14.,18.,36.)+native[0][18:]
legacy_path.write_bytes(struct.pack('<4sIII',b'FGA1',2,attachments.RECORD.size,1)+attachments.RECORD.pack(*row))
subprocess.run([str(exe),str(legacy_path),str(canonical_path),'native-migration'],check=True,timeout=30)
catalog=load()
for view,options in (('stock',{'archives':'stock'}),('active',{}),('without-zy',{'without':'zy'})):
    assets=Assets(**options)
    try:
        for name,expected_bone,expected_reference in (('zangar',1,0),('darnassus',0,1)):
            model=('world\\expansion01\\doodads\\zangar\\lamp\\zangarlamppost01.m2' if name=='zangar' else
                   'world\\generic\\nightelf\\passive doodads\\lamps\\darnassusstreetlamp01.m2')
            blob=assets.read(model)
            lights=fallback(catalog,model,blob,extract_m2(blob,collections.Counter()))
            templates=attachments.templates(assets,model,blob,lights)
            assert lights,(view,model)
            if view=='stock':
                assert templates and all(t[1:3]==(expected_bone,expected_reference) for t in templates),(model,templates)
            elif not templates:
                # A custom native light on an explicitly static bone needs no
                # moving attachment. Never impose the stock palette on an HD mesh.
                native=extract_m2(blob,collections.Counter())
                assert lights==native and native,(view,model)
                offset=struct.unpack_from('<I',blob,268)[0]
                for light in native:static_bone_offset(blob,struct.unpack_from('<h',blob,offset+156*light[4]+2)[0])
                print('PASS static native source preserved',view,model)
                continue
            placement=(b'x'*32,17,1,*([0.]*6),1.,0.,0.,0.,1.,0.,0.,0.,1.,10.,20.,30.)
            placed=attachments.placed(templates,placement,[(lights[0][4],(0,)*8+(42,))])
            assert placed and placed[0][0]==42 and placed[0][-12:]==placement[9:]
            assert all(all(math.isfinite(x) for x in t[3]+t[4]+t[5]) for t in templates)
            print('PASS actual model attachment',view,model,'sections',len(templates))
            if view=='stock' and name=='zangar':
                from m2_emitter_patch import append_lights
                patched=bytearray(append_lights(blob,[dict(position=lights[0][0],rgb=(0,.8,1),intensity=1,start=1,end=10)]))
                offset=struct.unpack_from('<I',patched,268)[0];struct.pack_into('<h',patched,offset+2,1)
                dynamic=attachments.native_sources(patched)
                assert len(dynamic)==1 and dynamic[0][4:]==(0,2,2)
                assert all(t[1:3]==(1,0) for t in attachments.templates(assets,model,patched,dynamic))
                skin_path=model[:-3]+'00.skin';bad=bytearray(assets.read(skin_path))
                count,lookup=struct.unpack_from('<II',bad,4)
                for i in range(count):struct.pack_into('<H',bad,lookup+2*i,65535)
                read=assets.read
                with patch.object(assets,'read',side_effect=lambda path:bytes(bad) if path==skin_path else read(path)):
                    assert attachments.templates(assets,model,patched,dynamic)==[]
                struct.pack_into('<h',patched,offset+56,2) # Unsupported changing colour must not freeze into a static source.
                assert attachments.native_sources(patched)==[]
        model='world\\generic\\nightelf\\passive doodads\\lamps\\kalidarstreetlamp02.m2'
        blob=assets.read(model);lights=fallback(catalog,model,blob,extract_m2(blob,collections.Counter()))
        assert not attachments.templates(assets,model,blob,lights) # Camera-facing glow on a stationary lamp.
    finally:
        assets.close()
# Reject malformed files through the production reader, without accepting a prefix.
for label,data in [('truncated',path.read_bytes()[:-1]),('magic',b'BAD!'+path.read_bytes()[4:]),
                   ('version',path.read_bytes()[:4]+struct.pack('<I',4)+path.read_bytes()[8:])]:
    bad=out/(label+'.fga');bad.write_bytes(data)
    result=subprocess.run([str(exe),str(bad),'invalid'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,
                          env={**os.environ,'LLVM_DISABLE_CRASH_REPORT':'1'},timeout=30)
    assert result.returncode==0,label
