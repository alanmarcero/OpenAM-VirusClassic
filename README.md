# OpenAM-VirusClassic

> Independent hardware-emulated software recreation of the Virus Classic hardware synthesizer.

![OpenAM-VirusClassic front panel](docs/screenshots/preview.png)

Cross-platform JUCE 8 synthesizer plugin and standalone app (**Windows VST3 / CLAP / Standalone `.exe`**, **macOS 11.0+ Universal `arm64;x86_64` VST3 / AU / CLAP / Standalone `.app` + `.pkg`**, and **Linux VST3 / LV2 / CLAP / Standalone**) executing the unmodified **Virus Classic OS 4.90 Build 061 (`vcl_490`)** firmware on clean-room emulated **Siemens `SAB 80C535-N` (12 MHz)** and **Motorola `DSP56362` (108 MHz boot / 100-101 MHz runtime)** silicon.

## Pre-Loaded Firmware & Presets

The unmodified OS 4.90 Build 061 firmware MIDI files (`roms/first_cl_061_release.mid` and `roms/second_cl_1024.mid`) are bundled directly in the repository and decoded at startup into the verified 512 KB flash image (`CRC32 a202e443`, `SHA-1 33d5f4ebbacc817ab1e5dd572e8dc755f6c5e253`). On fresh boot, RAM Bank `A` is seeded with **`Alan M Bank A`** and the plugin opens immediately onto **`A000 BA Air4Lfe`**, while RAM Bank `B` and ROM Banks `C-H` retain the factory Single presets (including immutable ROM Bank `C`, the factory copy of Bank `A` with `C000 AutoBendBC` and `C127 - START -`) and the **128 Multi presets** remap Bank `A` part references to ROM Bank `C`. Both embedded read-only preset banks by Alan Marcero remain featured at the top of the Patch Browser (**`Alan M Bank A`**, 128 presets, and **`Alan M: Virus TI Classic`**, 63 presets; **1,343 presets** total — see [`presets/README.md`](presets/README.md)). *(In the official `roms/second_cl_1024.mid` image, Bank G and Bank H, flash Sectors 14 and 15, are byte-identical across all 128 presets, `CRC32 0xef720974`.)*

You can also drag and drop or use **`LOAD ROM`** (top bar or Settings) to load a custom Virus Classic OS 4.90 (`cmd=0x59`) or compatible Virus B OS 4.90 (`.zip`, `.mid` pair, or raw `524,288`-byte `.bin`) dump and restore the bundled firmware at any time. *(When loading a `.zip` archive, `OS in Chunks/` is automatically ignored.)*

## Hardware Architecture

- **Real dual-chip synthesis at native `46,875 Hz` (`12 MHz / 256`):** 24 voices, 16-part multitimbral, 24-bit output (`OUT 1` main + optional stereo `OUT 2` / `OUT 3` + optional mono/stereo `EXT IN` sidechain), resampled with a zero-allocation Catmull-Rom cubic resampler (`0.000 cents` drift across `44.1 / 48 / 96 kHz`).
- **Full OS 4.90 engine:** 3 oscillators + Sub + Noise, 13 FM modes, 3 LFOs (68 shapes), `3x6` modulation matrix (`Assign 1`: 1 dest, `Assign 2`: 2 dests, `Assign 3`: 3 dests; 28 sources) plus Velocity modulation, Delay/Reverb (`26` modes `0..25`: `Off`, `Delay`, `Reverb`, `Rev+Feedb1/2`, 4 ratio delays `2:1, 4:3, 4:1, 8:7`, and 17 multi-tap pattern delays `Pattern 1+1..5+5`; Reverb offers 4 types: `Ambience`, `SmallRoom`, `LargeRoom`, `Hall`), 6-stage phaser, chorus, ring modulator, analog boost, 15 filter saturation curves (`PageA #49`), `EFFECTS` Distortion block with 12 curves (`Off..HighPass`, `PageB #100`), 32-band vocoder (`Mode` selector, 13 entries in OS 4.90 `EFFECTS`), unison, arpeggiator (Delay/Reverb clock: 17 entries `Off..3/4`; Arp clock: 18 entries `Off..1/1`; LFO 1–3 clock: 22 entries `Off..16/1`), adaptive control smoothing, input follower/ringmod, global Pure Tuning (hardware `CTRL` menu item 25, `PageC part=0x40 #76`, `0=Tempered, 1..`; not a Single-patch `PageB` or Deep Edit control), and Definable 1 & 2 soft knobs.
- **Peripherals:** `HDI08` (gated on active-low `P3.3`), `ESAI` (with `SAISR.TFS` frame sync and `TCR.TLIE` last-slot gate, fast-to-long `P:$0038` vector transition), Triple Timer (`TCPR1`/`TCPR2` active-low PWM driving both breathing yellow LFO Rate LEDs), `GPIOD`, `SHI`, 4-bit `HD44780`/`LM16255` 2x16 LCD, 32 ADC pots, 30 tactile switches, and 51 matrix LEDs.
- **Measured single-core CPU (pure C++17 interpreter, Apple M4 Pro, arm64 Release `-O3 -ffp-contract=off`, 48 kHz):** ~`4.4%` idle, ~`32.8%` 4-voice (`A127`) / 4-note twin unison (`A000`, 8v), ~`26.2%` 12-voice (`A127`), ~`42.2%` 12-note twin unison (`A127`, 24v), ~`52.4%` 24-voice + Reverb/Phaser/Osc 3/LFO 3 (`A127`), and ~`54.8%` 12-note twin-unison chord (`A000`, 24v) (`0` unknown opcodes across all 1,024 presets). The first instance cold-boots in ~`2.7 s` and shares a booted template so additional instances open in ~`0.1 ms`.

