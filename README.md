# FireWall

A mastering limiter plugin: VST3 for Windows, VST3 and Audio Unit for Mac.
FireWall is an original design with its own code, tuning and interface. It is not affiliated with any other plugin maker.

## Install

Pushing to `main` builds the plugin on GitHub. Open the repository's **Actions** tab, click the newest run and download it under **Artifacts**.

- **Windows:** unzip, then copy `FireWall.vst3` to `C:\Program Files\Common Files\VST3`.
- **Mac:** unzip, then copy `FireWall.vst3` to `/Library/Audio/Plug-Ins/VST3` and `FireWall.component` to `/Library/Audio/Plug-Ins/Components`. The build isn't notarised by Apple, so if it is blocked run:
  `sudo xattr -dr com.apple.quarantine /Library/Audio/Plug-Ins/VST3/FireWall.vst3 /Library/Audio/Plug-Ins/Components/FireWall.component`

Then rescan plugins in your DAW.

## Controls

- **Limiter:** eight styles, lookahead, attack, release, separate channel linking for transients and release, true peak.
- **Multiband:** 2 to 5 linear-phase bands, each with its own ceiling, gain and release, plus band linking.
- **Impact:** 20-band loudness stage that turns down mainly the bands hitting the ceiling, lifts transients and soft-clips hits.
- **Output:** oversampling to 32x, dither and noise shaping, unity gain, audition limiting, DC filter.

Multiband and Impact each add roughly 80 ms of latency at 48 kHz. Your DAW compensates, but leave them off while recording or playing live.

## Known limits

- At 88.2/96 kHz oversampling tops out at 16x, and at 176.4/192 kHz at 8x.
- True-peak limiting measured within 0.02 dB of the ceiling on music-like signals. Full-band white noise driven 18 dB over can exceed it by about 0.2 dB.

## Build and test yourself

`cmake -B build && cmake --build build --config Release` builds the plugin; `sh tests/run.sh` runs the audio tests.

Built with [JUCE](https://juce.com), which has its own licence terms. Check them before distributing or selling builds.
