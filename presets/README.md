# Bundled Preset Banks

This directory contains original and translated Access Virus Classic (OS 4.90) Single Dump (`.syx`) patch banks by **Alan Marcero**, embedded into the plugin at build time (`VirusClassicPresets`) and featured as read-only banks at the top of the Patch Browser.

## Files

| File | Browser Name | Slots | Size (bytes) | Format | SHA-256 |
|---|---|---:|---:|---|---|
| `Alan_M_VirusClassic_Bank_A.syx` | `Alan M Bank A` | 128 | 34,176 | 267-byte Single Dumps (`cmd=0x10`, `bank=1`, `prog=0..127`, `dev=0x10`, `ver=7`) | `579ef440c56ea4c777a10ed6c18c4040a63f2f676b5b98ac7a6d1a764a017425` |
| `Alan_M_VirusTI_ClassicSubset_63.syx` | `Alan M: Virus TI Classic` | 63 | 16,821 | 267-byte Single Dumps (`cmd=0x10`, `bank=1`, `prog=0..62`, `dev=0x10`, `ver=7`) | `4f2a52c85b8d8ba3c5077af008b1fc8ecec2d0c11837f8cbe01caad08062954b` |

## Bank Compositions

- **`Alan_M_VirusClassic_Bank_A.syx` (128 presets)**
  - Slots `0..50` (**51**): Virus TI `vc_clean` slices (trimmed to OS 4.90 256-byte payloads with `ver=7`, `B[99]` and `B[103..111]` zeroed).
  - Slots `51..106` (**56**): Translated non-chord SH-01A patches.
  - Slots `107..127` (**21**): Translated zero-cross-mod JP-08 patches (category-balanced).
  - Native `B[123]` categories: `Bass: 44`, `Lead: 33`, `Pad: 24`, `Pluck: 17`, `Classic: 10`.
- **`Alan_M_VirusTI_ClassicSubset_63.syx` (63 presets)**
  - Slots `0..62` (**63**): All `classic_ok` Virus TI slices — the 51 `vc_clean` patches plus 12 `non_vc_clean` patches that originally used TI-only Character modes or Assign 4–6 modulation slots.
  - Native `B[123]` categories: `Lead: 25`, `Bass: 24`, `Pluck: 11`, `Pad: 3`.

## Overlap & Usage Notes

- `Alan_M_VirusTI_ClassicSubset_63.syx` overlaps all **51** `vc_clean` Virus TI patches in slots `0..50` of `Alan_M_VirusClassic_Bank_A.syx` (identical 256-byte payloads); only the 12 `non_vc_clean` patches are unique to the 63-slot bank. Enable **Hide Dups** in the Patch Browser to collapse duplicates when viewing **All Banks**.
- Clicking a bundled preset loads its raw OS 4.90 Single Dump into the live Single edit buffer (`bank=0`, `program=0x40`) without overwriting RAM Bank A or Bank B. Both `.syx` files can also be imported directly into RAM Bank A via the plugin's SysEx import menu or hardware MIDI tools.
- On fresh boot, RAM Bank A is seeded with `Alan M Bank A` and the plugin opens on `A000 BA Air4Lfe` (factory Bank A remains intact in immutable ROM Bank C starting at `C000 AutoBendBC`, and factory Multis referencing RAM A are remapped to ROM Bank C; RAM Bank B is untouched, and restoring the bundled ROM resets RAM A to factory `AutoBendBC`). Keep these raw `.syx` files as the source of truth.

## Authorship & Licensing

Both `.syx` files in this `presets/` directory are authored by **Alan Marcero** (© 2026 Alan Marcero). They are completely separate from the proprietary Access Music / Kemper GmbH OS 4.90 firmware and factory preset banks under `roms/` (see [`../roms/README.md`](../roms/README.md)).
