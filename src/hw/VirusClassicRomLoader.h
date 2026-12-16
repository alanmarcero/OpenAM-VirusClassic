/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-VirusClassic) */
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace virusclassic {

struct VirusClassicRomImage {
    static constexpr size_t kFlashSize = 524288; // AM29F040 512 KB (16 x 32 KB sectors)
    static constexpr size_t kSectorSize = 32768;
    static constexpr uint32_t kOfficialVcl490Crc32 = 0xa202e443u;
    static constexpr const char* kOfficialVcl490Sha1 = "33d5f4ebbacc817ab1e5dd572e8dc755f6c5e253";
    static constexpr const char* kOfficialVcl490Sha256 =
        "2174b100d6c36600d5fb9157a325aba4d23ff5c6364670ef33091b603f2400f4";

    std::vector<uint8_t> flash; // 524,288 bytes
    uint32_t crc32 = 0;
    std::string sha1Hex;
    std::string sha256Hex;
    std::string versionTag;
    std::string sourcePath;
    std::string statusMessage;
    uint32_t dspChunkWordCount = 0;
    bool valid = false;
    bool officialVcl490 = false;
    bool bundled = false;
};

struct FactoryPresetInfo {
    std::string name;
    uint8_t bank = 0;    // 0=A, 1=B, 2=C, 3=D, 4=E, 5=F, 6=G, 7=H, 8=Multi
    uint8_t program = 0; // 0..127
    uint8_t category1 = 0;
    uint8_t category2 = 0;
    uint8_t versionByte = 0;
};

class VirusClassicRomLoader {
public:
    static bool loadBundledRom(VirusClassicRomImage& out);
    static bool loadFromFile(const std::string& path, VirusClassicRomImage& out);
    static bool loadFromMidPair(const std::string& firstMidPath,
                                const std::string& secondMidPath,
                                VirusClassicRomImage& out);
    static bool loadFromMemory(const uint8_t* data, size_t size,
                               const std::string& sourceLabel, VirusClassicRomImage& out);
    static bool loadFromMidBuffers(const uint8_t* firstData, size_t firstSize,
                                   const uint8_t* secondData, size_t secondSize,
                                   const std::string& sourceLabel, VirusClassicRomImage& out);

    // Search standard user Documents / Downloads / Desktop / workspace directories.
    static std::string findDefaultRomPath();

    // Parse all 768 ROM Single presets (Banks C..H, Sectors 10..15) + 128 Multi presets (Sector 9).
    static std::vector<FactoryPresetInfo> extractFactoryPresets(const VirusClassicRomImage& rom);

    // Count total 24-bit DSP words across Sectors 3..7 using the 8051 DJNZ 3-byte chunk header.
    static uint32_t countDspChunkWords(const std::vector<uint8_t>& flash);

    // Pure checksum & DEFLATE helpers (zero external dependencies).
    static uint32_t computeCrc32(const uint8_t* data, size_t size);
    static std::string computeSha1Hex(const uint8_t* data, size_t size);
    static std::string computeSha256Hex(const uint8_t* data, size_t size);
    static bool inflateRaw(const uint8_t* src, size_t srcLen,
                           std::vector<uint8_t>& out, size_t expectedLen = 0);
};

} // namespace virusclassic
