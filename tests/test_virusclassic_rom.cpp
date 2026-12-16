/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-VirusClassic) */
#include "hw/VirusClassicRomLoader.h"

#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace {

int gFailures = 0;

void check(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++gFailures;
        return;
    }
    std::cout << "[PASS] " << msg << "\n";
}

void testCryptoAndSynthetic() {
    const uint8_t abc[3] = { 'a', 'b', 'c' };
    check(virusclassic::VirusClassicRomLoader::computeSha1Hex(abc, 3) ==
              "a9993e364706816aba3e25717850c26c9cd0d89d",
          "SHA-1 matches FIPS 180-4 'abc' vector");
    check(virusclassic::VirusClassicRomLoader::computeSha256Hex(abc, 3) ==
              "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
          "SHA-256 matches FIPS 180-4 'abc' vector");
    check(virusclassic::VirusClassicRomLoader::computeCrc32(
              reinterpret_cast<const uint8_t*>("123456789"), 9) == 0xCBF43926u,
          "CRC-32 matches IEEE 802.3 check value");

    std::vector<uint8_t> synth(virusclassic::VirusClassicRomImage::kFlashSize, 0xFF);
    synth[0] = 0x02;
    synth[1] = 0x00;
    synth[2] = 0xCB;
    const char* tag = "(C)ACCESS [SYNTHETIC-TEST][vcl_490]";
    std::memcpy(synth.data() + 0x39251u, tag, std::strlen(tag));

    virusclassic::VirusClassicRomImage img;
    const bool ok = virusclassic::VirusClassicRomLoader::loadFromMemory(
        synth.data(), synth.size(), "synthetic.bin", img);
    check(ok && img.valid, "Raw 512 KB .bin passes structural validation");
    check(!img.officialVcl490, "Synthetic .bin does not falsely report official vcl_490 checksum");
}

void verifyOfficialRom(const virusclassic::VirusClassicRomImage& rom, const std::string& label) {
    check(rom.valid, label + " loaded cleanly (" + rom.statusMessage + ")");
    if (!rom.valid)
        return;
    check(rom.flash.size() == 524288u, label + " flash size is 524,288 bytes");
    check(rom.crc32 == 0xa202e443u, label + " CRC32 == 0xa202e443");
    check(rom.sha1Hex == "33d5f4ebbacc817ab1e5dd572e8dc755f6c5e253",
          label + " SHA-1 matches official vcl_490");
    check(rom.sha256Hex == "2174b100d6c36600d5fb9157a325aba4d23ff5c6364670ef33091b603f2400f4",
          label + " SHA-256 matches official vcl_490");
    check(rom.officialVcl490, label + " recognized as official OS 4.90 Build 061");
    check(rom.versionTag.find("(C)ACCESS [03-25-2004-13:53:10][vcl_490]") != std::string::npos,
          label + " version tag matches vcl_490 (" + rom.versionTag + ")");
    check(rom.dspChunkWordCount == 45246u,
          label + " DSP chunks across Sectors 3..7 equal 45,246 words (got " +
              std::to_string(rom.dspChunkWordCount) + ")");

    const auto presets = virusclassic::VirusClassicRomLoader::extractFactoryPresets(rom);
    check(presets.size() == 896u,
          label + " extracted 896 ROM presets (768 Singles C..H + 128 Multis)");
    if (presets.size() == 896u) {
        check(presets[0].name == "AutoBendBC" && presets[0].versionByte == 0x07u,
              label + " Bank C000 = 'AutoBendBC' (v=0x07)");
        check(presets[127].name == " - START -", label + " Bank C127 = ' - START -'");
        check(presets[128].name == "AndromdaHS", label + " Bank D000 = 'AndromdaHS'");
        check(presets[255].name == "Zorch HS", label + " Bank D127 = 'Zorch HS'");
        check(presets[256].name == "AESound zs", label + " Bank E000 = 'AESound zs'");
        check(presets[384].name == "7thHeavnJS", label + " Bank F000 = '7thHeavnJS'");
        check(presets[512].name == "AandreasM@", label + " Bank G000 = 'AandreasM@'");
        check(presets[639].name == "Zyntar M@", label + " Bank G127 = 'Zyntar M@'");
        check(presets[640].name == "AandreasM@", label + " Bank H000 = 'AandreasM@'");
        check(presets[767].name == "Zyntar M@", label + " Bank H127 = 'Zyntar M@'");
        check(presets[768].name == "Sequencer" && presets[768].versionByte == 0x01u,
              label + " Multi M000 = 'Sequencer' (v=0x01)");
        check(presets[895].name == " BAEUMI", label + " Multi M127 = ' BAEUMI'");
    }
}

} // namespace

int main(int argc, char** argv) {
    std::cout << "=== OpenAM-VirusClassic ROM Decoder Tests ===\n";
    testCryptoAndSynthetic();

    virusclassic::VirusClassicRomImage bundled;
    const bool okBundled = virusclassic::VirusClassicRomLoader::loadBundledRom(bundled);
    check(okBundled && bundled.bundled, "Bundled OS 4.90 Build 061 decoded unconditionally");
    verifyOfficialRom(bundled, "Bundled");

    // Round-trip raw 512 KB .bin buffer load.
    virusclassic::VirusClassicRomImage fromRaw;
    const bool okRaw = virusclassic::VirusClassicRomLoader::loadFromMemory(
        bundled.flash.data(), bundled.flash.size(), "roundtrip.bin", fromRaw);
    check(okRaw && fromRaw.crc32 == bundled.crc32, "Raw 512 KB .bin round-trip matches CRC32");

    // Optional zip archive verification (confirms OS in Chunks/ is ignored).
    std::string zipPath = (argc > 1) ? std::string(argv[1]) : std::string();
    if (zipPath.empty()) {
        const std::string def = virusclassic::VirusClassicRomLoader::findDefaultRomPath();
        if (def.size() >= 4 && def.compare(def.size() - 4, 4, ".zip") == 0)
            zipPath = def;
    }
    if (!zipPath.empty() && std::filesystem::exists(zipPath)) {
        virusclassic::VirusClassicRomImage fromZip;
        const bool okZip = virusclassic::VirusClassicRomLoader::loadFromFile(zipPath, fromZip);
        check(okZip, "ZIP archive loaded cleanly while ignoring OS in Chunks/: " + zipPath);
        verifyOfficialRom(fromZip, "ZIP");
    }

    std::cout << "=== ROM Tests: " << (gFailures == 0 ? "ALL PASSED" : "FAILED")
              << " (" << gFailures << " failure(s)) ===\n";
    return (gFailures == 0) ? 0 : 1;
}
