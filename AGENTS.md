# Notes for AI coding agents

- **Developer name (1.3.0):** the developer brand is **EasyAudio** (formerly Clarity Audio): `COMPANY_NAME` in CMakeLists.txt and visible texts say EasyAudio. Never change the plugin IDs (`Clrt`/`Kmmc`), parameter IDs or the `.mmcpreset` format. The product name stays mmCompressor.
- **Build/test loop:** configure with `-DMMC_BUILD_TESTS=ON`, build `MMCTests` and run it. All checks must pass before shipping. JUCE is looked up in `./JUCE`, otherwise `../EasyAudio/JUCE` or `../Clarity-XL/JUCE` (or pass `-DJUCE_DIR=...`).
- **Extra test modes:** `MMCTests --bench` (CPU load), `MMCTests --snapshot ui.png` (renders the editor for visual checks), `--msdiag`, `--msdiag2`, `--userdiag` (M/S and user-scenario diagnostics).
- **Parameter IDs are frozen.** The 29 IDs from the design spec v3.4 never change; new parameters (`upwardRatio`, `msTarget`, `sideThreshold`, `lookahead`) are only ever appended so existing DAW projects keep loading. Plugin ID: manufacturer `Clrt`, plugin `Kmmc`.
- **Adding a parameter:** ID + layout in `CompressorParameters.*` -> field in `ParameterSnapshot.h` (and `sanitized()`) -> `ParameterReader` -> DSP -> UI attachment in `PluginEditor.cpp`.
- **Latency is constant** for every oversampling and look-ahead setting: largest oversampling latency (62 samples) + largest look-ahead (2 ms, 96 samples at 48 kHz). Any new stage must be padded to keep it constant; the dry path and SC Listen must stay latency-aligned (diff null test < -90 dBFS).
- **Discrete switches** (model, direction, topology, stereo mode, oversampling, look-ahead) go through the two-slot raised-cosine crossfade in `MultiModeCompressorDSP`, never by switching state in place.
- **Look-ahead** (`Lookahead.h`): gain reductions fade in linearly over the look-ahead time and are complete when the peak arrives. Only for models whose profile has `lookahead = true` (Digital, VCA, FET, PWM) and never with internal Feed-Back; `lookaheadSamplesFor()` in the DSP and the editor use the same rule.
- **Compressor models** live in `CompressorModels.cpp` (ballistics, attack/release scaling, knee scale/offset, saturation) plus the detector emphasis in `SidechainEQ.cpp`. Saturation curves must stay strictly monotonic.
- **Real-time rules:** no allocation in the audio thread (the test replaces `operator new` and counts), GUI <-> audio only via atomics and the lock-free waveform FIFO.
- Windows path assumptions live only in `Build-Windows.bat`.
