#!/usr/bin/env python3
# northlight-test: requires=zig,windows-exe
"""Exercise D3D11 texture identity across views, predicated reads and resource writes."""
from pathlib import Path
import subprocess
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
fp.use_source_modules()
from build_d3d11_menu_weather import sample_filter, sample_key
from build_sky_material_catalog import fnv
out=fp.output_dir();out.mkdir(parents=True,exist_ok=True)
# Compile the real lookup with CPU stand-ins for D3D11, without the shader package.
sky=fp.src('d3d11_sky_emission.h').read_text(encoding='utf-8')
identity=sky[sky.index('    struct Identity '):sky.index('    NorthlightEmission::Catalog catalog;')]
lookup=sky[sky.index('    Identity identify('):sky.index('    static unsigned auroraBatch(')]
(out/'sky_identity_fixture.inl').write_text(identity+lookup,encoding='utf-8',newline='\n')
# Keep the actual asynchronous liquid and synchronous planet readback paths.
liquid=fp.src('d3d11_liquid_surface.h').read_text(encoding='utf-8')
liquid=liquid[liquid.index('struct LiquidTextures {'):liquid.index('struct LavaPatterns {')]
planets=fp.src('d3d11_planets.h').read_text(encoding='utf-8')
bodies=planets[planets.index('struct Planets {'):planets.index('    ComPtr<ID3D11PixelShader> shader;')]
lookup=planets[planets.index('    int identify('):planets.index('    int draw(')]
(out/'surface_identity_fixture.inl').write_text(liquid+bodies+lookup+'};\n',encoding='utf-8',newline='\n')
# Synthetic 16x16 RGBA mip payloads for the production liquid matcher.
(out/'liquid_texture_identity.h').write_bytes(fp.src('liquid_texture_identity.h').read_bytes())
(out/'liquid_texture_ids.inl').write_text(''.join(
    f'case {fnv(bytes([value])*16*16*4)}ull:return LiquidSurface::{kind};\n'
    for value,kind in ((4,'Water'),(42,'Slime'))),encoding='ascii',newline='\n')
# Synthetic BC3 blocks. Both fingerprint samples contain eight bytes of 0x5a.
catalog=['inline constexpr CanopyMip canopyMips[]={']
canopy=[]
for w,h in ((64,64),(32,32),(16,16),(1024,16)):
    canopy.append((fnv(b"Z"*16),fnv(b"Z"*(w*h)),0x35545844,w,h))
rgba=bytes((17+i*29)%256 for i in range(32*16*4))
points=[y*128+128//3 for y in (16//3,32//3)]
canopy.append((fnv(b''.join(rgba[p:p+8] for p in points)),fnv(rgba),21,32,16))
for fingerprint,digest,fmt,w,h in sorted(canopy):
    catalog.append(f'    {{{fingerprint}ull,{digest}ull,{fmt}u,{w},{h}}},')
(out/'tree_canopy_catalog.h').write_text('\n'.join(catalog+['};','']),encoding='ascii',newline='\n')
keys=[]
for fmt in (0x31545844,0x33545844,0x35545844,21):
    rows=128 if fmt==21 else 32
    pitch=256 if fmt==0x31545844 else 512
    keys.append(sample_key(bytes((i*37+5)&255 for i in range(rows*pitch)),fmt,128,128))
(out/'texture_sample_filter.inl').write_text('\n'.join(sample_filter(keys))+'\n',encoding='ascii',newline='\n')
for opt in ('0','2'):
    exe=out/('weather-lens-O'+opt+'.exe')
    subprocess.run([str(fp.zig()),'c++','-target','x86-windows-gnu','-std=c++17','-O'+opt,'-UNDEBUG','-Wall','-Wextra','-Werror','-I',str(out),*fp.test_include_flags(),str(fp.TESTS/'test_texture_identity.cpp'),'-o',str(exe)],env=fp.zig_env(),check=True)
    subprocess.run([str(exe)],check=True)
