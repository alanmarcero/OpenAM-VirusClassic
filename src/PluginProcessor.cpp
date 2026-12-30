/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-VirusClassic) */
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "VirusClassicPresets.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#if defined(__SSE2__) || defined(_M_X64) || defined(_M_AMD64)
#include <emmintrin.h>
#endif
#include <initializer_list>
#include <map>
#include <utility>

namespace {

constexpr const char* kBankNames[9] = {
    "Bank A (RAM)", "Bank B (RAM)", "Bank C (ROM)", "Bank D (ROM)",
    "Bank E (ROM)", "Bank F (ROM)", "Bank G (ROM)", "Bank H (ROM)",
    "Multi (RAM)"
};

constexpr char kBankLetters[9] = { 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'M' };
constexpr juce::int64 kMaxSysexFileBytes = 16LL * 1024LL * 1024LL;
constexpr size_t kMidiOutReserveBytes = 16384u;
constexpr size_t kMidiBufferEventOverhead = 16u;
constexpr size_t kSysRamGlobalBase = 0x2400u;
constexpr size_t kSysRamModeOff = 0x7F02u; // Live OS 4.90 mode: 0=Single, 1=MultiSingle, 2=Multi
constexpr int kModeToMultiDelayMs = 260;     // OS 4.90 finishes 16-part Multi load (~190 ms) after PageC 0x7A=2
constexpr int kModeToSingleSettleMs = 60;    // Settle gap after PageC 0x7A=0 before restoring PageC #86=0
constexpr int kMultiPcEnableTimeoutMs = 300; // Wait for OS 4.90 to commit PageC #86=1 before sending 0xC0
constexpr int kMultiPcRestoreTurboMs = 80;   // Drain delay after UI Multi PC before restoring PageC #86=0
constexpr int kMultiPcRestoreSlowMs = 180;
constexpr int kMultiPcRestoreSettleMs = 120;
constexpr int kSwitchMinDwellMs = 45;

bool parseVirusClassicLcdHeader(const char line0[17], int& outBank, int& outProg) noexcept {
    int i = 0;
    while (i < 6 && line0[i] == ' ')
        ++i;
    if (i >= 5)
        return false;
    int bank = -1;
    const char c = line0[i];
    if (c >= 'A' && c <= 'H') bank = c - 'A';
    else if (c >= 'a' && c <= 'h') bank = c - 'a';
    else if (c == 'M' || c == 'm') bank = 8;
    else return false;
    ++i;
    if (i >= 6 || line0[i] < '0' || line0[i] > '9')
        return false;
    int prog = 0;
    int digits = 0;
    while (i < 6 && line0[i] >= '0' && line0[i] <= '9' && digits < 3) {
        prog = prog * 10 + (line0[i] - '0');
        ++i;
        ++digits;
    }
    if (prog < 0 || prog > 127)
        return false;
    if (i < 6 && line0[i] != ' ')
        return false;
    outBank = bank;
    outProg = prog;
    return true;
}

uint8_t readSysRamPageCMode(const virusclassic::VirusClassicBoard& board) noexcept {
    if (!board.isBooted() || board.sysRam.size() <= kSysRamModeOff)
        return 0u;
    return static_cast<uint8_t>(board.sysRam[kSysRamModeOff] & 0x7Fu);
}

bool isMultiPrgChgDisabled(const virusclassic::VirusClassicBoard& board) noexcept {
    constexpr size_t kOff = kSysRamGlobalBase + virusclassic::kPageCMultiPrgChg;
    if (!board.isBooted() || board.sysRam.size() <= kOff)
        return false;
    return (board.sysRam[kOff] & 0x7Fu) == 0u;
}

void removeOwnedTempDir(const juce::File& dir) {
    if (!dir.isDirectory())
        return;
    const auto tempRoot = juce::File::getSpecialLocation(juce::File::tempDirectory);
    if (dir.isAChildOf(tempRoot) && !dir.isSymbolicLink())
        dir.deleteRecursively();
}

juce::String formatRomSummary(const virusclassic::VirusClassicRomImage& rom) {
    if (!rom.valid)
        return "No Virus Classic OS 4.90 ROM loaded";
    const juce::String crcHex = juce::String::toHexString(static_cast<int>(rom.crc32)).paddedLeft('0', 8);
    static constexpr char kVendorPrefix[] = {
        '(', 'C', ')', char(0x41), char(0x43), char(0x43), char(0x45), char(0x53), char(0x53), ' ', '\0'
    };
    std::string cleanTag = rom.versionTag;
    if (cleanTag.rfind(kVendorPrefix, 0) == 0)
        cleanTag.erase(0, 10);
    const juce::String tag = cleanTag.empty() ? juce::String("Virus Classic OS 4.90") : juce::String(cleanTag);
    const juce::String sha = rom.sha1Hex.size() >= 12 ? juce::String(rom.sha1Hex.substr(0, 12)) : juce::String();
    return tag + " | CRC32 " + crcHex + " | SHA1 " + sha + "...";
}

bool tryGetDistinctStereoBus(juce::AudioProcessor& proc, juce::AudioBuffer<float>& buffer, int busIndex,
                             std::initializer_list<const float*> used, float*& outL, float*& outR) {
    outL = nullptr;
    outR = nullptr;
    if (proc.getBusCount(false) <= busIndex)
        return false;
    const auto* bus = proc.getBus(false, busIndex);
    if (bus == nullptr || !bus->isEnabled())
        return false;
    auto busBuf = proc.getBusBuffer(buffer, false, busIndex);
    if (busBuf.getNumChannels() < 2)
        return false;
    float* const p0 = busBuf.getWritePointer(0);
    float* const p1 = busBuf.getWritePointer(1);
    if (p0 == nullptr || p1 == nullptr || p0 == p1)
        return false;
    for (const float* u : used) {
        if (p0 == u || p1 == u)
            return false;
    }
    outL = p0;
    outR = p1;
    return true;
}

bool isSafeLeafToken(const juce::String& leaf) {
    return leaf.isNotEmpty() && leaf != "." && leaf != ".." &&
           !leaf.containsChar('/') && !leaf.containsChar('\\') &&
           !leaf.containsChar(static_cast<juce::juce_wchar>(0));
}

juce::String sanitizeNewLeafName(const juce::String& raw) {
    const auto trimmed = raw.trim();
    if (!isSafeLeafToken(trimmed))
        return {};
    const auto legal = juce::File::createLegalFileName(trimmed).trim();
    return isSafeLeafToken(legal) ? legal : juce::String();
}

// Rejects any bankId that does not map directly to a single legal, non-symlink child folder inside root.
juce::File resolveSafeUserBankDir(const juce::File& root, const juce::String& bankId) {
    if (root == juce::File() || root.isSymbolicLink() || !bankId.startsWith("user_"))
        return {};
    const auto rawLeaf = bankId.substring(5);
    if (!isSafeLeafToken(rawLeaf) || rawLeaf != rawLeaf.trim())
        return {};
    if (juce::File::createLegalFileName(rawLeaf).trim() != rawLeaf)
        return {};
    const auto child = root.getChildFile(rawLeaf);
    if (!child.isAChildOf(root) || child.getParentDirectory() != root || child.isSymbolicLink())
        return {};
    return child;
}

juce::File resolveSafeChildFile(const juce::File& dir, const juce::String& fileName) {
    if (dir == juce::File() || dir.isSymbolicLink() || !isSafeLeafToken(fileName))
        return {};
    const auto child = dir.getChildFile(fileName);
    if (!child.isAChildOf(dir) || child.getParentDirectory() != dir || child.isSymbolicLink())
        return {};
    return child;
}

bool isValidExportFile(const juce::File& file) {
    if (file == juce::File() || file.isDirectory() || file.isSymbolicLink())
        return false;
    const auto parent = file.getParentDirectory();
    return parent != juce::File() && isSafeLeafToken(file.getFileName()) &&
           file.isAChildOf(parent) && file.getParentDirectory() == parent;
}

std::vector<uint8_t> buildBankSysexBytes(const uint8_t* bankData, int bank) {
    const bool isMulti = (bank == 8);
    std::vector<uint8_t> all;
    all.reserve(128u * 267u);
    for (int p = 0; p < 128; ++p) {
        const uint8_t* slot = bankData + static_cast<size_t>(p) * 256u;
        const auto syx = isMulti
            ? virusclassic::buildMultiDumpSysex(0x01u, static_cast<uint8_t>(p), slot)
            : virusclassic::buildSingleDumpSysex(static_cast<uint8_t>(bank + 1), static_cast<uint8_t>(p), slot);
        if (syx.size() != 267u)
            return {};
        all.insert(all.end(), syx.begin(), syx.end());
    }
    return all;
}

juce::File makeDefaultUserBanksRoot(const suite::ExtendedSettings& settings, bool& ownsTemp) {
    if (suite::LastSessionState::isPluginHelperProcess()) {
        static std::atomic<uint64_t> sCounter{ 1u };
        const uint64_t seq = sCounter.fetch_add(1u, std::memory_order_relaxed);
        const uint64_t rnd = static_cast<uint64_t>(juce::Random::getSystemRandom().nextInt64());
        ownsTemp = true;
        return juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getChildFile("openam_vc_helper_userbanks_" +
                          juce::String::toHexString(static_cast<juce::int64>(rnd)) + "_" +
                          juce::String(static_cast<juce::int64>(seq)));
    }
    ownsTemp = false;
    const auto custom = settings.userLibraryDir.trim();
    if (custom.isNotEmpty() && juce::File::isAbsolutePath(custom))
        return juce::File(custom);
    return juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
        .getChildFile("Alan Marcero")
        .getChildFile("OpenAM-VirusClassic")
        .getChildFile("UserBanks");
}

bool shouldSkipParamSend(const virusclassic::ParamSpec& spec, bool isMulti, bool isReverbMode) noexcept {
    if (!isMulti && (spec.page == virusclassic::ParamPage::MultiPartVol ||
                     spec.page == virusclassic::ParamPage::MultiPartPan))
        return true;
    if (virusclassic::isSharedReverbParam(spec) && !isReverbMode)
        return true;
    if (virusclassic::isSharedDelayParam(spec) && isReverbMode)
        return true;
    return false;
}

bool shouldSkipRandomizeParam(const virusclassic::ParamSpec& spec) noexcept {
    if (spec.page == virusclassic::ParamPage::PanelPot ||
        spec.page == virusclassic::ParamPage::PageC ||
        spec.page == virusclassic::ParamPage::MultiPartVol ||
        spec.page == virusclassic::ParamPage::MultiPartPan)
        return true;
    return std::strcmp(spec.id, "patch_volume") == 0 ||
           std::strcmp(spec.id, "transpose") == 0 ||
           std::strcmp(spec.id, "category1") == 0 ||
           std::strcmp(spec.id, "category2") == 0 ||
           std::strcmp(spec.id, "soft_knob1_fn") == 0 ||
           std::strcmp(spec.id, "soft_knob2_fn") == 0;
}

void copyHwTelemetry(const virusclassic::VirusClassicBoard::Telemetry& hw,
                     OpenAMVirusClassicProcessor::UiSnapshot& dst) noexcept {
    std::memcpy(dst.lcdLine0, hw.lcdLine0, 17);
    std::memcpy(dst.lcdLine1, hw.lcdLine1, 17);
    std::memcpy(dst.lcdRaw0, hw.lcdRaw0, 16);
    std::memcpy(dst.lcdRaw1, hw.lcdRaw1, 16);
    std::memcpy(dst.lcdCgram, hw.lcdCgram, 64);
    dst.hasLcdRaw = hw.hasLcdRaw;
    dst.ledBits = hw.ledBits;
    dst.lfo1LedPwm = hw.lfo1LedPwm;
    dst.lfo2LedPwm = hw.lfo2LedPwm;
    dst.dspPc = hw.dspPc;
    dst.mcuPc = hw.mcuPc;
    dst.unknownOps = hw.unknownOps;
    dst.dspInsns = hw.dspInsns;
    dst.activeVoices = hw.activeVoices;
    dst.numBanks = hw.numBanks;
    dst.romValid = hw.romValid;
    dst.booted = hw.booted;
}

void maskBytes7Bit(uint8_t* data, size_t count) noexcept {
    for (size_t i = 0; i < count; ++i)
        data[i] = static_cast<uint8_t>(data[i] & 0x7Fu);
}

bool readSysexBytesFromFile(const juce::File& file, juce::MemoryBlock& out) {
    out.reset();
    if (!file.existsAsFile() || file.isSymbolicLink() || file.getSize() < 267 || file.getSize() > kMaxSysexFileBytes)
        return false;
    if (!file.hasFileExtension(".mid"))
        return file.loadFileAsData(out) && out.getSize() >= 267u && static_cast<juce::int64>(out.getSize()) <= kMaxSysexFileBytes;
    auto in = file.createInputStream();
    if (in == nullptr)
        return false;
    juce::MidiFile mf;
    if (!mf.readFrom(*in, false))
        return false;
    for (int t = 0; t < mf.getNumTracks(); ++t) {
        const auto* track = mf.getTrack(t);
        if (track == nullptr)
            continue;
        for (int e = 0; e < track->getNumEvents(); ++e) {
            const auto& msg = track->getEventPointer(e)->message;
            if (!msg.isSysEx())
                continue;
            const auto* raw = msg.getRawData();
            const int len = msg.getRawDataSize();
            if (raw == nullptr || len < 267 || raw[0] != 0xF0u || raw[len - 1] != 0xF7u)
                continue;
            if (static_cast<juce::int64>(out.getSize()) + len > kMaxSysexFileBytes)
                return out.getSize() >= 267u;
            out.append(raw, static_cast<size_t>(len));
        }
    }
    return out.getSize() >= 267u;
}

bool isOnMessageThread() noexcept {
    auto* mm = juce::MessageManager::getInstanceWithoutCreating();
    return mm != nullptr && mm->isThisTheMessageThread();
}

void setParamWithGesture(juce::RangedAudioParameter& param, float rawVal) {
    const float norm = std::clamp(param.convertTo0to1(rawVal), 0.0f, 1.0f);
    param.beginChangeGesture();
    param.setValueNotifyingHost(norm);
    param.endChangeGesture();
}

struct BundledPresetBank {
    const char* id;
    const char* name;
    std::vector<std::array<uint8_t, 256>> patches;
};

const std::array<BundledPresetBank, 2>& bundledPresetBanks() {
    static const std::array<BundledPresetBank, 2> kBanks = [] {
        const auto load = [](const char* id, const char* name, const char* raw, int size) {
            BundledPresetBank bank{ id, name, {} };
            if (raw != nullptr && size > 0) {
                bank.patches = virusclassic::parseSingleDumpsFromSysex(
                    reinterpret_cast<const uint8_t*>(raw), static_cast<size_t>(size));
            }
            return bank;
        };
        return std::array<BundledPresetBank, 2>{{
            load("bundled_alan_m_bank_a", "Alan M Bank A",
                 virusclassicpresets::Alan_M_VirusClassic_Bank_A_syx,
                 virusclassicpresets::Alan_M_VirusClassic_Bank_A_syxSize),
            load("bundled_alan_m_virus_ti_classic", "Alan M: Virus TI Classic",
                 virusclassicpresets::Alan_M_VirusTI_ClassicSubset_63_syx,
                 virusclassicpresets::Alan_M_VirusTI_ClassicSubset_63_syxSize)
        }};
    }();
    return kBanks;
}

const std::array<uint8_t, 256>* findBundledPresetPatch(const juce::String& bankId, int slotIndex) {
    if (slotIndex < 0)
        return nullptr;
    for (const auto& bank : bundledPresetBanks()) {
        if (bankId == bank.id && static_cast<size_t>(slotIndex) < bank.patches.size())
            return &bank.patches[static_cast<size_t>(slotIndex)];
    }
    return nullptr;
}

juce::File getRomConfigFile() {
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Alan Marcero")
        .getChildFile("OpenAM-VirusClassic")
        .getChildFile("rom-path.txt");
}

void saveRomPathConfig(const juce::String& path) {
    const auto cfg = getRomConfigFile();
    cfg.getParentDirectory().createDirectory();
    (void)cfg.replaceWithText(path);
}

void seedAlanMBankAAndBounce(virusclassic::VirusClassicBoard& b) {
    const auto& bankA = bundledPresetBanks()[0];
    if (!b.rom.valid || !b.isBooted() || bankA.patches.size() != 128u)
        return;

    for (int i = 0; i < 128; ++i)
        b.writePresetBytes(0, i, bankA.patches[static_cast<size_t>(i)].data());

    if (b.nvram.size() >= 0x10000u) {
        // Remap factory Multi part bank refs from RAM A (0) to identical ROM C (2).
        for (size_t m = 0; m < 128u; ++m) {
            uint8_t* bankRefs = b.nvram.data() + 0x08000u + m * 256u + 32u;
            for (size_t part = 0; part < 16u; ++part) {
                if (bankRefs[part] == 0u)
                    bankRefs[part] = 2u;
            }
        }
    }

    // Bounce A001 -> A000 so OS 4.90 does not skip a same-slot PC after seeding RAM A.
    b.setTurboMidi(true);
    static constexpr uint8_t kSelA001[5] = { 0xB0u, 0x20u, 0x00u, 0xC0u, 0x01u };
    static constexpr uint8_t kSelA000[5] = { 0xB0u, 0x20u, 0x00u, 0xC0u, 0x00u };
    uint8_t eb[256]{};
    b.pushMidiMessage(kSelA001, sizeof(kSelA001));
    for (int waited = 0; waited < 100; waited += 10) {
        b.runMs(10);
        if (b.readEditBuffer(eb) &&
            std::memcmp(eb + 240u, bankA.patches[1].data() + 240u, 10u) == 0)
            break;
    }
    b.pushMidiMessage(kSelA000, sizeof(kSelA000));
    for (int waited = 0; waited < 250; waited += 10) {
        b.runMs(10);
        if (b.readEditBuffer(eb) &&
            std::memcmp(eb + 240u, bankA.patches[0].data() + 240u, 10u) == 0) {
            b.runMs(40); // Let OS 4.90 finish DSP upload and LCD refresh.
            break;
        }
    }
    b.setTurboMidi(false);
}

std::unique_ptr<virusclassic::VirusClassicBoard> bootOrCloneUserRomBoard(const virusclassic::VirusClassicRomImage& img) {
    if (!img.valid)
        return nullptr;
    struct BootedRomCache {
        std::mutex mutex;
        std::string sha256;
        virusclassic::VirusClassicBoard board;
        bool valid = false;
    };
    static BootedRomCache cache;
    std::lock_guard<std::mutex> lk(cache.mutex);
    if (!cache.valid || cache.sha256 != img.sha256Hex) {
        virusclassic::VirusClassicBoard booted;
        booted.loadRom(img);
        if (!booted.boot(12000))
            return nullptr;
        seedAlanMBankAAndBounce(booted);
        cache.board.copyStateFrom(booted);
        cache.sha256 = img.sha256Hex;
        cache.valid = true;
    }
    auto fresh = std::make_unique<virusclassic::VirusClassicBoard>();
    fresh->copyStateFrom(cache.board);
    return fresh;
}

} // namespace

