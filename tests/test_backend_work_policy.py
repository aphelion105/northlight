#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig
"""Compile actual loader/device gates, including fallback and lock-policy independence."""

from source_units import source_text
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

p = argparse.ArgumentParser(__doc__)
p.add_argument('--before', type=Path)
a = p.parse_args()
out = fp.output_dir()
renderer = fp.src('renderer.cpp')
source = source_text(renderer)


def gates(text):
    begin = text.index('    materialCacheAsyncReadback=')
    if '    const bool loadedDxvk=' in text:
        begin = text.index('    const bool loadedDxvk=')
    end = text.index('    NorthlightStream::dxvk311EventPayload.store(', begin)
    setup = re.search(r'world->setHdrBaseCompositeEnabled\([^\n]+', text).group()
    dry = re.search(r'world->setDryMaterialCompositeEnabled\([^\n]+', text)
    if dry: setup += '\n#ifndef _WIN64\n' + dry.group() + '\n#endif\n'
    zero_weight = re.search(r'world->setTemporalZeroWeightEnabled\([^\n]+', text)
    setup += '\n' + (zero_weight.group() if zero_weight else 'world->setTemporalZeroWeightEnabled(false);')
    fog = re.search(r'world->enableSparseActorFog\([^\n]+', text)
    if fog:
        setup += '\n#if defined(_WIN32) && defined(__i386__)\n' + fog.group() + '\n#endif\n'
    point_copy = re.search(r'world->setPointCopyClearEnabled\([^\n]+', text)
    setup += '\n' + (point_copy.group() if point_copy else 'world->setPointCopyClearEnabled(false);')
    warm = re.search(r'HRESULT warmPointPipelinesAtDeviceInit\(\)\{\s*([^\n]+)', text).group(1)
    match = re.search(r'const bool hdrMaterialCombine=([^;]+);', text)
    material = match.group(1) if match else 'hdrFrameSettings.legacyExpansion==0'
    if match:assert ',hdrMaterialCombine,inlineHdrBase&&hdrSkyValid,' in text
    return text[begin:end], setup, warm, material


