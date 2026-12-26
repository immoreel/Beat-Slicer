// Beat Slicer 5.0 | Teensy 4.1 + Audio Adaptor Rev D/D2
// Arduino IDE: Teensy 4.1, USB Serial. Libraries: Teensy Audio, Encoder, U8g2.
// Gebruik de SD-sleuf van de Teensy. Sluit LINE OUT L + GND aan op J6.
#include "Hardware.h"

void setup() { bs::startHardware(); }
void loop()  { bs::serviceUI(); }
