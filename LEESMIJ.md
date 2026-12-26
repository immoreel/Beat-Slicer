# Beat Slicer • print 5.1 THT, firmware v5 timing

Prototype voor Teensy 4.1 + Audio Adaptor Rev D/D2. Open BeatSlicerV5.kicad_pro in KiCad 10. Laat de projectbibliotheken BS5.kicad_sym en BS5.pretty en beide lib-tables in de projectmap staan.

## Bestellen

Gebruik alleen Beat-Slicer-v5-THT-Gerbers.zip voor de kale print. Kies 2 lagen, FR4, 1,6 mm, 35 µm koper en doormetallisering. Controleer in de preview de buitenmaat 66 × 100 mm, de rechthoekige uitsparing voor de schakelaar en de vier gemetalliseerde sleufgaten van de encoder en potmeter. Een frees laat kleine binnenradii achter. Er is geen stencil nodig. Bestel eerst een proefserie.

Montageblad.pdf toont beide zijden op ware grootte. Onderdelen.csv bevat de 46 printposities, met als coördinaten de KiCad-oorsprong van elke footprint vanaf de linkerbovenhoek, door de print gezien vanaf de voorkant. Gebruik Paneel/Hartmaten.csv voor de afzonderlijke paneelboringen. Het oorspronkelijke Illustrator-bestand is ongewijzigd.

## Onderdelen en montage

Voor de draagprint volstaat handmatig through-hole solderen. Gebruik 16 liggende ¼ W metaalfilmweerstanden van 1% in DIN 0207 met gaten op 10,16 mm. R14–R16 komen in dit schema niet voor. Kies voor de tien keramische condensatoren 50 V, steek 5 mm en een behuizing van maximaal 5 × 2,5 mm op de print. Controleer de vrije hoogte, vooral bij het scherm. Gebruik voor C3 en C5 radiale elco’s met Ø 5 mm en steek 2,5 mm. De plus zit bij de opdruk +. De BAT85S heeft een andere lekstroom en doorlaatkarakteristiek dan de oorspronkelijke dubbele diode. Meet de omslagpunten en kalibreer de CV-ingang op je prototype.

Voorzie aanvullend in de voorgemonteerde Teensy 4.1, Audio Adaptor D of D2, het scherm, de DPDT-schakelaar, de 2,54 mm headers en sockets, bedrading, een microSD-kaart, afstandhouders en bevestigingsmateriaal. De kant-en-klare modules bevatten zelf SMD. Kies lage onderdelen en pas alles eerst met paneel en scherm. Houd aan de achterkant ruimte vrij voor de USB-aansluiting, de kaart en de voedingskabel. Soldeer eerst de laagste componenten en plaats de modules als laatste.


- 66 × 100 mm, 1,6 mm dik, twee koperlagen. Print linksboven op (2,4 mm, 16,5 mm) ten opzichte van het paneel van 70,8 × 128,5 mm. Bovenaanzicht vanaf de knoppen. De hulplijnen staan op Dwgs.User.
- Plaats RV1 links (lineair B10k), ENC1 rechts (EC11E), SW1 rechts onder ENC1 (6 × 6 mm, kies een passende stiftlengte). De drie bussen zijn WQP-PJ398SM. De hartmaten volgen tekengebied 1 van het oorspronkelijke frontpanel.ai. Controleer fysieke busdiameter, ashoogten en vrije ruimte in de diepte vóór productie. Het OLED-venster is 57 × 30 mm. Voorzie ruimte tussen frontpaneel en print voor het scherm, de kabel en isolatie.
- Plaats de DPDT ON-ON-ON in het paneel, door de uitsparing van 15,6 × 17,4 mm. Verbind beide middencontacten met JSW2.1 (GND). Verbind de twee contacten aan hetzelfde uiteinde met JSW2.2 en JSW2.3. De overige twee blijven los. Controleer met de multimeter dat 0, 1 en 2 contacten naar GND schakelen. Bepaal de draairichting voor montage.
- Achterzijde U1 op twee rijen van 24 contacten. Controleer de USB-kant en VIN. Stapel het shield met doorvoerheaders op de juiste 14 posities aan de USB-kant. Houd de SD-kaart bereikbaar. Gebruik korte draadjes van LINE OUT L naar J6.1 en GND naar J6.2. Geen hoofdtelefoonmassa. Eén mono-uitgang op lijnniveau.
- J3 in volgorde 1 GND, 2 3V3, 3 SCL, 4 SDA. Sluit de 128 × 64 SSD1309 aan in I²C-modus, adres 0x3C. Let op de volgorde van de OLED-module. Gebruik geen pull-ups naar 5 V.
- J4 op de achterkant, rode streep bij 1/2 (−12 V ongebruikt). 3–8 GND, 9/10 +12 V. D5 band naar VIN_PROT. Plaats U2 op de achterkant. C3 10 µF/25 V, C5 10 µF/16 V, C4 100 nF/50 V. Gebruik 1% weerstanden. D1–D4 zijn losse BAT85S-diodes. K is de band. Vanaf de voorkant zit die op D1 en D4 rechts, op D2 en D3 links. De kathode van D1 gaat naar G_CLAMP, die van D2 naar CV_CLAMP en die van D3 en D4 naar 3V3. Plaats U3 (MCP6002-I/P) met de inkeping naar C10 en pen 1 linksboven in een lage DIP-8-voet.
- Geen USB en rackvoeding tegelijk zonder de VUSB/VIN-verbinding van de Teensy te scheiden volgens PJRC.

