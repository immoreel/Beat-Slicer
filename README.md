# Beat Slicer

A Eurorack module that cuts a loop into 16 slices and plays them back on incoming triggers. Built around a Teensy 4.1 with the Audio Adaptor (Rev D/D2). Board 5.1, firmware v5.

> **Prototype:** this board has not been built or measured yet. ERC, DRC, Gerber and firmware logic checks pass, but order a small test batch first.

## Features

- Pick slices with the pot, by CV, or at random
- Three modes: One Shot, Gated and Loop
- Adjust the start and length of each slice with the encoder; settings are saved
- 128 × 64 SSD1309 OLED (I²C, address 0x3C)
- Loop is read from the Teensy's own microSD slot
- One mono output at line level
- Carrier board is all through-hole, 66 × 100 mm, 2 layers

## Loop file

Put `loop.raw` in the root of the microSD card: signed 16-bit little-endian PCM, 44.1 kHz, mono, no WAV header, 4,096 to 245,760 samples (about 5.5 seconds at most).

## Files

| Path | Contents |
|---|---|
| `BeatSlicerV5.kicad_pro` | KiCad 10 project; keep the `BS5` libraries next to it |
| `Beat-Slicer-v5-THT-Gerbers.zip` | Gerbers for ordering the board |
| `Onderdelen.csv` | Parts list with positions |
| `Montageblad.pdf` | Assembly sheet at actual size |
| `Software/` | Firmware source and a prebuilt hex file |
| `Paneel/` | Front panel artwork and drill positions |
| `Controle/` | Schematic PDF, check reports and firmware test |
| `BeatSlicer-earlier versions/` | Older versions, for reference |

Read [LEESMIJ.md](LEESMIJ.md) before building: it has the full assembly, wiring and test instructions (in Dutch).

**Do not connect USB and rack power at the same time** unless you have separated VUSB from VIN on the Teensy, as described by PJRC.

## License

[WTFPL](LICENSE), version 2. Do what the fuck you want to. Copyright © 2026 immoreel.

Provided as is, without any warranty. Building and using it is at your own risk.

Third-party libraries, including those compiled into the hex file, and KiCad library parts keep their own licenses.
