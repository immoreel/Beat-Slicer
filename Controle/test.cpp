// Build from Controle: c++ -std=c++17 -O2 test.cpp -o /tmp/bs5-test && /tmp/bs5-test
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <algorithm>
#include <cstdlib>
#include "../Software/BeatSlicerV5/Storage.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace bs;
struct Memory {
  unsigned char data[4096]{};
  void get(int a,Record &r) {assert(a+sizeof(r)<=sizeof(data));memcpy(&r,data+a,sizeof(r));}
  void update(int a,uint8_t v){assert(a>=256 && a<4096);data[a]=v;}
};
static int16_t pcm[MAX_FRAMES];
// Meet de PCM-uitvoer van twee pulsen van 600 us met 1200 us tussen de starts.
// Slice 1 is positief, slice 16 negatief en alle andere slices zijn stil.
static void rapidPair(Source src,Mode mode,uint32_t base,unsigned phase){
 constexpr unsigned block=128, blocks=4, spacing=1200;
 Player p;
 p.sample={pcm,pcm+BANK,LOWEST};
 p.selector.seed=60;  // Random kiest hiermee eerst index 0 en dan 15.
 int16_t out[block*blocks]{};
 unsigned next=0;
 for(unsigned b=0;b<blocks;++b){
  const unsigned now=(uint64_t(b)*block*1000000+RATE/2)/RATE;
  while(next<4){
   const unsigned t=phase+next*spacing/2;
   const bool high=next%2==0;
   // Simuleer een 50 us timer. De ADC is op de volgende tick klaar.
   const bool adc=high && src!=Random;
   const unsigned hold=adc && src==Cv ? 150 : 0;
   const unsigned ready=((t+hold+49)/50)*50+(adc?50:0);
   if(ready>now)break;
   const uint16_t raw=next==2 && src!=Random ? (src==Cv?CV_MAX:POT_MAX) : 0;
   assert(p.events.push({base+t,raw,mode,src,high}));
   ++next;
  }
  p.render(out+b*block,block,base+now);
 }
 // Onafhankelijke verwachting in samples vanaf het begin van de opname.
 const unsigned delay=src==Cv?3300:3100;
 auto slot=[](unsigned us){return unsigned((uint64_t(us)*RATE+500000)/1000000);};
 const unsigned a=slot(phase+delay), b=slot(phase+spacing+delay);
 assert(b+48<=block*blocks);
 unsigned first=block*blocks,secondFull=block*blocks,positive=0,negative=0;
 for(unsigned i=0;i<block*blocks;++i){
  if(out[i] && first==block*blocks)first=i;
  if(out[i]==-12000 && secondFull==block*blocks)secondFull=i;
  if(i>=a && i<b && out[i]>3000)++positive;
  // Na de 22 samples van de crossfade moet de tweede slice zelf klinken.
  if(i>=b+22 && i<b+48 && out[i]<-3000)++negative;
 }
 if(positive<8 || negative<8){
  fprintf(stderr,"%s mode=%u base=%u phase=%u us: starts=%u, PCM slice 1=%u, slice 16=%u (min 8 per slice)\n",
          src==Cv?"CV":src==Pot?"POT":"Random",unsigned(mode),base,phase,p.starts,positive,negative);
  std::exit(1);
 }
 // De eerste fade-sample is nul. Afgeronde bloktijden kunnen 1 sample schelen.
 assert(first>=a && first<=a+2);
 // Na 22 fade-samples bereikt slice 16 voor het eerst volle sterkte.
 assert(secondFull>=b+21 && secondFull<=b+23);
 assert(out[a+24]==12000 && out[b+24]==-12000);
 Edge pending;
 assert(next==4 && !p.events.peek(pending) && p.starts==2 && !p.held && p.index==15);
}
static void rapidTriggers(){
 std::fill_n(pcm,LOWEST,0);
 std::fill_n(pcm,LOWEST/COUNT,12000);
 std::fill_n(pcm+LOWEST-LOWEST/COUNT,LOWEST/COUNT,-12000);
 for(auto src:{Pot,Random,Cv}){
  unsigned cases=0;
  for(auto mode:{Shot,Gated,Loop}){
   for(uint32_t base:{100000u,0xfffffb00u}){
    for(unsigned phase=0;phase<=2902;++phase){
     rapidPair(src,mode,base,phase);
     ++cases;
    }
   }
  }
  assert(renderDelay(src)==(src==Cv?3300:3100));
  printf("%s: %u trigger pairs, PCM slices 1 + 16, timing %d us OK\n",
         src==Cv?"CV":src==Pot?"POT":"Random",cases,renderDelay(src));
 }
 assert(HOLD_POT_US==0 && HOLD_CV_US==150);
}
int main(){
 unsigned tests=0;
 for(unsigned frames:{LOWEST,LOWEST+9,44100u,88200u,196607u,196608u,196609u,MAX_FRAMES}){
  Sample s{pcm,pcm+BANK,frames};
  unsigned at=0;
  for(int i=0;i<16;++i){
   auto base=bounds(s,i,{});
   assert(base.first==at);at=base.end;
   for(int off:{-32768,-200,0,500,32767})for(int l:{0,1,345,65535}){
    auto b=bounds(s,i,{int16_t(off),uint16_t(l)});
    assert(b.first<b.end && b.end<=frames && b.fade>0 && b.fade*2<=b.end-b.first);
    tests++;
   }
  }
  assert(at==frames);
 }
 printf("%u trim combinations, contiguous slice boundaries OK\n",tests);
 for(auto src:{Cv,Pot}){
  int top=src==Cv?CV_MAX:POT_MAX;
  for(int dir:{-1,1}){
   Selector sel;unsigned mask=0;
   for(int i=0;i<=top;i++){
    unsigned x=dir==1?i:top-i;
    mask|=1u<<sel.select({0,uint16_t(x),Shot,uint8_t(src),true});
   }
   assert(mask==65535);
  }
  Selector sel;
  assert(sel.select({0,0,Shot,uint8_t(src),true})==0);
  assert(sel.select({0,1023,Shot,uint8_t(src),true})==15);
 }
 Selector randSel;unsigned mask=0;
 for(int k=0;k<1024;k++)mask|=1u<<randSel.select({0,0,Shot,Random,true});
 assert(mask==65535);puts("POT, CV (0 V included), random: all 16 slices OK");
 for(auto &x:pcm)x=12345;
 for(unsigned frames:{LOWEST,44100u,MAX_FRAMES}){
  Player p;p.sample={pcm,pcm+BANK,frames};
  for(unsigned k=0;k<16;k++){
   p.event({0,uint16_t(k*64+32),Shot,Pot,true});
   assert(p.active && p.index==k);int n=p.sample.size(k);
   p.event({1,0,Shot,Pot,false});
   for(int j=0;j<n;j++){
    int y=p.tick();if(!j||j==n-1)assert(y==0);
    if(j==n/2)assert(y==12345);
   }
   assert(!p.active);
   p.event({2,0,Gated,Cv,true});
   for(unsigned j=0;j<=p.span.fade;++j)p.tick();
   p.event({3,0,Gated,Cv,false});unsigned tail=p.span.fade;
   while(tail--)p.tick();
   assert(!p.active);
   p.event({4,0,Loop,Cv,true});
   for(int j=0;j<p.sample.size(0)*4;++j)p.tick();
   assert(p.active&&p.position==0);
   p.event({5,0,Loop,Cv,false});
   for(int j=0;j<p.sample.size(0);++j)p.tick();
   assert(!p.active);
  }
 }
 puts("One Shot, Gated, Loop, fades, split RAM OK");
 rapidTriggers();
 Ring<64> q;Edge e;
 for(int i=0;i<63;i++)assert(q.push({unsigned(i),0,Shot,Pot,true}));
 assert(!q.push({}));
 for(int i=0;i<63;i++){assert(q.peek(e)&&e.time==unsigned(i));q.pop();}
 assert(!q.peek(e));puts("FIFO ordering and overflow OK");
 Memory mem;Player p;p.sample={pcm,pcm+BANK,44100};
 bool cv=false;Journal<Memory> j(mem);
 assert(!j.load(888,p,cv));p.trims[4]={-80,3100};j.begin(p,true);
 while(j.busy())j.advance();
 p.trims[4]={150,2100};j.begin(p,false);
 for(unsigned i=0;i<=sizeof(Record);++i){
  Journal<Memory> reload(mem);Player x;x.sample=p.sample;
  assert(reload.load(888,x,cv)&&cv&&x.trims[4].offset==-80);j.advance();
 }
 Journal<Memory> finalStore(mem);
 assert(finalStore.load(888,p,cv)&&!cv&&p.trims[4].offset==150);
 mem.data[j.address(j.current)+30]^=1;
 Journal<Memory> fallback(mem);
 assert(fallback.load(888,p,cv)&&p.trims[4].offset==-80);
 Journal<Memory> other(mem);assert(!other.load(999,p,cv));
 puts("EEPROM recovery, sample ID, source persistence and checksum OK");
}
