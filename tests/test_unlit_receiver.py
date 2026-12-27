#!/usr/bin/env python3
# northlight-test: requires=cxx
"""Unlit M2 RGB proof ignores alpha/fog normals; stencil marks share no name bit."""
import ast
import os
from pathlib import Path
import subprocess
import sys
import tempfile
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
import client_fixtures

tree = ast.parse((fp.TESTS/'test_terrain_snapshot.py').read_text())
stub = next(ast.literal_eval(n.value) for n in tree.body if isinstance(n, ast.Assign) and any(isinstance(t, ast.Name) and t.id == 'stub' for t in n.targets))
source = r'''
#include "unlit_receiver.h"
#include <cassert>
#include <cstdio>
using Word=uint32_t;
static std::vector<Word> code(bool lit,bool alphaNormal){
 std::vector<Word> w={0xfffe0300};
 auto op=[&](unsigned n,std::initializer_list<Word> v){w.push_back(n|(unsigned(v.size())<<24));w.insert(w.end(),v);};
 op(31,{0x80000003,0x900f0001}); // NORMAL v1
 op(31,{0x8000000a,0xe00f0001}); // COLOR0 o1
 op(1,{0xe0070001,lit?0x90e40001u:0xa0e4001cu});
 op(1,{0xe0080001,alphaNormal?0x90000001u:0xa0ff001cu});
 w.push_back(0xffff);return w;
}
int main(){
#ifdef REAL_CLIENT_PROGRAMS
 assert(NorthlightUnlitReceiver::shader(ClientShaders::NoBoneVs3,sizeof ClientShaders::NoBoneVs3/4,true));
 assert(!NorthlightUnlitReceiver::shader(ClientShaders::OneBoneVs3,sizeof ClientShaders::OneBoneVs3/4,true));
#endif
 for(bool alpha:{false,true})for(bool lit:{false,true}){
  auto w=code(lit,alpha);
  assert(NorthlightUnlitReceiver::shader(w.data(),w.size(),true)==!lit);
  assert(!NorthlightUnlitReceiver::shader(w.data(),w.size(),false));
  w.back()=0;assert(!NorthlightUnlitReceiver::shader(w.data(),w.size(),true));
 }
 assert(!NorthlightUnlitReceiver::shader(nullptr,0,true));
 using namespace NorthlightUnlitReceiver;
 for(bool preserve:{false,true}){
  assert(!modelRoomProbeOcclusion(false,3,true,preserve));
  assert(modelRoomProbeOcclusion(false,3,false,preserve)==!preserve);
  assert(!modelRoomProbeOcclusion(true,3,false,preserve)&&!modelRoomProbeOcclusion(false,2,false,preserve));
 }
 assert(receiverMaskKind(false,false,0)==3&&receiverMaskKind(true,false,0)==4);
 assert(receiverMaskKind(false,true,0)==5&&receiverMaskKind(false,true,3)==4);
 assert(receiverMaskKind(false,true,RoomSharedTint)==5+RoomSharedTint);
 // The equation must be in live RGB, use native constants and a normalized normal.
 std::vector<Word> room={0xfffe0300,0x0200001f,0x80000003,0x900f0001,
  0x0200001f,0x8000000a,0xe00f0001,0x02000024,0x80070000,0x90e40001,
  0x03000008,0x80010001,0x80e40000,0xa1e4000c,
  0x04000004,0xe0070001,0x80000001,0xa0e4000b,0xa0e4000a,
  0x02000001,0xe0080001,0xa0ff001c,0xffff};
 assert(nativeLightingShader(room.data(),room.size()));
 assert(!nativeLightingShader(room.data(),room.size(),true));
 auto model=room;std::swap(model[17],model[18]);assert(nativeLightingShader(model.data(),model.size(),true));assert(!nativeLightingShader(model.data(),model.size()));
 auto moved=room;moved[17]=0x80e40002;moved.insert(moved.begin()+14,{0x02000001u,0x80070002u,0xa0e4000bu});assert(nativeLightingShader(moved.data(),moved.size()));
 for(auto mutation:std::initializer_list<std::pair<unsigned,Word>>{{7,0x02000001},{13,0xa0e4000c},{17,0xa0e4001b},{18,0xa0e4001a},{17,0xa000000b}}){
  auto changed=room;changed[mutation.first]=mutation.second;assert(!nativeLightingShader(changed.data(),changed.size()));
 }
 auto dead=room;dead.insert(dead.end()-1,{0x02000001u,0xe0070001u,0xa0e4001cu});assert(!nativeLightingShader(dead.data(),dead.size()));
 auto defined=room;defined.insert(defined.begin()+1,{0x05000051u,0xa00f000bu,0,0,0,0});assert(!nativeLightingShader(defined.data(),defined.size()));
 assert(!nativeLightingShader(nullptr,0));
 const float ambient[]={.196078f,.305882f,.258824f},direct[]={0,.360784f,.478431f};
 float bank[]={.439216f,.419608f,.47451f,0,0,0,0,0};
 assert(lightingOverride(bank,ambient,direct));
 for(unsigned i=0;i<3;++i){bank[i]=ambient[i];bank[4+i]=direct[i];}
 float modelBank[8];std::copy_n(bank+4,4,modelBank);std::copy_n(bank,4,modelBank+4);
 assert(!lightingOverride(modelBank,ambient,direct,true));assert(lightingOverride(modelBank,ambient,direct,false));
 modelBank[4]+=.1f;assert(lightingOverride(modelBank,ambient,direct,true));
 // Outdoor models can still use the previous byte colours at the start of rain.
 // The client multiplies by a reciprocal while the scene decoder divides.
 constexpr float byte=1.f/255.f;
 const float rainAmbient[]={95.f/255,125.f/255,155.f/255},rainDirect[]={254.f/255,110.f/255,0};
 float doodad[]={255*byte*.5f,111*byte*.5f,0,0,96*byte,126*byte,156*byte,0};
 assert(!lightingOverride(doodad,rainAmbient,rainDirect,true));
 assert(lightingOverride(doodad,rainAmbient,rainDirect,false));
 doodad[5]=127*byte;
 assert(lightingOverride(doodad,rainAmbient,rainDirect,true));
 doodad[5]=126*byte;doodad[1]+=5*byte;
 assert(lightingOverride(doodad,rainAmbient,rainDirect,true));
 // Cover both anchor rows and both directions across the full byte range.
 for(int delta:{-1,1})for(int channel=0;channel<256;++channel){
  if(channel+delta<0||channel+delta>255)continue;
  const float tint[]={float(channel)/255,.5f,.75f};
  float halfDirect[]={.5f,.25f,.125f,0,(channel+delta)*byte,.5f,.75f,0};
  float moreAmbient[]={(channel+delta)*byte,.5f,.75f,0,1.125f,.5625f,.28125f,0};
  const float reference[]={1.f,.5f,.25f};
  assert(!lightingOverride(halfDirect,tint,reference,true));
  assert(!lightingOverride(moreAmbient,reference,tint,true));
  if(channel+2*delta<0||channel+2*delta>255)continue;
  halfDirect[4]=moreAmbient[0]=(channel+2*delta)*byte;
  assert(lightingOverride(halfDirect,tint,reference,true));
  assert(lightingOverride(moreAmbient,reference,tint,true));
 }
 // At rain reversal, some draws retained the last outdoor bank, while
 // others had updated only the direct term. Neither is a room override.
 const float beforeAmbient[]={80*byte,83*byte,102*byte},beforeDirect[]={119*byte,102*byte,88*byte};
 const float afterAmbient[]={78*byte,78*byte,95*byte},afterDirect[]={101*byte,101*byte,101*byte};
 const float delayed[]={60*byte,51*byte,44*byte,0,80*byte,84*byte,102*byte,0};
 const float mixed[]={50.5f*byte,50.5f*byte,50.5f*byte,0,80*byte,83*byte,102*byte,0};
 const float tinted[]={52*byte,40*byte,31*byte,0,80*byte,83*byte,102*byte,0};
 const float nearbyRoom[]={101*byte,101*byte,101*byte,0,75*byte,88*byte,107*byte,0};
 const float nearbyDirect[]={101*byte,96*byte,101*byte,0,80*byte,83*byte,102*byte,0};
 OutdoorLightHistory history;
 const auto isRoom=[&](const float* bank){return lightingOverride(bank,afterAmbient,afterDirect,true,&history);};
 history.update("Azeroth",beforeAmbient,beforeDirect,10);
 assert(isRoom(delayed));
 history.update("Azeroth",afterAmbient,afterDirect,26);
 assert(lightingOverride(delayed,afterAmbient,afterDirect,true)&&!isRoom(delayed));
 assert(lightingOverride(mixed,afterAmbient,afterDirect,true)&&!isRoom(mixed));
 assert(lightingOverride(delayed,afterAmbient,afterDirect,false,&history));
 assert(isRoom(tinted));
 for(const auto* nearMiss:{nearbyRoom,nearbyDirect}){
  assert(lightingOverride(nearMiss,beforeAmbient,beforeDirect,true));
  assert(lightingOverride(nearMiss,afterAmbient,afterDirect,true));
  assert(isRoom(nearMiss));
 }
 history.update("Azeroth",afterAmbient,afterDirect,42);
 assert(!isRoom(delayed));
 history.update("Azeroth",afterAmbient,afterDirect,42+OutdoorLightHistory::HoldMs);
 assert(isRoom(delayed));
 history.update("Azeroth",beforeAmbient,beforeDirect,1000);
 history.update("Azeroth",afterAmbient,afterDirect,1001+OutdoorLightHistory::HoldMs);
 assert(isRoom(delayed));
 history.update("Azeroth",beforeAmbient,beforeDirect,~0u-8);
 history.update("Azeroth",afterAmbient,afterDirect,7);
 assert(!isRoom(delayed));
 history.update("Azeroth",beforeAmbient,beforeDirect,8);
 history.update("Northrend",afterAmbient,afterDirect,9);
 assert(isRoom(delayed));
 history.update("Northrend",beforeAmbient,beforeDirect,10);
 history.update(nullptr,nullptr,nullptr,11);
 history.update("Northrend",afterAmbient,afterDirect,12);
 assert(isRoom(delayed));
 // The same Kalimdor player body used full and half direct light across two captures.
 const float captureAmbient[]={.3882353f,.34509805f,.4745098f};
 const float fullDirect[]={.99607843f,.80784315f,.2784314f};
 const float laterDirect[]={.99607843f,.8039216f,.2784314f};
 const float fullPlayer[]={.99607855f,.80784327f,.27843142f,.62117654f,
                           .62117654f,.55215687f,.75921577f,.43079451f};
 float halfPlayer[]={.49803925f,.40196082f,.13921569f,.62117654f,
                     .62117654f,.55215687f,.75921577f,.43085521f};
 assert(!lightingOverride(fullPlayer,captureAmbient,fullDirect,true));
 assert(!lightingOverride(halfPlayer,captureAmbient,laterDirect,true));
 halfPlayer[4]+=.05f;
 assert(lightingOverride(halfPlayer,captureAmbient,laterDirect,true));
 // The regional colours and the player draw can update on adjacent frames.
 const float ratchetAmbient[2][3]={{101.f/255,88.f/255,121.f/255},{102.f/255,88.f/255,122.f/255}};
 const float ratchetDirect[2][3]={{254.f/255,213.f/255,75.f/255},{254.f/255,214.f/255,76.f/255}};
 for(float directWeight:{.5f,.75f,1.f})for(unsigned d=0;d<2;++d){
  float movingPlayer[8]={};
  for(unsigned c=0;c<3;++c){
   movingPlayer[c]=ratchetDirect[d][c]*directWeight;
   movingPlayer[4+c]=ratchetAmbient[1-d][c]*1.6f;
  }
  assert(!lightingOverride(movingPlayer,ratchetAmbient[d],ratchetDirect[d],true));
  assert(!lightingOverride(movingPlayer,ratchetAmbient[1-d],ratchetDirect[1-d],true));
  movingPlayer[2]+=.05f;
  assert(lightingOverride(movingPlayer,ratchetAmbient[d],ratchetDirect[d],true));
 }
 const float authoredRatchet[]={.9176466f,.470588f,.08627447f,0,.60235316f,.30745107f,.056470603f,0};
 assert(lightingOverride(authoredRatchet,ratchetAmbient[0],ratchetDirect[0],true));
 assert(!lightingOverride(bank,ambient,direct));bank[3]=NAN;assert(!lightingOverride(bank,ambient,direct));
 bank[0]=NAN;assert(!lightingOverride(bank,ambient,direct));bank[0]=-1;assert(!lightingOverride(bank,ambient,direct));
 const float bannerRoom[]={.823529f,.745098f,.784313f,0,.376471f,.341177f,.356863f,0};
 assert(roomAmbientLevel(bannerRoom)==RoomSharedTint&&RoomAmbientShare[RoomSharedTint]==.8f);
 assert(RoomAmbientShare[3]==.8f);
 const float strawRoom[]={1.f,.780392f,.780392f,0,.376471f,.294118f,.294118f,0};
 assert(roomAmbientLevel(strawRoom)==RoomSharedTint);
 const float mixedRoom[]={.823529f,.745098f,.784313f,0,.376471f,.341177f,.275f,0};
 assert(roomAmbientLevel(mixedRoom)==RoomAmbientQuarter&&RoomAmbientShare[RoomAmbientQuarter]==.25f);
 // Wintergarde: WMO barrels, the seasonal tree and a posed character all
 // carry the room lightmap split. Keep their emissive draw layers separate.
 const float barrel[]={112*byte,107*byte,121*byte,0,89*byte,85*byte,96*byte,0};
 const float tree[]={168*byte,156*byte,161*byte,0,96*byte,89*byte,92*byte,0};
 const float actor[]={170*byte,153*byte,123*byte,0,96*byte,87*byte,70*byte,0};
 for(const auto* model:{barrel,tree,actor}){
  const auto level=roomAmbientLevel(model);
  assert(modelRoomLevel(model,level,false)==authoredLevel(true));
  assert(modelRoomLevel(model,level,true)==authoredLevel(true));
  for(bool skinned:{false,true})for(bool preserve:{false,true}){
   assert(modelRoomReceiver(model,ambient,direct,false,skinned,preserve)==int(RoomSharedTint));
   assert(modelRoomReceiver(model,ambient,direct,true,skinned,preserve)==0);
  }
 }
 assert(modelRoomLevel(authoredRatchet,roomAmbientLevel(authoredRatchet),false)==0);
 assert(modelRoomLevel(mixedRoom,roomAmbientLevel(mixedRoom),false)==0);
 assert(modelRoomLevel(mixedRoom,roomAmbientLevel(mixedRoom),true)==RoomAmbientQuarter);
 // Stormwind: a vendor and a keg retained different ambient but both used
 // the current outdoor sun, at full and half direct strength respectively.
 const float outdoorDirect[]={174*byte,120*byte,82*byte};
 const float vendor[]={174*byte,120*byte,82*byte,0,102*byte,118*byte,144*byte,0};
 const float keg[]={87*byte,60*byte,41*byte,0,87*byte,97*byte,107*byte,0};
 const float view[]={-.331985f,.943285f,0,0,0,0,1,0,-.943285f,-.331985f,0,0};
 const float sun[]={.611580f,.611581f,.501935f},sunRow[]={-.373859f,-.501935f,.779930f};
 const float missingSun[]={0,0,0};
 const float wrongRow[]={-.06927f,-.9f,-.43035f};
 for(const auto* model:{vendor,keg}){
  assert(modelUsesRegionalSun(model,sunRow,view,sun,outdoorDirect));
  assert(modelRoomReceiver(model,ambient,outdoorDirect,false,true,true,nullptr,sunRow,view,sun)==-1);
  assert(modelRoomReceiver(model,ambient,outdoorDirect,false,true,true,nullptr,wrongRow,view,sun)==0);
  assert(!modelUsesRegionalSun(model,wrongRow,view,sun,outdoorDirect));
  assert(!modelUsesRegionalSun(model,missingSun,view,missingSun,outdoorDirect));
 }
 assert(!modelUsesRegionalSun(barrel,sunRow,view,sun,outdoorDirect));
 const float brighterDirect[]={4,1,1,0,1,1,1,0};
 assert(roomAmbientLevel(brighterDirect)==0);
 assert(roomStencilMask(1u<<RoomAmbientQuarter)==(AuthoredBit|PrelitBit|Bit));
 assert(roomStencilMask(1u<<RoomSharedTint)==(PrelitBit|Bit));
 assert(roomStencilMask(1,true)==(AuthoredBit|Bit));
 for(unsigned level=0;level<RoomLevelCount;++level){
     float row[4];
     assert(roomComposite(level,true,row)==RoomRef[level]);
     assert(row[0]==1&&std::fabs(row[1]-(1-RoomAmbientShare[level]))<.00001f&&row[3]==float(level==RoomSharedTint));
     for(unsigned percent:{0u,20u,50u,100u}){
         assert(roomComposite(level,true,row,percent)==RoomRef[level]);
         assert(std::fabs(row[1]-(level==RoomSharedTint?float(percent)/100.f:1-RoomAmbientShare[level]))<.00001f);
     }
     assert(row[2]==float(level!=2&&level!=3));
     assert(roomComposite(level,false,row)==RoomRef[level]&&row[0]==0);
 }
 for(const auto& s:receiverMark(5+RoomAmbientQuarter))if(s.state==StencilRef)assert(s.value==RoomRef[RoomAmbientQuarter]);
 for(const auto& s:receiverMark(5+RoomSharedTint))if(s.state==StencilRef)assert(s.value==RoomRef[RoomSharedTint]);
 assert(stencilFormat(75,123)&&stencilFormat(81,123)&&stencilFormat(123,123));
 assert(!stencilFormat(79,123)&&!stencilFormat(73,123)&&!stencilFormat(77,123));
 assert((Bit&NorthlightNameStencil::kBit)==0&&(PrelitBit&(Bit|NorthlightNameStencil::kBit))==0);
 unsigned long marks=0,names=NorthlightNameStencil::kBit;
 for(const auto& s:Mark)if(s.state==StencilWriteMask)marks=s.value;
 assert(marks==(Bit|PrelitBit|AuthoredBit|names)&&((names&~marks)|(Bit&marks))==Bit);
 for(const auto& s:Unmark)if(s.state==StencilWriteMask)assert(s.value==(Bit|PrelitBit|AuthoredBit|names));
 for(const auto& s:MarkPrelit){if(s.state==StencilRef)assert(s.value==PrelitBit);if(s.state==StencilWriteMask)assert(s.value==(Bit|PrelitBit|AuthoredBit|names));}
 for(bool normal:{false,true})for(bool global:{false,true}){
  std::vector<Word> w={0xfffe0300,0x0200001f,0x8000000a,0x900f0002,0x0200001f,0x80000003,0x900f0001,
   0x0200001f,0x8000000a,0xe00f0001,0x03000005,0xe0070001,0x90e40002,global?0xa0e4000au:normal?0x90e40001u:0x90e40002u,
   0x02000001,0xe0080001,0x90000001,0x0000ffff};
  assert(prelitShader(w.data(),w.size(),true)==(!normal&&!global));
  assert(!prelitShader(w.data(),w.size(),false)); // Identical M2 RGB does not qualify as a prelit WMO.
 }
 assert(!prelitShader(nullptr,0,true));
 std::puts("PASS unlit RGB proof: normal-dependent lighting rejected, alpha/fog independent, unknown/malformed rejected, stencil bits isolated");
}
'''
with tempfile.TemporaryDirectory(prefix='unlit-receiver-') as tmp:
    folder=Path(tmp)
    if os.name!='nt':(folder/'d3d9.h').write_text(stub)
    if client_fixtures.shaders_available():
        client_fixtures.actor_client_programs(folder)
        source='#define REAL_CLIENT_PROGRAMS\n#include "actor_client_programs.h"\n'+source
    (folder/'test.cpp').write_text(source)
    compiler=[str(fp.zig()),'c++','-target','x86-windows-gnu'] if os.name=='nt' else ['clang++']
    for flags in ([['-O2']] if os.name=='nt' else [['-O2'], ['-O1','-g','-fsanitize=address,undefined','-fno-omit-frame-pointer']]):
        exe=folder/('test.exe' if os.name=='nt' else 'test')
        subprocess.run([*compiler,'-std=c++17','-UNDEBUG','-Wall','-Wextra','-Werror',*flags,'-I',str(folder),*fp.test_include_flags(),str(folder/'test.cpp'),'-o',str(exe)],env=fp.zig_env() if os.name=='nt' else None,check=True)
        subprocess.run([str(exe)],check=True)
