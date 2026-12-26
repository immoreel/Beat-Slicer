// ================================================================
//  EURORACK BEAT SLICER v4.2 — Teensy 4.1 + Audio Shield (SGTL5000)
//
//  v4.2 = v4.1 aangepast aan de al geroute PCB (geen PCB-wijziging):
//    - Random-knop: schakelt naar +3.3V met R6 pull-down → gedrukt = HIGH
//    - MODE_B blijft pin 15 (volumepot op Audio Shield NIET solderen)
//    - Toggle: beide commons met een brugje op de schakelaar zelf naar
//      pad 1 van JSW2; pole 1 throw B → pad 2, pole 2 throw B → pad 3
//
//  v4.1 = code-review fixes op v4:
//    [1] Gate-ISR: één handler op CHANGE (twee attachInterrupt-calls
//        op dezelfde pin overschreven elkaar → gate werkte niet)
//    [2] Toggle: beide poles van de DPDT gebruikt, firmware telt
//        LOW-pinnen (fabrikant-onafhankelijk)
//    [3] Random-knop: naar GND met INPUT_PULLUP, flankdetectie
//        (toggelde elke 50 ms bij ingedrukt houden)
//    [4] Audio-queue volledig bijvullen per loop + I²C op 400 kHz
//        (display-update kon de queue laten leeglopen)
//    [5] (v4.1) MODE_B 15→16 — in v4.2 teruggedraaid, zie boven
//    [6] Display-driver SSD1309 2.42"
//    [7] lineOutLevel(13) voor maximaal uitgangsniveau (~3 Vpp)
//    [8] randomSeed, ongebruikte includes weg, isPlaying eerder uit
//        in GATED-modus, CV-bereik instelbaar (CV_ADC_MAX)
//
//  Hardware pins:
//    Pin 0   Gate-ingang (interrupt CHANGE) + beschermingscircuit
//    Pin 1   Encoder SW (drukknop, INPUT_PULLUP → naar GND)
//    Pin 2   Toggle MODE_A (pole 1, throw B)
//    Pin 3   Random-knop (naar +3.3V, R6 10k pull-down → gedrukt = HIGH)
//    Pin 4   Encoder CLK (A-kanaal)
//    Pin 5   Encoder DT  (B-kanaal)
//    Pin 15  Toggle MODE_B (pole 2, throw B) — volumepot Shield niet solderen!
//    A0      Potmeter 1 — slice-selectie
//    A2      CV-ingang slice-selectie (0–3.25V via 56k/27k deler)
//
//  Toggle DPDT On-On-On (1M series) — BEIDE poles gebruiken:
//    Pole 1 common ─┬→ JSW2 pad 1 (GND)   ← brugje tussen beide commons
//    Pole 2 common ─┘                        op de schakelaar zelf
//    Pole 1 throw B → JSW2 pad 2 → Pin 2  (+R7 pull-up)
//    Pole 2 throw B → JSW2 pad 3 → Pin 15 (+R8 pull-up)
//    Throw A van beide poles → niet verbonden
//
//    Boven  : beide HIGH        → ONE SHOT
//    Midden : één van beide LOW → GATED
//    Onder  : beide LOW         → LOOP
//    (welke pole in de middenstand omklapt verschilt per merk;
//     de firmware telt daarom alleen het aantal LOW-pinnen)
// ================================================================

#include <Audio.h>
#include <Wire.h>
#include <SD.h>
#include <EEPROM.h>
#include <Encoder.h>
#include <U8g2lib.h>

// ── Configuratie ──────────────────────────────────────────────
#define SAMPLE_FILENAME  "loop.raw"
#define NUM_SLICES       16

#define GATE_PIN         0
#define ENC_SW_PIN       1
#define MODE_A_PIN       2    // Toggle pole 1 throw B
#define RND_BTN_PIN      3
#define ENC_CLK_PIN      4
#define ENC_DT_PIN       5
#define MODE_B_PIN       15   // Toggle pole 2 throw B (volumepot Shield niet solderen)
#define POT_SLICE_PIN    A0
#define CV_PIN           A2
#define CV_THRESHOLD     30

