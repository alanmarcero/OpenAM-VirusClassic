# OpenAM-VirusClassic changes

## 1.0.11
- Add top-level MIDI Learn and MIDI Unlearn items to every parameter right-click menu, an in-editor MIDI Learn status and confirmation banner (Esc or click to cancel), and friendly parameter names in the footer bar while learning.
- Allow CC 0 and CC 32 to be learned or mapped even when Ignore Program Change is enabled (bypassing Bank Select when consumed) while ignoring Channel Mode Messages (CC 120-127) during MIDI Learn.

## 1.0.10
- Removed firmware ROM files from the repository and release builds (bring your own Virus Classic OS 4.90 `.zip`, `.mid` pair, or 512 KB `.bin` ROM via `LOAD ROM`, drag-and-drop, or the `ROMs` folder).

## 1.0.9
- Accelerated `DSP56362` and `80C535` real-time DAW throughput on Windows (`/clang:-O3` core flags, `preserve_most` cold helpers on x64/ARM64, in-object memory arrays, `OMR.DE` ROM overlay, fast linear dual-parallel AGU, direct `80C535` fast-memory pointers, dirty-driven parameter sync, and skipped `OUT 2`/`OUT 3` resampling when auxiliary buses are disabled).

## 1.0.8
- Added a 20 px bottom version footer bar showing `v1.0.8` across normal, Deep Edit, and Silicon views without overlapping controls, keybed, wood cheeks, or the resize grip.
- Excluded Python host/test processes (`python`, `python3*`, `pythonw`) from automatic last-session state persistence.
- Enabled `/Zc:lambda` on MSVC and separated deterministic DSP56362 idle-load checks from CI wall-clock timing jitter.

## 1.0.7
- Added Single vs Multi `.syx` export tooltips, section-qualified stepper and switch tooltips, Unison model and `[CC n]` knob tooltips, wheel/meter tooltips, and `Osc 3 Detune` UI labels.
- Synchronized Multi Mix strip levels and pans from live emulated RAM, linked `F1+F2` right-click Value edits across both filters, and widened the `A>B` toolbar button.
- Direct value entry parses formatted parameter values, async file choosers use `SafePointer`, and resetting to default clears active MIDI CC overrides.

## 1.0.6
- Reserve a 16 MB stack on MSVC for console test tools and set JUCEApplicationBase::createInstance in test_virusclassic_ui.

## 1.0.5
- Set JUCEApplicationBase::createInstance in OpenAMVirusClassicShot before GUI initialization for headless X11 menu verification.

## 1.0.4
- The switch tooltips show both caption lines. FILTER ROUTING showed "FILTER", ENV MODE showed "ENV", and FILT 1 MODE and FILT 2 MODE showed the same text as the FILT 1 and FILT 2 select buttons.
- Osc 1 and Osc 2 Wave Sel use the wave names of the OS 4.90 display: Sin, Tri, then Wave 3 to Wave 64. The host text, the WAVE SEL / PW tooltip and the Deep Edit OSC 1 WAVE and OSC 2 WAVE knobs showed the raw value 0 to 63. Typing a shown name, such as "Wave 12", sets that wave. Saved patches and automation keep their values.
- Osc 3 Mode numbers its waves Wave 3 to Wave 64, as the OS 4.90 display does. It showed Wave 2 to Wave 63, one below the number that the LFO shapes and the Wave Sel text give the same wave. Saved patches and automation keep their values.

## 1.0.3
- The delay and reverb add their wet signal. The emulated DSP read the DMA status register as 0, so the OS 4.90 effect code returned early on every pass, and raising Delay/Rev Send only lowered the dry signal. A note at send 100 leaves -19.4 dBFS of delay and -2.0 dBFS of reverb 0.5 s after note-off.
- The delay and reverb use CPU whenever Delay/Rev Mode is on, even at send 0. The emulated DSP does about 9% more work with the delay on and about a third more with the reverb on. Every program in Alan M Bank A has the delay on at send 0.
- The plugin reports a 793 s tail (it reported 4 s), which covers the longest amp release through the chorus, the phaser and the delay at maximum, so offline bounces keep the whole tail. Reverb Decay 127 never fades, as the manual describes, so no tail covers it.
- Arp Pattern, Arp Clock and Input Select cover the full OS 4.90 ranges. Patches such as F025, C000 and C033 were clamped on load and saved back clamped. Saved host automation on these three parameters can land on a different value, because each range is wider.
- The Part Vol and Pan strips of the multi mixer change their own part. They sent CC 7 and CC 10 on the MIDI channel with the part's number, so in the factory multis, where Part 11 listens on channel 14, they changed the wrong part or no part.
- Host text shows OS 4.90 units and names: Clock Tempo in BPM, Arp Swing in percent, Keyfollow Base as a note, Arp Octave Range as 1 to 4, the LFO shapes by name with Wave 3 to 64, and the 117 modulation destinations by name. It showed the raw value, such as Clock Tempo 57 for 120 BPM. Typing a shown value, such as "120 BPM" or "C3", sets that value.
- Destination values 117 to 122, which OS 4.90 does not define, no longer reach the synth or exported patches. The host range stays 0 to 122.
- The ANALOG menu has a Lock / CC / Value item with Lock, CC Assignment and Value for the model, body and vintage parameters, as on the other controls.
- The SoftClip limiter passes audio below 0.70 of its ceiling unchanged.
- Switch parameters restore as fully on or off when a session loads.
- The patch browser tooltip lists the two bundled Alan M banks.
- Two bundled programs, slot 18 of Alan M Bank A and slot 24 of Alan M: Virus TI Classic, are renamed "LD Accent".
- The A>B button is wide enough for its label in wider fonts such as Verdana.
- The README lit and silicon images show the LCD and LEDs of A000 BA Air4Lfe, the program on the toolbar.