OpenAMVirusClassicProcessor::ScopedParamSync::ScopedParamSync(OpenAMVirusClassicProcessor& owner, uint8_t mode)
    : owner_(owner) {
    owner_.paramSyncMutex_.lock();
    if (owner_.paramSyncDepth_++ == 0) {
        owner_.paramSyncPendingMode_ = mode;
        const uint32_t curSeq = owner_.paramSyncSeq_.load(std::memory_order_acquire);
        const uint32_t consumedSeq = owner_.lastConsumedSyncSeq_.load(std::memory_order_acquire);
        const bool unconsumed = (curSeq != consumedSeq);
        const bool prevWasFlush = (owner_.paramSyncMode_.load(std::memory_order_acquire) == kSyncModeFlush);
        if (!unconsumed || prevWasFlush) {
            const int fillVal = (unconsumed && prevWasFlush) ? kUnsetLastSent : kKeepLastSent;
            const size_t n = owner_.paramSpecList_.size();
            for (size_t i = 0; i < n; ++i)
                owner_.syncSnapshotVals_[i].store(fillVal, std::memory_order_relaxed);
        }
        owner_.paramSyncSeq_.fetch_add(1u, std::memory_order_seq_cst);
        return;
    }
    if (mode == kSyncModeFlush)
        owner_.paramSyncPendingMode_ = kSyncModeFlush;
}

OpenAMVirusClassicProcessor::ScopedParamSync::~ScopedParamSync() {
    if (--owner_.paramSyncDepth_ == 0) {
        owner_.paramSyncMode_.store(owner_.paramSyncPendingMode_, std::memory_order_release);
        owner_.paramSyncSeq_.fetch_add(1u, std::memory_order_seq_cst);
    }
    owner_.paramSyncMutex_.unlock();
}

OpenAMVirusClassicProcessor::OpenAMVirusClassicProcessor()
    : AudioProcessor(BusesProperties()
                         .withOutput("OUT 1 (Main)", juce::AudioChannelSet::stereo(), true)
                         .withOutput("OUT 2", juce::AudioChannelSet::stereo(), false)
                         .withOutput("OUT 3", juce::AudioChannelSet::stereo(), false)
                         .withInput("EXT IN", juce::AudioChannelSet::stereo(), false)),
      apvts_(*this, nullptr, "OpenAMVirusClassicState", virusclassic::createParameterLayout()),
      midiCc_(apvts_),
      bankCache_(static_cast<size_t>(kNumHwBanks) * kBankBytes, 0u),
      board_(std::make_unique<virusclassic::VirusClassicBoard>()),
      lastSession_(*this, "OpenAM-VirusClassic") {
    for (auto& sw : isPanelSwitchDown)
        sw.store(false, std::memory_order_relaxed);
    for (auto& pk : outPeakNow_)
        pk.store(0.0f, std::memory_order_relaxed);

    paramDirtyListener_.seq = &paramDirtySeq_;
    for (auto* p : getParameters())
        p->addListener(&paramDirtyListener_);

    const auto& specs = virusclassic::paramSpecs();
    paramSpecList_.reserve(specs.size());
    paramRawList_.reserve(specs.size());
    paramCcEntryList_.reserve(specs.size());
    lastSentParamVal_.assign(specs.size(), kUnsetLastSent);
    adoptScratch_.assign(specs.size(), kUnsetLastSent);
    syncSnapshotVals_ = std::make_unique<std::atomic<int>[]>(specs.size());
    for (size_t i = 0; i < specs.size(); ++i) {
        const auto& s = specs[i];
        auto* raw = apvts_.getRawParameterValue(s.id);
        paramSpecList_.push_back(&s);
        paramRawList_.push_back(raw);
        paramCcEntryList_.push_back(midiCc_.findEntry(raw));
        syncSnapshotVals_[i].store(kKeepLastSent, std::memory_order_relaxed);
        if (std::strcmp(s.id, "delay_rev_mode") == 0)
            delayRevModeIdx_ = static_cast<int>(i);
        if (std::strcmp(s.id, "output_select") == 0)
            outputSelectIdx_ = static_cast<int>(i);
    }
    ccUnisonOn_ = midiCc_.findEntry(apvts_.getRawParameterValue("openam_unison_on"));
    ccUnisonModel_ = midiCc_.findEntry(apvts_.getRawParameterValue("openam_unison_model"));
    ccUnisonVoices_ = midiCc_.findEntry(apvts_.getRawParameterValue("openam_unison_voices"));
    ccUnisonDetune_ = midiCc_.findEntry(apvts_.getRawParameterValue("openam_unison_detune"));
    ccUnisonSpread_ = midiCc_.findEntry(apvts_.getRawParameterValue("openam_unison_spread"));
    ccUnisonBody_ = midiCc_.findEntry(apvts_.getRawParameterValue("openam_unison_body"));
    ccUnisonVintage_ = midiCc_.findEntry(apvts_.getRawParameterValue("openam_unison_vintage"));
    analogUnison_.prepare(sampleRate_);

    if (wrapperType != wrapperType_Undefined && !suite::LastSessionState::isPluginHelperProcess())
        extSettings_.loadDefaults("OpenAM-VirusClassic");
    userBanksRoot_ = makeDefaultUserBanksRoot(extSettings_, ownsTempUserBanksRoot_);
    midiOut_.ensureSize(kMidiOutReserveBytes);
    const auto initialSettings = extSettings_;
    applyExtendedSettings(initialSettings);
    lastTurboMidi_ = extSettings_.rt.turboMidi;
    midiOutWasEnabled_ = extSettings_.rt.midiOutEnabled;

    board_->setHostSampleRate(sampleRate_);
    board_->setTurboMidi(extSettings_.rt.turboMidi);
    wireMidiOutCallback(*board_);
    boardInMultiMode_ = false;
    savedEditBuffer_.fill(0);
    savedEditBuffer_[0] = 0x07u;

    if (!loadInitialRom())
        snapshotAllBanksFromBoard(*board_);

    for (size_t i = 0; i < paramRawList_.size(); ++i) {
        if (paramRawList_[i] != nullptr)
            lastSentParamVal_[i] = juce::roundToInt(paramRawList_[i]->load(std::memory_order_relaxed));
    }
    lastObservedSyncSeq_ = paramSyncSeq_.load(std::memory_order_acquire);
    lastConsumedSyncSeq_.store(lastObservedSyncSeq_, std::memory_order_release);
    paramsInitialized_ = true;

    patchManager_.setDatabaseFile(
        suite::LastSessionState::isPluginHelperProcess()
            ? juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("openam_vc_helper_db.json")
            : juce::File());
    rebuildPatchManagerBanksInternal(false);
    forceSyncTelemetryNow();

    const juce::MemoryBlock initSnap = capturePatchOnlyState();
    abSlots_.captureCurrentIntoActive(initSnap);
    undo_.reset(initSnap);

    lastSession_.initialize();
}

OpenAMVirusClassicProcessor::~OpenAMVirusClassicProcessor() {
    cancelPendingUpdate();
    lastSession_.shutdown();
    for (auto* p : getParameters())
        p->removeListener(&paramDirtyListener_);
    if (ownsTempUserBanksRoot_)
        removeOwnedTempDir(userBanksRoot_);
}

void OpenAMVirusClassicProcessor::wireMidiOutCallback(virusclassic::VirusClassicBoard& target) {
    target.setMidiOutCallback([this](uint8_t byte) {
        // Drop MIDI Active Sensing (0xFE) to avoid spamming DAW hosts or failing silent-MIDI checks.
        if (!captureMidiOut_ || byte == 0xFEu)
            return;
        midiOutFramer_.pushByte(byte, midiOutSamplePos_, [this](const uint8_t* data, int len, int pos) {
            if (data == nullptr || len <= 0)
                return;
            const size_t needed = static_cast<size_t>(len) + kMidiBufferEventOverhead;
            if (midiOutBytesUsed_ + needed > kMidiOutReserveBytes)
                return;
            midiOut_.addEvent(data, len, pos);
            midiOutBytesUsed_ += needed;
        });
    });
}

void OpenAMVirusClassicProcessor::prepareToPlay(double sampleRate, int /*samplesPerBlock*/) {
    const double sr = (sampleRate > 8000.0 && std::isfinite(sampleRate)) ? sampleRate : 48000.0;
    atomicSampleRate_.store(sr, std::memory_order_relaxed);
    suite::SafetyLimiter::Mode mode = suite::SafetyLimiter::Mode::SoftClip;
    {
        const juce::SpinLock::ScopedLockType guard(boardLock_);
        const auto rt = rtSettings_.copyLatest();
        mode = suite::SafetyLimiter::effectiveMode(rt.limiterMode, rt.zeroLatencyMode);
        analogUnison_.prepare(sr);
        limiter_.prepare(sr);
        limiter_.setMode(mode);
        auxDelay_[0].reset();
        auxDelay_[1].reset();
        prevAuxDelayLookahead_ = false;
        sampleRate_ = sr;
        deferredMidi_.ensureSize(4096);
        dcR_ = static_cast<float>(std::exp(-6.28318530717958647692 * 5.0 / sampleRate_));
        std::memset(dcX_, 0, sizeof(dcX_));
        std::memset(dcY_, 0, sizeof(dcY_));
        midiOutFramer_.reset();
        midiOut_.clear();
        midiOut_.ensureSize(kMidiOutReserveBytes);
        midiOutBytesUsed_ = 0;
        board_->setHostSampleRate(sampleRate_);
    }
    setLatencySamples(suite::SafetyLimiter::latencyForMode(mode));
}

void OpenAMVirusClassicProcessor::releaseResources() {
    const juce::SpinLock::ScopedLockType guard(boardLock_);
    analogUnison_.reset();
}

void OpenAMVirusClassicProcessor::reset() {
    keyboardState.reset();
    const juce::SpinLock::ScopedLockType guard(boardLock_);
    analogUnison_.reset();
    limiter_.reset();
    auxDelay_[0].reset();
    auxDelay_[1].reset();
    prevAuxDelayLookahead_ = false;
    std::memset(dcX_, 0, sizeof(dcX_));
    std::memset(dcY_, 0, sizeof(dcY_));
    midiOutFramer_.reset();
    midiOut_.clear();
    midiOutBytesUsed_ = 0;
    releaseTrackedNotesLocked(-1);
    for (uint8_t ch = 0; ch < 16; ++ch) {
        const uint8_t msg[6] = {
            static_cast<uint8_t>(0xB0u | ch), 64u, 0u,
            static_cast<uint8_t>(0xB0u | ch), 123u, 0u
        };
        board_->pushMidiMessage(msg, sizeof(msg));
    }
}

bool OpenAMVirusClassicProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    const auto mainOut = layouts.getMainOutputChannelSet();
    if (mainOut != juce::AudioChannelSet::mono() && mainOut != juce::AudioChannelSet::stereo())
        return false;
    for (int i = 1; i < layouts.outputBuses.size(); ++i) {
        const auto ch = layouts.outputBuses.getReference(i);
        if (!ch.isDisabled() && ch != juce::AudioChannelSet::stereo())
            return false;
    }
    for (int i = 0; i < layouts.inputBuses.size(); ++i) {
        const auto ch = layouts.inputBuses.getReference(i);
        if (!ch.isDisabled() && ch != juce::AudioChannelSet::stereo() && ch != juce::AudioChannelSet::mono())
            return false;
    }
    return true;
}

bool OpenAMVirusClassicProcessor::enqueueCmd(const UiCmd& cmd) noexcept {
    const juce::SpinLock::ScopedLockType prodGuard(cmdProdLock_);
    const auto scope = cmdFifo_.write(1);
    if (scope.blockSize1 < 1)
        return false;
    cmdRing_[static_cast<size_t>(scope.startIndex1)] = cmd;
    return true;
}

bool OpenAMVirusClassicProcessor::enqueueSysex267(const uint8_t frame[267], bool ensureSingleMode) noexcept {
    if (frame == nullptr)
        return false;
    std::array<uint8_t, 267> copy{};
    std::memcpy(copy.data(), frame, copy.size());
    const juce::SpinLock::ScopedLockType prodGuard(cmdProdLock_);
    if (cmdFifo_.getFreeSpace() < 1)
        return false;
    if (!sysexRing_.push(copy))
        return false;
    const auto scope = cmdFifo_.write(1);
    if (scope.blockSize1 < 1)
        return false;
    UiCmd cmd;
    cmd.type = UiCmd::Type::SendPendingSysex;
    cmd.a = ensureSingleMode ? 1u : 0u;
    cmdRing_[static_cast<size_t>(scope.startIndex1)] = cmd;
    return true;
}

void OpenAMVirusClassicProcessor::trackHeldNote(int channel, int note, bool isOn) noexcept {
    if (note < 0 || note > 127)
        return;
    const size_t ch = static_cast<size_t>(channel & 0x0F);
    if (note < 64) {
        const uint64_t mask = 1ULL << static_cast<uint64_t>(note);
        activeNotesChLo_[ch] = isOn ? (activeNotesChLo_[ch] | mask) : (activeNotesChLo_[ch] & ~mask);
        uint64_t any = 0;
        for (uint64_t m : activeNotesChLo_)
            any |= m;
        heldNotesLo.store(any, std::memory_order_relaxed);
        return;
    }
    const uint64_t mask = 1ULL << static_cast<uint64_t>(note - 64);
    activeNotesChHi_[ch] = isOn ? (activeNotesChHi_[ch] | mask) : (activeNotesChHi_[ch] & ~mask);
    uint64_t any = 0;
    for (uint64_t m : activeNotesChHi_)
        any |= m;
    heldNotesHi.store(any, std::memory_order_relaxed);
}

void OpenAMVirusClassicProcessor::releaseTrackedNotesLocked(int channelOrNeg1) noexcept {
    const int chStart = (channelOrNeg1 >= 0) ? (channelOrNeg1 & 0x0F) : 0;
    const int chEnd = (channelOrNeg1 >= 0) ? chStart : 15;
    for (int ch = chStart; ch <= chEnd; ++ch) {
        uint64_t lo = activeNotesChLo_[static_cast<size_t>(ch)];
        uint64_t hi = activeNotesChHi_[static_cast<size_t>(ch)];
        for (int n = 0; lo != 0 && n < 64; ++n, lo >>= 1) {
            if (lo & 1ULL) {
                const uint8_t off[3] = { static_cast<uint8_t>(0x80u | ch), static_cast<uint8_t>(n), 0u };
                board_->pushMidiMessage(off, 3);
            }
        }
        for (int n = 0; hi != 0 && n < 64; ++n, hi >>= 1) {
            if (hi & 1ULL) {
                const uint8_t off[3] = { static_cast<uint8_t>(0x80u | ch), static_cast<uint8_t>(64 + n), 0u };
                board_->pushMidiMessage(off, 3);
            }
        }
        activeNotesChLo_[static_cast<size_t>(ch)] = 0;
        activeNotesChHi_[static_cast<size_t>(ch)] = 0;
    }
    uint64_t anyLo = 0;
    uint64_t anyHi = 0;
    for (int ch = 0; ch < 16; ++ch) {
        anyLo |= activeNotesChLo_[static_cast<size_t>(ch)];
        anyHi |= activeNotesChHi_[static_cast<size_t>(ch)];
    }
    heldNotesLo.store(anyLo, std::memory_order_relaxed);
    heldNotesHi.store(anyHi, std::memory_order_relaxed);
}

bool OpenAMVirusClassicProcessor::sendPageCSysexLocked(uint8_t param, uint8_t value) noexcept {
    uint8_t syx[11]{};
    const int n = virusclassic::buildParamChangeSysex(
        virusclassic::ParamPage::PageC, 0x00u, param, value, syx);
    if (n <= 0 || board_->mcu.pendingRxCount() + static_cast<size_t>(n) >= virusclassic::Sab80c535::kUartQueueCap)
        return false;
    board_->pushMidiMessage(syx, static_cast<size_t>(n));
    return true;
}

int OpenAMVirusClassicProcessor::msToSamplesLocked(int ms) const noexcept {
    const double sr = (sampleRate_ > 1.0) ? sampleRate_ : 48000.0;
    return std::max(1, static_cast<int>(std::llround(sr * static_cast<double>(ms) / 1000.0)));
}

void OpenAMVirusClassicProcessor::resetMultiPcStateLocked() noexcept {
    multiPcState_ = MultiPcState::Idle;
    multiPcSamplesLeft_ = 0;
    multiPcTargetProg_ = -1;
    multiPcRestoreAfter_ = false;
}

void OpenAMVirusClassicProcessor::startUiMultiProgramChangeLocked(int prog) noexcept {
    const int clamped = std::clamp(prog, 0, 127);
    if (multiPcState_ == MultiPcState::WaitEnable || multiPcState_ == MultiPcState::WaitRestore) {
        multiPcTargetProg_ = clamped;
        return;
    }
    if (!isMultiPrgChgDisabled(*board_)) {
        const uint8_t pc[2] = { 0xC0u, static_cast<uint8_t>(clamped) };
        board_->pushMidiMessage(pc, 2);
        if (multiPcRestoreAfter_) {
            multiPcState_ = MultiPcState::WaitPc;
            multiPcSamplesLeft_ = msToSamplesLocked(lastTurboMidi_ ? kMultiPcRestoreTurboMs : kMultiPcRestoreSlowMs);
        }
        return;
    }
    // OS 4.90 commits PageC #86 asynchronously (~2-5 ms); wait for sysRam[0x2456]==1 before sending 0xC0.
    if (!sendPageCSysexLocked(virusclassic::kPageCMultiPrgChg, 0x01u))
        return;
    multiPcRestoreAfter_ = true;
    multiPcState_ = MultiPcState::WaitEnable;
    multiPcTargetProg_ = clamped;
    multiPcSamplesLeft_ = msToSamplesLocked(kMultiPcEnableTimeoutMs);
}

void OpenAMVirusClassicProcessor::advanceMultiPcLocked(int numSamples) noexcept {
    if (!board_->isBooted() || multiPcState_ == MultiPcState::Idle || numSamples <= 0)
        return;
    const bool enabled = !isMultiPrgChgDisabled(*board_);
    multiPcSamplesLeft_ -= numSamples;
    if (multiPcState_ == MultiPcState::WaitMode) {
        if (multiPcSamplesLeft_ > 0 || readSysRamPageCMode(*board_) != 2u) {
            if (multiPcSamplesLeft_ > -msToSamplesLocked(500))
                return;
            if (!multiPcRestoreAfter_) {
                resetMultiPcStateLocked();
                return;
            }
            multiPcTargetProg_ = -1;
            multiPcState_ = MultiPcState::WaitPc;
            multiPcSamplesLeft_ = 0;
            return;
        }
        const int target = multiPcTargetProg_;
        multiPcTargetProg_ = -1;
        multiPcState_ = MultiPcState::Idle;
        if (target >= 0 && boardInMultiMode_) {
            startUiMultiProgramChangeLocked(target);
            return;
        }
        if (multiPcRestoreAfter_) {
            multiPcState_ = MultiPcState::WaitPc;
            multiPcSamplesLeft_ = 0;
        }
        return;
    }
    if (multiPcState_ == MultiPcState::WaitEnable) {
        if (!enabled && multiPcSamplesLeft_ > 0)
            return;
        const int target = multiPcTargetProg_;
        multiPcTargetProg_ = -1;
        const bool sendPc = enabled && target >= 0 && boardInMultiMode_;
        if (sendPc) {
            const uint8_t pc[2] = { 0xC0u, static_cast<uint8_t>(target) };
            board_->pushMidiMessage(pc, 2);
        }
        if (!multiPcRestoreAfter_) {
            resetMultiPcStateLocked();
            return;
        }
        multiPcState_ = MultiPcState::WaitPc;
        multiPcSamplesLeft_ = sendPc
            ? msToSamplesLocked(lastTurboMidi_ ? kMultiPcRestoreTurboMs : kMultiPcRestoreSlowMs)
            : 0;
        return;
    }
    if (multiPcState_ == MultiPcState::WaitRestore) {
        if (enabled && multiPcSamplesLeft_ > 0)
            return;
        const int nextProg = multiPcTargetProg_;
        resetMultiPcStateLocked();
        if (nextProg >= 0 && boardInMultiMode_)
            startUiMultiProgramChangeLocked(nextProg);
        return;
    }
    if (multiPcSamplesLeft_ > 0)
        return;
    if (board_->mcu.pendingRxCount() != 0u && multiPcSamplesLeft_ > -msToSamplesLocked(250))
        return;
    if (!sendPageCSysexLocked(virusclassic::kPageCMultiPrgChg, 0x00u))
        return;
    multiPcState_ = MultiPcState::WaitRestore;
    multiPcSamplesLeft_ = msToSamplesLocked(kMultiPcRestoreSettleMs);
}