// CV-bereik: ADC-waarde die overeenkomt met slice 15.
// 1023 = volledig 0–10V bereik (56k/27k deler → 10V ≈ 3.25V).
// Heb je een 0–5V sequencer, zet dan CV_ADC_MAX op ~500.
#define CV_ADC_MAX       1023

// Fine-tune grenzen
#define TRIM_START_RANGE  0.30f   // ±30% (v3 was ±40%, per feedback verlaagd)
#define TRIM_LEN_MIN      0.10f
#define TRIM_LEN_MAX      1.50f

// Dynamische fades — proportioneel aan slicelengte
// Attack en release = FADE_PCT % van de fineLen, met min/max begrenzing
#define FADE_PCT          0.02f   // 2% van slicelengte
#define FADE_MIN_SAMPLES  22UL    // minimaal 0.5ms
#define FADE_MAX_SAMPLES  4410UL  // maximaal 100ms

// CV hysteresis — deadband in ADC-eenheden (0–1023)
// Voorkomt flipperen als CV op een slice-grens zweeft
#define CV_HYSTERESIS     25      // ~1.5 slices breedte als marge

// EEPROM
#define EEPROM_MAGIC_0  'B'
#define EEPROM_MAGIC_1  'S'
#define EEPROM_VERSION  2         // versie verhoogd voor v4
#define EEPROM_BASE     0
#define AUTOSAVE_MS     3000

// ── Playback-modus ────────────────────────────────────────────
enum PlayMode { ONE_SHOT, GATED, LOOP };
PlayMode currentMode = ONE_SHOT;

// ── Sample-buffer ─────────────────────────────────────────────
#define MAX_SAMPLES      (240UL * 1024UL)
DMAMEM int16_t sampleBuffer[MAX_SAMPLES];

// ── Audio ─────────────────────────────────────────────────────
AudioPlayQueue       queue;
AudioEnvelope        envelope;
AudioOutputI2S       i2sOut;
AudioControlSGTL5000 sgtl5000;
AudioConnection patchCord1(queue,    0, envelope, 0);
AudioConnection patchCord2(envelope, 0, i2sOut,   0);
AudioConnection patchCord3(envelope, 0, i2sOut,   1);

// ── OLED ──────────────────────────────────────────────────────
U8G2_SSD1309_128X64_NONAME2_F_HW_I2C display(U8G2_R0, U8X8_PIN_NONE);  // 2.42" SSD1309
// U8G2_SSD1306_128X64_NONAME_F_HW_I2C display(U8G2_R0, U8X8_PIN_NONE); // 0.96" SSD1306
// U8G2_SH1106_128X64_NONAME_F_HW_I2C  display(U8G2_R0, U8X8_PIN_NONE); // 0.96" SH1106

// ── Encoder ───────────────────────────────────────────────────
Encoder trimEnc(ENC_CLK_PIN, ENC_DT_PIN);
long    encPrevPos = 0;

// ── Sample metadata ───────────────────────────────────────────
uint32_t totalSamples = 0;
uint32_t sliceSamples = 0;
uint32_t ENC_STEP     = 1;

// ── Fine-tune per slice ───────────────────────────────────────
int32_t  startOffset[NUM_SLICES];
uint32_t lengthOverride[NUM_SLICES];

enum TrimMode { TRIM_START, TRIM_LEN };
TrimMode trimMode = TRIM_START;

// ── Playback state ────────────────────────────────────────────
volatile bool gateTriggered = false;
volatile bool gateHigh      = false;   // realtime gate-staat voor Gated/Loop
uint8_t  activeSlice        = 0;
uint32_t playPosition       = 0;
uint32_t playStart          = 0;       // beginpunt van huidige slice (voor Loop)
uint32_t playEnd            = 0;
bool     isPlaying          = false;
bool     releaseStarted     = false;
uint32_t releaseSamples     = 0;       // dynamisch berekend per slice

// ── CV state (hysteresis) ─────────────────────────────────────
int lastCvRaw    = -1;   // laatste ruwe ADC-waarde
uint8_t cvSlice  = 0;    // laatste stabiele CV-slice
bool    srcIsCV  = false;// bron van laatste trigger (voor display)

