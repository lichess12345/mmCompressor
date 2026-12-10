# Architecture (source map)

All code is in `Source/`.

## DSP (no GUI, testable on its own)
| File | Purpose |
|---|---|
| `DspCommon.h` | Constants, enums, dB/linear helpers, coefficients |
| `ParameterSnapshot.h` | POD holding all values of one block; `sanitized()` clamps everything |
| `Lookahead.h` | Look-ahead gain shaping: linear fade-in of every reduction over the look-ahead window (after D. Rudrich's SimpleCompressor) |
| `GainComputer.*` | Down/Up/Dual, C¹ soft knee, upward floor, max. +18 dB |
| `Detector.*` | Level detector in the dB domain, model ballistics, peak/RMS, link |
| `CompressorModels.*` | Model table (times, knee, emphasis), saturation curves, DC blocker |
| `SidechainEQ.*` | TPT state variable filters (Simper/Zavalishin) for model emphasis plus 3-band detector EQ; RBJ coefficients only for drawing the curve |
| `StereoProcessor.*` | M/S encode/decode, mono<->stereo, elliptic side HPF |
| `OversamplingStage.*` | Half-band FIR cascade 2x/4x/8x, integer latency, 4 channels (audio + gain) |
| `AutoGain.*` | Level matching: windows 150/500/1500 ms, -12 to +18 dB, freeze on silence |
| `MultiModeCompressorDSP.*` | Overall flow, two crossfaded slots, dry delay, mix, delta, meters |

## Plugin and GUI
| File | Purpose |
|---|---|
| `CompressorParameters.*` | Parameter IDs, APVTS layout, `ParameterReader` -> snapshot |
| `Presets.*` | 12 factory presets, save/load `.mmcpreset` |
| `PluginProcessor.*` | Buses (stereo + sidechain), processBlock, meter atomics, waveform FIFO, A/B, state |
| `StudioLookAndFeel.*` | Suite look shared with EasyAudio (formerly Clarity-XL) (colours, knobs, buttons) |
| `GuiComponents.*` | Transfer curve display, meter strip, detector EQ, knob/bar/segment widgets |
| `PluginEditor.*` | Layout 1060 x 740, scales with fixed aspect ratio |

## Signal flow
Input -> input gain -> (M/S encode) -> **detector**: internal or external sidechain -> model emphasis -> 3-band detector EQ -> peak/RMS -> model ballistics -> link.

Then: **gain computer** (down/up/dual, soft knee) -> look-ahead gain shaping (audio delayed by the same time) -> oversampling -> gain x signal -> model saturation -> downsampling -> (M/S decode) -> auto gain -> output trim -> dry/wet -> output.

Latency is constant for every oversampling and look-ahead setting: 62 samples of oversampling headroom plus the largest look-ahead (2 ms), i.e. 158 samples (3.3 ms) at 48 kHz; the DAW compensates it.

## Real-time rules
- All buffers are allocated in `prepareToPlay`; the audio thread never allocates (verified by a test that replaces `operator new`).
- GUI <-> audio: atomics for the meters and a lock-free `AbstractFifo` for the waveform.
- Continuous parameters are smoothed per sample (20 ms); discrete ones via the slot crossfade.
- A NaN guard resets the state instead of outputting noise.
