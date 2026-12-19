#include "local_light_scissor.h"
#include <cassert>
#include <cstdio>
#include <limits>
#include <random>
using namespace NorthlightLocalLightScissor;
static bool same(Rect a,Rect b){return a.left==b.left&&a.top==b.top&&a.right==b.right&&a.bottom==b.bottom;}
static void regressions(){
 const float iv[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},p[3]={1,1,1};
 const auto v=view(iv,p,.1f,3.5f,1920,1080);
 std::array<std::array<float,4>,8> lights{},sigma{};
 lights[0]={-100,0,10,1};lights[1]={100,0,10,1};
 lights[2]={0,100,10,1};lights[3]={0,-100,10,1};
 assert(!batchRect(v,lights,4).area());
 lights[4]={0,0,0,1}; // Full direct coverage, zero glow.
 lights[5]={0,0,10,1};
 sigma[0][0]=1;sigma[4][0]=-0.f;sigma[5][0]=1e-20f;
 Rect fog[2]{},direct[1]{};
 pairedBatchRects<4>(v,lights,6,fog,direct,&sigma);
 Bounds center;add(v,lights[5].data(),center);
 assert(!fog[0].area()&&same(fog[1],rect(v,center))&&fog[1].area()>0);
 assert(direct[0].area()==960*540);
 // Padding keeps a light just beyond the mathematical frustum.
 const float edge[4]={10.02f,0,10,.001f};
 Bounds padded;add(v,edge,padded);assert(rect(v,padded).area());
}
int main(){regressions();std::mt19937 random(72841);unsigned cases=0;
 for(unsigned iteration=0;iteration<12000;++iteration){
  float iv[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},p[3]={.7f,1.1f,1};
  iv[12]=float(int(random()%40000)-20000);iv[13]=float(int(random()%40000)-20000);iv[14]=float(int(random()%40000)-20000);
  auto v=view(iv,p,.1f,3.5f,iteration%2?137:128,iteration%2?79:96);if(iteration%29==0)v.valid=false;
  std::array<std::array<float,4>,136> positions;const unsigned count=iteration%137;
  for(unsigned i=0;i<count;++i){for(unsigned k=0;k<3;++k)positions[i][k]=iv[12+k]+float(int(random()%1000)-500);positions[i][3]=float(random()%200);if(iteration%31==0&&i==count/2)positions[i][0]=std::numeric_limits<float>::quiet_NaN();}
  Rect fog[34]{},direct[17]{};pairedBatchRects<4>(v,positions,count,fog,direct);
  for(unsigned first=0;first<count;first+=4){std::array<std::array<float,4>,4> b{};unsigned n=std::min(4u,count-first);std::copy_n(positions.begin()+first,n,b.begin());assert(same(fog[first/4],batchRect(v,b,n)));}
  for(unsigned first=0;first<count;first+=8){std::array<std::array<float,4>,8> b{};unsigned n=std::min(8u,count-first);std::copy_n(positions.begin()+first,n,b.begin());assert(same(direct[first/8],batchRect(v,b,n)));}
  std::array<std::array<float,4>,136> sigma{};
  const float values[]={0,-0.f,.001f,-1.f,std::numeric_limits<float>::quiet_NaN()};
  for(unsigned i=0;i<count;++i)sigma[i][0]=values[(i+iteration)%5];
  Rect filtered[34]{},all[17]{};pairedBatchRects<4>(v,positions,count,filtered,all,&sigma);
  for(unsigned first=0;first<count;first+=4){
   Bounds expected;
   for(unsigned i=first;i<count&&i<first+4;++i)if(sigma[i][0]!=0)add(v,positions[i].data(),expected);
   assert(same(filtered[first/4],rect(v,expected)));
   assert(same(all[first/8],direct[first/8]));
  }
  ++cases;
 }
 std::printf("LIGHT_SCISSOR_PAIRS_PASS cases=%u exactRects=1 timings=0\n",cases);
}