// ── Random ────────────────────────────────────────────────────
bool randomMode = false;

// ── Knop-state ────────────────────────────────────────────────
uint32_t encSwPressTime = 0;
bool     encSwHeld      = false;
uint32_t lastRndPress   = 0;
bool     rndWasDown     = false;   // flankdetectie random-knop
#define  DEBOUNCE_MS    50
#define  LONG_PRESS_MS  600

// ── EEPROM / auto-save ────────────────────────────────────────
uint32_t lastEncActivity = 0;
bool     pendingSave     = false;
bool     savedFlash      = false;
uint32_t savedFlashTime  = 0;
#define  SAVED_FLASH_MS 1200

// ================================================================
//  ISR
// ================================================================
// Eén ISR op CHANGE: Teensy heeft één ISR-slot per pin, dus twee
// attachInterrupt-calls (RISING + FALLING) overschrijven elkaar.
void FASTRUN gateISR() {
  bool hi = digitalReadFast(GATE_PIN);
  if (hi && !gateHigh) gateTriggered = true;   // stijgende flank
  gateHigh = hi;
}

// ================================================================
//  Hulpfuncties: dynamische fades + CV hysteresis
// ================================================================

// Bereken releaseSamples proportioneel aan de slicelengte.
uint32_t computeReleaseSamples(uint32_t fineLen) {
  uint32_t rel = (uint32_t)((float)fineLen * FADE_PCT);
  return constrain(rel, FADE_MIN_SAMPLES, FADE_MAX_SAMPLES);
}

// Stel envelope in met dynamische attack/release (in ms).
void applyDynamicEnvelope(uint32_t fineLen) {
  float ms = ((float)fineLen * FADE_PCT / 44100.0f) * 1000.0f;
  ms = constrain(ms, 0.5f, 100.0f);
  envelope.attack(ms);
  envelope.release(ms);
  envelope.hold(0);
  envelope.decay(0);
  envelope.sustain(1.0f);
}

// Lees DPDT On-On-On (beide poles, commons naar GND, throw B → pins).
// Boven: 0 pins LOW · Midden: 1 pin LOW · Onder: 2 pins LOW.
PlayMode readPlayMode() {
  int n = (digitalRead(MODE_A_PIN) == LOW) + (digitalRead(MODE_B_PIN) == LOW);
  if (n == 0) return ONE_SHOT;
  if (n == 1) return GATED;
  return LOOP;
}

// Lees CV met hysteresis. Geeft stabiele slice-index terug.
uint8_t readCVSlice(int cvRaw) {
  if (lastCvRaw < 0) {
    lastCvRaw = cvRaw;
    cvSlice   = (uint8_t)constrain(map(cvRaw, 0, CV_ADC_MAX, 0, NUM_SLICES - 1), 0, NUM_SLICES - 1);
    return cvSlice;
  }
  if (abs(cvRaw - lastCvRaw) > CV_HYSTERESIS) {
    lastCvRaw = cvRaw;
    cvSlice   = (uint8_t)constrain(map(cvRaw, 0, CV_ADC_MAX, 0, NUM_SLICES - 1), 0, NUM_SLICES - 1);
  }
  return cvSlice;
}

// Bereken play-grenzen voor de actieve slice (incl. fine-tune).
void computePlayBounds(uint8_t slice) {
  int32_t fineStartSigned = (int32_t)(slice * sliceSamples)
                            + startOffset[slice];
  if (fineStartSigned < 0) fineStartSigned = 0;
  playStart    = (uint32_t)fineStartSigned;
  if (playStart >= totalSamples) playStart = slice * sliceSamples;
  playPosition = playStart;

  uint32_t fineLen = (lengthOverride[slice] > 0)
                     ? lengthOverride[slice] : sliceSamples;
  playEnd = playStart + fineLen;
  if (playEnd > totalSamples) playEnd = totalSamples;

  releaseSamples = computeReleaseSamples(playEnd - playStart);
  applyDynamicEnvelope(playEnd - playStart);
}

