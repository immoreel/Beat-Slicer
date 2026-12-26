#pragma once
#include "Slicer.h"
#include <stddef.h>
// Elke sample heeft twee records. De vorige kopie blijft geldig bij spanningsuitval.
// Oude v4-gegevens op adres 0..130 blijven ongemoeid.
namespace bs {
struct Record {
  uint32_t version=0x42530501u, key=0, seq=0, source=Pot;
  Trim trims[COUNT]{};
  uint32_t check=0;
  uint32_t checksum()const {
    return hashBytes(2166136261u,reinterpret_cast<const uint8_t*>(this),offsetof(Record,check));
  }
  bool valid()const{return version==0x42530501u && source<=Cv && checksum()==check;}
};
template<class Store> struct Journal {
  static constexpr int base=256,slots=8;
  Store &mem;
  int current=-1,target=-1,step=-1;
  uint32_t seq=0,key=0;
  Record pending;
  Journal(Store &m):mem(m){}
  int address(int i){return base+int(sizeof(Record))*i;}
  bool load(uint32_t id,Player &p,bool &cv) {
    key=id;int empty=-1;uint32_t oldest=~0u;int candidate=0;
    for(int i=0;i<slots;i+=2){
      uint32_t latest=0;
      for(int j=i;j<i+2;++j){
        Record r;mem.get(address(j),r);
        if(!r.valid())continue;
        if(r.seq>seq)seq=r.seq;
        if(r.seq>latest)latest=r.seq;
        if(r.key==key && (current<0 || r.seq>pending.seq)){current=j;pending=r;}
      }
      if(!latest && empty<0)empty=i;
      if(latest<oldest){oldest=latest;candidate=i;}
    }
    if(current<0){target=empty>=0?empty:candidate;return false;}
    cv=pending.source==Cv;
    for(int k=0;k<16;k++)p.trims[k]=limitTrim(pending.trims[k],p.sample.size(k));
    target=current^1;return true;
  }
  bool busy()const{return step>=0;}
  void begin(const Player &p,bool cv){
    pending.key=key;pending.seq=++seq;pending.source=cv?Cv:Pot;
    for(int k=0;k<16;k++)pending.trims[k]=p.trims[k];
    pending.check=pending.checksum();step=0;
  }
  // Hoogstens één gewijzigde byte per stap. Versiebyte als laatste vastleggen.
  bool advance(){
    if(step<0)return false;
    int a=address(target);
    auto bytes=reinterpret_cast<const uint8_t*>(&pending);
    if(step==0)mem.update(a,0);
    else if(step<int(sizeof(Record)))mem.update(a+step,bytes[step]);
    else {mem.update(a,bytes[0]);current=target;target^=1;step=-1;return true;}
    ++step;return false;
  }
};
}