void OpenAMVirusClassicProcessor::advanceSwitchDwellLocked(int numSamples) noexcept {
    if (numSamples <= 0)
        return;
    for (int sw = 0; sw < 32; ++sw) {
        const size_t idx = static_cast<size_t>(sw);
        if (switchHoldSamples_[idx] <= 0)
            continue;
        switchHoldSamples_[idx] -= numSamples;
        if (switchHoldSamples_[idx] <= 0 && switchPendingRelease_[idx]) {
            switchPendingRelease_[idx] = false;
            board_->setSwitch(sw, false);
            isPanelSwitchDown[sw].store(false, std::memory_order_relaxed);
        }
    }
}

void OpenAMVirusClassicProcessor::sendSingleModeIfMultiLocked() noexcept {
    if (boardInMultiMode_ || readSysRamPageCMode(*board_) != 0u)
        (void)sendPageCSysexLocked(virusclassic::kPageCMode, 0x00u);
    boardInMultiMode_ = false;
    multiPcTargetProg_ = -1;
    if (!multiPcRestoreAfter_) {
        resetMultiPcStateLocked();
        return;
    }
    if (multiPcState_ == MultiPcState::WaitMode || multiPcState_ == MultiPcState::WaitPc) {
        multiPcState_ = MultiPcState::WaitPc;
        multiPcSamplesLeft_ = msToSamplesLocked(kModeToSingleSettleMs);
    }
}

void OpenAMVirusClassicProcessor::sendBankAndProgramToBoardLocked(int bank, int prog, bool reassertLocks) noexcept {
    const uint8_t b = static_cast<uint8_t>(std::clamp(bank, 0, 8));
    const uint8_t p = static_cast<uint8_t>(prog & 0x7F);
    lastLcdBank_ = -1;
    lastLcdProg_ = -1;
    if (b < 8u) {
        sendSingleModeIfMultiLocked();
        const uint8_t msg[5] = { 0xB0u, 0x20u, b, 0xC0u, p };
        board_->pushMidiMessage(msg, 5);
    }
    if (b == 8u) {
        const bool waitingMode = (multiPcState_ == MultiPcState::WaitMode);
        const bool alreadyMulti = !waitingMode && boardInMultiMode_ && (readSysRamPageCMode(*board_) == 2u);
        boardInMultiMode_ = true;
        if (alreadyMulti)
            startUiMultiProgramChangeLocked(p);
        if (!alreadyMulti) {
            if (!waitingMode)
                (void)sendPageCSysexLocked(virusclassic::kPageCMode, 0x02u);
            multiPcState_ = MultiPcState::WaitMode;
            multiPcTargetProg_ = p;
            multiPcSamplesLeft_ = msToSamplesLocked(kModeToMultiDelayMs);
        }
    }
    if (reassertLocks) {
        pendingReassertLocks_ = true;
        reassertCursor_ = 0u;
    }
}

void OpenAMVirusClassicProcessor::sendParamToBoard(const virusclassic::ParamSpec& spec, int value,
                                                   uint8_t activePart) noexcept {
    const int clamped = virusclassic::boardValueFor(spec, value);
    if (spec.page == virusclassic::ParamPage::PanelPot) {
        if (spec.hwPot >= 0 && spec.hwPot < 32) {
            const uint8_t raw = static_cast<uint8_t>(std::clamp(clamped * 2 + (clamped >= 127 ? 1 : 0), 0, 255));
            board_->setPotRaw(spec.hwPot, raw);
        }
        return;
    }
    if (spec.page == virusclassic::ParamPage::MultiPartVol || spec.page == virusclassic::ParamPage::MultiPartPan) {
        // Address the part, not a MIDI channel. Parts in a multi can share a channel.
        const uint8_t param = (spec.page == virusclassic::ParamPage::MultiPartVol) ? 7u : 10u;
        uint8_t syx[11]{};
        const int n = virusclassic::buildParamChangeSysex(virusclassic::ParamPage::PageA, spec.index, param,
                                                          static_cast<uint8_t>(clamped), syx);
        if (n > 0)
            board_->pushMidiMessage(syx, static_cast<size_t>(n));
        return;
    }
    const uint8_t part = (spec.page == virusclassic::ParamPage::PageC) ? 0x00u : activePart;
    uint8_t syx[11]{};
    const int n = virusclassic::buildParamChangeSysex(spec.page, part, spec.index,
                                                      static_cast<uint8_t>(clamped), syx);
    if (n > 0)
        board_->pushMidiMessage(syx, static_cast<size_t>(n));
}

void OpenAMVirusClassicProcessor::drainCmdRingOnAudioThread() noexcept {
    const int ready = cmdFifo_.getNumReady();
    if (ready <= 0)
        return;
    const auto scope = cmdFifo_.read(ready);
    auto processOne = [&](const UiCmd& c) noexcept {
        switch (c.type) {
            case UiCmd::Type::NoteOn: {
                const uint8_t msg[3] = { static_cast<uint8_t>(0x90u | (c.c & 0x0Fu)),
                                         static_cast<uint8_t>(c.a & 0x7Fu),
                                         static_cast<uint8_t>(std::clamp<int>(c.b, 1, 127)) };
                board_->pushMidiMessage(msg, 3);
                trackHeldNote(c.c, c.a, true);
                return;
            }
            case UiCmd::Type::NoteOff: {
                const uint8_t msg[3] = { static_cast<uint8_t>(0x80u | (c.c & 0x0Fu)),
                                         static_cast<uint8_t>(c.a & 0x7Fu), 0u };
                board_->pushMidiMessage(msg, 3);
                trackHeldNote(c.c, c.a, false);
                return;
            }
            case UiCmd::Type::PitchWheel: {
                const int v14 = std::clamp<int>(c.i16, 0, 16383);
                const uint8_t msg[3] = { static_cast<uint8_t>(0xE0u | (c.c & 0x0Fu)),
                                         static_cast<uint8_t>(v14 & 0x7Fu),
                                         static_cast<uint8_t>((v14 >> 7) & 0x7Fu) };
                board_->pushMidiMessage(msg, 3);
                pitchBendNow.store(static_cast<float>(v14 - 8192) / 8192.0f, std::memory_order_relaxed);
                return;
            }
            case UiCmd::Type::ModWheel: {
                const uint8_t v = static_cast<uint8_t>(c.a & 0x7Fu);
                const uint8_t msg[3] = { static_cast<uint8_t>(0xB0u | (c.c & 0x0Fu)), 1u, v };
                board_->pushMidiMessage(msg, 3);
                modWheelNow.store(static_cast<float>(v) / 127.0f, std::memory_order_relaxed);
                return;
            }
            case UiCmd::Type::Aftertouch: {
                const uint8_t msg[2] = { static_cast<uint8_t>(0xD0u | (c.c & 0x0Fu)),
                                         static_cast<uint8_t>(c.a & 0x7Fu) };
                board_->pushMidiMessage(msg, 2);
                return;
            }
            case UiCmd::Type::PotDirect:
                board_->setPotRaw(c.a, c.b);
                return;
            case UiCmd::Type::SwitchSet: {
                const int sw = static_cast<int>(c.a);
                if (sw < 0 || sw >= 32)
                    return;
                const size_t idx = static_cast<size_t>(sw);
                const bool down = (c.b != 0u);
                if (down) {
                    board_->setSwitch(sw, true);
                    isPanelSwitchDown[sw].store(true, std::memory_order_relaxed);
                    switchHoldSamples_[idx] = msToSamplesLocked(kSwitchMinDwellMs);
                    switchPendingRelease_[idx] = false;
                    return;
                }
                if (switchHoldSamples_[idx] > 0) {
                    switchPendingRelease_[idx] = true;
                    return;
                }
                board_->setSwitch(sw, false);
                isPanelSwitchDown[sw].store(false, std::memory_order_relaxed);
                return;
            }
            case UiCmd::Type::SelectBankProg:
                sendBankAndProgramToBoardLocked(c.a, c.b, c.c != 0);
                pendingEditCommit_.store(false, std::memory_order_release);
                return;
            case UiCmd::Type::ParamChange: {
                const auto page = static_cast<virusclassic::ParamPage>(c.a);
                const uint8_t part = (page == virusclassic::ParamPage::PageC ||
                                      currentBank_.load(std::memory_order_relaxed) == 8)
                                         ? 0x00u
                                         : 0x40u;
                uint8_t syx[11]{};
                const int n = virusclassic::buildParamChangeSysex(page, part, c.b, c.c, syx);
                if (n > 0)
                    board_->pushMidiMessage(syx, static_cast<size_t>(n));
                return;
            }
            case UiCmd::Type::SendPendingSysex: {
                std::array<uint8_t, 267> frame{};
                if (!sysexRing_.pop(frame))
                    return;
                if (c.a != 0u)
                    sendSingleModeIfMultiLocked();
                board_->pushMidiMessage(frame.data(), frame.size());
                pendingEditCommit_.store(false, std::memory_order_release);
                return;
            }
            case UiCmd::Type::ResetControllers: {
                pitchBendNow.store(0.0f, std::memory_order_relaxed);
                modWheelNow.store(0.0f, std::memory_order_relaxed);
                midiCc_.clearPerformance();
                const uint8_t rst[9] = { 0xB0u, 121u, 0u, 0xB0u, 1u, 0u, 0xE0u, 0x00u, 0x40u };
                board_->pushMidiMessage(rst, sizeof(rst));
                return;
            }
            case UiCmd::Type::Panic: {
                analogUnison_.reset();
                releaseTrackedNotesLocked(-1);
                pitchBendNow.store(0.0f, std::memory_order_relaxed);
                for (uint8_t ch = 0; ch < 16; ++ch) {
                    const uint8_t msg[12] = {
                        static_cast<uint8_t>(0xE0u | ch), 0x00u, 0x40u,
                        static_cast<uint8_t>(0xB0u | ch), 64u, 0u,
                        static_cast<uint8_t>(0xB0u | ch), 120u, 0u,
                        static_cast<uint8_t>(0xB0u | ch), 123u, 0u
                    };
                    board_->pushMidiMessage(msg, sizeof(msg));
                }
                return;
            }
        }
    };
    for (int i = 0; i < scope.blockSize1; ++i)
        processOne(cmdRing_[static_cast<size_t>(scope.startIndex1 + i)]);
    for (int i = 0; i < scope.blockSize2; ++i)
        processOne(cmdRing_[static_cast<size_t>(scope.startIndex2 + i)]);
}

void OpenAMVirusClassicProcessor::applyPendingHostProgramLocked() noexcept {
    const int hostProg = pendingAudioHostProgram_.exchange(-1, std::memory_order_acq_rel);
    if (hostProg >= 0)
        sendBankAndProgramToBoardLocked(currentBank_.load(std::memory_order_relaxed), hostProg, true);
}

int OpenAMVirusClassicProcessor::readCurrentDelayRevMode(int fallback) const noexcept {
    if (delayRevModeIdx_ < 0)
        return fallback;
    const auto idx = static_cast<size_t>(delayRevModeIdx_);
    const auto* raw = paramRawList_[idx];
    if (raw == nullptr)
        return fallback;
    return juce::roundToInt(midiCc_.valueFor(paramCcEntryList_[idx], raw));
}

void OpenAMVirusClassicProcessor::syncChangedParamsToBoard() noexcept {
    if (!paramsInitialized_)
        return;
    const uint32_t seq0 = paramSyncSeq_.load(std::memory_order_acquire);
    if ((seq0 & 1u) != 0u)
        return;

    const bool syncChanged = (seq0 != lastObservedSyncSeq_);
    const uint64_t dirtyNow = paramDirtySeq_.load(std::memory_order_relaxed);
    const uint32_t ccRevNow = midiCc_.revision();
    if (!syncChanged && !pendingReassertLocks_ &&
        dirtyNow == lastObservedDirtySeq_ && ccRevNow == lastObservedCcRev_) {
        return;
    }

    const size_t n = paramSpecList_.size();
    if (syncChanged) {
        const uint8_t mode = paramSyncMode_.load(std::memory_order_acquire);
        if (mode == kSyncModeFlush) {
            std::fill(adoptScratch_.begin(), adoptScratch_.end(), kUnsetLastSent);
        }
        if (mode != kSyncModeFlush) {
            for (size_t i = 0; i < n; ++i)
                adoptScratch_[i] = syncSnapshotVals_[i].load(std::memory_order_relaxed);
        }
        std::atomic_thread_fence(std::memory_order_acquire);
        if (paramSyncSeq_.load(std::memory_order_acquire) != seq0)
            return;
        for (size_t i = 0; i < n; ++i) {
            if (mode == kSyncModeFlush || adoptScratch_[i] != kKeepLastSent)
                lastSentParamVal_[i] = adoptScratch_[i];
        }
        lastObservedSyncSeq_ = seq0;
        lastConsumedSyncSeq_.store(seq0, std::memory_order_release);
    }

    const bool isMulti = (currentBank_.load(std::memory_order_relaxed) == 8);
    const uint8_t part = isMulti ? 0x00u : 0x40u;
    const bool isReverbMode = virusclassic::isReverbDelayMode(readCurrentDelayRevMode(0));
    int budget = 24; // Avoid overflowing 31,250-baud MIDI FIFO on sudden automation spikes

    // Reassert locked parameters incrementally using reassertCursor_ so >= 24 locks finish cleanly.
    if (pendingReassertLocks_) {
        while (reassertCursor_ < n && budget > 0) {
            const size_t i = reassertCursor_;
            const auto* raw = paramRawList_[i];
            const auto* entry = paramCcEntryList_[i];
            if (raw == nullptr || !midiCc_.isLocked(entry)) {
                ++reassertCursor_;
                continue;
            }
            const int cur = juce::roundToInt(midiCc_.valueFor(entry, raw));
            std::atomic_thread_fence(std::memory_order_seq_cst);
            if (paramSyncSeq_.load(std::memory_order_acquire) != seq0)
                return;
            ++reassertCursor_;
            const auto* spec = paramSpecList_[i];
            lastSentParamVal_[i] = cur;
            if (shouldSkipParamSend(*spec, isMulti, isReverbMode))
                continue;
            sendParamToBoard(*spec, cur, part);
            --budget;
        }
        if (reassertCursor_ >= n) {
            pendingReassertLocks_ = false;
            reassertCursor_ = 0u;
        }
        if (budget <= 0)
            return;
    }

    for (size_t i = 0; i < n; ++i) {
        const auto* raw = paramRawList_[i];
        if (raw == nullptr)
            continue;
        const int cur = juce::roundToInt(midiCc_.valueFor(paramCcEntryList_[i], raw));
        if (cur == lastSentParamVal_[i])
            continue;
        std::atomic_thread_fence(std::memory_order_seq_cst);
        if (paramSyncSeq_.load(std::memory_order_acquire) != seq0)
            return;
        const auto* spec = paramSpecList_[i];
        lastSentParamVal_[i] = cur;
        if (shouldSkipParamSend(*spec, isMulti, isReverbMode))
            continue;
        sendParamToBoard(*spec, cur, part);
        if (--budget <= 0)
            return;
    }
    lastObservedDirtySeq_ = dirtyNow;
    lastObservedCcRev_ = ccRevNow;
}

void OpenAMVirusClassicProcessor::handleIncomingMidiOnAudioThread(const juce::MidiBuffer& midi,
                                                                   const suite::RtSettings& rt) noexcept {
    for (const auto meta : midi) {
        const auto msg = meta.getMessage();
        const uint8_t* raw = msg.getRawData();
        const int sz = msg.getRawDataSize();
        if (raw == nullptr || sz <= 0)
            continue;
        if (rt.midiChannelFilter > 0 && msg.getChannel() > 0 && msg.getChannel() != rt.midiChannelFilter)
            continue;
        // OS 4.90 maps CC 6/38/98/99 directly to Page A (no NRPN), so only gate SysEx param changes.
        if (virusclassic::isVirusParamChangeSysex(raw, static_cast<size_t>(sz))) {
            if (!rt.nrpnEnabled)
                continue;
            if (raw[6] == static_cast<uint8_t>(virusclassic::ParamPage::PageC) &&
                raw[8] == virusclassic::kPageCMultiPrgChg) {
                multiPcRestoreAfter_ = false;
                if (multiPcState_ == MultiPcState::WaitPc || multiPcState_ == MultiPcState::WaitRestore)
                    resetMultiPcStateLocked();
            }
        }
        if (rt.ignoreProgramChange && msg.isProgramChange())
            continue;

        const int midiCh = (msg.getChannel() > 0) ? ((msg.getChannel() - 1) & 0x0F) : 0;
        if (msg.isNoteOn())
            trackHeldNote(midiCh, msg.getNoteNumber(), msg.getVelocity() > 0);
        if (msg.isNoteOff())
            trackHeldNote(midiCh, msg.getNoteNumber(), false);
        if (msg.isPitchWheel()) {
            const float norm = static_cast<float>(msg.getPitchWheelValue() - 8192) / 8192.0f;
            pitchBendNow.store(std::clamp(norm, -1.0f, 1.0f), std::memory_order_relaxed);
        }
        if (msg.isController()) {
            const int cc = msg.getControllerNumber();
            const int rawVal = msg.getControllerValue();
            const int effVal = (cc == 64 && rt.sustainInverted)
                                   ? (127 - std::clamp(rawVal, 0, 127))
                                   : rawVal;
            if (cc == 121) {
                pitchBendNow.store(0.0f, std::memory_order_relaxed);
                modWheelNow.store(0.0f, std::memory_order_relaxed);
                midiCc_.clearPerformance();
                const uint8_t pb[3] = { static_cast<uint8_t>(0xE0u | midiCh), 0x00u, 0x40u };
                board_->pushMidiMessage(pb, 3);
            }
            if (cc == 120 || cc == 123) {
                if (cc == 120)
                    analogUnison_.reset();
                releaseTrackedNotesLocked(midiCh);
                const uint8_t cc64[3] = { static_cast<uint8_t>(0xB0u | midiCh), 64u, 0u };
                board_->pushMidiMessage(cc64, 3);
            }
            const bool isBankCc = (cc == 0 || cc == 32);
            const bool allowCc = (cc != 120 && cc != 121 && cc != 123)
                                 && (!isBankCc || !rt.ignoreProgramChange || midiCc_.isLearning() || midiCc_.hasMapping(cc));
            const bool ccConsumed = allowCc && midiCc_.applyCc(cc, effVal);
            if (ccConsumed || (isBankCc && rt.ignoreProgramChange))
                continue;
            if (cc == 1)
                modWheelNow.store(static_cast<float>(effVal) / 127.0f, std::memory_order_relaxed);
            if (cc == 32 && effVal >= 0 && effVal < 8)
                currentBank_.store(effVal, std::memory_order_relaxed);
            if (cc == 64 && rt.sustainInverted) {
                const uint8_t inv[3] = { raw[0], 64u, static_cast<uint8_t>(effVal & 0x7F) };
                board_->pushMidiMessage(inv, 3);
                continue;
            }
        }
        if (msg.isProgramChange() &&
            !(currentBank_.load(std::memory_order_relaxed) == 8 && isMultiPrgChgDisabled(*board_))) {
            currentProgram_.store(msg.getProgramChangeNumber() & 127, std::memory_order_relaxed);
            clearUserPatchLabel();
        }
        if (msg.isNoteOn() && msg.getVelocity() > 0 && sz >= 3 && std::abs(rt.velocityCurve) > 1e-4f) {
            const uint8_t shaped[3] = {
                raw[0], raw[1],
                static_cast<uint8_t>(suite::shapeVelocity127(static_cast<int>(raw[2] & 0x7Fu), rt.velocityCurve))
            };
            board_->pushMidiMessage(shaped, 3);
            continue;
        }

        board_->pushMidiMessage(raw, static_cast<size_t>(sz));
    }
}