// ================================================================
//  EEPROM
// ================================================================
void eepromSave() {
  EEPROM.write(EEPROM_BASE + 0, EEPROM_MAGIC_0);
  EEPROM.write(EEPROM_BASE + 1, EEPROM_MAGIC_1);
  EEPROM.write(EEPROM_BASE + 2, EEPROM_VERSION);
  for (int i = 0; i < NUM_SLICES; i++)
    EEPROM.put(EEPROM_BASE + 3  + i * 4, startOffset[i]);
  for (int i = 0; i < NUM_SLICES; i++)
    EEPROM.put(EEPROM_BASE + 67 + i * 4, lengthOverride[i]);
  Serial.println("EEPROM: opgeslagen.");
  savedFlash = true; savedFlashTime = millis();
}

bool eepromLoad() {
  if (EEPROM.read(EEPROM_BASE + 0) != EEPROM_MAGIC_0 ||
      EEPROM.read(EEPROM_BASE + 1) != EEPROM_MAGIC_1 ||
      EEPROM.read(EEPROM_BASE + 2) != EEPROM_VERSION) {
    Serial.println("EEPROM: geen geldige v4-data, start met nulwaarden.");
    return false;
  }
  for (int i = 0; i < NUM_SLICES; i++)
    EEPROM.get(EEPROM_BASE + 3  + i * 4, startOffset[i]);
  for (int i = 0; i < NUM_SLICES; i++)
    EEPROM.get(EEPROM_BASE + 67 + i * 4, lengthOverride[i]);
  Serial.println("EEPROM: geladen.");
  return true;
}

void clampAllTrimValues() {
  int32_t  maxOff = (int32_t)(TRIM_START_RANGE * (float)sliceSamples);
  uint32_t minLen = (uint32_t)(TRIM_LEN_MIN * (float)sliceSamples);
  uint32_t maxLen = (uint32_t)(TRIM_LEN_MAX * (float)sliceSamples);
  for (int i = 0; i < NUM_SLICES; i++) {
    startOffset[i]    = constrain(startOffset[i], -maxOff, maxOff);
    if (lengthOverride[i] > 0)
      lengthOverride[i] = constrain(lengthOverride[i], minLen, maxLen);
  }
}

void resetSliceTrim(uint8_t slice) {
  startOffset[slice]    = 0;
  lengthOverride[slice] = 0;
  pendingSave = true; lastEncActivity = millis();
}

// ================================================================
//  SETUP
// ================================================================
void setup() {
  Serial.begin(115200); delay(200);
  display.begin();
  Wire.setClock(400000);              // I²C 400 kHz: sendBuffer ~6 ms i.p.v. ~25 ms
  showMessage("Beat Slicer v4.2", "Initialiseren...");

  randomSeed(micros() ^ analogRead(A1));   // A1 is ongebruikt → ruis als seed

  AudioMemory(40);
  sgtl5000.enable();
  sgtl5000.volume(0.7f);              // koptelefoon-uitgang
  sgtl5000.lineOutLevel(13);          // line-out max ≈ 3.16 Vpp (default ≈ 1.3 Vpp)
  // Envelope wordt per slice dynamisch ingesteld in applyDynamicEnvelope()
  envelope.hold(0); envelope.decay(0); envelope.sustain(1.0f);

  pinMode(ENC_SW_PIN,  INPUT_PULLUP);
  pinMode(RND_BTN_PIN, INPUT);          // externe R6 pull-down, gedrukt = HIGH
  pinMode(MODE_A_PIN,  INPUT_PULLUP);  // Toggle pole 1
  pinMode(MODE_B_PIN,  INPUT_PULLUP);  // Toggle pole 2

  memset(startOffset,    0, sizeof(startOffset));
  memset(lengthOverride, 0, sizeof(lengthOverride));

  if (!SD.begin(BUILTIN_SDCARD)) fatalError("SD init mislukt!");
  loadSample(SAMPLE_FILENAME);
  if (eepromLoad()) clampAllTrimValues();

  // Gate: één ISR op CHANGE (zie gateISR)
  pinMode(GATE_PIN, INPUT);           // externe 10k pull-down in schema
  gateHigh = digitalReadFast(GATE_PIN);
  attachInterrupt(digitalPinToInterrupt(GATE_PIN), gateISR, CHANGE);

  showMessage("Beat Slicer v4.2", "Klaar!");
  delay(400);
}

