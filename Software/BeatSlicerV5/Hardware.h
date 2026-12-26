#pragma once
#include <Arduino.h>
#include <Audio.h>
#include <Wire.h>
#include <SD.h>
#include <EEPROM.h>
#include <Encoder.h>
#include <U8g2lib.h>
#include <IntervalTimer.h>
#include "Storage.h"

namespace bs {
constexpr int gatePin=0, encSw=1, modeA=2, rndPin=3, encA=4, encB=5, modeB=17;
constexpr int potPin=A0, cvPin=A2;
constexpr int encoderSteps=4;
static_assert(AUDIO_BLOCK_SAMPLES==128,"Gebruik de standaard Teensy audioblokgrootte");
DMAMEM int16_t ram2[BANK];
int16_t ram1[MAX_FRAMES-BANK];
Player engine;
Journal<decltype(EEPROM)> store(EEPROM);
Ring<64> edges;
std::atomic<unsigned> uiBits{0}, dropped{0}, audioMiss{0};
std::atomic<bool> panicStop{false};
IntervalTimer sampler;
Encoder encoder(encA,encB);
U8G2_SSD1309_128X64_NONAME2_F_HW_I2C oled(U8G2_R0,U8X8_PIN_NONE);
bool useCV=false,randomOn=false,editLength=false,dirty=false;
uint32_t editedAt=0,savedAt=0;
long encoderBase=0;
int selectedMode=Shot;

struct View {unsigned slice,progress;bool playing;};
View view{};
class SlicerStream : public AudioStream {
public:
  SlicerStream():AudioStream(0,nullptr){}
  void update() override {
    auto block=allocate();
    if(!block){++audioMiss;return;}
    uint32_t now=micros();
    if(panicStop.exchange(false)){
      Edge e;while(engine.events.peek(e))engine.events.pop();
      engine.active=false;engine.held=false;
    }
    engine.render(block->data,AUDIO_BLOCK_SAMPLES,now);
    view.slice=engine.index;view.playing=engine.active;
    view.progress=engine.active?126u*(engine.position-engine.span.first)/(engine.span.end-engine.span.first):0;
    transmit(block);release(block);
  }
} stream;
AudioOutputI2S i2s;
AudioConnection left(stream,0,i2s,0),right(stream,0,i2s,1);
AudioControlSGTL5000 codec;
void errorScreen(const char *msg){
  Serial.println(msg);oled.clearBuffer();oled.setFont(u8g2_font_6x10_tf);
  oled.drawStr(0,17,"BEAT SLICER 5 / FOUT");oled.drawStr(0,37,msg);oled.sendBuffer();
  for(;;)delay(500);
}
uint32_t loadRaw(){
  if(!SD.begin(BUILTIN_SDCARD))errorScreen("SD niet gevonden");
  File file=SD.open("loop.raw",FILE_READ);
  if(!file || file.isDirectory())errorScreen("loop.raw ontbreekt");
  uint64_t bytes=file.size();
  if(bytes%2 || bytes<2u*LOWEST)errorScreen("Ongeldige lengte");
  if(bytes>2u*MAX_FRAMES)errorScreen("Te lang: max 5.57 s");
  uint32_t key=2166136261u;
  for(unsigned i=0;i<bytes;){
    unsigned want=uint32_t(bytes)-i;
    if(want>4096)want=4096;
    auto ptr=i<2*BANK?reinterpret_cast<uint8_t*>(ram2)+i:reinterpret_cast<uint8_t*>(ram1)+(i-2*BANK);
    if(file.read(ptr,want)!=want)errorScreen("Leesfout loop.raw");
    key=hashBytes(key,ptr,want);i+=want;
  }
  file.close();engine.sample={ram2,ram1,uint32_t(bytes/2)};
  return key;
}
void overflow(){++dropped;panicStop.store(true);}
void onGate(){
  const uint32_t t=micros();
  const bool high=digitalReadFast(gatePin);
  const unsigned u=uiBits.load(std::memory_order_relaxed);
  if(!edges.push({t,0,uint8_t(u&3),uint8_t(u>>2),high}))overflow();
}
// De enige ADC-gebruiker na setup. A0 = ADC1_IN7, A2 = ADC1_IN12 op T4.1.
// Een omzetting start pas na de insteltijd van de CV. Geen yield() of wachten in een ISR.
void sampleEdge(){
  static bool waiting=false;
  static uint32_t started=0;
  static Edge e{};
  const uint32_t now=micros();
  if(waiting){
    if(!(ADC1_HS & ADC_HS_COCO0)){
      if(now-started<400)return;
      waiting=false;edges.pop();overflow();return;
    }
    e.raw=uint16_t(ADC1_R0);waiting=false;
  } else {
    if(!edges.peek(e))return;
    if(e.high && e.source!=Random){
      const uint32_t hold=e.source==Cv?HOLD_CV_US:HOLD_POT_US;
      if(now-e.time<hold)return;
      started=now;waiting=true;
      ADC1_HC0=e.source==Cv?12:7;
      return;
    }
  }
  edges.pop();
  if(!engine.events.push(e))overflow();
}
struct Button {
  bool stable=false,prev=false;
  uint32_t changed=0,down=0;
  int update(bool level,uint32_t now){
    if(level!=prev){prev=level;changed=now;}
    if(level==stable || now-changed<20)return 0;
    stable=level;
    if(stable){down=now;return 0;}
    return now-down>=600?2:1;
  }
} randomKey,trimKey;
int readMode(){return int(!digitalRead(modeA))+int(!digitalRead(modeB));}
void publish(){
  unsigned source=randomOn?Random:(useCV?Cv:Pot);
  uiBits.store(unsigned(selectedMode)|(source<<2));
}
void startHardware(){
  Serial.begin(115200);
  pinMode(encSw,INPUT_PULLUP);pinMode(rndPin,INPUT);
  pinMode(modeA,INPUT_PULLUP);pinMode(modeB,INPUT_PULLUP);pinMode(gatePin,INPUT);
  oled.setBusClock(400000);oled.begin();Wire.setClock(400000);
  oled.clearBuffer();oled.setFont(u8g2_font_6x10_tf);
  oled.drawStr(0,22,"BEAT SLICER 5.0");oled.drawStr(0,39,"SD  /  loop.raw");oled.sendBuffer();
  uint32_t key=loadRaw();
  store.load(key,engine,useCV);
  analogReadResolution(10);analogReadAveraging(4);
  uint32_t entropy=uint32_t(analogRead(potPin))<<12;
  entropy^=analogRead(cvPin);
  engine.selector.seed=(entropy^micros()^key)|1u;
  encoderBase=encoder.read();selectedMode=readMode();publish();
  AudioMemory(16);
  if(!codec.enable())errorScreen("Audio Shield / I2C");
  codec.lineOutLevel(13);codec.muteHeadphone();
  Wire.setClock(400000);
  if(!sampler.begin(sampleEdge,50))errorScreen("Timer niet gestart");
  sampler.priority(96);
  attachInterrupt(digitalPinToInterrupt(gatePin),onGate,CHANGE);
  Serial.printf("BS5  %lu samples  id=%08lx\n",(unsigned long)engine.sample.frames,(unsigned long)key);
}
void draw(const View &v,uint32_t now){
  char line[32];const char *m=selectedMode==Shot?"SHOT":selectedMode==Gated?"GATE":"LOOP";
  unsigned k=v.slice;
  oled.clearBuffer();oled.setFont(u8g2_font_6x10_tf);
  snprintf(line,sizeof(line),"%02u/16  %s  %s",k+1,m,randomOn?"RND":(useCV?"CV":"POT"));
  oled.drawStr(0,9,line);oled.drawFrame(0,13,128,5);
  if(v.progress)oled.drawBox(1,14,v.progress,3);
  const Trim t=engine.trims[k];
  snprintf(line,sizeof(line),"%c Start  %+d",editLength?' ':'>',int(t.offset));oled.drawStr(0,29,line);
  snprintf(line,sizeof(line),"%c Lengte %u",editLength?'>':' ',unsigned(t.length?t.length:engine.sample.size(k)));
  oled.drawStr(0,40,line);
  for(unsigned i=0;i<16;++i){
    if(i==k)oled.drawBox(i*8,44,6,6);
    else {
      oled.drawFrame(i*8,44,6,6);
      if(engine.trims[i].offset||engine.trims[i].length)oled.drawBox(i*8+2,46,2,2);
    }
  }
  if(dropped.load()||audioMiss.load())snprintf(line,sizeof(line),"! gate %u audio %u",dropped.load(),audioMiss.load());
  else snprintf(line,sizeof(line),"%s",dirty||store.busy()?"Opslaan na pauze":(savedAt && now-savedAt<1200?"Opgeslagen":"RND lang: POT/CV"));
  oled.drawStr(0,62,line);
}
void serviceUI(){
  uint32_t now=millis();
  static uint32_t modeChanged=0;
  static int lastMode=-1;
  int rawMode=readMode();
  if(rawMode!=lastMode){lastMode=rawMode;modeChanged=now;}
  if(now-modeChanged>=10)selectedMode=rawMode;
  int rnd=randomKey.update(digitalRead(rndPin),now);
  if(rnd==1)randomOn=!randomOn;
  if(rnd==2){randomOn=false;useCV=!useCV;dirty=true;editedAt=now;}
  publish();
  AudioNoInterrupts();View v=view;AudioInterrupts();
  int key=trimKey.update(digitalRead(encSw)==LOW,now);
  if(key==1)editLength=!editLength;
  long clicks=(encoder.read()-encoderBase)/encoderSteps;
  if(clicks || key==2){
    encoderBase+=clicks*encoderSteps;
    const unsigned k=v.slice;
    int n=engine.sample.size(k),step=bound(n/200,1,n);
    int delta=bound(clicks,-1024,1024)*step;
    Trim t=engine.trims[k];
    if(key==2)t=Trim{};
    else if(editLength){
      int len=bound(int(t.length?t.length:n)+delta,n/10,n*3/2);
      t.length=len==n?0:len;
    }else t.offset=bound(int(t.offset)+delta,-n*3/10,n*3/10);
    AudioNoInterrupts();engine.trims[k]=t;AudioInterrupts();
    editedAt=now;dirty=true;
  }
  static uint32_t busyAt=0;
  if(v.playing || digitalReadFast(gatePin))busyAt=now;
  if(now-busyAt>180){
    if(dirty && !store.busy() && now-editedAt>=3000){
      store.begin(engine,useCV);dirty=false;
    }
    if(store.advance())savedAt=now;
  }
  // 16 bytes aan pixels per transactie. Audio en gate werken onafhankelijk.
  static unsigned tile=128;
  static uint32_t frameTime=0;
  if(tile==128 && now-frameTime>=65){draw(v,now);frameTime=now;tile=0;}
  if(tile<128){oled.updateDisplayArea(tile%16,tile/16,2,1);tile+=2;}
}
}
