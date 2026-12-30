# Virus Classic OS 4.90 Build 061 Firmware ROM Setup

This repository does **not** distribute Virus Classic firmware ROM files. Supply your own legally obtained Virus Classic OS 4.90 (or compatible Virus B OS 4.90) firmware image.

## Accepted Formats

- Official OS 4.90 archive (`Virus_Classic490x061_INT.zip` — `OS in Chunks/` is automatically ignored)
- Standard MIDI File update pair (`first_cl_061_release.mid` + `second_cl_1024.mid`)
- Raw decoded 512 KB (`524,288`-byte) flash image (`.bin` / `.rom`)

Verified official OS 4.90 Build 061 (`vcl_490`) flash image checksums:
- Size: `524,288` bytes
- CRC32: `a202e443`
- SHA-1: `33d5f4ebbacc817ab1e5dd572e8dc755f6c5e253`
- SHA-256: `2174b100d6c36600d5fb9157a325aba4d23ff5c6364670ef33091b603f2400f4`
- Build stamp: `[03-25-2004-13:53:10][vcl_490]`

## Loading the ROM

1. Click **`LOAD ROM`** in the top bar (or in Settings) and select your `.zip`, `.mid` pair, or `.bin` file, or drag and drop it onto the plugin window.
2. Or place the ROM files in one of the auto-discovered folders:
   - `~/Documents/Alan Marcero/OpenAM-VirusClassic/ROMs/`
   - `~/Documents/OpenAM-VirusClassic/ROMs/`
   - This local `roms/` folder when building and testing from source (git-ignored).

OpenAM-VirusClassic is an independent hardware-emulated software recreation and is not affiliated with or endorsed by the original hardware manufacturer.