// ================================================================
//  LOOP
// ================================================================
void loop() {

  // ── 1. Lees playback-modus van toggle ────────────────────
  currentMode = readPlayMode();

  // ── 2. Encoder rotatie ───────────────────────────────────
  long encPos    = trimEnc.read();
  long encClicks = (encPos - encPrevPos) / 4;
  if (encClicks != 0) {
    encPrevPos     += encClicks * 4;
    lastEncActivity = millis();
    pendingSave     = true;
    int32_t maxOff  = (int32_t)(TRIM_START_RANGE * (float)sliceSamples);

    if (trimMode == TRIM_START) {
      startOffset[activeSlice] = constrain(
        startOffset[activeSlice] + encClicks * (int32_t)ENC_STEP,
        -maxOff, maxOff);
    } else {
      uint32_t minLen = (uint32_t)(TRIM_LEN_MIN * (float)sliceSamples);
      uint32_t maxLen = (uint32_t)(TRIM_LEN_MAX * (float)sliceSamples);
      int32_t  cur    = (int32_t)(lengthOverride[activeSlice] > 0
                                  ? lengthOverride[activeSlice]
                                  : sliceSamples);
      lengthOverride[activeSlice] = (uint32_t)constrain(
        cur + encClicks * (int32_t)ENC_STEP,
        (int32_t)minLen, (int32_t)maxLen);
    }
  }

  // ── 3. Encoder drukknop ──────────────────────────────────
  bool swNow = (digitalRead(ENC_SW_PIN) == LOW);
  if (swNow && !encSwHeld && (millis() - encSwPressTime) > DEBOUNCE_MS) {
    encSwHeld = true; encSwPressTime = millis();
  }
  if (!swNow && encSwHeld) {
    uint32_t held = millis() - encSwPressTime;
    encSwHeld = false;
    if (held >= LONG_PRESS_MS) resetSliceTrim(activeSlice);
    else trimMode = (trimMode == TRIM_START) ? TRIM_LEN : TRIM_START;
  }

  // ── 4. Random-knop (flankdetectie + debounce) ────────────
  bool rndDown = (digitalRead(RND_BTN_PIN) == HIGH);   // R6 pull-down
  if (rndDown && !rndWasDown && (millis() - lastRndPress) > DEBOUNCE_MS) {
    lastRndPress = millis();
    randomMode   = !randomMode;
  }
  rndWasDown = rndDown;

  // ── 5. Auto-save ─────────────────────────────────────────
  if (pendingSave && (millis() - lastEncActivity) > AUTOSAVE_MS) {
    pendingSave = false;
    eepromSave();
  }

  // ── 6. Gate trigger (RISING) → start playback ────────────
  if (gateTriggered) {
    gateTriggered = false;

    int cvRaw  = analogRead(CV_PIN);
    int potVal = analogRead(POT_SLICE_PIN);
    uint8_t newSlice;

    srcIsCV = (cvRaw > CV_THRESHOLD);
    if (randomMode) {
      newSlice = (uint8_t)random(0, NUM_SLICES);
    } else if (srcIsCV) {
      newSlice = readCVSlice(cvRaw);    // hysteresis toegepast
    } else {
      lastCvRaw = -1;                   // reset hysteresis als CV los is
      newSlice  = (uint8_t)map(potVal, 0, 1023, 0, NUM_SLICES - 1);
    }
    activeSlice = newSlice;

    computePlayBounds(activeSlice);    // grenzen + fades berekenen
    isPlaying      = true;
    releaseStarted = false;
    envelope.noteOn();
  }

  // ── 7. Audio queue vullen ────────────────────────────────
  // while i.p.v. if: na een display-update (blokkerend) moet de
  // queue in één loop-iteratie weer helemaal vol kunnen lopen.
  while (isPlaying && queue.available()) {
    int16_t *buf = queue.getBuffer();
    if (!buf) break;

    for (int i = 0; i < 128; i++) {

      // ── Gated mode: stop als gate laag gaat ──────────────
      if (currentMode == GATED && !gateHigh && !releaseStarted) {
        envelope.noteOff();
        releaseStarted = true;
      }

      if (playPosition < playEnd && playPosition < totalSamples) {

        // Release starten vóór het einde (ONE_SHOT + LOOP)
        if (!releaseStarted &&
            currentMode != GATED &&
            (playEnd - playPosition) <= releaseSamples) {
          envelope.noteOff();
          releaseStarted = true;
        }

        buf[i] = sampleBuffer[playPosition++];

      } else {
        // Einde van slice bereikt
        if (currentMode == LOOP && gateHigh) {
          // Loop: terug naar begin als gate nog hoog is
          playPosition   = playStart;
          releaseStarted = false;
          envelope.noteOn();
          buf[i] = sampleBuffer[playPosition++];
        } else {
          buf[i] = 0;
          if (!releaseStarted) { envelope.noteOff(); releaseStarted = true; }
        }
      }
    }
    queue.playBuffer();

    // Stop zodra de release klaar is — ook midden in een slice (GATED)
    if (releaseStarted && !envelope.isActive()) isPlaying = false;
  }

  // ── 8. Display ───────────────────────────────────────────
  static uint32_t lastDisplay = 0;
  if (millis() - lastDisplay > 33) {
    lastDisplay = millis();
    updateDisplay();
  }
}