## Interface & Workflow

- **Panoramic Virus Classic Keyboard (`1840 x 808`, resizable, aspect-locked):** Bright crimson-red powder-coated steel faceplate with deep-burgundy curved-tab section zones, integrated **`ANALOG UNISON`** ensemble module (`[UNISON]`, `[ANALOG 60%]` with right-click Model/Body/Vintage circuit menu, `VOICES`, `DETUNE`, `SPREAD`), oiled dark mahogany end cheeks and horizontal keybed rail, fluted satin-black knobs, 30 beveled tactile switches, yellow dome LEDs with 3-tier optical bloom, recessed green-yellow 2x16 `LM16255` LCD, left-hand `PITCH` (spring-return) and `MOD` (latching) wheels, and a 49-key `C2-C6` playable keybed with Y-axis velocity and vertical-drag aftertouch.
- **Deep Edit & Silicon drawers:** Toggle `DEEP EDIT` for direct access to `185` Deep Edit controls (`217` verified OS 4.90 parameters total including the 32 front-panel knobs), the `3x6` Mod Matrix, Velocity modulation, and the 16-part Multi mixer (global `CTRL` menu items such as Pure Tuning remain accessible via the front-panel LCD), or `SILICON` for live `SAB 80C535` / `DSP56362` telemetry, `OUT 1/2/3` meters, and oscilloscope.
- **Patch & Bank Browser:** Search, filter, and organize the bundled **`Alan M Bank A`** (128) and **`Alan M: Virus TI Classic`** (63) read-only banks (loaded into the live Single edit buffer without modifying RAM `A`/`B`), Banks `A-H`, `Multi`, and persistent user `.syx` banks (`Save` / `Save As` write to the currently selected user bank or default `User` bank). Import/export `.syx` Single patches and export the active Single (`A-H`) or `Multi` bank (128 dumps) or selected user bank as a `.zip` patch pack via **`Exp .zip`**.
- **Controls & shortcuts:**
  - Right-click or Alt-click any knob or Deep Edit control for **`Lock Param`**, **`CC Assignment`** (including MIDI Learn), and **`Value`**. Locked parameters stay unchanged across program changes, SysEx imports, and Random Sound while still responding to direct edits and live MIDI CC.
  - `Shift`-drag for fine adjustment; double-click to reset to default; scroll wheel steps knobs and `MOD` wheel (`PITCH` wheel ignores scroll wheel).
  - 25-key QWERTY keyboard (`C3-C5`): `Z S X D C V G B H N J M` and `Q 2 W 3 E R 5 T 6 Y 7 U I` (off by default via `qwertyCaptureEnabled = false` so DAW shortcuts are not stolen; enable in Settings).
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

Requires CMake 3.22+, a C++17 compiler, and platform JUCE 8 dependencies (macOS 11.0+ deployment target). Pass `-DOPENAMVIRUSCLASSIC_JUCE_DIR=<path>` to reuse a local JUCE 8.0.9 checkout (otherwise CMake fetches it automatically).

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel 4
ctest --test-dir build -C Release --output-on-failure
```

On Windows with a Visual Studio generator, configure with `-T ClangCL` (or run `.\build.ps1`, which adds `-T ClangCL` automatically when using Visual Studio):

```powershell
cmake -B build -T ClangCL -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel 4
ctest --test-dir build -C Release --output-on-failure
```

## Licensing

- Source code is licensed under the **Mozilla Public License 2.0** (`LICENSE`), written clean-room from hardware datasheets and the Virus Classic manual (no GPL-3.0 `dsp56300`/`gearmulator` or MAME code).
- Embedded static fonts under `fonts/` are licensed under the SIL Open Font License 1.1 (`fonts/OFL-*.txt`).
- Bundled preset banks under `presets/` are authored by Alan Marcero, separate from `roms/`; see [`presets/README.md`](presets/README.md).
- The firmware files in `roms/` are excluded from the MPL-2.0 grant; see [`roms/README.md`](roms/README.md).