void OpenAMVirusClassicProcessor::publishTelemetryLocked(uint64_t dAct, uint64_t dIdl,
                                                         float hostCpuPct, bool updateLoad) noexcept {
    const auto hw = board_->captureTelemetry();
    auto& dst = snapBuf_.writeSlot();
    copyHwTelemetry(hw, dst);
    if (!hw.romValid) {
        static constexpr char kLine0[17] = "  NO ROM LOADED ";
        static constexpr char kLine1[17] = " CLICK LOAD ROM ";
        std::memcpy(dst.lcdLine0, kLine0, 17);
        std::memcpy(dst.lcdLine1, kLine1, 17);
        std::memcpy(dst.lcdRaw0, kLine0, 16);
        std::memcpy(dst.lcdRaw1, kLine1, 16);
        dst.hasLcdRaw = true;
    }
    dst.hasEditBuffer = hw.booted && board_->readEditBuffer(dst.editBuffer);
    if (dst.hasEditBuffer)
        maskBytes7Bit(dst.editBuffer, sizeof(dst.editBuffer));
    dst.hasMultiParts = hw.booted && multiPcState_ == MultiPcState::Idle &&
                        readSysRamPageCMode(*board_) == 2u &&
                        board_->sysRam.size() >= 0x1200u &&
                        (board_->sysRam[0x0200u] & 0x80u) == 0u;
    if (dst.hasMultiParts) {
        for (size_t p = 0; p < 16u; ++p) {
            dst.multiPartVol[p] = board_->sysRam[0x0200u + p * 0x100u + 7u] & 0x7Fu;
            dst.multiPartPan[p] = board_->sysRam[0x0200u + p * 0x100u + 10u] & 0x7Fu;
        }
    }
    int lcdBank = -1;
    int lcdProg = -1;
    if (hw.booted && multiPcState_ == MultiPcState::Idle &&
        parseVirusClassicLcdHeader(hw.lcdLine0, lcdBank, lcdProg)) {
        if (lastLcdBank_ >= 0 && (lcdBank != lastLcdBank_ || lcdProg != lastLcdProg_)) {
            currentBank_.store(lcdBank, std::memory_order_relaxed);
            currentProgram_.store(lcdProg, std::memory_order_relaxed);
            boardInMultiMode_ = (lcdBank == 8);
            clearUserPatchLabel();
        }
        lastLcdBank_ = lcdBank;
        lastLcdProg_ = lcdProg;
    }
    if (updateLoad) {
        const double tot = static_cast<double>(dAct + dIdl);
        const float load = (tot > 0.0) ? static_cast<float>(100.0 * static_cast<double>(dAct) / tot) : 0.0f;
        smoothedDspLoadPct_ = smoothedDspLoadPct_ * 0.7f + load * 0.3f;
        smoothedHostCpuPct_ = smoothedHostCpuPct_ * 0.7f + hostCpuPct * 0.3f;
    }
    dst.dspLoadPct = smoothedDspLoadPct_;
    dst.hostCpuPct = smoothedHostCpuPct_;
    dst.limiterGrDb = limiter_.gainReductionDb();
    dst.clipped = limiter_.clipped();
    for (int i = 0; i < kScopeSize; ++i)
        dst.scope[static_cast<size_t>(i)] = scopeRing_[static_cast<size_t>((scopeWritePos_ + i) & (kScopeSize - 1))];
    snapBuf_.publish();
}

void OpenAMVirusClassicProcessor::processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) {
    buffer.clear();
    if (bypassReleased_)
        return;
    const juce::SpinLock::ScopedTryLockType guard(boardLock_);
    if (!guard.isLocked())
        return;
    deferredMidi_.clear();
    if (board_ != nullptr) {
        for (uint8_t ch = 0; ch < 16; ++ch) {
            const uint8_t susOff[3] = { static_cast<uint8_t>(0xB0u | ch), 64u, 0u };
            board_->pushMidiMessage(susOff, 3);
        }
        releaseTrackedNotesLocked(-1);
    }
    bypassReleased_ = true;
}

void OpenAMVirusClassicProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) {
    juce::ScopedNoDenormals noDenormals;
    bypassReleased_ = false;
    const int numSamples = buffer.getNumSamples();
    const int totalCh = buffer.getNumChannels();

    bool locked = boardLock_.tryEnter();
    for (int spin = 0; !locked && spin < 512; ++spin) {
#if defined(__SSE2__) || defined(_M_X64) || defined(_M_AMD64)
        _mm_pause();
#endif
        locked = boardLock_.tryEnter();
    }
    if (!locked) {
        buffer.clear();
        for (const auto meta : midiMessages)
            deferredMidi_.addEvent(meta.data, meta.numBytes, 0);
        midiMessages.clear();
        return;
    }
    struct BoardLockRelease {
        juce::SpinLock& lk;
        ~BoardLockRelease() { lk.exit(); }
    } guard{ boardLock_ };
    if (!deferredMidi_.isEmpty()) {
        deferredMidi_.addEvents(midiMessages, 0, -1, 0);
        midiMessages.swapWith(deferredMidi_);
        deferredMidi_.clear();
    }

    const auto rt = rtSettings_.copyLatest();
    if (rt.turboMidi != lastTurboMidi_) {
        lastTurboMidi_ = rt.turboMidi;
        board_->setTurboMidi(rt.turboMidi);
    }

    const auto tStart = std::chrono::steady_clock::now();
    drainCmdRingOnAudioThread();
    applyPendingHostProgramLocked();
    handleIncomingMidiOnAudioThread(midiMessages, rt);
    syncChangedParamsToBoard();
    midiMessages.clear();

    if (numSamples <= 0 || totalCh <= 0)
        return;

    auto mainBus = getBusBuffer(buffer, false, 0);
    if (mainBus.getNumChannels() <= 0) {
        buffer.clear();
        return;
    }
    float* const mainL = mainBus.getWritePointer(0);
    float* const mainR = (mainBus.getNumChannels() >= 2 && totalCh >= 2) ? mainBus.getWritePointer(1) : nullptr;
    const bool hasMainR = (mainR != nullptr && mainR != mainL);

    float* out2L = nullptr;
    float* out2R = nullptr;
    const bool hasOut2 = tryGetDistinctStereoBus(*this, buffer, 1, { mainL, mainR }, out2L, out2R);

    float* out3L = nullptr;
    float* out3R = nullptr;
    const bool hasOut3 = tryGetDistinctStereoBus(*this, buffer, 2, { mainL, mainR, out2L, out2R }, out3L, out3R);

    const float* inBaseL = nullptr;
    const float* inBaseR = nullptr;
    if (getBusCount(true) > 0) {
        if (const auto* inBusMeta = getBus(true, 0); inBusMeta != nullptr && inBusMeta->isEnabled()) {
            const auto inBus = getBusBuffer(buffer, true, 0);
            const int inCh = inBus.getNumChannels();
            if (inCh >= 1) {
                inBaseL = inBus.getReadPointer(0);
                inBaseR = (inCh >= 2) ? inBus.getReadPointer(1) : inBaseL;
            }
        }
    }
    const bool hasExtIn = (inBaseL != nullptr);

    const bool wantMidiOut = rt.midiOutEnabled;
    if (wantMidiOut != midiOutWasEnabled_) {
        midiOutFramer_.reset();
        midiOutWasEnabled_ = wantMidiOut;
    }
    midiOut_.clear();
    midiOutBytesUsed_ = 0;
    captureMidiOut_ = wantMidiOut;

    const uint64_t act0 = board_->dsp.totalInsns;
    const uint64_t idl0 = board_->dsp.idleInsns;
    float peaks[6]{};

    suite::AnalogUnisonEnsemble::Params uniP;
    uniP.enabled = midiCc_.valueFor(ccUnisonOn_) > 0.5f;
    uniP.model = std::clamp(static_cast<int>(std::lround(midiCc_.valueFor(ccUnisonModel_))), 0, 2);
    uniP.voices = std::clamp(static_cast<int>(std::lround(midiCc_.valueFor(ccUnisonVoices_))), 2, 12);
    uniP.detuneCents = std::clamp(midiCc_.valueFor(ccUnisonDetune_), 0.0f, 50.0f);
    uniP.spread = std::clamp(midiCc_.valueFor(ccUnisonSpread_) * 0.01f, 0.0f, 1.0f);
    uniP.body = midiCc_.valueFor(ccUnisonBody_) > 0.5f ? 1.0f : 0.0f;
    uniP.vintage = midiCc_.valueFor(ccUnisonVintage_) > 0.5f ? 1.0f : 0.0f;

    int offset = 0;
    while (offset < numSamples) {
        const int chunk = std::min(kChunkSize, numSamples - offset);
        float* mL = mainL + offset;
        float* mR = monoScratchR_.data();
        if (hasMainR)
            mR = mainR + offset;
        float* o2L = hasOut2 ? (out2L + offset) : nullptr;
        float* o2R = hasOut2 ? (out2R + offset) : nullptr;
        float* o3L = hasOut3 ? (out3L + offset) : nullptr;
        float* o3R = hasOut3 ? (out3R + offset) : nullptr;
        const float* eL = nullptr;
        const float* eR = nullptr;
        if (hasExtIn) {
            std::memcpy(extScratchL_.data(), inBaseL + offset, sizeof(float) * static_cast<size_t>(chunk));
            std::memcpy(extScratchR_.data(), inBaseR + offset, sizeof(float) * static_cast<size_t>(chunk));
            eL = extScratchL_.data();
            eR = extScratchR_.data();
        }

        midiOutSamplePos_ = offset;
        board_->renderHostBlock(mL, mR, o2L, o2R, o3L, o3R, eL, eR, chunk);
        advanceSwitchDwellLocked(chunk);
        advanceMultiPcLocked(chunk);

        const float rDc = dcR_;
        auto applyDc = [&](float* ptr, int ch) noexcept {
            float x1 = dcX_[ch];
            float y1 = dcY_[ch];
            for (int i = 0; i < chunk; ++i) {
                const float x = ptr[i];
                const float y = x - x1 + rDc * y1;
                x1 = x;
                y1 = (std::abs(y) < 1e-24f) ? 0.0f : y;
                ptr[i] = y1;
            }
            dcX_[ch] = x1;
            dcY_[ch] = y1;
        };
        applyDc(mL, 0);
        applyDc(mR, 1);
        if (hasOut2) {
            applyDc(o2L, 2);
            applyDc(o2R, 3);
        }
        if (hasOut3) {
            applyDc(o3L, 4);
            applyDc(o3R, 5);
        }
        analogUnison_.process(mL, mR, chunk, uniP);
        limiter_.process(mL, mR, chunk);
        const bool lookaheadActive = (limiter_.lastMode() == suite::SafetyLimiter::Mode::Lookahead);
        if (lookaheadActive) {
            if (!prevAuxDelayLookahead_) {
                auxDelay_[0].reset();
                auxDelay_[1].reset();
            }
            if (hasOut2) auxDelay_[0].process(o2L, o2R, chunk);
            if (hasOut3) auxDelay_[1].process(o3L, o3R, chunk);
        }
        prevAuxDelayLookahead_ = lookaheadActive;

        // Compute scope and peaks from the unfolded stereo pair before folding mono into mL.
        for (int i = 0; i < chunk; ++i) {
            const float l = mL[i];
            const float r = mR[i];
            const float mono = 0.5f * (l + r);
            peaks[0] = std::max(peaks[0], std::abs(l));
            peaks[1] = std::max(peaks[1], std::abs(r));
            if (hasOut2) {
                peaks[2] = std::max(peaks[2], std::abs(o2L[i]));
                peaks[3] = std::max(peaks[3], std::abs(o2R[i]));
            }
            if (hasOut3) {
                peaks[4] = std::max(peaks[4], std::abs(o3L[i]));
                peaks[5] = std::max(peaks[5], std::abs(o3R[i]));
            }
            if ((i & 1) == 0) {
                scopeRing_[static_cast<size_t>(scopeWritePos_)] = mono;
                scopeWritePos_ = (scopeWritePos_ + 1) & (kScopeSize - 1);
            }
            if (!hasMainR)
                mL[i] = mono;
        }
        if (!hasOut2) {
            constexpr float kRawScale = 1.0f / 8388608.0f;
            peaks[2] = std::max(peaks[2], std::abs(static_cast<float>(board_->dsp.esai.out2[0]) * kRawScale));
            peaks[3] = std::max(peaks[3], std::abs(static_cast<float>(board_->dsp.esai.out2[1]) * kRawScale));
        }
        if (!hasOut3) {
            constexpr float kRawScale = 1.0f / 8388608.0f;
            peaks[4] = std::max(peaks[4], std::abs(static_cast<float>(board_->dsp.esai.out3[0]) * kRawScale));
            peaks[5] = std::max(peaks[5], std::abs(static_cast<float>(board_->dsp.esai.out3[1]) * kRawScale));
        }
        offset += chunk;
    }

    captureMidiOut_ = false;
    if (wantMidiOut && !midiOut_.isEmpty()) {
        // Copy into host buffer instead of swapWith so the host's heap buffer is never freed here.
        midiMessages.addEvents(midiOut_, 0, -1, 0);
        midiOut_.clear();
        midiOutBytesUsed_ = 0;
    }

    // Clear any host buffer channels not driven by active output buses (after reading EXT IN).
    for (int ch = 0; ch < totalCh; ++ch) {
        const float* pCh = buffer.getReadPointer(ch);
        const bool isOut = (pCh == mainL) || (hasMainR && pCh == mainR) ||
                           (hasOut2 && (pCh == out2L || pCh == out2R)) ||
                           (hasOut3 && (pCh == out3L || pCh == out3R));
        if (!isOut)
            buffer.clear(ch, 0, numSamples);
    }

    const float* tapPtrs[2] = { mainL, hasMainR ? mainR : mainL };
    auto& bridge = suite::StandaloneAudioBridge::instance();
    bridge.tapAudioBlock(tapPtrs, 2, numSamples);
    bridge.mixMetronomeIfEnabled(mainL, hasMainR ? mainR : nullptr, numSamples, sampleRate_);

    const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - tStart).count();
    const float hostCpu = static_cast<float>((elapsed * sampleRate_ / static_cast<double>(numSamples)) * 100.0);
    for (int c = 0; c < 6; ++c) {
        smoothedPeaks_[c] = std::max(peaks[c], smoothedPeaks_[c] * 0.82f);
        outPeakNow_[c].store(smoothedPeaks_[c], std::memory_order_relaxed);
    }

    telemetryDecim_ += numSamples;
    if (telemetryDecim_ >= 1024) {
        telemetryDecim_ = 0;
        publishTelemetryLocked(board_->dsp.totalInsns - act0, board_->dsp.idleInsns - idl0, hostCpu, true);
    }
}

void OpenAMVirusClassicProcessor::sendUiNoteOn(int midiNote, int velocity, int channel) {
    UiCmd c;
    c.type = UiCmd::Type::NoteOn;
    c.a = static_cast<uint8_t>(std::clamp(midiNote, 0, 127));
    c.b = static_cast<uint8_t>(std::clamp(velocity, 1, 127));
    c.c = static_cast<uint8_t>(std::clamp(channel, 0, 15));
    enqueueCmd(c);
}

void OpenAMVirusClassicProcessor::sendUiNoteOff(int midiNote, int channel) {
    UiCmd c;
    c.type = UiCmd::Type::NoteOff;
    c.a = static_cast<uint8_t>(std::clamp(midiNote, 0, 127));
    c.c = static_cast<uint8_t>(std::clamp(channel, 0, 15));
    enqueueCmd(c);
}

void OpenAMVirusClassicProcessor::sendUiPitchWheel(float normMinus1To1, int channel) {
    const float clamped = std::clamp(normMinus1To1, -1.0f, 1.0f);
    const int v14 = std::clamp(static_cast<int>(std::lround(clamped * 8192.0f + 8192.0f)), 0, 16383);
    pitchBendNow.store(clamped, std::memory_order_relaxed);
    UiCmd c;
    c.type = UiCmd::Type::PitchWheel;
    c.c = static_cast<uint8_t>(std::clamp(channel, 0, 15));
    c.i16 = static_cast<int16_t>(v14);
    enqueueCmd(c);
}

void OpenAMVirusClassicProcessor::sendUiModWheel(float norm0To1, int channel) {
    const float clamped = std::clamp(norm0To1, 0.0f, 1.0f);
    const int v7 = std::clamp(static_cast<int>(std::lround(clamped * 127.0f)), 0, 127);
    modWheelNow.store(clamped, std::memory_order_relaxed);
    UiCmd c;
    c.type = UiCmd::Type::ModWheel;
    c.a = static_cast<uint8_t>(v7);
    c.c = static_cast<uint8_t>(std::clamp(channel, 0, 15));
    enqueueCmd(c);
}

void OpenAMVirusClassicProcessor::sendUiAftertouch(float norm0To1, int channel) {
    const int v7 = std::clamp(static_cast<int>(std::lround(std::clamp(norm0To1, 0.0f, 1.0f) * 127.0f)), 0, 127);
    UiCmd c;
    c.type = UiCmd::Type::Aftertouch;
    c.a = static_cast<uint8_t>(v7);
    c.c = static_cast<uint8_t>(std::clamp(channel, 0, 15));
    enqueueCmd(c);
}

void OpenAMVirusClassicProcessor::setPanelSwitch(int switchId, bool pressed) {
    if (switchId < 0 || switchId >= 32)
        return;
    isPanelSwitchDown[switchId].store(pressed, std::memory_order_relaxed);
    UiCmd c;
    c.type = UiCmd::Type::SwitchSet;
    c.a = static_cast<uint8_t>(switchId);
    c.b = pressed ? 1u : 0u;
    enqueueCmd(c);
}

void OpenAMVirusClassicProcessor::setPanelPotDirect(int potId, uint8_t raw0to255) {
    if (potId < 0 || potId >= 32)
        return;
    UiCmd c;
    c.type = UiCmd::Type::PotDirect;
    c.a = static_cast<uint8_t>(potId);
    c.b = raw0to255;
    enqueueCmd(c);
}

void OpenAMVirusClassicProcessor::applyEditBufferToApvts(const uint8_t data256[256], bool preserveLocked) {
    if (data256 == nullptr)
        return;
    const ScopedParamSync sync(*this, kSyncModeAdopt);
    const auto suppress = lastSession_.suppressMarkingDirty();
    const bool modeLocked = preserveLocked && delayRevModeIdx_ >= 0 &&
                            midiCc_.isLocked(paramCcEntryList_[static_cast<size_t>(delayRevModeIdx_)]);
    const int drMode = modeLocked ? readCurrentDelayRevMode(static_cast<int>(data256[112] & 0x7Fu))
                                  : static_cast<int>(data256[112] & 0x7Fu);
    const bool isReverbMode = virusclassic::isReverbDelayMode(drMode);

    for (size_t i = 0; i < paramSpecList_.size(); ++i) {
        const auto* s = paramSpecList_[i];
        if (preserveLocked && midiCc_.isLocked(paramCcEntryList_[i]))
            continue;
        if (s->page != virusclassic::ParamPage::PageA && s->page != virusclassic::ParamPage::PageB)
            continue;
        if ((virusclassic::isSharedReverbParam(*s) && !isReverbMode) ||
            (virusclassic::isSharedDelayParam(*s) && isReverbMode)) {
            if (paramRawList_[i] != nullptr) {
                syncSnapshotVals_[i].store(
                    juce::roundToInt(paramRawList_[i]->load(std::memory_order_relaxed)),
                    std::memory_order_relaxed);
            }
            continue;
        }
        const int rawByte = (s->page == virusclassic::ParamPage::PageA)
                                ? static_cast<int>(data256[s->index] & 0x7Fu)
                                : static_cast<int>(data256[128u + s->index] & 0x7Fu);
        const int val = std::clamp(rawByte, s->minVal, s->maxVal);
        if (auto* p = apvts_.getParameter(s->id)) {
            const float norm = std::clamp(p->convertTo0to1(static_cast<float>(val)), 0.0f, 1.0f);
            p->setValueNotifyingHost(norm);
            syncSnapshotVals_[i].store(juce::roundToInt(p->convertFrom0to1(norm)), std::memory_order_relaxed);
        }
    }
}