// ================================================================
//  HULPFUNCTIES
// ================================================================

void loadSample(const char *filename) {
  showMessage("Laden:", filename);
  File f = SD.open(filename);
  if (!f) fatalError("Bestand niet gevonden!");
  uint32_t fileSize = f.size();
  totalSamples = min((uint32_t)(fileSize / 2), (uint32_t)MAX_SAMPLES);
  size_t bytesRead = f.read((uint8_t *)sampleBuffer, totalSamples * 2);
  f.close();
  totalSamples = bytesRead / 2;
  sliceSamples = totalSamples / NUM_SLICES;
  if (sliceSamples == 0) fatalError("Sample te klein!");
  ENC_STEP = max(1UL, sliceSamples / 200UL);
  Serial.printf("Geladen: %lu samples | %lu/slice\n",
                (unsigned long)totalSamples, (unsigned long)sliceSamples);
}

// Modus-label voor OLED
const char* modeLabel() {
  if (randomMode) return "RND";
  switch (currentMode) {
    case ONE_SHOT: return "1SHOT";
    case GATED:    return "GATE";
    case LOOP:     return "LOOP";
  }
  return "?";
}

// Bronsymbool: CV / POT
const char* srcLabel() {
  if (randomMode) return "";
  return srcIsCV ? "CV" : "POT";   // bron van laatste trigger
}