## Firmware

Het meegeleverde hex-bestand is de eerdere Teensy 4.1-build met identieke broncode. Het bijbehorende log staat in Controle/Build-v5.txt. De twee U8g2-waarschuwingen gaan over ongebruikte code.

Open Software/BeatSlicerV5/BeatSlicerV5.ino met de headers in dezelfde map. Teensyduino, Teensy 4.1, USB Serial, standaard audioblokken van 128 samples. Installeer U8g2 en de Teensy-bibliotheken Audio, Wire, Encoder, SD, IntervalTimer en EEPROM. ADC1 is gereserveerd voor de ingestelde timer. Voeg na de initialisatie geen extra analogRead toe.

Gebruik de ingebouwde microSD van de Teensy. Zet loop.raw in de hoofdmap. Signed PCM16 little-endian, 44.100 Hz, mono, zonder WAV-header. 4.096–245.760 samples. Langere of afgebroken bestanden geven een foutmelding.

- Korte druk op RANDOM schakelt de willekeurige selectie. Houd ≥600 ms ingedrukt en laat los om POT/CV te wisselen. Ook 0 V kiest de eerste slice in CV-modus. CV_MAX is 870 voor 0–10 V, circa 435 voor 0–5 V. Kalibreer op de echte ADC.
- De laatst getriggerde slice wordt bewerkt. Druk kort op de encoder om start of lengte te kiezen, draai om te wijzigen. Lang indrukken en loslaten herstelt de slice. Wijzigingen gelden vanaf de volgende trigger.
- One Shot speelt tot het einde. Gated stopt met een korte fade op een lage gate. Loop herhaalt zolang de gate hoog is en speelt daarna de laatste cyclus uit. Een nieuwe trigger start een nieuwe slice.
- Na 3 seconden zonder wijzigingen en een afspeelpauze wordt de opslag in kleine stappen uitgevoerd. Wacht op Opgeslagen voordat je uitschakelt. Instellingen zijn gekoppeld aan de sample-inhoud. Oude v4-trims worden niet geladen.

## Controle

De digitale controles staan in Controle. De nieuwe print is nog niet fysiek gebouwd of gemeten. Controleer zonder voeding eerst de soldeerverbindingen, oriëntatie van de componenten en eventuele sluiting tussen voeding en massa. Test de losse voeding met stroombegrenzing zonder Teensy. Controleer 5 V en polariteit. Controleer met geïsoleerde 3,3 V op de interface zonder Teensy de gate en CV bij −12, 0, 5, 10 en 12 V. GATE en CV_ADC moeten binnen 0–3,3 V blijven. Verwacht bij 10 V ongeveer 2,81 V op CV_ADC en gate-omslag rond 1,98 V omhoog en 1,65 V omlaag. Controleer daarna pas met Teensy en Audio Shield de eerste en laatste slice, snelle pulsen, alle modi, de encoder, de displaybelasting en herladen na uitschakelen.

C++-deeltest vanuit Controle met c++ -std=c++17 test.cpp -o /tmp/bs5-test && /tmp/bs5-test. Deze test draait de afspeelkern met een gesimuleerde EEPROM en zonder Teensy.
