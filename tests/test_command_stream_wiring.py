#!/usr/bin/env python3
# northlight-test:
"""Check command-stream settings, startup diagnostics and inactive hooks.

The direct path keeps its live reads when streaming is disabled. DllMain
stays free of thread creation. These checks inspect source only.
"""

from source_units import source_text
import sys; from pathlib import Path; sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # repo root
import northlight_paths as fp
import re
q=fp.src('quality_settings.h').read_text();r=source_text(fp.src('renderer.cpp'));w=source_text(fp.src('world_renderer.h'))
hooks=fp.src('stream_hooks.h').read_text();ctx=fp.src('world_context.h').read_text();disc=fp.src('celestial_disc_native.h').read_text()
gpu=fp.src('static_shadow_gpu.h').read_text();exp=fp.src('world_shadow_experiment.inl').read_text()
checks={}
checks['quality key: CommandStream 0..1, presets 1/1/1, default 1']=(re.search(r'\{\s*"CommandStream"\s*,\s*&Settings::commandStream\s*,\s*0\s*,\s*1\s*,\s*\{\s*1\s*,\s*1\s*,\s*1\s*\}\s*\}',q) is not None and 'unsigned commandStream=1;' in q)
checks['WorldRenderer exposes the loaded value; the early reader uses the same loader']=('bool commandStream()const{return quality.commandStream!=0;}' in w
    and 'const NorthlightQuality::Settings s=NorthlightQuality::load(hasFile?&in:nullptr,nullptr,problems);' in hooks and 'return s.commandStream!=0;' in hooks and 'northlight-quality.ini' in hooks)
checks['early reader is Win32-only and falls back to the direct path on any failure']=('inline bool commandStreamRequested(const wchar_t* rootPath,unsigned* framesAhead=nullptr,unsigned* frameSkip=nullptr,bool* nameMask=nullptr,bool* occlusionLocal=nullptr,bool* contactAO=nullptr){' in hooks and hooks.count('catch(...){return false;}')==2)
banner = re.search(r'logf\(\s*"Northlight renderer \d+\.\d+\.\d+;([^"\n]*)"', r)
checks['the versioned startup banner reports the command-stream replay thread'] = (
    bool(banner) and any(part.strip() == 'command-stream replay thread' for part in banner.group(1).split(';'))
)
checks['GATE threads logs gameTid and replayTid from the hook atomics']=('frame=%u gameTid=%lu replayTid=%lu event=%s' in r and 'NorthlightStream::gameTid.load(std::memory_order_relaxed),NorthlightStream::replayTid.load(std::memory_order_relaxed),event);' in r
    and 'inline std::atomic<unsigned long> gameTid{0},replayTid{0};' in hooks)
checks['inactive: every hook defaults to off']=all(x in hooks for x in ('inline thread_local const void* upIdentity=nullptr;','inline const void* (*innerOf)(const void*)=nullptr;','inline std::atomic<bool> streamActive{false};','return innerOf&&p?innerOf(p):p;'))
checks['inactive: readSelf is the live read behind one thread_local null check']=ctx.count('NorthlightStream::activeSnapshot')==1 and 'inline thread_local GameSnapshot* activeSnapshot=nullptr;' in fp.src('snapshot_store.h').read_text() and 'return readSelfLive(address,output,size);' in ctx
checks['inactive: celestial identities pass through innerOf (identity when null) before the registry map']=('map_(inner(exposed))' in disc and disc.count('map_(inner(exposed))')==2 and 'NorthlightStream::inner(reinterpret_cast<const void*>(exposed))' in disc)
# D3D11 and Vulkan use the shared host budget and have no D3D9 replay thread.
core_reads = {p.name:p.read_text().count('std::thread::hardware_concurrency()')
              for p in fp.sources({'.h','.inl','.cpp'})}
checks['D3D9 core budgets reserve the replay thread through NorthlightStream::cores()']=(
    'const unsigned prepareCores=NorthlightStream::cores();' in exp and 'NorthlightQuality::giSolverThreads(solverQuality,NorthlightStream::cores());' in w and 'solverQuality.giThreads=quality.giThreads;' in w
    and 'NorthlightStaticPlanJob::Async&&NorthlightStream::cores()>2;' in gpu
    and {name:n for name,n in core_reads.items() if n}=={'stream_hooks.h':1,'replay_worker_budget.h':1})
