# OpenAM-VirusClassic changes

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
