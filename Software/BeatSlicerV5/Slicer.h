#pragma once
#include <stdint.h>
#include <atomic>

// Onafhankelijk van Arduino. Eén schrijver en één lezer per wachtrij.
namespace bs {
constexpr unsigned COUNT=16, RATE=44100, MAX_FRAMES=240*1024, BANK=192*1024;
constexpr unsigned LOWEST=COUNT*256;  // 25 frames ook bij de kortste trim
constexpr int POT_MAX=1023, CV_MAX=870; // 10 V * 39/139 / 3.3 * 1023
// CV kan tegelijk met de gate veranderen. Lees de pot op de eerste timertick.
// Random gebruikt geen ADC.
constexpr int HOLD_CV_US=150;
constexpr int HOLD_POT_US=0;
// Geplande positie in de audiostream vanaf de flank, inclusief ADC-tijd.
// Reserveer één blok (128 samples bij 44,1 kHz = 2902,5 us) plus de
// aanlevertijd en marge. Zo behouden snelle flanken hun onderlinge afstand.
constexpr int RENDER_CV_US=3300;
constexpr int RENDER_FAST_US=3100;
enum Mode : uint8_t { Shot, Gated, Loop };
enum Source : uint8_t { Pot, Cv, Random };
inline int renderDelay(uint8_t source){return source==Cv?RENDER_CV_US:RENDER_FAST_US;}
inline int bound(int x,int a,int b){return x<a?a:(x>b?b:x);}
inline uint32_t hashBytes(uint32_t h,const uint8_t* p,unsigned n) {
  while(n--) h=(h ^ *p++)*16777619u;
  return h;
}
struct Sample {
  const int16_t *lo=nullptr,*hi=nullptr;
  uint32_t frames=0;
  int16_t at(unsigned i) const {return i<BANK?lo[i]:hi[i-BANK];}
  unsigned cut(int i)const{return frames*unsigned(i)/COUNT;}
  int size(int i)const{return int(cut(i+1)-cut(i));}
};
struct Trim { int16_t offset=0; uint16_t length=0; }; // nul = volledige slice
struct Bounds {unsigned first,end,fade;};
inline Trim limitTrim(Trim t,int n) {
  int d=n*3/10;
  t.offset=bound(t.offset,-d,d);
  if(t.length)t.length=bound(t.length,n/10,n*3/2);
  return t;
}
inline Bounds bounds(const Sample &s,int k,Trim t) {
  int n=s.size(k);
  t=limitTrim(t,n);
  unsigned a=bound(int(s.cut(k))+t.offset,0,s.frames-1);
  unsigned b=bound(int(a)+(t.length?int(t.length):n),a+1,s.frames);
  return {a,b,unsigned(bound(bound(int(b-a)/50,22,4410),1,(b-a)/2))};
}
struct Edge {uint32_t time; uint16_t raw; uint8_t mode,source; bool high;};
template<unsigned N> class Ring {
  static_assert((N&(N-1))==0,"power of two");
  Edge data[N];
  std::atomic<unsigned> wr{0},rd{0};
public:
  bool push(Edge e) {
    unsigned i=wr.load(std::memory_order_relaxed),next=(i+1)&(N-1);
    if(next==rd.load(std::memory_order_acquire))return false;
    data[i]=e;wr.store(next,std::memory_order_release);return true;
  }
  bool peek(Edge &e)const {
    unsigned i=rd.load(std::memory_order_relaxed);
    if(i==wr.load(std::memory_order_acquire))return false;
    e=data[i];return true;
  }
  void pop(){rd.store((rd.load(std::memory_order_relaxed)+1)&(N-1),std::memory_order_release);}
};
struct Selector {
  int prev=-1,source=-1;
  uint32_t seed=0x9e3779b9;
  int select(Edge e){
    if(e.source==Random) {
      source=Random;
      seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;
      return seed>>28;
    }
    const int full=e.source==Cv?CV_MAX:POT_MAX;
    int x=bound(e.raw,0,full);
    int k=x*16/(full+1);
    if(e.source==source && k!=prev){
      constexpr int margin=3;
      if(x*16>=prev*(full+1)-margin*16 && x*16<(prev+1)*(full+1)+margin*16)k=prev;
    }
    source=e.source;prev=k;return k;
  }
};
struct Player {
  Sample sample;
  Trim trims[COUNT]{};
  Selector selector;
  Ring<64> events;
  // De audio-interrupt is de enige schrijver van de afspeelstatus.
  unsigned index=0,position=0,release=0,starts=0;
  Bounds span{0,0,1};
  bool active=false,held=false;
  uint8_t mode=Shot;
  int last=0,carry=0;
  unsigned blend=0;
  void event(Edge e){
    held=e.high;
    if(!held){
      if(active && mode==Gated && !release)release=span.fade;
      return;
    }
    carry=last;blend=active?22:0;
    index=selector.select(e);mode=e.mode;
    span=bounds(sample,index,trims[index]);
    position=span.first;release=0;active=true;++starts;
  }
  int16_t tick(){
    if(!active)return last=0;
    const unsigned age=position-span.first,remain=span.end-position-1;
    unsigned gain=span.fade;
    if(age<gain)gain=age;
    if(remain<gain)gain=remain;
    if(release && release-1<gain)gain=release-1;
    int y=int(sample.at(position))*int(gain)/int(span.fade);
    if(blend) {
      y=(y*(22-int(blend))+carry*int(blend))/22;--blend;
    }
    ++position;
    if(release && --release==0)active=false;
    if(position==span.end){
      if(active && mode==Loop && held)position=span.first;
      else active=false;
    }
    last=active?y:0;
    return int16_t(last);
  }
  void render(int16_t *out,unsigned count,uint32_t now) {
    // Zet verschillen in microseconden om naar posities in dit audioblok.
    // Het 32-bit verschil blijft ook bij het omlopen van micros() geldig.
    unsigned cursor=0;
    Edge e;
    while(events.peek(e)){
      int32_t delta=int32_t(e.time+renderDelay(e.source)-now);
      if(delta>10000)break;
      int slot=delta<=0?0:int((int64_t(delta)*RATE+500000)/1000000);
      if(slot>=int(count))break;
      while(cursor<unsigned(slot))out[cursor++]=tick();
      events.pop();event(e);
    }
    while(cursor<count)out[cursor++]=tick();
  }
};
}