checks['UP identity: the stream value only replaces the vertex pointer in the shadow-fate key']=(w.count('NorthlightStream::upIdentity')==2 and 'NorthlightStream::upIdentity?NorthlightStream::upIdentity:userVertices' in w)
dllmain=r[r.index('BOOL WINAPI DllMain('):]
dllmain=dllmain[:dllmain.index('\n}\n')]
checks['DllMain creates no thread (loader lock)']=not any(x in dllmain for x in ('CreateThread','std::thread','_beginthread','CreateRemoteThread','QueueUserWorkItem'))
checks['stream_hooks.h starts no thread']=not any(x in hooks for x in ('CreateThread','std::thread t','_beginthread','std::async'))
create=r[r.index('HRESULT STDMETHODCALLTYPE CreateDevice(UINT adapter'):];create=create[:create.index('\n};')]
device=r[r.index('class Device final'):r.index('class Factory final')]
request='const bool streamRequested=NorthlightStream::commandStreamRequested(rootPath,&framesAhead,&frameSkip,&nameMaskWanted,&occlusionLocal,&contactAOWanted);'
checks['CreateDevice: stream flag read before the real create, streamActive before the Device, MULTITHREADED added only when streaming']=(
    request in create
    and 'const bool stream=streamRequested&&(presentation.dxvk||selectedBackend==NorthlightBackend::Kind::Native||sizeof(void*)==4);' in create
    and create.index(request)<create.index('if(stream)flags|=D3DCREATE_MULTITHREADED;')
        <create.index('HRESULT hr=\n#ifdef NORTHLIGHT_PRIVATE_HOST',create.index(request))
        <create.index('privateHost?privateHost->create(adapter,type,flags,pp,out):')
        <create.index('real->CreateDevice(adapter,type,window,flags,pp,out);',create.index(request))
        <create.index('streamSetup(stream&&SUCCEEDED(hr)&&out&&*out)')<create.index('new Device(*out,this,presentation,directDepth)'))
host=fp.src('private_d3d9_host.h').read_text()
checks['Offscreen native timing and profiling keep the HAL window hidden and never switch desktops']=(
    '#if defined(NORTHLIGHT_PROFILE_BUILD) || defined(NORTHLIGHT_OFFSCREEN_HOST)\n#define NORTHLIGHT_PRIVATE_HOST 1' in r
    and 'selectedBackend==NorthlightBackend::Kind::Native&&\n       NorthlightPrivateD3D9Host::requested()' in r
    and all(token in host for token in ('NORTHLIGHT_TEST_PRIVATE_DESKTOP','NorthlightM2','WS_EX_NOACTIVATE',
        'WS_POPUP','!pp->Windowed','IsWindowVisible(target)','type!=D3DDEVTYPE_HAL','D3DCREATE_MULTITHREADED'))
    and not any(token in host for token in ('ShowWindow','WS_VISIBLE','SwitchDesktop','SetForegroundWindow')))
checks['CreateDevice: any stream failure logs CSTREAM disabled and returns the Device unchanged']=(
    'logf("CSTREAM disabled reason=%s",reason);return device;' in r and 'catch(...){reason="exception";}' in r
    and '~StreamSetup(){rollback();}' in create
    and 'streamActive.store(previousActive' in create and 'enabled.store(previousCopies' in create
    and create.index('streamSetup.rollback()')<create.index('->disableHdrStream()'))
checks['the Device leaves command-stream selection to the Factory'] = (
    re.search(r'\bcommandStream(?:Requested)?\b', device) is None
    and 'NorthlightStream::StreamDevice' not in device
)
checks['the owner handoff runs on the replay thread through the one Device method']=('options.threadStart=[target]{target->adoptOwnerThread();};' in r and r.count('void adoptOwnerThread(){mirrorState.gate.ownerTid=MirrorGuard::threadId();}')==1)
checks['memory pressure reaches the stream only through the hook atomic']=('NorthlightStream::memoryPressure.store(memoryCaps==1' in r and 'inline std::atomic<bool> memoryPressure{false};' in hooks)
sp=source_text(fp.src('stream_proxies.h'))
checks['the stream\'s buffer read-backs use NorthlightUpload::readBackLock (NOOVERWRITE only on DXVK >= 3) and keep READONLY as the fallback']=('options.readBackLock=&NorthlightUpload::readBackLock;' in r and 'c.readBackLock?c.readBackLock():D3::kLockReadOnly' in ''.join(sp.split()))
# 0.3.200 (pipeline): StreamFramesAhead: 1..3, presets 2/2/2, read by the early reader with CommandStream (1 when unreadable) and handed to the
# stream with the bounded queue budget.
checks['StreamFramesAhead: key 1..3 2/2/2, read with CommandStream, passed with budgetForFramesAhead']=(
    re.search(r'\{\s*"StreamFramesAhead"\s*,\s*&Settings::streamFramesAhead\s*,\s*1\s*,\s*3\s*,\s*\{\s*2\s*,\s*2\s*,\s*2\s*\}\s*\}',q) is not None and 'unsigned streamFramesAhead=2;' in q
    and 'if(framesAhead)*framesAhead=s.streamFramesAhead;' in hooks and hooks.count('if(framesAhead)*framesAhead=1;')==2
    and 'options.framesAhead=framesAhead;options.budget=NorthlightStream::budgetForFramesAhead(framesAhead);' in r
    and re.search(r'device=\*out;\*out=startStream\(device,pp,framesAhead,frameSkip,occlusionLocal\s*#ifndef NORTHLIGHT_REPLAY_STAND\s*,nativeCapture,captureReason\s*#endif\s*\);',create) is not None)
