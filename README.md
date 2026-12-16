# OpenAM-VirusClassic

> Unofficial hardware-emulated software recreation of the Access Virus Classic; not made, endorsed, or supported by Access Music / Kemper GmbH.

![OpenAM-VirusClassic front panel](docs/screenshots/preview.png)

Cross-platform JUCE 8 synthesizer plugin and standalone app (**Windows VST3 / CLAP / Standalone `.exe`**, **macOS Universal `arm64;x86_64` VST3 / AU / CLAP / Standalone `.app` + `.pkg`**, and **Linux VST3 / LV2 / CLAP / Standalone**) executing the unmodified **Access Virus Classic OS 4.90 Build 061 (`vcl_490`)** firmware on clean-room emulated **Siemens `SAB 80C535-N` (12 MHz)** and **Motorola `DSP56362` (108 MHz boot / 100-101 MHz runtime)** silicon.

## Pre-Loaded Firmware & Presets

The unmodified OS 4.90 Build 061 firmware MIDI files (`roms/first_cl_061_release.mid` and `roms/second_cl_1024.mid`) are bundled directly in the repository and decoded at startup into the verified 512 KB flash image (`CRC32 a202e443`, `SHA-1 33d5f4ebbacc817ab1e5dd572e8dc755f6c5e253`). The plugin opens immediately onto **`A000 AutoBendBC`** with all **1,024 factory Single presets** (Banks `A-H` x 128) and **128 Multi presets** ready to play.

You can also drag and drop or use **`LOAD ROM`** (top bar or Settings) to load a custom Virus Classic OS 4.90 (`cmd=0x59`) or compatible Virus B OS 4.90 (`.zip`, `.mid` pair, or raw `524,288`-byte `.bin`) dump and restore the bundled firmware at any time. *(When loading a `.zip` archive, `OS in Chunks/` is automatically ignored.)*

## Hardware Architecture

- **Real dual-chip synthesis at native `46,875 Hz` (`12 MHz / 256`):** 24 voices, 16-part multitimbral, 24-bit output (`OUT 1` main + optional stereo `OUT 2` / `OUT 3` + optional stereo `EXT IN` sidechain), resampled with a zero-allocation Catmull-Rom cubic resampler (`0.000 cents` drift across `44.1 / 48 / 96 kHz`).
- **Full OS 4.90 engine:** 3 oscillators + Sub + Noise, 13 FM modes, 3 LFOs (68 shapes), 6x9 modulation matrix, Reverb (`Ambience`, `SmallRoom`, `LargeRoom`, `Hall`, `Rev+Feedb1/2`) + 18 multi-tap pattern delays (27 modes), 6-stage phaser, chorus, ring modulator, analog boost, 15 saturation/distortion/bit-reduce/rate-reduce/filter curves, 3-band EQ / BassCircuit (14 modes), 32-band vocoder, unison, pure tuning, arpeggiator, adaptive control smoothing, input follower/ringmod, and Definable 1 & 2 soft knobs.
- **Peripherals:** `HDI08` (gated on active-low `P3.3`), `ESAI` (with `SAISR.TFS` frame sync and `TCR.TLIE` last-slot gate, fast-to-long `P:$0038` vector transition), Triple Timer (`TCPR1`/`TCPR2` active-low PWM driving both breathing yellow LFO Rate LEDs), `GPIOD`, `SHI`, 4-bit `HD44780`/`LM16255` 2x16 LCD, 32 ADC pots, 30 tactile switches, and 51 matrix LEDs.
- **Measured single-core CPU (pure C++17 interpreter, Apple Silicon, 48 kHz):** ~`5.7%` idle, ~`20%` typical 4-voice playback, `79.4%` under 24-voice polyphony with Reverb/Phaser/Osc 3/LFO 3, and `84.5%` on a 12-note twin-unison chord (`0` unknown opcodes across all 1,024 presets). The first instance cold-boots in ~`2.5 s` and shares a booted template so additional instances open in ~`0.2 ms`.

## Interface & Workflow

- **Panoramic Virus Classic Keyboard (`1840 x 760`, resizable, aspect-locked):** Bright crimson-red powder-coated steel faceplate with 6 deep-burgundy curved-tab section zones, oiled dark mahogany end cheeks and horizontal keybed rail, 32 fluted satin-black knobs, 30 beveled tactile switches, 53 yellow dome LEDs with 3-tier optical bloom, recessed green-yellow 2x16 `LM16255` LCD, left-hand Fatar `PITCH` (spring-return) and `MOD` (latching) wheels, and a 49-key `C2-C6` playable keybed with Y-axis velocity and vertical-drag aftertouch.
- **Deep Edit & Silicon drawers:** Toggle `DEEP EDIT` for direct access to every OS 4.90 menu parameter (plus 6x9 Mod Matrix and 16-part Multi mixer), or `SILICON` for live `SAB 80C535` / `DSP56362` telemetry, `OUT 1/2/3` meters, and oscilloscope.
- **Controls & shortcuts:**
  - Right-click or Alt-click any knob or Deep Edit control for **`Lock Param`**, **`CC Assignment`** (including MIDI Learn), and **`Value`**. Locked parameters stay unchanged across program changes, SysEx imports, and Random Sound while still responding to direct edits and live MIDI CC.
  - `Shift`-drag for fine adjustment; double-click to reset to default; scroll wheel steps knobs and `MOD` wheel (`PITCH` wheel ignores scroll wheel).
  - 25-key QWERTY keyboard (`C3-C5`): `Z S X D C V G B H N J M` and `Q 2 W 3 E R 5 T 6 Y 7 U I`.
  - `Esc`: MIDI Panic (All Notes Off and release held inputs / pitch bend).
  - `Cmd/Ctrl+Z` / `Cmd/Ctrl+Shift+Z`: Undo / Redo.
- **Plugin IDs:** Manufacturer `Amrc`, Plugin Code `VCls` (AU `aumu VCls Amrc`), CLAP ID `com.alanmarcero.openamvirusclassic`.

<details>
<summary>Additional screenshots (Lit, Deep Edit, Silicon Inspector)</summary>

![Lit performance state](docs/screenshots/lit.png)
![Deep OS 4.90 Editor drawer](docs/screenshots/deep_edit.png)
![Silicon Hardware Inspector](docs/screenshots/silicon.png)

</details>

## Building from Source

Requires CMake 3.22+, a C++17 compiler, and platform JUCE 8 dependencies. Pass `-DOPENAMVIRUSCLASSIC_JUCE_DIR=<path>` to reuse a local JUCE 8.0.9 checkout (otherwise CMake fetches it automatically). Pass `-DOPENAM_VIRUSCLASSIC_TRADEMARK_FREE=ON` to replace the front-panel wordmarks with `OPENAM | CLASSIC`.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel 4
ctest --test-dir build -C Release --output-on-failure
```

## Licensing

- Source code is licensed under the **Mozilla Public License 2.0** (`LICENSE`), written clean-room from hardware datasheets and the Access Virus manual (no GPL-3.0 `dsp56300`/`gearmulator` or MAME code).
- Embedded static fonts under `fonts/` are licensed under the SIL Open Font License 1.1 (`fonts/OFL-*.txt`).
- The firmware files in `roms/` are excluded from the MPL-2.0 grant; see [`roms/README.md`](roms/README.md).
