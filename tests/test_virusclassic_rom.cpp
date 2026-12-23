/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-VirusClassic) */
#include "hw/VirusClassicRomLoader.h"

#include <cstring>
#include <fstream>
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
    static constexpr char kRomCopyrightPrefix[] = {
        '(', 'C', ')', char(0x41), char(0x43), char(0x43), char(0x45), char(0x53), char(0x53), '\0'
    };
    const std::string tag = std::string(kRomCopyrightPrefix) + " [SYNTHETIC-TEST][vcl_490]";
    std::memcpy(synth.data() + 0x39251u, tag.data(), tag.size());

    virusclassic::VirusClassicRomImage img;
    const bool ok = virusclassic::VirusClassicRomLoader::loadFromMemory(
        synth.data(), synth.size(), "synthetic.bin", img);
    check(ok && img.valid, "Raw 512 KB .bin passes structural validation");
    check(!img.officialVcl490, "Synthetic .bin does not falsely report official vcl_490 checksum");

    // Regression: ZIP locOff + 30 uint32 overflow must be rejected without OOB read.
    auto makeOverflowZip = [](uint32_t locOff) {
        const std::string name = "first_cl_061_release.mid";
        std::vector<uint8_t> z(46u + name.size() + 22u, 0u);
        auto wr16 = [&](size_t off, uint16_t v) {
            z[off] = static_cast<uint8_t>(v & 0xFFu);
            z[off + 1u] = static_cast<uint8_t>(v >> 8);
        };
        auto wr32 = [&](size_t off, uint32_t v) {
            z[off] = static_cast<uint8_t>(v & 0xFFu);
            z[off + 1u] = static_cast<uint8_t>((v >> 8) & 0xFFu);
            z[off + 2u] = static_cast<uint8_t>((v >> 16) & 0xFFu);
            z[off + 3u] = static_cast<uint8_t>(v >> 24);
        };
        wr32(0u, 0x02014B50u); // Central directory header signature
        wr16(10u, 0u);         // Stored
        wr32(20u, 16u);        // compSize
        wr32(24u, 16u);        // uncompSize
        wr16(28u, static_cast<uint16_t>(name.size()));
        wr32(42u, locOff);
        std::memcpy(z.data() + 46u, name.data(), name.size());
        const size_t eocd = 46u + name.size();
        wr32(eocd, 0x06054B50u);
        wr16(eocd + 8u, 1u);
        wr16(eocd + 10u, 1u);
        wr32(eocd + 12u, static_cast<uint32_t>(eocd));
        wr32(eocd + 16u, 0u);
        return z;
    };
    for (uint32_t badOff : { 0xFFFFFFF0u, 0xFFFFFFE5u, 0xFFFFFFFFu }) {
        const auto badZip = makeOverflowZip(badOff);
        virusclassic::VirusClassicRomImage badImg;
        check(!virusclassic::VirusClassicRomLoader::loadFromMemory(
                  badZip.data(), badZip.size(), "overflow.zip", badImg),
              "ZIP with overflowing locOff is rejected safely");
    }

    // Regression: SMF 8 + hdrLen uint32 overflow and truncated/oversized DEFLATE streams rejected.
    const uint8_t badSmf[16] = {
        'M','T','h','d', 0xFF,0xFF,0xFF,0xFC, 0x00,0x00, 0x00,0x01, 0x01,0xE0, 0x00,0x00
    };
    virusclassic::VirusClassicRomImage badSmfImg;
    check(!virusclassic::VirusClassicRomLoader::loadFromMidBuffers(
              badSmf, sizeof(badSmf), badSmf, sizeof(badSmf), "bad.mid", badSmfImg),
          "SMF with overflowing 8 + hdrLen is rejected safely");

    std::vector<uint8_t> infOut;
    const uint8_t truncDeflate[2] = { 0x05u, 0x00u }; // bfinal=1, btype=2 (dynamic), truncated
    check(!virusclassic::VirusClassicRomLoader::inflateRaw(truncDeflate, sizeof(truncDeflate), infOut, 64u),
          "Truncated dynamic DEFLATE stream is rejected safely");
    check(!virusclassic::VirusClassicRomLoader::inflateRaw(truncDeflate, sizeof(truncDeflate), infOut, 64u * 1024u * 1024u),
          "DEFLATE with oversized expectedLen (> 32 MB) is rejected safely");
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
    static constexpr char kRomCopyrightPrefix[] = {
        '(', 'C', ')', char(0x41), char(0x43), char(0x43), char(0x45), char(0x53), char(0x53), '\0'
    };
    const std::string expectedTag = std::string(kRomCopyrightPrefix) + " [03-25-2004-13:53:10][vcl_490]";
    check(rom.versionTag.find(expectedTag) != std::string::npos,
          label + " version tag matches vcl_490 (" + rom.versionTag + ")");
    check(rom.dspChunkWordCount == 45246u,
          label + " DSP chunks across Sectors 3..7 equal 45,246 words (got " +
              std::to_string(rom.dspChunkWordCount) + ")");
    const uint8_t* bankG = rom.flash.data() + 14u * virusclassic::VirusClassicRomImage::kSectorSize;
    const uint8_t* bankH = rom.flash.data() + 15u * virusclassic::VirusClassicRomImage::kSectorSize;
    check(std::memcmp(bankG, bankH, virusclassic::VirusClassicRomImage::kSectorSize) == 0 &&
              virusclassic::VirusClassicRomLoader::computeCrc32(bankG, virusclassic::VirusClassicRomImage::kSectorSize) == 0xEF720974u,
          label + " Bank G and Bank H are byte-identical in official OS 4.90 (CRC32 0xef720974)");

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
    if (!zipPath.empty() && std::ifstream(zipPath).good()) {
        virusclassic::VirusClassicRomImage fromZip;
        const bool okZip = virusclassic::VirusClassicRomLoader::loadFromFile(zipPath, fromZip);
        check(okZip, "ZIP archive loaded cleanly while ignoring OS in Chunks/: " + zipPath);
        verifyOfficialRom(fromZip, "ZIP");
    }

    std::cout << "=== ROM Tests: " << (gFailures == 0 ? "ALL PASSED" : "FAILED")
              << " (" << gFailures << " failure(s)) ===\n";
    return (gFailures == 0) ? 0 : 1;
}