harness = r'''#include "backend_policy.h"
#include <atomic>
#include <cassert>
#include <cstdio>
using HRESULT=int;
constexpr int S_OK=0;
namespace NorthlightUpload {std::atomic<bool> ReadBackNoOverwrite{false};bool fresh=false;void configureFreshBuffers(bool on){fresh=on;}}
bool materialCacheAsyncReadback=false,backendHdrBaseComposite=false,backendPointPipelinePrewarm=false;
bool backendHdrExpandedMaterial=false,backendTemporalZeroWeight=false,backendPointCopyClear=false;
#define NORTHLIGHT_WATER
bool backendX86Dxvk32=false;
template<class... A> void logf(const char*,A...){}
struct Info {bool dxvk;std::string dxvkVersion;};
struct Attempt {Info info;};
struct Result {bool fallback;};
void load(bool module,const Result& result,const Attempt& last,NorthlightBackend::Kind selectedBackend){LOADER}
bool material(float expansion){struct {float legacyExpansion;} hdrFrameSettings{expansion};return MATERIAL;}
struct World {bool hdr=false,zeroWeight=false,clearCopy=false;unsigned warms=0;
 bool sparseActorFog=false;
 void enableSparseActorFog(bool on){sparseActorFog=on;}
 void setPointCopyClearEnabled(bool on){clearCopy=on;}
 void setHdrBaseCompositeEnabled(bool on){hdr=on;}
 bool dry=false;
 void setDryMaterialCompositeEnabled(bool on){dry=on;}
 void setTemporalZeroWeightEnabled(bool on){zeroWeight=on;}
 HRESULT warmPointPipelinesAtDeviceInit(){++warms;return 42;}
};
struct Device {World state;World* world=&state;
 NorthlightBackend::Kind selectedBackend=NorthlightBackend::Kind::Legacy;
 void setup(){SETUP}
 HRESULT warmPointPipelinesAtDeviceInit(){WARM}
};
int main(){
 struct Case {const char* version;bool hdr,warm,readback;};
 const Case cases[]={{"",false,false,false},{"garbage",false,false,false},
 {"v1.10.2",false,false,false},{"v1.10.3",false,true,true},
 {"v2.7.0",false,false,false},{"v2.7.1",true,true,true},
 {"v3.1.1",true,true,false},{"v3.2",true,true,true},{"v3.2.0",true,true,false},{"v3.3",true,true,false}};
 unsigned count=0;
 for(const auto& c:cases)for(unsigned mask=0;mask<8;++mask)for(unsigned kind=0;kind<4;++kind)for(bool lock:{false,true}){
  const bool module=mask&1,fallback=mask&2,dxvk=mask&4,loaded=module&&!fallback&&dxvk;
  NorthlightUpload::ReadBackNoOverwrite.store(lock);
  materialCacheAsyncReadback=backendHdrBaseComposite=backendPointPipelinePrewarm=false;
  Device d;d.selectedBackend=NorthlightBackend::Kind(kind);
  load(module,{fallback},{{dxvk,c.version}},d.selectedBackend);
  d.setup();const auto hr=d.warmPointPipelinesAtDeviceInit();
  assert(NorthlightUpload::fresh==loaded);
  assert(d.state.hdr==(loaded&&c.hdr));assert(d.state.warms==unsigned(loaded&&c.warm));
  assert(hr==(loaded&&c.warm?42:S_OK));assert(materialCacheAsyncReadback==(loaded&&c.readback));
  const bool expanded=loaded&&std::string(c.version)=="v3.2";
  const bool packaged32=sizeof(void*)==4&&expanded&&d.selectedBackend==NorthlightBackend::Kind::Dxvk;
  assert(backendX86Dxvk32==packaged32);
  assert(d.state.dry==packaged32);
  assert(d.state.sparseActorFog==packaged32);
  assert(backendHdrExpandedMaterial==expanded);
  assert(d.state.clearCopy==(loaded&&std::string(c.version)=="v3.2"));
  assert(backendTemporalZeroWeight==expanded&&d.state.zeroWeight==expanded);
  for(float expansion:{0.f,.5f,2.f})assert(material(expansion)==(expansion==0||expanded));
  assert(NorthlightUpload::ReadBackNoOverwrite.load()==lock);++count;
 }
 std::printf("BACKEND_WORK_POLICY_PASS cases=%u actualLoadedRuntime=1 fallbackDisabled=1 nativeUnchanged=1 lockFlagsIndependent=1\n",count);
}
'''


def run(label, text):
    loader, setup, warm, material = gates(text)
    cpp, exe = out / (label+'.cpp'), out / (label+'.exe')
    cpp.write_text(harness.replace('LOADER', loader).replace('SETUP', setup).replace('WARM', warm).replace('MATERIAL', material), encoding='utf-8', newline='\n')
    command = list(map(str, [fp.zig(), 'c++', '-target', fp.zig_target(), '-std=c++17', '-O2', '-UNDEBUG',
                             '-I', fp.src('backend_policy.h').parent, cpp, '-o', exe]))
    subprocess.run(command, env=fp.zig_env(), check=True)
    result = subprocess.run([str(exe)], capture_output=True, text=True)
    (out / (label+'.log')).write_text(result.stdout+result.stderr, encoding='utf-8')
    return result


result = run('current', source)
print(result.stdout+result.stderr, end='')
result.check_returncode()
if a.before:
    negative = run('old-backend-gates', a.before.read_text(encoding='utf-8'))
    assert negative.returncode and 'Assertion failed:' in negative.stdout+negative.stderr
    print('BACKEND_WORK_NEGATIVE_PASS old-backend-gates')
assert source_text(renderer) == source
(out/'validation.json').write_text(json.dumps(dict(pass_=True, renderer_sha256=hashlib.sha256(renderer.read_bytes()).hexdigest(),
    negative_control=bool(a.before), scope='Actual loader assignments and Device selectors; GPU pixel/state equivalence tested separately.'), indent=2)+'\n', encoding='utf-8')