void OpenAMVirusClassicProcessor::syncGlobalOutputSelectToApvts(const virusclassic::VirusClassicBoard& src) {
    constexpr size_t kOutSelOff = kSysRamGlobalBase + virusclassic::kPageCSecondOutSel;
    if (outputSelectIdx_ < 0 || !src.isBooted() || src.sysRam.size() <= kOutSelOff)
        return;
    const auto idx = static_cast<size_t>(outputSelectIdx_);
    const auto* s = paramSpecList_[idx];
    const int val = std::clamp(static_cast<int>(src.sysRam[kOutSelOff] & 0x7Fu), s->minVal, s->maxVal);
    if (auto* p = apvts_.getParameter(s->id)) {
        const float norm = std::clamp(p->convertTo0to1(static_cast<float>(val)), 0.0f, 1.0f);
        p->setValueNotifyingHost(norm);
        syncSnapshotVals_[idx].store(juce::roundToInt(p->convertFrom0to1(norm)), std::memory_order_relaxed);
    }
}

void OpenAMVirusClassicProcessor::captureCurrentEditBuffer(uint8_t out256[256]) const {
    if (out256 == nullptr)
        return;
    std::memset(out256, 0, 256);
    const int bank = std::clamp(currentBank_.load(std::memory_order_relaxed), 0, 8);
    const int prog = std::clamp(currentProgram_.load(std::memory_order_relaxed), 0, 127);
    {
        const juce::SpinLock::ScopedLockType guard(boardLock_);
        // readEditBuffer holds the live Single edit buffer (sysRam[0..255]); fall back to preset bytes
        // pre-boot or when Multi mode (bank == 8) is active.
        const bool gotLive = (bank < 8) && board_->readEditBuffer(out256);
        if (!gotLive)
            board_->readPresetBytes(bank, prog, out256);
    }
    maskBytes7Bit(out256, 256u);
    if (bank < 8 && out256[0] == 0u)
        out256[0] = 0x07u;
}

void OpenAMVirusClassicProcessor::clearUserPatchLabel() noexcept {
    usingUserPatchLabel_.store(false, std::memory_order_release);
    patchLabelSeq_.fetch_add(1u, std::memory_order_release);
}

void OpenAMVirusClassicProcessor::setUserPatchLabel(const juce::String& name) {
    const auto trimmed = name.trim();
    {
        const juce::SpinLock::ScopedLockType guard(telLock_);
        activeUserPatchName_ = trimmed;
    }
    usingUserPatchLabel_.store(trimmed.isNotEmpty(), std::memory_order_release);
    patchLabelSeq_.fetch_add(1u, std::memory_order_release);
}

void OpenAMVirusClassicProcessor::applyBankAndProgramUiState(int bank, int prog, bool preserveLocked, bool sendToBoard) {
    std::array<uint8_t, 256> data256{};
    readCachedPresetBytes(bank, prog, data256.data());
    maskBytes7Bit(data256.data(), 256u);
    if (bank < 8 && data256[0] == 0u)
        data256[0] = 0x07u;

    {
        const juce::SpinLock::ScopedLockType eGuard(editBufLock_);
        savedEditBuffer_ = data256;
    }
    clearUserPatchLabel();
    if (bank == 8)
        hasLastSyncedMultiParts_.store(false, std::memory_order_release);
    if (bank < 8)
        applyEditBufferToApvts(data256.data(), preserveLocked);

    if (sendToBoard) {
        pendingEditCommit_.store(true, std::memory_order_release);
        UiCmd c;
        c.type = UiCmd::Type::SelectBankProg;
        c.a = static_cast<uint8_t>(bank);
        c.b = static_cast<uint8_t>(prog);
        c.c = preserveLocked ? 1u : 0u;
        enqueueCmd(c);
    }

    const juce::String uri = juce::String(kBankNames[bank]) + "::" + juce::String(prog);
    if (isOnMessageThread()) {
        patchManager_.recordRecent(uri);
        updateHostDisplay(ChangeDetails{}.withProgramChanged(true));
        pushUndoSnapshot("prog");
    }
}

void OpenAMVirusClassicProcessor::handleAsyncUpdate() {
    const int prog = pendingUiHostProgram_.exchange(-1, std::memory_order_acq_rel);
    if (prog < 0)
        return;
    const int bank = std::clamp(currentBank_.load(std::memory_order_relaxed), 0, 8);
    applyBankAndProgramUiState(bank, prog, true, false);
}

void OpenAMVirusClassicProcessor::selectBankAndProgram(int bank0to8, int prog0to127, bool preserveLocked) {
    const int bank = std::clamp(bank0to8, 0, 8);
    const int prog = std::clamp(prog0to127, 0, 127);
    pendingAudioHostProgram_.store(-1, std::memory_order_release);
    pendingUiHostProgram_.store(-1, std::memory_order_release);
    currentBank_.store(bank, std::memory_order_relaxed);
    currentProgram_.store(prog, std::memory_order_relaxed);
    applyBankAndProgramUiState(bank, prog, preserveLocked, true);
}

void OpenAMVirusClassicProcessor::stepProgram(int delta) {
    constexpr int kTotalPrograms = kNumHwBanks * 128;
    const int bank = std::clamp(currentBank_.load(std::memory_order_relaxed), 0, 8);
    const int prog = std::clamp(currentProgram_.load(std::memory_order_relaxed), 0, 127);
    const int cur = bank * 128 + prog;
    const int next = ((cur + delta) % kTotalPrograms + kTotalPrograms) % kTotalPrograms;
    selectBankAndProgram(next / 128, next % 128, true);
}

void OpenAMVirusClassicProcessor::setCurrentProgram(int index) {
    // Hosts may invoke setCurrentProgram from any thread (including audio); defer UI/APVTS sync.
    const int clamped = std::clamp(index, 0, 127);
    currentProgram_.store(clamped, std::memory_order_relaxed);
    clearUserPatchLabel();
    pendingAudioHostProgram_.store(clamped, std::memory_order_release);
    pendingUiHostProgram_.store(clamped, std::memory_order_release);
    if (juce::MessageManager::getInstanceWithoutCreating() != nullptr)
        triggerAsyncUpdate();
}

juce::String OpenAMVirusClassicProcessor::lookupProgramName(int bank0to8, int prog0to127) const {
    const int bank = std::clamp(bank0to8, 0, 8);
    const int prog = std::clamp(prog0to127, 0, 127);
    uint8_t data256[256]{};
    if (!readCachedPresetBytes(bank, prog, data256))
        return "Init";
    const juce::String nm = (bank == 8) ? virusclassic::extractMultiName(data256)
                                        : virusclassic::extractSingleName(data256);
    return nm.isEmpty() ? ("Patch " + juce::String(prog)) : nm;
}

const juce::String OpenAMVirusClassicProcessor::getProgramName(int index) {
    const int bank = std::clamp(currentBank_.load(std::memory_order_relaxed), 0, 8);
    return lookupProgramName(bank, index);
}

void OpenAMVirusClassicProcessor::changeProgramName(int /*index*/, const juce::String& /*newName*/) {}

void OpenAMVirusClassicProcessor::mutatePatch(float amount01) {
    if (!std::isfinite(amount01))
        return;
    const float amt = std::clamp(amount01, 0.0f, 1.0f);
    if (amt <= 0.0f)
        return;

    auto& rng = juce::Random::getSystemRandom();
    const bool fullRandom = (amt >= 0.99f);
    const auto suppress = lastSession_.suppressMarkingDirty();

    for (size_t i = 0; i < paramSpecList_.size(); ++i) {
        const auto* s = paramSpecList_[i];
        if (midiCc_.isLocked(paramCcEntryList_[i]) || shouldSkipRandomizeParam(*s))
            continue;
        auto* p = apvts_.getParameter(s->id);
        if (p == nullptr)
            continue;
        const int range = s->maxVal - s->minVal;
        if (range <= 0)
            continue;
        const int cur = (paramRawList_[i] != nullptr)
                            ? juce::roundToInt(paramRawList_[i]->load(std::memory_order_relaxed))
                            : s->defaultVal;
        int next = cur;
        if (fullRandom) {
            next = rng.nextInt(juce::Range<int>(s->minVal, s->maxVal + 1));
        }
        if (!fullRandom && (s->choices != nullptr || range <= 1)) {
            if (rng.nextFloat() < amt)
                next = rng.nextInt(juce::Range<int>(s->minVal, s->maxVal + 1));
        }
        if (!fullRandom && s->choices == nullptr && range > 1) {
            const int span = std::max(1, juce::roundToInt(static_cast<float>(range) * amt));
            const int delta = rng.nextInt(juce::Range<int>(-span, span + 1));
            next = std::clamp(cur + delta, s->minVal, s->maxVal);
        }
        if (next != cur)
            setParamWithGesture(*p, static_cast<float>(next));
    }

    if (fullRandom) {
        // Keep patch audible after full randomization unless locked.
        if (!midiCc_.isLocked("amp_sustain")) {
            if (auto* p = apvts_.getParameter("amp_sustain"))
                setParamWithGesture(*p, 110.0f);
        }
        if (!midiCc_.isLocked("cutoff1")) {
            if (auto* p = apvts_.getParameter("cutoff1"))
                setParamWithGesture(*p, static_cast<float>(rng.nextInt({ 48, 125 })));
        }
    }

    setStatusToast(fullRandom
                       ? juce::String("Randomized sound (locked params preserved)")
                       : ("Mutated patch " + juce::String(juce::roundToInt(amt * 100.0f)) +
                          "% (locked params preserved)"));
    lastSession_.markDirty();
    pushUndoSnapshot(fullRandom ? "random" : "mutate");
}

void OpenAMVirusClassicProcessor::triggerRandomSound() {
    mutatePatch(1.0f);
}

void OpenAMVirusClassicProcessor::triggerInitSound() {
    selectBankAndProgram(2, 127, true); // C127 = ' - START -'
    setStatusToast("Loaded C127 - START -");
}

void OpenAMVirusClassicProcessor::uiPanic() {
    heldNotesLo.store(0, std::memory_order_relaxed);
    heldNotesHi.store(0, std::memory_order_relaxed);
    pitchBendNow.store(0.0f, std::memory_order_relaxed);
    keyboardState.reset();
    UiCmd c;
    c.type = UiCmd::Type::Panic;
    enqueueCmd(c);
    setStatusToast("MIDI Panic: All Notes Off");
}

void OpenAMVirusClassicProcessor::clearClip() {
    limiter_.clearClip();
}

void OpenAMVirusClassicProcessor::snapshotAllBanksFromBoard(const virusclassic::VirusClassicBoard& src) {
    std::lock_guard<std::mutex> lk(bankCacheMutex_);
    if (!src.rom.valid) {
        bankCacheValid_.fill(false);
        return;
    }
    for (int b = 0; b < kNumHwBanks; ++b) {
        uint8_t* dst = bankCache_.data() + static_cast<size_t>(b) * kBankBytes;
        bool ok = true;
        for (int p = 0; p < 128; ++p) {
            if (!src.readPresetBytes(b, p, dst + static_cast<size_t>(p) * 256u)) {
                ok = false;
                break;
            }
        }
        bankCacheValid_[static_cast<size_t>(b)] = ok;
    }
}

void OpenAMVirusClassicProcessor::storeRamBanksToCache(const uint8_t* bank8Ptr, const uint8_t* bank0Ptr,
                                                       const uint8_t* bank1Ptr) {
    std::lock_guard<std::mutex> lk(bankCacheMutex_);
    std::memcpy(bankCache_.data() + 8u * kBankBytes, bank8Ptr, kBankBytes);
    std::memcpy(bankCache_.data() + 0u * kBankBytes, bank0Ptr, kBankBytes);
    std::memcpy(bankCache_.data() + 1u * kBankBytes, bank1Ptr, kBankBytes);
    bankCacheValid_[8] = true;
    bankCacheValid_[0] = true;
    bankCacheValid_[1] = true;
}

void OpenAMVirusClassicProcessor::refreshRamBanksFromBoard() {
    std::vector<uint8_t> ramSnap(3u * kBankBytes, 0u);
    bool ok = false;
    {
        const juce::SpinLock::ScopedLockType guard(boardLock_);
        if (board_ != nullptr && board_->rom.valid && board_->nvram.size() >= 0x20000u) {
            std::memcpy(ramSnap.data(), board_->nvram.data() + 0x08000u, ramSnap.size());
            ok = true;
        }
    }
    if (!ok)
        return;
    storeRamBanksToCache(ramSnap.data(), ramSnap.data() + kBankBytes, ramSnap.data() + 2u * kBankBytes);
}

void OpenAMVirusClassicProcessor::updateCachedRamPreset(int bank0or1or8, int prog0to127, const uint8_t data256[256]) {
    if (data256 == nullptr || prog0to127 < 0 || prog0to127 >= 128)
        return;
    if (bank0or1or8 != 0 && bank0or1or8 != 1 && bank0or1or8 != 8)
        return;
    std::lock_guard<std::mutex> lk(bankCacheMutex_);
    if (!bankCacheValid_[static_cast<size_t>(bank0or1or8)])
        return;
    uint8_t* dst = bankCache_.data() + static_cast<size_t>(bank0or1or8) * kBankBytes +
                   static_cast<size_t>(prog0to127) * 256u;
    std::memcpy(dst, data256, 256u);
}

bool OpenAMVirusClassicProcessor::readCachedPresetBytes(int bank0to8, int prog0to127, uint8_t out256[256]) const {
    if (out256 == nullptr || bank0to8 < 0 || bank0to8 >= kNumHwBanks || prog0to127 < 0 || prog0to127 >= 128)
        return false;
    std::lock_guard<std::mutex> lk(bankCacheMutex_);
    if (!bankCacheValid_[static_cast<size_t>(bank0to8)])
        return false;
    const uint8_t* src = bankCache_.data() + static_cast<size_t>(bank0to8) * kBankBytes +
                         static_cast<size_t>(prog0to127) * 256u;
    std::memcpy(out256, src, 256u);
    return true;
}

bool OpenAMVirusClassicProcessor::installBootedBoard(std::unique_ptr<virusclassic::VirusClassicBoard> fresh,
                                                     const juce::String& label, bool rebuildBanks, bool showToast) {
    if (fresh == nullptr || !fresh->rom.valid || !fresh->isBooted())
        return false;

    const double sr = atomicSampleRate_.load(std::memory_order_relaxed);
    fresh->setHostSampleRate(sr);
    fresh->setTurboMidi(getExtendedSettings().rt.turboMidi);
    wireMidiOutCallback(*fresh);

    const juce::String summary = formatRomSummary(fresh->rom);
    const bool isMulti = (readSysRamPageCMode(*fresh) != 0u);
    snapshotAllBanksFromBoard(*fresh);

    std::array<uint8_t, 256> editBuf{};
    if (!fresh->readEditBuffer(editBuf.data()))
        fresh->readPresetBytes(0, 0, editBuf.data());
    maskBytes7Bit(editBuf.data(), 256u);
    if (editBuf[0] == 0u)
        editBuf[0] = 0x07u;

    {
        const ScopedParamSync sync(*this, kSyncModeAdopt);
        const auto suppress = lastSession_.suppressMarkingDirty();
        applyEditBufferToApvts(editBuf.data(), false);
        syncGlobalOutputSelectToApvts(*fresh);
    }

    // Swap pointer under boardLock_ so the ~4.5 MB board copy/destruction never stalls the audio thread.
    std::unique_ptr<virusclassic::VirusClassicBoard> retired;
    {
        const juce::SpinLock::ScopedLockType guard(boardLock_);
        fresh->setHostSampleRate(sampleRate_);
        fresh->setTurboMidi(lastTurboMidi_);
        retired = std::move(board_);
        board_ = std::move(fresh);
        boardInMultiMode_ = isMulti;
        resetMultiPcStateLocked();
        pendingReassertLocks_ = false;
        reassertCursor_ = 0u;
        midiOutFramer_.reset();
        publishTelemetryLocked(0, 0, 0.0f, false);
    }
    retired.reset();

    {
        const juce::SpinLock::ScopedLockType tGuard(telLock_);
        romSourceLabel_ = label;
        romSummary_ = summary;
    }
    {
        const juce::SpinLock::ScopedLockType eGuard(editBufLock_);
        savedEditBuffer_ = editBuf;
    }
    romValid_.store(true, std::memory_order_relaxed);
    currentBank_.store(0, std::memory_order_relaxed);
    currentProgram_.store(0, std::memory_order_relaxed);
    clearUserPatchLabel();
    if (rebuildBanks)
        rebuildPatchManagerBanksInternal(false);
    if (showToast) {
        setStatusToast("Loaded ROM: " + label);
        lastSession_.markDirty();
    }
    return true;
}

bool OpenAMVirusClassicProcessor::loadRomFromFileInternal(const juce::File& file, juce::String* statusOut,
                                                          bool rebuildBanks, bool persistPath) {
    virusclassic::VirusClassicRomImage img;
    if (!virusclassic::VirusClassicRomLoader::loadFromFile(file.getFullPathName().toStdString(), img)) {
        if (statusOut)
            *statusOut = img.statusMessage;
        setStatusToast("ROM load failed: " + juce::String(img.statusMessage));
        return false;
    }
    auto fresh = bootOrCloneUserRomBoard(img);
    if (fresh == nullptr) {
        if (statusOut)
            *statusOut = "ROM failed to boot";
        setStatusToast("ROM failed to boot");
        return false;
    }
    if (statusOut)
        *statusOut = img.statusMessage;
    if (!installBootedBoard(std::move(fresh), file.getFileName(), rebuildBanks, persistPath))
        return false;
    {
        const juce::SpinLock::ScopedLockType tGuard(telLock_);
        customRomPath_ = file.getFullPathName();
    }
    if (persistPath && wrapperType != wrapperType_Undefined && !suite::LastSessionState::isPluginHelperProcess())
        saveRomPathConfig(file.getFullPathName());
    return true;
}

bool OpenAMVirusClassicProcessor::loadInitialRom() {
    if (wrapperType != wrapperType_Undefined && !suite::LastSessionState::isPluginHelperProcess()) {
        const auto cfg = getRomConfigFile();
        if (cfg.existsAsFile()) {
            const auto saved = cfg.loadFileAsString().trim();
            if (saved.isNotEmpty() && juce::File::isAbsolutePath(saved)) {
                const juce::File f(saved);
                if (f.existsAsFile() && loadRomFromFileInternal(f, nullptr, false, false))
                    return true;
            }
        }
    }
    const auto found = virusclassic::VirusClassicRomLoader::findDefaultRomPath();
    if (!found.empty()) {
        const juce::File f = juce::File::isAbsolutePath(found)
                                 ? juce::File(found)
                                 : juce::File::getCurrentWorkingDirectory().getChildFile(found);
        if (f.existsAsFile() && loadRomFromFileInternal(f, nullptr, false, false))
            return true;
    }
    return false;
}

