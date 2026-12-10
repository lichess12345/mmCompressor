# mmCompressor

Multi-mode compressor as a VST3 plugin and standalone app, built after the design spec "JUCE 8 Multi-Mode Kompressor v3.4 Professional".
Developer: **EasyAudio** (formerly Clarity Audio). mmCompressor shares its look and its compressor core with the sister plugin [EasyAudio](https://github.com/lichess12345/EasyAudio) (formerly Clarity-XL). Tech: JUCE 8.0.4, C++17, CMake.

![mmCompressor](docs/screenshot.jpg)

## Features
- **6 models:** Digital, VCA, FET, Opto, Tube, PWM. Each has its own ballistics, knee curve, detector emphasis and saturation.
- **Direction:** Down, Up (upward with floor) or Dual (separate Upward ratio).
- **Topology:** feed-forward or feed-back.
- **Stereo:** L/R or M/S, with an elliptic side HPF; M/S target M+S / Mid / Side and a side threshold offset.
- **Detector EQ:** 3 bands as TPT SVFs (smooth even under fast automation); internal or external sidechain; SC Listen.
- **Monitoring:** Delta listen, dry/wet, auto gain (Fast/Med/Slow).
- **Lookahead:** Off/0.5/1/2 ms for Digital, VCA, FET and PWM (feed-forward). The gain reduction fades in before the peak and is complete when it arrives. Greyed out for Opto and Tube.
- **Oversampling:** Off/2x/4x/8x. The latency is constant (158 samples at 48 kHz, including the lookahead reserve) and never changes when switching.
- **Presets and compare:** 12 factory presets, user presets (`Documents\mmCompressor Presets\*.mmcpreset`), A/B compare.

## Developer name
Since 1.3.0 the developer brand is **EasyAudio** (formerly Clarity Audio); hosts list mmCompressor under "EasyAudio". Only the visible name changed: the plugin IDs (manufacturer `Clrt`, plugin `Kmmc`), the parameter IDs and the preset format stay the same, so existing projects and presets load unchanged. The user preset folder (`Documents\mmCompressor Presets`) does not depend on the developer name and stays where it is.

## Building
Run `Build-Windows.bat` as administrator. The script:
1. installs the Build Tools and CMake if needed,
2. builds VST3 and Standalone,
3. runs the tests,
4. installs to `C:\Program Files\Common Files\VST3\mmCompressor.vst3`.

Manually:

```
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DMMC_BUILD_TESTS=ON
cmake --build build --config Release --target MultiModeKompressor_VST3 MultiModeKompressor_Standalone MMCTests
build\MMCTests_artefacts\Release\MMCTests.exe
```

JUCE is looked up in `./JUCE`, otherwise in `../EasyAudio/JUCE` or `../Clarity-XL/JUCE` (or pass `-DJUCE_DIR=...`).

## Tests
`MMCTests` runs 275 checks:
- gain computer formulas and soft knee C1 continuity
- detector ballistics
- M/S and saturation (DC free)
- latency and Delta null test (< -90 dBFS) for every oversampling and lookahead setting
- lookahead: ramp shape, catching transients, no effect for Opto/Tube/Feed-Back
- sidechain
- click-free state changes
- robustness (NaN, silence, extreme values)
- no allocations on the audio thread
- state round trip

Extra modes:
- `MMCTests --bench` measures the CPU load.
- `MMCTests --snapshot ui.png` renders the editor to an image.

## For AI agents
See `AGENTS.md` and `docs/ARCHITECTURE.md`.

## License
**AGPL-3.0** (required because the plugin uses JUCE 8 under the AGPLv3 option). See `LICENSE`.