# 0.3.200 (frame skip): StreamFrameSkip: 0..1, presets 1/1/1, read by the early reader with CommandStream (0 when unreadable), handed to the
# stream (Options::frameSkip, whose own default stays 0) and logged on the CSTREAM active line.
sd=fp.src('stream_device.h').read_text();rt=fp.src('replay_thread.h').read_text()
checks['StreamFrameSkip: key 0..1 1/1/1, read with CommandStream, passed to the stream, logged']=(
    re.search(r'\{\s*"StreamFrameSkip"\s*,\s*&Settings::streamFrameSkip\s*,\s*0\s*,\s*1\s*,\s*\{\s*1\s*,\s*1\s*,\s*1\s*\}\s*\}',q) is not None and 'unsigned streamFrameSkip=1;' in q
    and 'if(frameSkip)*frameSkip=s.streamFrameSkip;' in hooks and hooks.count('if(frameSkip)*frameSkip=0;')==2 and 'return commandStreamFromText(text,has,framesAhead,frameSkip,nameMask,occlusionLocal,contactAO);' in hooks
    and 'options.frameSkip=frameSkip;' in r and 'framesAhead=%u frameSkip=%u occlusionLocal=%d budgetMiB=%u' in r and 'unsigned frameSkip=0;' in sd and 'replayer.frameSkip=opt.frameSkip!=0;' in sd
    and 'put(buf,n," skipped=%llu",(unsigned long long)get(s.skippedFrames));' in rt and '"CSTREAM frame skip: first skipped frame=%llu' in rt)
# StreamOcclusionLocal: 0..1, presets 1/1/1, read with CommandStream (false when unreadable), handed to the stream (Options default true), logged.
checks['StreamOcclusionLocal: key 0..1 1/1/1, read with CommandStream, passed to the stream, logged']=(
    re.search(r'\{\s*"StreamOcclusionLocal"\s*,\s*&Settings::streamOcclusionLocal\s*,\s*0\s*,\s*1\s*,\s*\{\s*1\s*,\s*1\s*,\s*1\s*\}\s*\}',q) is not None and 'unsigned streamOcclusionLocal=1;' in q
    and 'if(occlusionLocal)*occlusionLocal=s.streamOcclusionLocal!=0;' in hooks and hooks.count('if(occlusionLocal)*occlusionLocal=false;')==2
    and 'options.occlusionLocal=occlusionLocal;' in r and 'bool occlusionLocal=true;' in sd and 'core.occlusionLocal=opt.occlusionLocal;' in sd)
checks['image proxies free a still-staged lock Block at destruction (surface, 3 texture kinds)']=(
    'inline void dropSubStage(StreamCore& c,SubRes& s){if(c.idleImages.enabled())c.idleImages.retire(std::uint64_t(reinterpret_cast<std::uintptr_t>(&s)));if(s.stage){c.q.freeBlock(s.stage);s.stage=nullptr;}}' in sp
    and 'dropSubShadow(*core,own);dropSubStage(*core,own);' in sp and sp.count('for(auto& s:subs){dropSubShadow(*core,s);dropSubStage(*core,s);}')==3)
for name,ok in checks.items():print(('PASS ' if ok else 'FAIL ')+name)
assert all(checks.values())
print('PASS command stream wiring: key, banner, GATE fields, inert hooks, no DllMain thread')