bool OpenAMVirusClassicProcessor::loadRomFromFile(const juce::File& file, juce::String* statusOut) {
    return loadRomFromFileInternal(file, statusOut, true, true);
}

bool OpenAMVirusClassicProcessor::loadRomFromMidPair(const juce::File& firstMid, const juce::File& secondMid,
                                                     juce::String* statusOut) {
    virusclassic::VirusClassicRomImage img;
    if (!virusclassic::VirusClassicRomLoader::loadFromMidPair(firstMid.getFullPathName().toStdString(),
                                                              secondMid.getFullPathName().toStdString(), img)) {
        if (statusOut)
            *statusOut = img.statusMessage;
        setStatusToast("ROM load failed: " + juce::String(img.statusMessage));
        return false;
    }
    auto fresh = bootOrCloneUserRomBoard(img);
    if (fresh == nullptr) {
        if (statusOut)
            *statusOut = "ROM pair failed to boot";
        setStatusToast("ROM pair failed to boot");
        return false;
    }
    if (statusOut)
        *statusOut = img.statusMessage;
    if (!installBootedBoard(std::move(fresh), firstMid.getFileName(), true, true))
        return false;
    {
        const juce::SpinLock::ScopedLockType tGuard(telLock_);
        customRomPath_ = firstMid.getFullPathName();
    }
    if (wrapperType != wrapperType_Undefined && !suite::LastSessionState::isPluginHelperProcess())
        saveRomPathConfig(firstMid.getFullPathName());
    return true;
}

juce::String OpenAMVirusClassicProcessor::getRomSummary() const {
    const juce::SpinLock::ScopedLockType guard(telLock_);
    return romSummary_;
}

juce::String OpenAMVirusClassicProcessor::getRomSourceLabel() const {
    const juce::SpinLock::ScopedLockType guard(telLock_);
    return romSourceLabel_;
}

bool OpenAMVirusClassicProcessor::applySingleDumpBytes(const uint8_t in256[256], bool preserveLocked) {
    if (in256 == nullptr)
        return false;
    std::array<uint8_t, 256> merged{};
    std::memcpy(merged.data(), in256, 256u);
    maskBytes7Bit(merged.data(), 256u);

    if (preserveLocked) {
        std::array<uint8_t, 256> cur{};
        exportSingleDumpBytes(cur);
        const bool modeLocked = delayRevModeIdx_ >= 0 &&
                                midiCc_.isLocked(paramCcEntryList_[static_cast<size_t>(delayRevModeIdx_)]);
        if (modeLocked)
            merged[112] = cur[112];
        const bool isReverbMode = virusclassic::isReverbDelayMode(static_cast<int>(merged[112]));
        for (size_t i = 0; i < paramSpecList_.size(); ++i) {
            const auto* s = paramSpecList_[i];
            if (!midiCc_.isLocked(paramCcEntryList_[i]))
                continue;
            if ((virusclassic::isSharedReverbParam(*s) && !isReverbMode) ||
                (virusclassic::isSharedDelayParam(*s) && isReverbMode))
                continue;
            if (s->page == virusclassic::ParamPage::PageA)
                merged[s->index] = cur[s->index];
            if (s->page == virusclassic::ParamPage::PageB)
                merged[128u + s->index] = cur[128u + s->index];
        }
    }
    const auto syx = virusclassic::buildSingleDumpSysex(0x00u, 0x40u, merged.data());
    if (syx.size() != 267u)
        return false;
    pendingEditCommit_.store(true, std::memory_order_release);
    if (!enqueueSysex267(syx.data(), true)) {
        pendingEditCommit_.store(false, std::memory_order_release);
        return false;
    }
    {
        const juce::SpinLock::ScopedLockType eGuard(editBufLock_);
        savedEditBuffer_ = merged;
    }
    applyEditBufferToApvts(merged.data(), preserveLocked);
    return true;
}

void OpenAMVirusClassicProcessor::overlayApvtsOntoEditBuffer(std::array<uint8_t, 256>& out256) const {
    const int drMode = readCurrentDelayRevMode(static_cast<int>(out256[112] & 0x7Fu));
    const bool isReverbMode = virusclassic::isReverbDelayMode(drMode);
    for (size_t i = 0; i < paramSpecList_.size(); ++i) {
        const auto* s = paramSpecList_[i];
        const auto* raw = paramRawList_[i];
        if (raw == nullptr)
            continue;
        if (s->page != virusclassic::ParamPage::PageA && s->page != virusclassic::ParamPage::PageB)
            continue;
        if ((virusclassic::isSharedReverbParam(*s) && !isReverbMode) ||
            (virusclassic::isSharedDelayParam(*s) && isReverbMode))
            continue;
        const uint8_t v = static_cast<uint8_t>(virusclassic::boardValueFor(
            *s, juce::roundToInt(midiCc_.valueFor(paramCcEntryList_[i], raw))));
        if (s->page == virusclassic::ParamPage::PageA)
            out256[s->index] = v;
        if (s->page == virusclassic::ParamPage::PageB)
            out256[128u + s->index] = v;
    }
}

bool OpenAMVirusClassicProcessor::exportSingleDumpBytes(std::array<uint8_t, 256>& out256) const {
    const int bank = std::clamp(currentBank_.load(std::memory_order_relaxed), 0, 8);
    bool gotLive = false;
    if (bank < 8 && !pendingEditCommit_.load(std::memory_order_acquire) && cmdFifo_.getNumReady() == 0) {
        const juce::SpinLock::ScopedLockType guard(boardLock_);
        gotLive = (board_ != nullptr && board_->isBooted() && board_->mcu.pendingRxCount() == 0u &&
                   board_->readEditBuffer(out256.data()));
    }
    if (!gotLive) {
        const juce::SpinLock::ScopedLockType eGuard(editBufLock_);
        out256 = savedEditBuffer_;
    }
    maskBytes7Bit(out256.data(), 256u);
    if (out256[0] == 0u)
        out256[0] = 0x07u; // Preserve OS 4.90 Virus Classic version byte & reserved bytes
    overlayApvtsOntoEditBuffer(out256);
    return true;
}

bool OpenAMVirusClassicProcessor::exportCurrentMultiSysex(const juce::File& file) const {
    if (!isValidExportFile(file))
        return false;
    const int prog = std::clamp(currentProgram_.load(std::memory_order_relaxed), 0, 127);
    std::array<uint8_t, 256> multi256{};
    {
        const juce::SpinLock::ScopedLockType guard(boardLock_);
        if (board_ == nullptr || !board_->readPresetBytes(8, prog, multi256.data()))
            return false;
    }
    maskBytes7Bit(multi256.data(), multi256.size());
    const auto syx = virusclassic::buildMultiDumpSysex(0x01u, static_cast<uint8_t>(prog), multi256.data());
    return syx.size() == 267u && suite::LastSessionState::writeFileAtomic(file, syx.data(), syx.size());
}

void OpenAMVirusClassicProcessor::syncLiveEditBufferToApvts(const UiSnapshot& snap) {
    if (!snap.booted)
        return;
    if (pendingEditCommit_.load(std::memory_order_acquire)
        || cmdFifo_.getNumReady() > 0
        || lastSession_.hasActiveGesture())
        return;
    if (snap.currentBank == 8) {
        if (!snap.hasMultiParts)
            return;
        std::array<uint8_t, 32> liveMulti{};
        for (size_t p = 0; p < 16u; ++p) {
            liveMulti[p] = snap.multiPartVol[p] & 0x7Fu;
            liveMulti[16u + p] = snap.multiPartPan[p] & 0x7Fu;
        }
        const bool firstMultiSync = !hasLastSyncedMultiParts_.load(std::memory_order_acquire);
        if (!firstMultiSync && liveMulti == lastSyncedMultiParts_)
            return;
        const auto prevMulti = lastSyncedMultiParts_;
        lastSyncedMultiParts_ = liveMulti;
        hasLastSyncedMultiParts_.store(true, std::memory_order_release);

        const ScopedParamSync sync(*this, kSyncModeAdopt);
        const auto suppress = lastSession_.suppressMarkingDirty();
        for (size_t i = 0; i < paramSpecList_.size(); ++i) {
            const auto* s = paramSpecList_[i];
            if (s->page != virusclassic::ParamPage::MultiPartVol &&
                s->page != virusclassic::ParamPage::MultiPartPan)
                continue;
            if (midiCc_.isLocked(paramCcEntryList_[i]))
                continue;
            const size_t slot = (s->page == virusclassic::ParamPage::MultiPartVol)
                                    ? static_cast<size_t>(s->index)
                                    : (16u + static_cast<size_t>(s->index));
            if (slot >= liveMulti.size())
                continue;
            const uint8_t curByte = liveMulti[slot];
            if (!firstMultiSync && curByte == prevMulti[slot])
                continue;
            const int val = std::clamp(static_cast<int>(curByte), s->minVal, s->maxVal);
            if (auto* p = apvts_.getParameter(s->id)) {
                const float norm = std::clamp(p->convertTo0to1(static_cast<float>(val)), 0.0f, 1.0f);
                const int curApvts = juce::roundToInt(p->convertFrom0to1(p->getValue()));
                if (curApvts != val)
                    p->setValueNotifyingHost(norm);
                syncSnapshotVals_[i].store(val, std::memory_order_relaxed);
            }
        }
        return;
    }
    if (!snap.hasEditBuffer || snap.currentBank >= 8)
        return;
    std::array<uint8_t, 256> live{};
    std::memcpy(live.data(), snap.editBuffer, live.size());
    maskBytes7Bit(live.data(), live.size());
    if (!hasLastSyncedBoardEdit_) {
        lastSyncedBoardEdit_ = live;
        hasLastSyncedBoardEdit_ = true;
        return;
    }
    if (live == lastSyncedBoardEdit_)
        return;
    const auto prev = lastSyncedBoardEdit_;
    lastSyncedBoardEdit_ = live;

    const ScopedParamSync sync(*this, kSyncModeAdopt);
    const auto suppress = lastSession_.suppressMarkingDirty();
    const bool isReverbMode = virusclassic::isReverbDelayMode(static_cast<int>(live[112] & 0x7Fu));
    for (size_t i = 0; i < paramSpecList_.size(); ++i) {
        const auto* s = paramSpecList_[i];
        if (midiCc_.isLocked(paramCcEntryList_[i]))
            continue;
        if (s->page != virusclassic::ParamPage::PageA && s->page != virusclassic::ParamPage::PageB)
            continue;
        if ((virusclassic::isSharedReverbParam(*s) && !isReverbMode) ||
            (virusclassic::isSharedDelayParam(*s) && isReverbMode))
            continue;
        const size_t off = (s->page == virusclassic::ParamPage::PageA) ? size_t(s->index) : (128u + size_t(s->index));
        const uint8_t curByte = live[off] & 0x7Fu;
        const uint8_t prevByte = prev[off] & 0x7Fu;
        if (curByte == prevByte)
            continue;
        const int val = std::clamp(static_cast<int>(curByte), s->minVal, s->maxVal);
        if (auto* p = apvts_.getParameter(s->id)) {
            const float norm = std::clamp(p->convertTo0to1(static_cast<float>(val)), 0.0f, 1.0f);
            const int curApvts = juce::roundToInt(p->convertFrom0to1(p->getValue()));
            if (curApvts != val)
                p->setValueNotifyingHost(norm);
            syncSnapshotVals_[i].store(val, std::memory_order_relaxed);
        }
    }
    const juce::SpinLock::ScopedLockType eGuard(editBufLock_);
    savedEditBuffer_ = live;
}

bool OpenAMVirusClassicProcessor::importSysexFile(const juce::File& file, juce::String* statusOut) {
    juce::MemoryBlock mb;
    if (!readSysexBytesFromFile(file, mb)) {
        if (statusOut)
            *statusOut = "Not a valid Virus .syx / .mid Single dump";
        setStatusToast("Invalid .syx/.mid file");
        return false;
    }
    const auto dumps = virusclassic::parseSingleDumpsWithAddressFromSysex(
        static_cast<const uint8_t*>(mb.getData()), mb.getSize());
    if (dumps.empty()) {
        if (statusOut)
            *statusOut = "No Virus Single dumps found";
        setStatusToast("No Virus Singles in .syx");
        return false;
    }

    const bool appliedFirst = applySingleDumpBytes(dumps[0].data.data(), true);
    if (appliedFirst) {
        if (currentBank_.load(std::memory_order_relaxed) == 8)
            currentBank_.store(0, std::memory_order_relaxed);
        const juce::String importedName = virusclassic::extractSingleName(dumps[0].data.data());
        if (importedName.isNotEmpty())
            setUserPatchLabel(importedName);
        if (importedName.isEmpty())
            clearUserPatchLabel();
    }
    int storedRam = 0;
    if (dumps.size() > 1u) {
        {
            const juce::SpinLock::ScopedLockType guard(boardLock_);
            for (const auto& d : dumps) {
                if ((d.bank == 1u || d.bank == 2u) && d.program < 128u) {
                    if (board_->writePresetBytes(static_cast<int>(d.bank - 1u), static_cast<int>(d.program), d.data.data()))
                        ++storedRam;
                }
            }
        }
        if (storedRam > 0) {
            for (const auto& d : dumps) {
                if ((d.bank == 1u || d.bank == 2u) && d.program < 128u)
                    updateCachedRamPreset(static_cast<int>(d.bank - 1u), static_cast<int>(d.program), d.data.data());
            }
            patchLabelSeq_.fetch_add(1u, std::memory_order_release);
            rebuildPatchManagerBanksInternal(false);
        }
    }

    if (!appliedFirst && storedRam == 0) {
        if (statusOut)
            *statusOut = "SysEx queue busy; failed to import " + file.getFileName();
        setStatusToast("Import failed: SysEx queue busy");
        return false;
    }

    juce::String msg = "Imported " + file.getFileName();
    if (dumps.size() > 1u) {
        msg = appliedFirst
                  ? ("Imported " + juce::String(static_cast<int>(dumps.size())) +
                     " patch(es) (" + juce::String(storedRam) + " to RAM) from " + file.getFileName())
                  : ("Imported " + juce::String(storedRam) + " patch(es) to RAM from " +
                     file.getFileName() + " (edit buffer skipped: SysEx queue busy)");
    }
    if (statusOut)
        *statusOut = msg;
    setStatusToast(msg);
    lastSession_.markDirty();
    pushUndoSnapshot("import");
    return true;
}

bool OpenAMVirusClassicProcessor::exportCurrentSingleSysex(const juce::File& file) const {
    if (!isValidExportFile(file))
        return false;
    std::array<uint8_t, 256> data256{};
    exportSingleDumpBytes(data256);
    const auto syx = virusclassic::buildSingleDumpSysex(
        static_cast<uint8_t>(std::clamp(currentBank_.load(std::memory_order_relaxed), 0, 7) + 1),
        static_cast<uint8_t>(currentProgram_.load(std::memory_order_relaxed) & 127),
        data256.data());
    return suite::LastSessionState::writeFileAtomic(file, syx.data(), syx.size());
}

bool OpenAMVirusClassicProcessor::exportPatchPackZip(const juce::File& destZip, const juce::String& bankId) {
    if (!isValidExportFile(destZip)) {
        setStatusToast("ZIP export failed");
        return false;
    }

    auto writeZipAtomic = [&](juce::ZipFile::Builder& builder) -> bool {
        juce::MemoryOutputStream zipOut;
        if (!builder.writeToStream(zipOut, nullptr) || zipOut.getDataSize() == 0u)
            return false;
        return suite::LastSessionState::writeFileAtomic(destZip, zipOut.getData(), zipOut.getDataSize());
    };

    if (bankId.startsWith("user_")) {
        const auto dir = resolveSafeUserBankDir(getUserBanksRoot(), bankId);
        if (dir == juce::File() || !dir.isDirectory() || dir.isSymbolicLink()) {
            setStatusToast("ZIP export failed");
            return false;
        }
        auto files = dir.findChildFiles(juce::File::findFiles, false, "*.syx");
        files.sort();
        juce::ZipFile::Builder builder;
        int added = 0;
        for (const auto& f : files) {
            const auto fsz = f.getSize();
            if (f.isSymbolicLink() || !f.isAChildOf(dir) || f.getParentDirectory() != dir ||
                !isSafeLeafToken(f.getFileName()) || fsz <= 0 || fsz > kMaxSysexFileBytes)
                continue;
            builder.addFile(f, 6, f.getFileName());
            ++added;
        }
        const bool wrote = (added > 0) && writeZipAtomic(builder);
        setStatusToast(wrote ? ("Exported " + destZip.getFileName()) : "ZIP export failed");
        return wrote;
    }

    const int bank = std::clamp(currentBank_.load(std::memory_order_relaxed), 0, 8);
    const bool isMulti = (bank == 8);
    std::vector<uint8_t> bankData(kBankBytes, 0u);
    bool hasData = false;
    {
        const juce::SpinLock::ScopedLockType guard(boardLock_);
        if (board_ != nullptr && board_->rom.valid) {
            hasData = true;
            for (int p = 0; p < 128; ++p) {
                if (!board_->readPresetBytes(bank, p, bankData.data() + static_cast<size_t>(p) * 256u)) {
                    hasData = false;
                    break;
                }
            }
        }
    }
    if (!hasData) {
        setStatusToast("ZIP export failed");
        return false;
    }

    const std::vector<uint8_t> syxBytes = buildBankSysexBytes(bankData.data(), bank);
    if (syxBytes.empty()) {
        setStatusToast("ZIP export failed");
        return false;
    }

    const juce::String entryName = isMulti
        ? juce::String("OpenAM-VirusClassic-MultiBank.syx")
        : ("OpenAM-VirusClassic-Bank" + juce::String::charToString(kBankLetters[bank]) + ".syx");

    juce::ZipFile::Builder builder;
    builder.addEntry(new juce::MemoryInputStream(syxBytes.data(), syxBytes.size(), false),
                     6, entryName, juce::Time::getCurrentTime());
    const bool wrote = writeZipAtomic(builder);
    setStatusToast(wrote ? ("Exported " + destZip.getFileName()) : "ZIP export failed");
    return wrote;
}

OpenAMVirusClassicProcessor::UiSnapshot OpenAMVirusClassicProcessor::captureUiSnapshot(bool freezeScope) const {
    UiSnapshot s;
    {
        std::lock_guard<std::mutex> lk(snapReadMutex_);
        s = snapBuf_.copyLatest();
    }
    for (int c = 0; c < 6; ++c)
        s.outPeak[c] = outPeakNow_[c].load(std::memory_order_relaxed);
    s.pitchBend = pitchBendNow.load(std::memory_order_relaxed);
    s.modWheel = modWheelNow.load(std::memory_order_relaxed);
    s.heldNotesLo = heldNotesLo.load(std::memory_order_relaxed);
    s.heldNotesHi = heldNotesHi.load(std::memory_order_relaxed);
    s.currentBank = currentBank_.load(std::memory_order_relaxed);
    s.currentProgram = currentProgram_.load(std::memory_order_relaxed);
    s.activeSlot = abSlots_.activeSlot();
    if (freezeScope || snapshotFrozen_.load(std::memory_order_relaxed)) {
        for (int i = 0; i < kScopeSize; ++i)
            s.scope[static_cast<size_t>(i)] = 0.55f * std::sin(6.2831853f * 3.0f * float(i) / float(kScopeSize));
    }
    return s;
}

