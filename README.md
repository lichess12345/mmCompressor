# mmCompressor

Multi-Mode-Kompressor als VST3-Plugin und Standalone, gebaut nach dem Bauplan „JUCE 8 Multi-Mode Kompressor v3.4 Professional“.
Er gehört zur Clarity-Suite und hat dasselbe Look-and-Feel wie [Clarity-XL](https://github.com/lichess12345/Clarity-XL). Technik: JUCE 8.0.4, C++17, CMake.

![mmCompressor](docs/screenshot.jpg)

## Funktionen
- **6 Modelle:** Digital, VCA, FET, Opto, Tube, PWM. Jedes hat eigene Ballistik, Knie-Kurve, Detektor-Emphasis und Sättigung.
- **Richtung:** Down, Up (Upward mit Floor) oder Dual.
- **Topologie:** Feed-Forward oder Feed-Back.
- **Stereo:** L/R oder M/S, mit elliptischem Side-HPF.
- **Detektor-EQ:** 3 Bänder als TPT-SVF (ruhig auch bei schneller Automation); Sidechain intern oder extern; SC Listen.
- **Monitoring:** Diff-/Delta-Listen, Dry/Wet, Auto-Gain (Fast/Med/Slow).
- **Lookahead:** Off/0.5/1/2 ms bei Digital, VCA, FET und PWM (Feed-Forward). Die Gain Reduction wird vor der Spitze eingeblendet und ist voll da, wenn sie ankommt. Bei Opto und Tube ist der Schalter ausgegraut.
- **Oversampling:** Off/2x/4x/8x. Die Latenz ist konstant (158 Samples bei 48 kHz, inklusive Lookahead-Reserve) und ändert sich beim Umschalten nie.
- **Presets und Vergleich:** 12 Werks-Presets, eigene Presets (`Dokumente\mmCompressor Presets\*.mmcpreset`), A/B-Vergleich.

## Bauen
`Build-Windows.bat` als Administrator ausführen. Das Skript:
1. installiert bei Bedarf die Build Tools und CMake,
2. baut VST3 und Standalone,
3. führt die Tests aus,
4. installiert nach `C:\Program Files\Common Files\VST3\mmCompressor.vst3`.

Manuell geht es so:

```
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DMMC_BUILD_TESTS=ON
cmake --build build --config Release --target MultiModeKompressor_VST3 MultiModeKompressor_Standalone MMCTests
build\MMCTests_artefacts\Release\MMCTests.exe
```

JUCE wird in `./JUCE` gesucht, sonst in `../Clarity-XL/JUCE`.

## Tests
Das Programm `MMCTests` umfasst 275 Prüfungen:
- Formeln des Gain-Computers und Soft-Knee-C¹
- Detektor-Ballistik
- M/S und Sättigung (DC-frei)
- Latenz und Diff-Nulltest (< -90 dBFS) bei allen Oversampling- und Lookahead-Stufen
- Lookahead: Rampenverlauf, Transienten-Fang, wirkungslos bei Opto/Tube/Feed-Back
- Sidechain
- knackfreie Zustandswechsel
- Robustheit (NaN, Stille, Extremwerte)
- keine Allokationen im Audio-Thread
- State-Roundtrip

Zusätzliche Modi:
- `MMCTests --bench` misst die CPU-Last.
- `MMCTests --snapshot ui.png` rendert die Oberfläche als Bild.

## Für KI-Agents
Siehe `AGENTS.md` und `docs/ARCHITECTURE.md`.

## Lizenz
**AGPL-3.0** (Pflicht, weil das Plugin JUCE 8 unter der AGPLv3-Option nutzt). Siehe `LICENSE`.