void updateDisplay() {
  display.clearBuffer();

  if (savedFlash) {
    if (millis() - savedFlashTime < SAVED_FLASH_MS) {
      display.setFont(u8g2_font_8x13_tf);
      display.drawStr(14, 28, "Instellingen");
      display.drawStr(28, 44, "opgeslagen");
      display.sendBuffer(); return;
    }
    savedFlash = false;
  }

  // ── Regel 1: slice + modus + bron ─────────────────────────
  display.setFont(u8g2_font_8x13_tf);
  char sliceStr[14];
  snprintf(sliceStr, sizeof(sliceStr), "Slice %02d/16", activeSlice + 1);
  display.drawStr(0, 12, sliceStr);

  display.setFont(u8g2_font_5x7_tf);
  char modeStr[14];
  // Toon modus + bron rechts: bijv. "[GATE|CV]"
  snprintf(modeStr, sizeof(modeStr), "[%s|%s]", modeLabel(), srcLabel());
  display.drawStr(128 - strlen(modeStr) * 5, 12, modeStr);

  if (pendingSave && ((millis() / 500) % 2 == 0))
    display.drawDisc(124, 6, 2);

  // ── Regel 2: voortgangsbalk ────────────────────────────────
  const uint8_t barX=0,barY=15,barW=128,barH=7;
  display.drawFrame(barX,barY,barW,barH);
  if (isPlaying && (playEnd > playStart)) {
    uint32_t elapsed = (playPosition > playStart) ? (playPosition - playStart) : 0;
    uint32_t fineLen = playEnd - playStart;
    uint8_t  fillW   = (uint8_t)min((uint32_t)(barW-2), elapsed*(uint32_t)(barW-2)/fineLen);
    display.drawBox(barX+1,barY+1,fillW,barH-2);
  }

  // ── Regel 3: trim-balkje ───────────────────────────────────
  const uint8_t ftY=25,ftH=6,ftW=128;
  display.setFont(u8g2_font_4x6_tf);

  if (trimMode == TRIM_START) {
    int32_t maxOff=(int32_t)(TRIM_START_RANGE*(float)sliceSamples);
    int32_t off=startOffset[activeSlice];
    display.drawLine(ftW/2,ftY,ftW/2,ftY+ftH);
    if (off>0){uint8_t pw=(uint8_t)min((int32_t)(ftW/2-1),(off*(int32_t)(ftW/2))/maxOff);display.drawBox(ftW/2,ftY+1,pw,ftH-2);}
    else if(off<0){uint8_t pw=(uint8_t)min((int32_t)(ftW/2-1),(-off*(int32_t)(ftW/2))/maxOff);display.drawBox(ftW/2-pw,ftY+1,pw,ftH-2);}
    char buf[20]; snprintf(buf,sizeof(buf),"start %+d smp",(int)off);
    display.drawStr(0,ftY+ftH+6,buf);
  } else {
    uint32_t minLen=(uint32_t)(TRIM_LEN_MIN*(float)sliceSamples);
    uint32_t maxLen=(uint32_t)(TRIM_LEN_MAX*(float)sliceSamples);
    uint32_t curLen=(lengthOverride[activeSlice]>0)?lengthOverride[activeSlice]:sliceSamples;
    uint8_t  fillW2=(uint8_t)((curLen-minLen)*(uint32_t)(ftW-2)/(maxLen-minLen));
    display.drawFrame(0,ftY,ftW,ftH);display.drawBox(1,ftY+1,fillW2,ftH-2);
    uint8_t nomX=(uint8_t)((sliceSamples-minLen)*(uint32_t)(ftW-2)/(maxLen-minLen));
    display.drawLine(nomX,ftY,nomX,ftY+ftH);
    char buf2[22]; snprintf(buf2,sizeof(buf2),"len %lu smp",(unsigned long)curLen);
    display.drawStr(0,ftY+ftH+6,buf2);
  }

  // ── Regel 4: slice-raster ─────────────────────────────────
  const uint8_t gridY=50,boxW=6,boxH=8,spacing=8;
  for (uint8_t i=0;i<NUM_SLICES;i++){
    uint8_t x=i*spacing;
    bool hasEdit=(startOffset[i]!=0)||(lengthOverride[i]>0&&lengthOverride[i]!=sliceSamples);
    if (i==activeSlice&&isPlaying)      display.drawBox(x,gridY,boxW,boxH);
    else if (i==activeSlice)            {display.drawFrame(x,gridY,boxW,boxH);display.drawBox(x+1,gridY+1,boxW-2,boxH-2);}
    else if (hasEdit)                   {display.drawFrame(x,gridY,boxW,boxH);display.drawPixel(x+2,gridY+3);}
    else                                display.drawFrame(x,gridY,boxW,boxH);
  }

  display.setFont(u8g2_font_4x6_tf);
  char cpuStr[10]; snprintf(cpuStr,sizeof(cpuStr),"CPU:%d%%",(int)AudioProcessorUsage());
  display.drawStr(100,63,cpuStr);
  display.sendBuffer();
}

void showMessage(const char *line1, const char *line2) {
  display.clearBuffer();
  display.setFont(u8g2_font_8x13_tf); display.drawStr(0,16,line1);
  display.setFont(u8g2_font_6x10_tf); display.drawStr(0,36,line2);
  display.sendBuffer();
}

void fatalError(const char *msg) {
  Serial.print("FOUT: "); Serial.println(msg);
  showMessage("!! FOUT !!", msg);
  while (true) { delay(1000); }
}