juce::String OpenAMVirusClassicProcessor::getCurrentPatchLabel() const {
    if (usingUserPatchLabel_.load(std::memory_order_acquire)) {
        const juce::SpinLock::ScopedLockType guard(telLock_);
        if (activeUserPatchName_.isNotEmpty())
            return "[USR] " + activeUserPatchName_;
    }
    if (!romValid_.load(std::memory_order_relaxed))
        return "[NO ROM] Click LOAD ROM";
    const int bank = std::clamp(currentBank_.load(std::memory_order_relaxed), 0, 8);
    const int prog = std::clamp(currentProgram_.load(std::memory_order_relaxed), 0, 127);
    const juce::String code = juce::String::charToString(kBankLetters[bank]) +
                              juce::String(prog).paddedLeft('0', 3);
    return "[" + code + "] " + lookupProgramName(bank, prog);
}

suite::ExtendedSettings OpenAMVirusClassicProcessor::getExtendedSettings() const {
    std::lock_guard<std::mutex> lk(settingsPublishMutex_);
    return extSettings_;
}

juce::File OpenAMVirusClassicProcessor::getUserBanksRoot() const {
    std::lock_guard<std::mutex> lk(settingsPublishMutex_);
    return userBanksRoot_;
}

bool OpenAMVirusClassicProcessor::applyExtendedSettingsInternal(const suite::ExtendedSettings& next) {
    const auto mode = suite::SafetyLimiter::effectiveMode(next.rt.limiterMode, next.rt.zeroLatencyMode);
    bool userDirChanged = false;
    {
        std::lock_guard<std::mutex> lk(settingsPublishMutex_);
        const juce::String prevUserDir = extSettings_.userLibraryDir;
        extSettings_ = next;
        limiter_.setMode(mode);
        limiter_.setCeilingDb(extSettings_.rt.limiterCeilingDb);
        limiter_.setMasterVolumeDb(extSettings_.rt.masterVolumeDb);
        rtSettings_.publish(extSettings_.rt);
        if (!suite::LastSessionState::isPluginHelperProcess() && !ownsTempUserBanksRoot_ &&
            extSettings_.userLibraryDir != prevUserDir) {
            userBanksRoot_ = makeDefaultUserBanksRoot(extSettings_, ownsTempUserBanksRoot_);
            userDirChanged = true;
        }
    }
    setLatencySamples(suite::SafetyLimiter::latencyForMode(mode));
    return userDirChanged;
}

void OpenAMVirusClassicProcessor::applyExtendedSettings(const suite::ExtendedSettings& next) {
    if (applyExtendedSettingsInternal(next))
        rebuildPatchManagerBanksInternal(false);
}

std::vector<suite::ParamChoiceItem> OpenAMVirusClassicProcessor::buildParamChoices() const {
    std::vector<suite::ParamChoiceItem> out;
    out.reserve(paramSpecList_.size() + 7u);
    for (const auto* s : paramSpecList_)
        out.push_back({ s->id, juce::String(s->group) + " / " + s->name });
    out.push_back({ "openam_unison_on", "Analog Unison / Analog Unison" });
    out.push_back({ "openam_unison_model", "Analog Unison / Unison Model" });
    out.push_back({ "openam_unison_voices", "Analog Unison / Unison Voices" });
    out.push_back({ "openam_unison_detune", "Analog Unison / Unison Detune" });
    out.push_back({ "openam_unison_spread", "Analog Unison / Unison Spread" });
    out.push_back({ "openam_unison_body", "Analog Unison / Unison Body Anchor" });
    out.push_back({ "openam_unison_vintage", "Analog Unison / Unison Vintage Trim" });
    return out;
}

void OpenAMVirusClassicProcessor::rebuildPatchManagerBanks() {
    rebuildPatchManagerBanksInternal(true);
}

void OpenAMVirusClassicProcessor::rebuildPatchManagerBanksInternal(bool refreshRam) {
    if (refreshRam)
        refreshRamBanksFromBoard();

    std::vector<uint8_t> snap;
    std::array<bool, kNumHwBanks> valid{};
    {
        std::lock_guard<std::mutex> lk(bankCacheMutex_);
        snap = bankCache_;
        valid = bankCacheValid_;
    }

    const auto& bundled = bundledPresetBanks();
    std::vector<suite::BankRecord> banks;
    banks.reserve(bundled.size() + static_cast<size_t>(kNumHwBanks) + 4u);
    int nextOrigIdx = 0;
    for (const auto& src : bundled) {
        suite::BankRecord rec;
        rec.id = src.id;
        rec.name = src.name;
        rec.kind = suite::BankKind::Factory;
        rec.readOnly = true;
        rec.originalIndex = nextOrigIdx++;
        rec.patches.reserve(src.patches.size());
        for (size_t i = 0; i < src.patches.size(); ++i) {
            const uint8_t* raw = src.patches[i].data();
            const int slot = static_cast<int>(i);
            suite::PatchRecord pr;
            pr.uri = rec.id + "::" + juce::String(slot);
            pr.bankId = rec.id;
            pr.bankIndex = -1;
            pr.slotIndex = slot;
            const juce::String nm = virusclassic::extractSingleName(raw);
            pr.name = juce::String(slot).paddedLeft('0', 3) + " " + (nm.isEmpty() ? juce::String("Init") : nm);
            pr.nativeCategory = virusclassic::categoryNameForByte(raw[251]);
            pr.stdCategory = suite::mapNativeCategoryToStandard(pr.nativeCategory);
            pr.contentHash = suite::fnv1a64(raw, 256);
            pr.readOnly = true;
            rec.patches.push_back(std::move(pr));
        }
        banks.push_back(std::move(rec));
    }

    for (int b = 0; b < kNumHwBanks; ++b) {
        suite::BankRecord rec;
        rec.id = kBankNames[b];
        rec.name = kBankNames[b];
        rec.kind = (b >= 2 && b <= 7) ? suite::BankKind::HardwareRom : suite::BankKind::Factory;
        rec.readOnly = (b >= 2 && b <= 7);
        rec.originalIndex = nextOrigIdx++;
        if (!valid[static_cast<size_t>(b)]) {
            banks.push_back(std::move(rec));
            continue;
        }
        rec.patches.reserve(128);
        const uint8_t* bankPtr = snap.data() + static_cast<size_t>(b) * kBankBytes;
        for (int p = 0; p < 128; ++p) {
            const uint8_t* raw = bankPtr + static_cast<size_t>(p) * 256u;
            suite::PatchRecord pr;
            pr.uri = rec.id + "::" + juce::String(p);
            pr.bankId = rec.id;
            pr.bankIndex = b;
            pr.slotIndex = p;
            const juce::String nm = (b == 8) ? virusclassic::extractMultiName(raw)
                                             : virusclassic::extractSingleName(raw);
            const juce::String code = juce::String::charToString(kBankLetters[b]) +
                                      juce::String(p).paddedLeft('0', 3);
            pr.name = code + " " + (nm.isEmpty() ? juce::String("Init") : nm);
            pr.nativeCategory = (b == 8) ? "Multi" : virusclassic::categoryNameForByte(raw[251]);
            pr.stdCategory = suite::mapNativeCategoryToStandard(pr.nativeCategory);
            pr.contentHash = suite::fnv1a64(raw, 256);
            pr.readOnly = rec.readOnly;
            rec.patches.push_back(std::move(pr));
        }
        banks.push_back(std::move(rec));
    }

    auto scanFolder = [&](const juce::String& bankId, const juce::String& bankName, const juce::File& folder,
                          bool readOnly, bool recursive) {
        suite::BankRecord ub;
        ub.id = bankId;
        ub.name = bankName;
        ub.kind = suite::BankKind::User;
        ub.readOnly = readOnly;
        ub.originalIndex = static_cast<int>(banks.size());
        ub.folderPath = folder;

        const auto files = suite::PatchBankManager::collectPatchFiles(
            folder, ".syx;.mid", patchManager_.zipCacheDirectory(), recursive);
        int slot = 0;
        for (const auto& f : files) {
            if (f.isSymbolicLink() || (folder.isDirectory() && !f.isAChildOf(folder)))
                continue;
            const auto fsz = f.getSize();
            if (fsz < 267 || fsz > kMaxSysexFileBytes)
                continue;
            juce::MemoryBlock raw;
            std::vector<virusclassic::ParsedSingleDump> parsed;
            if (readSysexBytesFromFile(f, raw)) {
                parsed = virusclassic::parseSingleDumpsWithAddressFromSysex(
                    static_cast<const uint8_t*>(raw.getData()), raw.getSize());
            }
            if (parsed.size() > 1u) {
                for (size_t di = 0; di < parsed.size(); ++di) {
                    const auto& d = parsed[di];
                    suite::PatchRecord pr;
                    pr.uri = f.getFullPathName() + "::" + juce::String(static_cast<int>(di));
                    pr.bankId = ub.id;
                    pr.bankIndex = ub.originalIndex;
                    pr.slotIndex = slot++;
                    const juce::String nm = virusclassic::extractSingleName(d.data.data());
                    pr.name = nm.isNotEmpty()
                                  ? (juce::String(static_cast<int>(di)).paddedLeft('0', 3) + " " + nm)
                                  : (f.getFileNameWithoutExtension() + " " + juce::String(static_cast<int>(di)));
                    pr.nativeCategory = virusclassic::categoryNameForByte(d.data[251]);
                    pr.stdCategory = suite::mapNativeCategoryToStandard(pr.nativeCategory);
                    pr.contentHash = suite::fnv1a64(d.data.data(), 256);
                    pr.readOnly = readOnly;
                    pr.sourceFile = f;
                    ub.patches.push_back(std::move(pr));
                }
                continue;
            }
            suite::PatchRecord pr;
            pr.uri = f.getFullPathName();
            pr.bankId = ub.id;
            pr.bankIndex = ub.originalIndex;
            pr.slotIndex = slot++;
            pr.name = f.getFileNameWithoutExtension();
            pr.nativeCategory = "Off";
            pr.stdCategory = "Init/Other";
            pr.readOnly = readOnly;
            pr.sourceFile = f;
            if (parsed.size() == 1u) {
                pr.nativeCategory = virusclassic::categoryNameForByte(parsed[0].data[251]);
                pr.stdCategory = suite::mapNativeCategoryToStandard(pr.nativeCategory);
                pr.contentHash = suite::fnv1a64(parsed[0].data.data(), 256);
            }
            ub.patches.push_back(std::move(pr));
        }
        banks.push_back(std::move(ub));
    };

    const auto userRoot = getUserBanksRoot();
    if (userRoot != juce::File() && userRoot.isDirectory() && !userRoot.isSymbolicLink()) {
        const auto rootFiles = suite::PatchBankManager::collectPatchFiles(
            userRoot, ".syx;.mid", patchManager_.zipCacheDirectory(), false);
        if (!rootFiles.empty())
            scanFolder("user_root", "UserBanks Root", userRoot, false, false);
        auto dirs = userRoot.findChildFiles(juce::File::findDirectories, false);
        dirs.sort();
        for (const auto& dir : dirs) {
            if (dir.isSymbolicLink() || !dir.isAChildOf(userRoot) ||
                dir.getParentDirectory() != userRoot)
                continue;
            const auto leaf = dir.getFileName();
            if (!isSafeLeafToken(leaf))
                continue;
            scanFolder("user_" + leaf, leaf, dir, false, true);
        }
    }
    for (const auto& src : patchManager_.externalSources()) {
        if (!src.enabled)
            continue;
        const juce::File target(src.path);
        if (!target.exists())
            continue;
        scanFolder("ext_" + src.id, target.getFileNameWithoutExtension(), target, true, true);
    }

    patchManager_.setBanks(std::move(banks));
}

bool OpenAMVirusClassicProcessor::loadSingleDumpRecord(const uint8_t data256[256], const suite::PatchRecord& rec,
                                                       const juce::String& label, bool preserveLocked) {
    const int prevBank = currentBank_.load(std::memory_order_relaxed);
    const int nextBank = (prevBank == 8 || rec.bankId == "bundled_alan_m_bank_a") ? 0 : std::clamp(prevBank, 0, 7);
    const int nextProg = std::clamp(rec.slotIndex, 0, 127);
    if (!applySingleDumpBytes(data256, preserveLocked))
        return false;
    pendingAudioHostProgram_.store(-1, std::memory_order_release);
    pendingUiHostProgram_.store(-1, std::memory_order_release);
    currentBank_.store(nextBank, std::memory_order_relaxed);
    currentProgram_.store(nextProg, std::memory_order_relaxed);
    setUserPatchLabel(label);
    if (isOnMessageThread()) {
        patchManager_.recordRecent(rec.uri);
        updateHostDisplay(ChangeDetails{}.withProgramChanged(true));
        pushUndoSnapshot("load");
    }
    return true;
}

bool OpenAMVirusClassicProcessor::loadPatchRecord(const suite::PatchRecord& rec) {
    if (const auto* bundled = findBundledPresetPatch(rec.bankId, rec.slotIndex)) {
        bool romReady = false;
        {
            const juce::SpinLock::ScopedLockType guard(boardLock_);
            romReady = (board_ != nullptr && board_->rom.valid && board_->isBooted());
        }
        if (!romReady) {
            setStatusToast("Load a valid Virus Classic ROM first");
            return false;
        }
        const juce::String nm = virusclassic::extractSingleName(bundled->data());
        // Preserve raw OS 4.90 bytes (bypassing locks) in the live edit buffer without touching RAM A/B.
        return loadSingleDumpRecord(bundled->data(), rec, nm.isNotEmpty() ? nm : rec.name, false);
    }
    if (rec.sourceFile != juce::File() && rec.sourceFile.existsAsFile()) {
        juce::MemoryBlock mb;
        if (!readSysexBytesFromFile(rec.sourceFile, mb))
            return false;
        const auto dumps = virusclassic::parseSingleDumpsWithAddressFromSysex(
            static_cast<const uint8_t*>(mb.getData()), mb.getSize());
        if (dumps.empty())
            return false;
        size_t dIdx = 0;
        if (rec.uri.contains("::")) {
            const int parsedIdx = rec.uri.fromLastOccurrenceOf("::", false, false).getIntValue();
            if (parsedIdx < 0 || static_cast<size_t>(parsedIdx) >= dumps.size())
                return false;
            dIdx = static_cast<size_t>(parsedIdx);
        }
        const juce::String label = rec.name.isNotEmpty() ? rec.name : rec.sourceFile.getFileNameWithoutExtension();
        return loadSingleDumpRecord(dumps[dIdx].data.data(), rec, label, true);
    }
    if (rec.bankIndex >= 0 && rec.bankIndex <= 8) {
        selectBankAndProgram(rec.bankIndex, rec.slotIndex, true);
        return true;
    }
    return false;
}

bool OpenAMVirusClassicProcessor::saveCurrentPatchToUserBank(const juce::String& name,
                                                             const juce::String& category,
                                                             const juce::String& bankId) {
    const auto userRoot = getUserBanksRoot();
    if (userRoot == juce::File())
        return false;
    const juce::String targetBankId = bankId.isEmpty() ? juce::String("user_User") : bankId;
    const auto dir = resolveSafeUserBankDir(userRoot, targetBankId);
    if (dir == juce::File() || dir.isSymbolicLink())
        return false;
    if (!dir.isDirectory() && !dir.createDirectory().wasOk())
        return false;
    if (dir.isSymbolicLink())
        return false;

    const juce::String trimmed = name.trim().isEmpty() ? "User Patch" : name.trim();
    const juce::String safeStem = sanitizeNewLeafName(trimmed);
    if (safeStem.isEmpty())
        return false;
    const auto dest = resolveSafeChildFile(dir, safeStem + ".syx");
    if (dest == juce::File() || dest.isSymbolicLink() || dest.isDirectory())
        return false;

    std::array<uint8_t, 256> dump{};
    exportSingleDumpBytes(dump);
    for (int i = 0; i < 10; ++i) {
        const auto ch = (i < trimmed.length()) ? trimmed[i] : juce::juce_wchar(' ');
        dump[static_cast<size_t>(240 + i)] = (ch >= 0x20 && ch <= 0x7E)
                                                 ? static_cast<uint8_t>(ch)
                                                 : static_cast<uint8_t>(' ');
    }
    const uint8_t catByte = virusclassic::categoryByteForName(category);
    dump[251] = catByte;

    const auto syx = virusclassic::buildSingleDumpSysex(0x00u, 0x40u, dump.data());
    if (!suite::LastSessionState::writeFileAtomic(dest, syx.data(), syx.size()))
        return false;

    {
        const juce::SpinLock::ScopedLockType eGuard(editBufLock_);
        savedEditBuffer_ = dump;
    }
    const auto catTrim = category.trim();
    const juce::String desiredCustomCat =
        (catTrim.isNotEmpty() && !catTrim.equalsIgnoreCase("Off") && catByte == 0u) ? catTrim : juce::String();
    const juce::String destUri = dest.getFullPathName();
    auto meta = patchManager_.metadataFor(destUri);
    if (meta.customCategory != desiredCustomCat) {
        meta.customCategory = desiredCustomCat;
        patchManager_.setMetadata(destUri, meta);
    }
    setUserPatchLabel(trimmed);
    rebuildPatchManagerBanksInternal(false);
    setStatusToast("Saved user patch: " + trimmed);
    lastSession_.markDirty();
    return true;
}

bool OpenAMVirusClassicProcessor::saveCurrentPatchToUser(const juce::String& name, const juce::String& category) {
    return saveCurrentPatchToUserBank(name, category, "user_User");
}

bool OpenAMVirusClassicProcessor::createUserPatchBank(const juce::String& name) {
    const auto userRoot = getUserBanksRoot();
    if (userRoot == juce::File())
        return false;
    const auto safe = sanitizeNewLeafName(name.trim().isEmpty() ? "User Bank" : name);
    if (safe.isEmpty())
        return false;
    const auto dir = resolveSafeUserBankDir(userRoot, "user_" + safe);
    if (dir == juce::File() || dir.isSymbolicLink() || dir.exists())
        return false;
    if (!dir.createDirectory().wasOk())
        return false;
    rebuildPatchManagerBanksInternal(false);
    setStatusToast("Created user bank: " + safe);
    return true;
}

bool OpenAMVirusClassicProcessor::renameUserPatchBank(const juce::String& bankId, const juce::String& newName) {
    const auto userRoot = getUserBanksRoot();
    const auto src = resolveSafeUserBankDir(userRoot, bankId);
    if (src == juce::File() || !src.isDirectory() || src.isSymbolicLink())
        return false;
    const auto safe = sanitizeNewLeafName(newName);
    if (safe.isEmpty())
        return false;
    const auto dst = resolveSafeUserBankDir(userRoot, "user_" + safe);
    if (dst == juce::File() || dst == src || dst.exists() || dst.isSymbolicLink())
        return false;
    if (!src.moveFileTo(dst))
        return false;
    rebuildPatchManagerBanksInternal(false);
    setStatusToast("Renamed user bank to: " + safe);
    return true;
}

bool OpenAMVirusClassicProcessor::duplicateUserPatchBank(const juce::String& bankId) {
    const auto userRoot = getUserBanksRoot();
    const auto src = resolveSafeUserBankDir(userRoot, bankId);
    if (src == juce::File() || !src.isDirectory() || src.isSymbolicLink())
        return false;
    const auto base = src.getFileName() + " Copy";
    juce::File dst;
    for (int n = 1; n < 1000; ++n) {
        const auto candidateName = (n == 1) ? base : (base + " " + juce::String(n));
        const auto candidate = resolveSafeUserBankDir(userRoot, "user_" + candidateName);
        if (candidate != juce::File() && !candidate.exists() && !candidate.isSymbolicLink()) {
            dst = candidate;
            break;
        }
    }
    if (dst == juce::File())
        return false;
    if (!src.copyDirectoryTo(dst))
        return false;
    rebuildPatchManagerBanksInternal(false);
    setStatusToast("Duplicated user bank: " + dst.getFileName());
    return true;
}

bool OpenAMVirusClassicProcessor::deleteUserPatchBank(const juce::String& bankId) {
    const auto userRoot = getUserBanksRoot();
    const auto src = resolveSafeUserBankDir(userRoot, bankId);
    if (src == juce::File() || !src.isDirectory() || src.isSymbolicLink())
        return false;
    if (!src.isAChildOf(userRoot) || src.getParentDirectory() != userRoot)
        return false;
    const auto removedName = src.getFileName();
    if (!src.deleteRecursively())
        return false;
    rebuildPatchManagerBanksInternal(false);
    setStatusToast("Deleted user bank: " + removedName);
    return true;
}

void OpenAMVirusClassicProcessor::setUserBanksRoot(const juce::File& dir) {
    juce::File oldTemp;
    {
        std::lock_guard<std::mutex> lk(settingsPublishMutex_);
        if (ownsTempUserBanksRoot_ && userBanksRoot_ != dir)
            oldTemp = userBanksRoot_;
        ownsTempUserBanksRoot_ = false;
        userBanksRoot_ = dir;
    }
    if (oldTemp != juce::File())
        removeOwnedTempDir(oldTemp);
    rebuildPatchManagerBanksInternal(false);
}

bool OpenAMVirusClassicProcessor::revertCurrentPatch() {
    selectBankAndProgram(currentBank_.load(std::memory_order_relaxed),
                         currentProgram_.load(std::memory_order_relaxed), true);
    setStatusToast("Reverted to stored patch");
    return true;
}

std::array<uint8_t, 256> OpenAMVirusClassicProcessor::captureEditBufferSnapshot(int bank) const {
    std::array<uint8_t, 256> editBuf{};
    if (bank < 8) {
        exportSingleDumpBytes(editBuf);
        return editBuf;
    }
    const juce::SpinLock::ScopedLockType eGuard(editBufLock_);
    return savedEditBuffer_;
}

void OpenAMVirusClassicProcessor::restoreEditBufferAndLabel(int bank, int prog, const juce::String& ebB64,
                                                            const juce::String& userName) {
    std::array<uint8_t, 256> editBuf{};
    bool hasEditBuf = false;
    if (ebB64.isNotEmpty()) {
        juce::MemoryBlock eb;
        if (eb.fromBase64Encoding(ebB64) && eb.getSize() == editBuf.size()) {
            std::memcpy(editBuf.data(), eb.getData(), editBuf.size());
            hasEditBuf = true;
        }
    }
    if (!hasEditBuf)
        readCachedPresetBytes(bank, prog, editBuf.data());
    maskBytes7Bit(editBuf.data(), editBuf.size());
    if (bank < 8) {
        if (editBuf[0] == 0u)
            editBuf[0] = 0x07u;
        overlayApvtsOntoEditBuffer(editBuf);
    }
    {
        const juce::SpinLock::ScopedLockType eGuard(editBufLock_);
        savedEditBuffer_ = editBuf;
    }
    if (userName.isNotEmpty()) {
        setUserPatchLabel(userName);
        return;
    }
    clearUserPatchLabel();
}

juce::MemoryBlock OpenAMVirusClassicProcessor::capturePatchOnlyState() {
    juce::MemoryBlock mb;
    auto state = apvts_.copyState();
    const int bank = currentBank_.load(std::memory_order_relaxed);
    state.setProperty("bank", bank, nullptr);
    state.setProperty("prog", currentProgram_.load(std::memory_order_relaxed), nullptr);
    const auto editBuf = captureEditBufferSnapshot(bank);
    juce::MemoryBlock eb(editBuf.data(), editBuf.size());
    state.setProperty("editBuf", eb.toBase64Encoding(), nullptr);
    if (usingUserPatchLabel_.load(std::memory_order_acquire)) {
        const juce::SpinLock::ScopedLockType tGuard(telLock_);
        if (activeUserPatchName_.isNotEmpty())
            state.setProperty("userPatchName", activeUserPatchName_, nullptr);
    }
    std::unique_ptr<juce::XmlElement> xml(state.createXml());
    if (xml != nullptr)
        copyXmlToBinary(*xml, mb);
    return mb;
}

void OpenAMVirusClassicProcessor::restorePatchOnlyState(const juce::MemoryBlock& data, bool preserveLocked) {
    if (data.getSize() == 0)
        return;
    std::unique_ptr<juce::XmlElement> xml(getXmlFromBinary(data.getData(), static_cast<int>(data.getSize())));
    if (xml == nullptr)
        return;
    const auto tree = juce::ValueTree::fromXml(*xml);
    if (!tree.isValid() || !tree.hasType(apvts_.state.getType()))
        return;

    std::map<juce::String, float> lockedVals;
    if (preserveLocked) {
        for (size_t i = 0; i < paramSpecList_.size(); ++i) {
            const auto* s = paramSpecList_[i];
            if (midiCc_.isLocked(paramCcEntryList_[i])) {
                if (auto* p = apvts_.getParameter(s->id))
                    lockedVals[s->id] = p->getValue();
            }
        }
        static constexpr const char* kUnisonIds[7] = {
            "openam_unison_on", "openam_unison_model", "openam_unison_voices",
            "openam_unison_detune", "openam_unison_spread", "openam_unison_body", "openam_unison_vintage"
        };
        for (const char* id : kUnisonIds) {
            if (midiCc_.isLocked(id)) {
                if (auto* p = apvts_.getParameter(id))
                    lockedVals[id] = p->getValue();
            }
        }
        if (getExtendedSettings().rt.lockMasterSection) {
            if (auto* mp = apvts_.getParameter("master_volume"))
                lockedVals["master_volume"] = mp->getValue();
        }
    }

    const int prevBank = currentBank_.load(std::memory_order_relaxed);
    const int prevProg = currentProgram_.load(std::memory_order_relaxed);
    const int b = std::clamp(static_cast<int>(tree.getProperty("bank", prevBank)), 0, 8);
    const int p = std::clamp(static_cast<int>(tree.getProperty("prog", prevProg)), 0, 127);

    {
        const ScopedParamSync sync(*this, kSyncModeFlush);
        const auto suppress = lastSession_.suppressMarkingDirty();
        apvts_.replaceState(tree);
        for (const auto& kv : lockedVals) {
            if (auto* param = apvts_.getParameter(kv.first))
                param->setValueNotifyingHost(kv.second);
        }

        restoreEditBufferAndLabel(b, p, tree.getProperty("editBuf").toString(),
                                  tree.getProperty("userPatchName").toString());

        pendingAudioHostProgram_.store(-1, std::memory_order_release);
        pendingUiHostProgram_.store(-1, std::memory_order_release);
        currentBank_.store(b, std::memory_order_relaxed);
        currentProgram_.store(p, std::memory_order_relaxed);

        if (b != prevBank || p != prevProg) {
            UiCmd c;
            c.type = UiCmd::Type::SelectBankProg;
            c.a = static_cast<uint8_t>(b);
            c.b = static_cast<uint8_t>(p);
            c.c = preserveLocked ? 1u : 0u;
            enqueueCmd(c);
        }
    }
    lastSession_.markDirty();
}

void OpenAMVirusClassicProcessor::pushUndoSnapshot(const juce::String& groupTag) {
    undo_.pushSnapshot(capturePatchOnlyState(), groupTag);
}

bool OpenAMVirusClassicProcessor::performUndo() {
    juce::MemoryBlock prev;
    if (!undo_.undo(prev))
        return false;
    restorePatchOnlyState(prev, false); // Undo/Redo bypasses parameter locks
    return true;
}

bool OpenAMVirusClassicProcessor::performRedo() {
    juce::MemoryBlock next;
    if (!undo_.redo(next))
        return false;
    restorePatchOnlyState(next, false);
    return true;
}

void OpenAMVirusClassicProcessor::selectAbSlot(int slot) {
    abSlots_.selectSlot(slot,
                        [this]() { return capturePatchOnlyState(); },
                        [this](const juce::MemoryBlock& mb) { restorePatchOnlyState(mb, false); });
}

void OpenAMVirusClassicProcessor::copyActiveAbSlot() {
    abSlots_.copyActiveToOther([this]() { return capturePatchOnlyState(); });
    setStatusToast(abSlots_.activeSlot() == 0 ? "Copied A -> B" : "Copied B -> A");
}

void OpenAMVirusClassicProcessor::setStatusToast(const juce::String& msg) {
    {
        const juce::SpinLock::ScopedLockType guard(telLock_);
        statusToast_ = msg;
    }
    statusToastSeq_.fetch_add(1u, std::memory_order_release);
}

juce::String OpenAMVirusClassicProcessor::getStatusToast() const {
    const juce::SpinLock::ScopedLockType guard(telLock_);
    return statusToast_;
}

void OpenAMVirusClassicProcessor::forceRenderBoardMs(int ms) {
    const juce::SpinLock::ScopedLockType guard(boardLock_);
    const auto rt = rtSettings_.copyLatest();
    if (rt.turboMidi != lastTurboMidi_) {
        lastTurboMidi_ = rt.turboMidi;
        board_->setTurboMidi(rt.turboMidi);
    }
    drainCmdRingOnAudioThread();
    applyPendingHostProgramLocked();
    syncChangedParamsToBoard();
    int remainingMs = std::max(0, ms);
    while (remainingMs > 0) {
        const int stepMs = (multiPcState_ != MultiPcState::Idle) ? std::min(10, remainingMs) : remainingMs;
        board_->runMs(stepMs);
        advanceMultiPcLocked(msToSamplesLocked(stepMs));
        remainingMs -= stepMs;
    }
    publishTelemetryLocked(0, 0, 0.0f, false);
}

void OpenAMVirusClassicProcessor::forceSyncTelemetryNow() {
    const juce::SpinLock::ScopedLockType guard(boardLock_);
    publishTelemetryLocked(0, 0, 0.0f, false);
}

bool OpenAMVirusClassicProcessor::hasPendingLockReassertForTest() const noexcept {
    const juce::SpinLock::ScopedLockType guard(boardLock_);
    return pendingReassertLocks_;
}

void OpenAMVirusClassicProcessor::captureCurrentEditBufferForTest(uint8_t out256[256]) const {
    captureCurrentEditBuffer(out256);
}

uint8_t OpenAMVirusClassicProcessor::readSysRamByteForTest(size_t offset) const noexcept {
    const juce::SpinLock::ScopedLockType guard(boardLock_);
    if (board_ == nullptr || offset >= board_->sysRam.size())
        return 0u;
    return board_->sysRam[offset];
}

void OpenAMVirusClassicProcessor::getStateInformation(juce::MemoryBlock& destData) {
    juce::ValueTree state = apvts_.copyState();
    midiCc_.writeState(state);

    const int bank = currentBank_.load(std::memory_order_relaxed);
    std::unique_ptr<juce::XmlElement> root(new juce::XmlElement("OpenAMVirusClassicPluginState"));
    root->setAttribute("version", 1);
    root->setAttribute("bank", bank);
    root->setAttribute("program", currentProgram_.load(std::memory_order_relaxed));
    root->setAttribute("editorW", savedEditorW_.load(std::memory_order_relaxed));
    root->setAttribute("editorH", savedEditorH_.load(std::memory_order_relaxed));
    {
        const juce::SpinLock::ScopedLockType tGuard(telLock_);
        if (customRomPath_.isNotEmpty())
            root->setAttribute("customRomPath", customRomPath_);
        if (usingUserPatchLabel_.load(std::memory_order_acquire) && activeUserPatchName_.isNotEmpty())
            root->setAttribute("userPatchName", activeUserPatchName_);
    }

    const auto editBuf = captureEditBufferSnapshot(bank);
    juce::MemoryBlock eb(editBuf.data(), editBuf.size());
    root->setAttribute("editBuf", eb.toBase64Encoding());

    if (auto apvtsXml = state.createXml())
        root->addChildElement(apvtsXml.release());
    const auto extCopy = getExtendedSettings();
    if (auto extXml = extCopy.toXml())
        root->addChildElement(extXml.release());
    if (auto abXml = abSlots_.toXml())
        root->addChildElement(abXml.release());

    // Persist 128 KB battery-backed SRAM (Multi + Bank A + Bank B)
    juce::MemoryBlock nvMb(virusclassic::VirusClassicBoard::kNvramSize);
    size_t nvCopied = 0;
    {
        const juce::SpinLock::ScopedLockType guard(boardLock_);
        nvCopied = std::min(nvMb.getSize(), board_->nvram.size());
        if (nvCopied > 0)
            std::memcpy(nvMb.getData(), board_->nvram.data(), nvCopied);
    }
    nvMb.setSize(nvCopied);
    root->setAttribute("nvram128k", nvMb.toBase64Encoding());
    copyXmlToBinary(*root, destData);
}

void OpenAMVirusClassicProcessor::setStateInformation(const void* data, int sizeInBytes) {
    if (lastSession_.shouldIgnoreIncomingState())
        return;
    std::unique_ptr<juce::XmlElement> root(getXmlFromBinary(data, sizeInBytes));
    if (root == nullptr || !root->hasTagName("OpenAMVirusClassicPluginState"))
        return;

    // Preserve currently locked parameters (prevLock == true) across recall per unified locking contract.
    std::vector<juce::String> prevLockedIds;
    std::map<juce::String, float> prevLockedVals;
    for (size_t i = 0; i < paramSpecList_.size(); ++i) {
        const auto* s = paramSpecList_[i];
        if (midiCc_.isLocked(paramCcEntryList_[i])) {
            prevLockedIds.emplace_back(s->id);
            if (auto* p = apvts_.getParameter(s->id))
                prevLockedVals[s->id] = p->getValue();
        }
    }
    static constexpr const char* kUnisonIds[7] = {
        "openam_unison_on", "openam_unison_model", "openam_unison_voices",
        "openam_unison_detune", "openam_unison_spread", "openam_unison_body", "openam_unison_vintage"
    };
    for (const char* id : kUnisonIds) {
        if (midiCc_.isLocked(id)) {
            prevLockedIds.emplace_back(id);
            if (auto* p = apvts_.getParameter(id))
                prevLockedVals[id] = p->getValue();
        }
    }

    const auto prevExt = getExtendedSettings();
    const bool prevLockMaster = prevExt.rt.lockMasterSection;
    const float prevMasterDb = prevExt.rt.masterVolumeDb;
    const int prevLimMode = prevExt.rt.limiterMode;
    const float prevLimCeil = prevExt.rt.limiterCeilingDb;
    float prevMasterNorm = 0.0f;
    bool hasPrevMasterNorm = false;
    if (prevLockMaster) {
        if (auto* mp = apvts_.getParameter("master_volume")) {
            prevMasterNorm = mp->getValue();
            hasPrevMasterNorm = true;
        }
    }

    {
        const ScopedParamSync sync(*this, kSyncModeFlush);
        const auto suppress = lastSession_.suppressMarkingDirty();
        bool needBankRebuild = false;

        const juce::String romPath = root->getStringAttribute("customRomPath");
        juce::String curRomPath;
        {
            const juce::SpinLock::ScopedLockType tGuard(telLock_);
            curRomPath = customRomPath_;
        }
        const bool shouldLoadRom = romPath.isNotEmpty() &&
                                   juce::File::isAbsolutePath(romPath) &&
                                   romPath != curRomPath &&
                                   juce::File(romPath).existsAsFile();
        if (shouldLoadRom && loadRomFromFileInternal(juce::File(romPath), nullptr, false, false))
            needBankRebuild = true;

        const juce::String nvB64 = root->getStringAttribute("nvram128k");
        if (nvB64.isNotEmpty()) {
            juce::MemoryBlock nvMb;
            if (nvMb.fromBase64Encoding(nvB64) && nvMb.getSize() == virusclassic::VirusClassicBoard::kNvramSize) {
                const auto* nvBytes = static_cast<const uint8_t*>(nvMb.getData());
                bool nvChanged = false;
                {
                    const juce::SpinLock::ScopedLockType guard(boardLock_);
                    const bool same = (board_->nvram.size() == nvMb.getSize() &&
                                       std::memcmp(board_->nvram.data(), nvBytes, nvMb.getSize()) == 0);
                    if (!same)
                        nvChanged = board_->restoreNvramState(nvBytes, nvMb.getSize());
                }
                if (nvChanged) {
                    storeRamBanksToCache(nvBytes + 0x08000u, nvBytes + 0x10000u, nvBytes + 0x18000u);
                    needBankRebuild = true;
                }
            }
        }

        if (auto* apvtsXml = root->getChildByName(apvts_.state.getType())) {
            const auto tree = juce::ValueTree::fromXml(*apvtsXml);
            if (tree.isValid() && tree.hasType(apvts_.state.getType())) {
                apvts_.replaceState(tree);
                // replaceState skips a bool whose snapped value did not change. Snap its raw value too.
                for (auto* p : getParameters())
                    if (auto* b = dynamic_cast<juce::AudioParameterBool*>(p))
                        p->setValue(b->get() ? 1.0f : 0.0f);
                midiCc_.restoreState(tree);
            }
        }
        for (const auto& id : prevLockedIds) {
            midiCc_.setLocked(id, true);
            const auto it = prevLockedVals.find(id);
            if (it != prevLockedVals.end()) {
                if (auto* p = apvts_.getParameter(id))
                    p->setValueNotifyingHost(it->second);
            }
        }

        if (auto* extXml = root->getChildByName("OpenAMExtendedSettings")) {
            suite::ExtendedSettings next = getExtendedSettings();
            next.fromXml(extXml);
            if (prevLockMaster) {
                next.rt.lockMasterSection = true;
                next.rt.masterVolumeDb = prevMasterDb;
                next.rt.limiterMode = prevLimMode;
                next.rt.limiterCeilingDb = prevLimCeil;
            }
            if (applyExtendedSettingsInternal(next))
                needBankRebuild = true;
        }
        if (prevLockMaster && hasPrevMasterNorm) {
            if (auto* mp = apvts_.getParameter("master_volume"))
                mp->setValueNotifyingHost(prevMasterNorm);
        }
        abSlots_.fromXml(root->getChildByName("OpenAMAbCompare"));

        const int bank = std::clamp(root->getIntAttribute("bank", 0), 0, 8);
        const int prog = std::clamp(root->getIntAttribute("program", 0), 0, 127);
        pendingAudioHostProgram_.store(-1, std::memory_order_release);
        pendingUiHostProgram_.store(-1, std::memory_order_release);
        currentBank_.store(bank, std::memory_order_relaxed);
        currentProgram_.store(prog, std::memory_order_relaxed);
        savedEditorW_.store(std::clamp(root->getIntAttribute("editorW", kDefaultEditorW), 640, 3840),
                            std::memory_order_relaxed);
        savedEditorH_.store(std::clamp(root->getIntAttribute("editorH", kDefaultEditorH), 260, 2160),
                            std::memory_order_relaxed);

        restoreEditBufferAndLabel(bank, prog, root->getStringAttribute("editBuf"),
                                  root->getStringAttribute("userPatchName"));

        UiCmd sel;
        sel.type = UiCmd::Type::SelectBankProg;
        sel.a = static_cast<uint8_t>(bank);
        sel.b = static_cast<uint8_t>(prog);
        sel.c = 0u; // ScopedParamSync(kSyncModeFlush) pushes all restored & locked params after exit.
        enqueueCmd(sel);

        if (needBankRebuild)
            rebuildPatchManagerBanksInternal(false);
    }

    // Call outside suppressMarkingDirty() so explicit external loads mark session dirty when UI is open.
    lastSession_.onExternalStateRestored();
}

juce::AudioProcessorEditor* OpenAMVirusClassicProcessor::createEditor() {
    return new OpenAMVirusClassicEditor(*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new OpenAMVirusClassicProcessor();
}
