/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-VirusClassic) */
#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace {

constexpr const char* kBankNames[9] = {
    "Bank A (RAM)", "Bank B (RAM)", "Bank C (ROM)", "Bank D (ROM)",
    "Bank E (ROM)", "Bank F (ROM)", "Bank G (ROM)", "Bank H (ROM)",
    "Multi (RAM)"
};

constexpr char kBankLetters[9] = { 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'M' };

juce::String formatRomSummary(const virusclassic::VirusClassicRomImage& rom) {
    if (!rom.valid)
        return "No valid ROM loaded";
    const juce::String crcHex = juce::String::toHexString(static_cast<int>(rom.crc32)).paddedLeft('0', 8);
    const juce::String origin = rom.bundled ? "Bundled " : "Custom ";
    const juce::String tag = rom.versionTag.empty() ? juce::String("Virus ROM") : juce::String(rom.versionTag);
    const juce::String sha = rom.sha1Hex.size() >= 12 ? juce::String(rom.sha1Hex.substr(0, 12)) : juce::String();
    return origin + tag + " | CRC32 " + crcHex + " | SHA1 " + sha + "...";
}

} // namespace

OpenAMVirusClassicProcessor::OpenAMVirusClassicProcessor()
    : AudioProcessor(BusesProperties()
                         .withOutput("OUT 1 (Main)", juce::AudioChannelSet::stereo(), true)
                         .withOutput("OUT 2", juce::AudioChannelSet::stereo(), false)
                         .withOutput("OUT 3", juce::AudioChannelSet::stereo(), false)
                         .withInput("EXT IN", juce::AudioChannelSet::stereo(), false)),
      apvts_(*this, nullptr, "OpenAMVirusClassicState", virusclassic::createParameterLayout()),
      midiCc_(apvts_),
      lastSession_(*this, "OpenAM-VirusClassic") {
    for (auto& sw : isPanelSwitchDown)
        sw.store(false, std::memory_order_relaxed);

    const auto& specs = virusclassic::paramSpecs();
    paramSpecList_.reserve(specs.size());
    paramRawList_.reserve(specs.size());
    lastSentParamVal_.assign(specs.size(), -9999);
    for (const auto& s : specs) {
        paramSpecList_.push_back(&s);
        paramRawList_.push_back(apvts_.getRawParameterValue(s.id));
    }

    extSettings_.loadDefaults("OpenAM-VirusClassic");
    applyExtendedSettings(extSettings_);

    // Instant-clone the lazily booted bundled Access Virus Classic OS 4.90 Build 061 template (~0.2 ms).
    {
        const juce::SpinLock::ScopedLockType guard(boardLock_);
        board_.copyStateFrom(virusclassic::VirusClassicBoard::bundledBootedTemplate());
        board_.setHostSampleRate(sampleRate_);
        board_.setTurboMidi(extSettings_.rt.turboMidi);
        prevDspInsns_ = board_.dsp.totalInsns;
        prevDspIdle_ = board_.dsp.idleInsns;
        romSummary_ = formatRomSummary(board_.rom);
        romSourceLabel_ = "Bundled OS 4.90 Build 061";
        usingBundledRom_.store(true, std::memory_order_relaxed);
    }

    savedEditBuffer_.fill(0);
    captureCurrentEditBuffer(savedEditBuffer_.data());
    applyEditBufferToApvts(savedEditBuffer_.data(), false);
    for (size_t i = 0; i < paramRawList_.size(); ++i) {
        if (paramRawList_[i] != nullptr)
            lastSentParamVal_[i] = juce::roundToInt(paramRawList_[i]->load(std::memory_order_relaxed));
    }
    paramsInitialized_ = true;

    patchManager_.setDatabaseFile(
        suite::LastSessionState::isPluginHelperProcess()
            ? juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("openam_vc_helper_db.json")
            : juce::File());
    rebuildPatchManagerBanks();
    forceSyncTelemetryNow();

    const juce::MemoryBlock initSnap = capturePatchOnlyState();
    abSlots_.captureCurrentIntoActive(initSnap);
    undo_.reset(initSnap);

    lastSession_.initialize();
}

OpenAMVirusClassicProcessor::~OpenAMVirusClassicProcessor() {
    lastSession_.shutdown();
}

void OpenAMVirusClassicProcessor::prepareToPlay(double sampleRate, int /*samplesPerBlock*/) {
    sampleRate_ = (sampleRate > 8000.0 && std::isfinite(sampleRate)) ? sampleRate : 48000.0;
    dcR_ = static_cast<float>(std::exp(-6.28318530717958647692 * 5.0 / sampleRate_));
    std::memset(dcX_, 0, sizeof(dcX_));
    std::memset(dcY_, 0, sizeof(dcY_));
    limiter_.prepare(sampleRate_);
    const auto mode = suite::SafetyLimiter::effectiveMode(extSettings_.rt.limiterMode, extSettings_.rt.zeroLatencyMode);
    limiter_.setMode(mode);
    setLatencySamples(suite::SafetyLimiter::latencyForMode(mode));
    const juce::SpinLock::ScopedLockType guard(boardLock_);
    board_.setHostSampleRate(sampleRate_);
}

void OpenAMVirusClassicProcessor::reset() {
    limiter_.reset();
    keyboardState.reset();
    const juce::SpinLock::ScopedLockType guard(boardLock_);
    std::memset(dcX_, 0, sizeof(dcX_));
    std::memset(dcY_, 0, sizeof(dcY_));
    releaseTrackedNotesLocked(-1);
    for (uint8_t ch = 0; ch < 16; ++ch) {
        const uint8_t msg[6] = {
            static_cast<uint8_t>(0xB0u | ch), 64u, 0u,
            static_cast<uint8_t>(0xB0u | ch), 123u, 0u
        };
        board_.pushMidiMessage(msg, sizeof(msg));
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
        if (!ch.isDisabled() && ch != juce::AudioChannelSet::stereo())
            return false;
    }
    return true;
}

bool OpenAMVirusClassicProcessor::enqueueCmd(const UiCmd& cmd) noexcept {
    const auto scope = cmdFifo_.write(1);
    if (scope.blockSize1 < 1)
        return false;
    cmdRing_[static_cast<size_t>(scope.startIndex1)] = cmd;
    return true;
}

void OpenAMVirusClassicProcessor::trackHeldNote(int channel, int note, bool isOn) noexcept {
    if (note < 0 || note > 127)
        return;
    const size_t ch = static_cast<size_t>(channel & 0x0F);
    if (note < 64) {
        const uint64_t mask = 1ULL << static_cast<uint64_t>(note);
        if (isOn) activeNotesChLo_[ch] |= mask;
        else      activeNotesChLo_[ch] &= ~mask;
        uint64_t any = 0;
        for (uint64_t m : activeNotesChLo_) any |= m;
        heldNotesLo.store(any, std::memory_order_relaxed);
        return;
    }
    const uint64_t mask = 1ULL << static_cast<uint64_t>(note - 64);
    if (isOn) activeNotesChHi_[ch] |= mask;
    else      activeNotesChHi_[ch] &= ~mask;
    uint64_t any = 0;
    for (uint64_t m : activeNotesChHi_) any |= m;
    heldNotesHi.store(any, std::memory_order_relaxed);
}

void OpenAMVirusClassicProcessor::releaseTrackedNotesLocked(int channelOrNeg1) noexcept {
    const int chStart = (channelOrNeg1 >= 0) ? (channelOrNeg1 & 0x0F) : 0;
    const int chEnd   = (channelOrNeg1 >= 0) ? chStart : 15;
    for (int ch = chStart; ch <= chEnd; ++ch) {
        uint64_t lo = activeNotesChLo_[static_cast<size_t>(ch)];
        uint64_t hi = activeNotesChHi_[static_cast<size_t>(ch)];
        for (int n = 0; lo != 0 && n < 64; ++n, lo >>= 1) {
            if (lo & 1ULL) {
                const uint8_t off[3] = { static_cast<uint8_t>(0x80u | ch), static_cast<uint8_t>(n), 0u };
                board_.pushMidiMessage(off, 3);
            }
        }
        for (int n = 0; hi != 0 && n < 64; ++n, hi >>= 1) {
            if (hi & 1ULL) {
                const uint8_t off[3] = { static_cast<uint8_t>(0x80u | ch), static_cast<uint8_t>(64 + n), 0u };
                board_.pushMidiMessage(off, 3);
            }
        }
        activeNotesChLo_[static_cast<size_t>(ch)] = 0;
        activeNotesChHi_[static_cast<size_t>(ch)] = 0;
    }
    uint64_t anyLo = 0, anyHi = 0;
    for (int ch = 0; ch < 16; ++ch) {
        anyLo |= activeNotesChLo_[static_cast<size_t>(ch)];
        anyHi |= activeNotesChHi_[static_cast<size_t>(ch)];
    }
    heldNotesLo.store(anyLo, std::memory_order_relaxed);
    heldNotesHi.store(anyHi, std::memory_order_relaxed);
}

void OpenAMVirusClassicProcessor::sendParamToBoard(const virusclassic::ParamSpec& spec, int value, uint8_t activePart) noexcept {
    const int clamped = std::clamp(value, spec.minVal, spec.maxVal);
    if (spec.page == virusclassic::ParamPage::PanelPot) {
        if (spec.hwPot >= 0 && spec.hwPot < 32) {
            const uint8_t raw = static_cast<uint8_t>(std::clamp(clamped * 2 + (clamped >= 127 ? 1 : 0), 0, 255));
            board_.setPotRaw(spec.hwPot, raw);
        }
        return;
    }
    if (spec.page == virusclassic::ParamPage::MultiPartVol) {
        const uint8_t cc[3] = { static_cast<uint8_t>(0xB0u | (spec.index & 0x0Fu)), 7u, static_cast<uint8_t>(clamped & 0x7Fu) };
        board_.pushMidiMessage(cc, 3);
        return;
    }
    if (spec.page == virusclassic::ParamPage::MultiPartPan) {
        const uint8_t cc[3] = { static_cast<uint8_t>(0xB0u | (spec.index & 0x0Fu)), 10u, static_cast<uint8_t>(clamped & 0x7Fu) };
        board_.pushMidiMessage(cc, 3);
        return;
    }
    uint8_t syx[11]{};
    const int n = virusclassic::buildParamChangeSysex(spec.page, activePart, spec.index,
                                                      static_cast<uint8_t>(clamped), syx);
    if (n > 0)
        board_.pushMidiMessage(syx, static_cast<size_t>(n));
    if (spec.page == virusclassic::ParamPage::PageA) {
        const uint8_t cc[3] = { 0xB0u, static_cast<uint8_t>(spec.index & 0x7Fu), static_cast<uint8_t>(clamped & 0x7Fu) };
        board_.pushMidiMessage(cc, 3);
    }
}

void OpenAMVirusClassicProcessor::drainCmdRingOnAudioThread() noexcept {
    const int ready = cmdFifo_.getNumReady();
    if (ready <= 0)
        return;
    const auto scope = cmdFifo_.read(ready);
    auto processOne = [&](const UiCmd& c) {
        switch (c.type) {
            case UiCmd::Type::NoteOn: {
                const uint8_t msg[3] = { static_cast<uint8_t>(0x90u | (c.c & 0x0Fu)),
                                         static_cast<uint8_t>(c.a & 0x7Fu),
                                         static_cast<uint8_t>(std::clamp<int>(c.b, 1, 127)) };
                board_.pushMidiMessage(msg, 3);
                trackHeldNote(c.c, c.a, true);
                return;
            }
            case UiCmd::Type::NoteOff: {
                const uint8_t msg[3] = { static_cast<uint8_t>(0x80u | (c.c & 0x0Fu)),
                                         static_cast<uint8_t>(c.a & 0x7Fu), 0u };
                board_.pushMidiMessage(msg, 3);
                trackHeldNote(c.c, c.a, false);
                return;
            }
            case UiCmd::Type::PitchWheel: {
                const int v14 = std::clamp<int>(c.i16, 0, 16383);
                const uint8_t msg[3] = { static_cast<uint8_t>(0xE0u | (c.c & 0x0Fu)),
                                         static_cast<uint8_t>(v14 & 0x7Fu),
                                         static_cast<uint8_t>((v14 >> 7) & 0x7Fu) };
                board_.pushMidiMessage(msg, 3);
                pitchBendNow.store(static_cast<float>(v14 - 8192) / 8192.0f, std::memory_order_relaxed);
                return;
            }
            case UiCmd::Type::ModWheel: {
                const uint8_t v = static_cast<uint8_t>(c.a & 0x7Fu);
                const uint8_t msg[3] = { static_cast<uint8_t>(0xB0u | (c.c & 0x0Fu)), 1u, v };
                board_.pushMidiMessage(msg, 3);
                modWheelNow.store(static_cast<float>(v) / 127.0f, std::memory_order_relaxed);
                return;
            }
            case UiCmd::Type::Aftertouch: {
                const uint8_t msg[2] = { static_cast<uint8_t>(0xD0u | (c.c & 0x0Fu)),
                                         static_cast<uint8_t>(c.a & 0x7Fu) };
                board_.pushMidiMessage(msg, 2);
                return;
            }
            case UiCmd::Type::PotDirect:
                board_.setPotRaw(c.a, c.b);
                return;
            case UiCmd::Type::SwitchSet:
                board_.setSwitch(c.a, c.b != 0);
                if (c.a < 32)
                    isPanelSwitchDown[c.a].store(c.b != 0, std::memory_order_relaxed);
                return;
            case UiCmd::Type::SelectBankProg: {
                const uint8_t bank = c.a;
                const uint8_t prog = static_cast<uint8_t>(c.b & 0x7Fu);
                if (bank < 8) {
                    const uint8_t msg[5] = { 0xB0u, 0x20u, bank, 0xC0u, prog };
                    board_.pushMidiMessage(msg, 5);
                }
                if (bank == 8) {
                    uint8_t syx[11]{};
                    const int n = virusclassic::buildParamChangeSysex(virusclassic::ParamPage::PageC, 0x40u, 100u, 1u, syx);
                    if (n > 0) board_.pushMidiMessage(syx, static_cast<size_t>(n));
                    const uint8_t pc[2] = { 0xC0u, prog };
                    board_.pushMidiMessage(pc, 2);
                }
                if (c.c != 0)
                    pendingReassertLocks_ = true;
                return;
            }
            case UiCmd::Type::ParamChange: {
                const uint8_t part = (currentBank_.load(std::memory_order_relaxed) == 8) ? 0x00u : 0x40u;
                uint8_t syx[11]{};
                const auto page = static_cast<virusclassic::ParamPage>(c.a);
                const int n = virusclassic::buildParamChangeSysex(page, part, c.b, c.c, syx);
                if (n > 0)
                    board_.pushMidiMessage(syx, static_cast<size_t>(n));
                return;
            }
            case UiCmd::Type::ResetControllers: {
                pitchBendNow.store(0.0f, std::memory_order_relaxed);
                modWheelNow.store(0.0f, std::memory_order_relaxed);
                midiCc_.clearPerformance();
                const uint8_t rst[9] = { 0xB0u, 121u, 0u, 0xB0u, 1u, 0u, 0xE0u, 0x00u, 0x40u };
                board_.pushMidiMessage(rst, sizeof(rst));
                return;
            }
            case UiCmd::Type::Panic: {
                releaseTrackedNotesLocked(-1);
                pitchBendNow.store(0.0f, std::memory_order_relaxed);
                for (uint8_t ch = 0; ch < 16; ++ch) {
                    const uint8_t msg[12] = {
                        static_cast<uint8_t>(0xE0u | ch), 0x00u, 0x40u,
                        static_cast<uint8_t>(0xB0u | ch), 64u, 0u,
                        static_cast<uint8_t>(0xB0u | ch), 120u, 0u,
                        static_cast<uint8_t>(0xB0u | ch), 123u, 0u
                    };
                    board_.pushMidiMessage(msg, sizeof(msg));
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

void OpenAMVirusClassicProcessor::syncChangedParamsToBoard() noexcept {
    if (!paramsInitialized_ || inProgramSync_.load(std::memory_order_acquire))
        return;
    const uint8_t part = (currentBank_.load(std::memory_order_relaxed) == 8) ? 0x00u : 0x40u;
    int budget = 24; // Avoid overflowing 31,250-baud MIDI FIFO on sudden automation spikes
    for (size_t i = 0; i < paramSpecList_.size(); ++i) {
        const auto* raw = paramRawList_[i];
        if (raw == nullptr)
            continue;
        const int cur = juce::roundToInt(midiCc_.valueFor(raw));
        if (cur == lastSentParamVal_[i] && !(pendingReassertLocks_ && midiCc_.isLocked(paramSpecList_[i]->id)))
            continue;
        lastSentParamVal_[i] = cur;
        sendParamToBoard(*paramSpecList_[i], cur, part);
        if (--budget <= 0)
            return;
    }
    pendingReassertLocks_ = false;
}

void OpenAMVirusClassicProcessor::handleIncomingMidiOnAudioThread(const juce::MidiBuffer& midi) noexcept {
    for (const auto meta : midi) {
        const auto msg = meta.getMessage();
        const uint8_t* raw = msg.getRawData();
        const int sz = msg.getRawDataSize();
        if (raw == nullptr || sz <= 0)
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
            const int val = msg.getControllerValue();
            midiCc_.applyCc(cc, val);
            if (cc == 1)
                modWheelNow.store(static_cast<float>(val) / 127.0f, std::memory_order_relaxed);
            if (cc == 121) {
                pitchBendNow.store(0.0f, std::memory_order_relaxed);
                modWheelNow.store(0.0f, std::memory_order_relaxed);
                midiCc_.clearPerformance();
                const uint8_t pb[3] = { static_cast<uint8_t>(0xE0u | ((msg.getChannel() - 1) & 0x0Fu)), 0x00u, 0x40u };
                board_.pushMidiMessage(pb, 3);
            }
            if (cc == 120 || cc == 123) {
                releaseTrackedNotesLocked(midiCh);
                const uint8_t cc64[3] = { static_cast<uint8_t>(0xB0u | midiCh), 64u, 0u };
                board_.pushMidiMessage(cc64, 3);
            }
            if (cc == 32 && val >= 0 && val < 8)
                currentBank_.store(val, std::memory_order_relaxed);
        }
        if (msg.isProgramChange())
            currentProgram_.store(msg.getProgramChangeNumber() & 127, std::memory_order_relaxed);

        board_.pushMidiMessage(raw, static_cast<size_t>(sz));
    }
}

void OpenAMVirusClassicProcessor::publishTelemetryOnAudioThread(uint64_t dAct, uint64_t dIdl,
                                                                float hostCpuPct, int numSamples) noexcept {
    telemetryDecim_ += numSamples;
    if (telemetryDecim_ < 1024)
        return;
    telemetryDecim_ = 0;

    const juce::SpinLock::ScopedTryLockType tGuard(telLock_);
    if (!tGuard.isLocked())
        return;
    const auto hw = board_.captureTelemetry();
    std::memcpy(publishedSnap_.lcdLine0, hw.lcdLine0, 17);
    std::memcpy(publishedSnap_.lcdLine1, hw.lcdLine1, 17);
    std::memcpy(publishedSnap_.lcdRaw0, hw.lcdRaw0, 16);
    std::memcpy(publishedSnap_.lcdRaw1, hw.lcdRaw1, 16);
    std::memcpy(publishedSnap_.lcdCgram, hw.lcdCgram, 64);
    publishedSnap_.hasLcdRaw = hw.hasLcdRaw;
    publishedSnap_.ledBits = hw.ledBits;
    publishedSnap_.lfo1LedPwm = hw.lfo1LedPwm;
    publishedSnap_.lfo2LedPwm = hw.lfo2LedPwm;
    publishedSnap_.dspPc = hw.dspPc;
    publishedSnap_.mcuPc = hw.mcuPc;
    publishedSnap_.unknownOps = hw.unknownOps;
    publishedSnap_.dspInsns = hw.dspInsns;
    publishedSnap_.activeVoices = hw.activeVoices;
    publishedSnap_.numBanks = hw.numBanks;
    publishedSnap_.romValid = hw.romValid;
    publishedSnap_.booted = hw.booted;
    const double tot = static_cast<double>(dAct + dIdl);
    const float load = (tot > 0.0) ? static_cast<float>(100.0 * static_cast<double>(dAct) / tot) : 0.0f;
    publishedSnap_.dspLoadPct = publishedSnap_.dspLoadPct * 0.7f + load * 0.3f;
    publishedSnap_.hostCpuPct = publishedSnap_.hostCpuPct * 0.7f + hostCpuPct * 0.3f;
    publishedSnap_.limiterGrDb = limiter_.gainReductionDb();
    publishedSnap_.clipped = limiter_.clipped();
    for (int i = 0; i < kScopeSize; ++i)
        publishedSnap_.scope[static_cast<size_t>(i)] = scopeRing_[static_cast<size_t>((scopeWritePos_ + i) & (kScopeSize - 1))];
}

void OpenAMVirusClassicProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) {
    juce::ScopedNoDenormals noDenormals;
    const int numSamples = buffer.getNumSamples();
    const int totalCh = buffer.getNumChannels();

    const juce::SpinLock::ScopedTryLockType guard(boardLock_);
    if (!guard.isLocked()) {
        buffer.clear();
        midiMessages.clear();
        return;
    }

    const auto tStart = std::chrono::steady_clock::now();
    drainCmdRingOnAudioThread();
    handleIncomingMidiOnAudioThread(midiMessages);
    syncChangedParamsToBoard();
    midiMessages.clear();

    if (numSamples <= 0 || totalCh <= 0)
        return;

    auto mainBus = getBusBuffer(buffer, false, 0);
    if (mainBus.getNumChannels() <= 0) {
        buffer.clear();
        return;
    }
    const bool hasMainR = mainBus.getNumChannels() >= 2 && totalCh >= 2;
    const bool hasOut2 = getBusCount(false) > 1 && getBus(false, 1)->isEnabled() &&
                         getBusBuffer(buffer, false, 1).getNumChannels() >= 2;
    const bool hasOut3 = getBusCount(false) > 2 && getBus(false, 2)->isEnabled() &&
                         getBusBuffer(buffer, false, 2).getNumChannels() >= 2;
    const bool hasExtIn = getBusCount(true) > 0 && getBus(true, 0)->isEnabled() &&
                          getBusBuffer(buffer, true, 0).getNumChannels() >= 2;

    const uint64_t act0 = board_.dsp.totalInsns;
    const uint64_t idl0 = board_.dsp.idleInsns;
    float peaks[6]{};

    int offset = 0;
    while (offset < numSamples) {
        const int chunk = std::min(kChunkSize, numSamples - offset);
        float* mL = mainBus.getWritePointer(0) + offset;
        float* mR = hasMainR ? (mainBus.getWritePointer(1) + offset) : monoScratchR_.data();
        float* o2L = hasOut2 ? (getBusBuffer(buffer, false, 1).getWritePointer(0) + offset) : out2ScratchL_.data();
        float* o2R = hasOut2 ? (getBusBuffer(buffer, false, 1).getWritePointer(1) + offset) : out2ScratchR_.data();
        float* o3L = hasOut3 ? (getBusBuffer(buffer, false, 2).getWritePointer(0) + offset) : out3ScratchL_.data();
        float* o3R = hasOut3 ? (getBusBuffer(buffer, false, 2).getWritePointer(1) + offset) : out3ScratchR_.data();
        const float* eL = nullptr;
        const float* eR = nullptr;
        if (hasExtIn) {
            auto inBus = getBusBuffer(buffer, true, 0);
            std::memcpy(extScratchL_.data(), inBus.getReadPointer(0) + offset, sizeof(float) * static_cast<size_t>(chunk));
            std::memcpy(extScratchR_.data(), inBus.getReadPointer(1) + offset, sizeof(float) * static_cast<size_t>(chunk));
            eL = extScratchL_.data();
            eR = extScratchR_.data();
        }

        board_.renderHostBlock(mL, mR, o2L, o2R, o3L, o3R, eL, eR, chunk);
        const float rDc = dcR_;
        auto applyDc = [&](float* ptr, int ch) {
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
        if (hasOut2) { applyDc(o2L, 2); applyDc(o2R, 3); }
        if (hasOut3) { applyDc(o3L, 4); applyDc(o3R, 5); }
        limiter_.process(mL, mR, chunk);
        if (!hasMainR) {
            for (int i = 0; i < chunk; ++i)
                mL[i] = 0.5f * (mL[i] + mR[i]);
        }

        for (int i = 0; i < chunk; ++i) {
            peaks[0] = std::max(peaks[0], std::abs(mL[i]));
            peaks[1] = std::max(peaks[1], std::abs(mR[i]));
            peaks[2] = std::max(peaks[2], std::abs(o2L[i]));
            peaks[3] = std::max(peaks[3], std::abs(o2R[i]));
            peaks[4] = std::max(peaks[4], std::abs(o3L[i]));
            peaks[5] = std::max(peaks[5], std::abs(o3R[i]));
            if ((i & 1) == 0) {
                scopeRing_[static_cast<size_t>(scopeWritePos_)] = 0.5f * (mL[i] + mR[i]);
                scopeWritePos_ = (scopeWritePos_ + 1) & (kScopeSize - 1);
            }
        }
        offset += chunk;
    }

    // Clear any host buffer channels not driven by active output buses (after reading EXT IN).
    for (int ch = 0; ch < totalCh; ++ch) {
        const float* pCh = buffer.getReadPointer(ch);
        bool isOut = (pCh == mainBus.getReadPointer(0)) || (hasMainR && pCh == mainBus.getReadPointer(1));
        if (!isOut && hasOut2) {
            const auto b2 = getBusBuffer(buffer, false, 1);
            isOut = (pCh == b2.getReadPointer(0) || pCh == b2.getReadPointer(1));
        }
        if (!isOut && hasOut3) {
            const auto b3 = getBusBuffer(buffer, false, 2);
            isOut = (pCh == b3.getReadPointer(0) || pCh == b3.getReadPointer(1));
        }
        if (!isOut)
            buffer.clear(ch, 0, numSamples);
    }

    const float* tapPtrs[2] = {
        mainBus.getReadPointer(0),
        hasMainR ? mainBus.getReadPointer(1) : mainBus.getReadPointer(0)
    };
    suite::StandaloneAudioBridge::instance().tapAudioBlock(tapPtrs, 2, numSamples);

    const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - tStart).count();
    const float hostCpu = static_cast<float>((elapsed * sampleRate_ / static_cast<double>(numSamples)) * 100.0);
    {
        const juce::SpinLock::ScopedTryLockType tGuard(telLock_);
        if (tGuard.isLocked()) {
            for (int c = 0; c < 6; ++c)
                publishedSnap_.outPeak[c] = std::max(peaks[c], publishedSnap_.outPeak[c] * 0.82f);
        }
    }
    publishTelemetryOnAudioThread(board_.dsp.totalInsns - act0, board_.dsp.idleInsns - idl0, hostCpu, numSamples);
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
    inProgramSync_.store(true, std::memory_order_release);
    const auto suppress = lastSession_.suppressMarkingDirty();
    for (size_t i = 0; i < paramSpecList_.size(); ++i) {
        const auto* s = paramSpecList_[i];
        if (preserveLocked && midiCc_.isLocked(s->id))
            continue;
        int val = -1;
        if (s->page == virusclassic::ParamPage::PageA)
            val = static_cast<int>(data256[s->index]);
        if (s->page == virusclassic::ParamPage::PageB)
            val = static_cast<int>(data256[128u + s->index]);
        if (val < 0)
            continue;
        val = std::clamp(val, s->minVal, s->maxVal);
        if (auto* p = apvts_.getParameter(s->id)) {
            const float norm = std::clamp(p->convertTo0to1(static_cast<float>(val)), 0.0f, 1.0f);
            p->setValueNotifyingHost(norm);
            lastSentParamVal_[i] = juce::roundToInt(p->convertFrom0to1(norm));
        }
    }
    inProgramSync_.store(false, std::memory_order_release);
}

void OpenAMVirusClassicProcessor::captureCurrentEditBuffer(uint8_t out256[256]) const {
    std::memset(out256, 0, 256);
    {
        const juce::SpinLock::ScopedLockType guard(boardLock_);
        if (!board_.readPresetBytes(currentBank_.load(std::memory_order_relaxed),
                                    currentProgram_.load(std::memory_order_relaxed), out256)) {
            board_.readEditBuffer(out256);
        }
    }
    if (out256[0] == 0)
        out256[0] = 0x07u;
}

void OpenAMVirusClassicProcessor::reassertLockedParams() {
    const uint8_t part = (currentBank_.load(std::memory_order_relaxed) == 8) ? 0x00u : 0x40u;
    for (size_t i = 0; i < paramSpecList_.size(); ++i) {
        const auto* s = paramSpecList_[i];
        if (!midiCc_.isLocked(s->id) || paramRawList_[i] == nullptr)
            continue;
        const int cur = juce::roundToInt(midiCc_.valueFor(paramRawList_[i]));
        if (s->page == virusclassic::ParamPage::PageA || s->page == virusclassic::ParamPage::PageB) {
            UiCmd c;
            c.type = UiCmd::Type::ParamChange;
            c.a = static_cast<uint8_t>(s->page);
            c.b = s->index;
            c.c = static_cast<uint8_t>(cur & 0x7Fu);
            enqueueCmd(c);
        }
        if (s->page == virusclassic::ParamPage::PanelPot && s->hwPot >= 0)
            setPanelPotDirect(s->hwPot, static_cast<uint8_t>(std::clamp(cur * 2, 0, 255)));
        (void)part;
    }
}

void OpenAMVirusClassicProcessor::selectBankAndProgram(int bank0to8, int prog0to127, bool preserveLocked) {
    const int bank = std::clamp(bank0to8, 0, 8);
    const int prog = std::clamp(prog0to127, 0, 127);
    currentBank_.store(bank, std::memory_order_relaxed);
    currentProgram_.store(prog, std::memory_order_relaxed);

    uint8_t data256[256]{};
    {
        const juce::SpinLock::ScopedLockType guard(boardLock_);
        board_.readPresetBytes(bank, prog, data256);
    }
    savedEditBuffer_.fill(0);
    std::memcpy(savedEditBuffer_.data(), data256, 256);
    if (bank < 8)
        applyEditBufferToApvts(data256, preserveLocked);

    UiCmd c;
    c.type = UiCmd::Type::SelectBankProg;
    c.a = static_cast<uint8_t>(bank);
    c.b = static_cast<uint8_t>(prog);
    c.c = preserveLocked ? 1u : 0u;
    enqueueCmd(c);
    if (preserveLocked)
        reassertLockedParams();

    const juce::String uri = juce::String(kBankNames[bank]) + "::" + juce::String(prog);
    patchManager_.recordRecent(uri);
    updateHostDisplay(ChangeDetails{}.withProgramChanged(true));
    pushUndoSnapshot("prog");
}

void OpenAMVirusClassicProcessor::stepProgram(int delta) {
    int bank = currentBank_.load(std::memory_order_relaxed);
    int prog = currentProgram_.load(std::memory_order_relaxed) + delta;
    if (prog < 0) {
        prog = 127;
        bank = (bank + 8) % 9;
    }
    if (prog > 127) {
        prog = 0;
        bank = (bank + 1) % 9;
    }
    selectBankAndProgram(bank, prog, true);
}

void OpenAMVirusClassicProcessor::setCurrentProgram(int index) {
    selectBankAndProgram(currentBank_.load(std::memory_order_relaxed), std::clamp(index, 0, 127), true);
}

const juce::String OpenAMVirusClassicProcessor::getProgramName(int index) {
    const int bank = currentBank_.load(std::memory_order_relaxed);
    uint8_t data256[256]{};
    {
        const juce::SpinLock::ScopedLockType guard(boardLock_);
        if (!board_.readPresetBytes(bank, std::clamp(index, 0, 127), data256))
            return "Init";
    }
    const juce::String nm = (bank == 8) ? virusclassic::extractMultiName(data256)
                                        : virusclassic::extractSingleName(data256);
    return nm.isEmpty() ? ("Patch " + juce::String(index)) : nm;
}

void OpenAMVirusClassicProcessor::changeProgramName(int /*index*/, const juce::String& /*newName*/) {}

void OpenAMVirusClassicProcessor::triggerRandomSound() {
    juce::Random rng;
    const auto suppress = lastSession_.suppressMarkingDirty();
    for (const auto* s : paramSpecList_) {
        if (midiCc_.isLocked(s->id))
            continue;
        if (s->page == virusclassic::ParamPage::PanelPot ||
            s->page == virusclassic::ParamPage::MultiPartVol ||
            s->page == virusclassic::ParamPage::MultiPartPan)
            continue;
        if (juce::String(s->id) == "output_select" || juce::String(s->id) == "patch_volume" ||
            juce::String(s->id) == "transpose" || juce::String(s->id) == "pure_tuning")
            continue;
        if (auto* p = apvts_.getParameter(s->id)) {
            const int v = rng.nextInt(juce::Range<int>(s->minVal, s->maxVal + 1));
            p->beginChangeGesture();
            p->setValueNotifyingHost(p->convertTo0to1(static_cast<float>(v)));
            p->endChangeGesture();
        }
    }
    // Keep patch audible after randomization unless locked
    if (!midiCc_.isLocked("amp_sustain")) {
        if (auto* p = apvts_.getParameter("amp_sustain"))
            p->setValueNotifyingHost(p->convertTo0to1(110.0f));
    }
    if (!midiCc_.isLocked("cutoff1")) {
        if (auto* p = apvts_.getParameter("cutoff1"))
            p->setValueNotifyingHost(p->convertTo0to1(static_cast<float>(rng.nextInt({ 48, 125 }))));
    }
    setStatusToast("Randomized sound (locked params preserved)");
    lastSession_.markDirty();
    pushUndoSnapshot("random");
}

void OpenAMVirusClassicProcessor::triggerInitSound() {
    selectBankAndProgram(0, 127, true); // A127 = ' - START -'
    setStatusToast("Loaded A127 - START -");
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

bool OpenAMVirusClassicProcessor::installBootedBoard(virusclassic::VirusClassicBoard&& fresh,
                                                     const juce::String& label, bool bundled) {
    if (!fresh.rom.valid || !fresh.isBooted())
        return false;
    {
        const juce::SpinLock::ScopedLockType guard(boardLock_);
        board_.copyStateFrom(fresh);
        board_.setHostSampleRate(sampleRate_);
        board_.setTurboMidi(extSettings_.rt.turboMidi);
        prevDspInsns_ = board_.dsp.totalInsns;
        prevDspIdle_ = board_.dsp.idleInsns;
    }
    {
        const juce::SpinLock::ScopedLockType tGuard(telLock_);
        romSourceLabel_ = label;
        romSummary_ = formatRomSummary(fresh.rom);
    }
    usingBundledRom_.store(bundled, std::memory_order_relaxed);
    currentBank_.store(0, std::memory_order_relaxed);
    currentProgram_.store(0, std::memory_order_relaxed);
    captureCurrentEditBuffer(savedEditBuffer_.data());
    applyEditBufferToApvts(savedEditBuffer_.data(), false);
    rebuildPatchManagerBanks();
    forceSyncTelemetryNow();
    setStatusToast(bundled ? "Restored bundled OS 4.90 Build 061 ROM" : ("Loaded ROM: " + label));
    lastSession_.markDirty();
    return true;
}

bool OpenAMVirusClassicProcessor::loadRomFromFile(const juce::File& file, juce::String* statusOut) {
    virusclassic::VirusClassicRomImage img;
    if (!virusclassic::VirusClassicRomLoader::loadFromFile(file.getFullPathName().toStdString(), img)) {
        if (statusOut) *statusOut = img.statusMessage;
        setStatusToast("ROM load failed: " + juce::String(img.statusMessage));
        return false;
    }
    virusclassic::VirusClassicBoard fresh;
    fresh.loadRom(img);
    if (!fresh.boot(12000)) {
        if (statusOut) *statusOut = "ROM failed to boot";
        setStatusToast("ROM failed to boot");
        return false;
    }
    customRomPath_ = file.getFullPathName();
    if (statusOut) *statusOut = img.statusMessage;
    return installBootedBoard(std::move(fresh), file.getFileName(), false);
}

bool OpenAMVirusClassicProcessor::loadRomFromMidPair(const juce::File& firstMid, const juce::File& secondMid,
                                                     juce::String* statusOut) {
    virusclassic::VirusClassicRomImage img;
    if (!virusclassic::VirusClassicRomLoader::loadFromMidPair(firstMid.getFullPathName().toStdString(),
                                                              secondMid.getFullPathName().toStdString(), img)) {
        if (statusOut) *statusOut = img.statusMessage;
        setStatusToast("ROM load failed: " + juce::String(img.statusMessage));
        return false;
    }
    virusclassic::VirusClassicBoard fresh;
    fresh.loadRom(img);
    if (!fresh.boot(12000)) {
        if (statusOut) *statusOut = "ROM pair failed to boot";
        return false;
    }
    customRomPath_ = firstMid.getFullPathName();
    if (statusOut) *statusOut = img.statusMessage;
    return installBootedBoard(std::move(fresh), firstMid.getFileName(), false);
}

bool OpenAMVirusClassicProcessor::restoreBundledRom(juce::String* statusOut) {
    virusclassic::VirusClassicBoard fresh;
    fresh.copyStateFrom(virusclassic::VirusClassicBoard::bundledBootedTemplate());
    customRomPath_.clear();
    if (statusOut) *statusOut = "Restored bundled OS 4.90 Build 061 ROM";
    return installBootedBoard(std::move(fresh), "Bundled OS 4.90 Build 061", true);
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
    if (!in256)
        return false;
    std::array<uint8_t, 256> merged{};
    std::memcpy(merged.data(), in256, 256);
    if (preserveLocked) {
        std::array<uint8_t, 256> cur{};
        exportSingleDumpBytes(cur);
        for (const auto* s : paramSpecList_) {
            if (!midiCc_.isLocked(s->id))
                continue;
            if (s->page == virusclassic::ParamPage::PageA)
                merged[s->index] = cur[s->index];
            if (s->page == virusclassic::ParamPage::PageB)
                merged[128u + s->index] = cur[128u + s->index];
        }
    }
    savedEditBuffer_ = merged;
    applyEditBufferToApvts(merged.data(), preserveLocked);
    const auto syx = virusclassic::buildSingleDumpSysex(0x00u, 0x40u, merged.data());
    {
        const juce::SpinLock::ScopedLockType guard(boardLock_);
        board_.pushMidiMessage(syx.data(), syx.size());
    }
    return true;
}

bool OpenAMVirusClassicProcessor::exportSingleDumpBytes(std::array<uint8_t, 256>& out256) const {
    out256 = savedEditBuffer_;
    if (out256[0] == 0)
        out256[0] = 0x07u; // Preserve OS 4.90 Virus Classic version byte & reserved bytes
    int drMode = static_cast<int>(out256[112]);
    if (const auto* rawMode = apvts_.getRawParameterValue("delay_rev_mode"))
        drMode = juce::roundToInt(midiCc_.valueFor(rawMode));
    const bool isReverbMode = (drMode >= 2 && drMode <= 4); // Reverb, Rev+Feedb1, Rev+Feedb2 share bytes 114..116,118
    for (size_t i = 0; i < paramSpecList_.size(); ++i) {
        const auto* s = paramSpecList_[i];
        const auto* raw = paramRawList_[i];
        if (raw == nullptr)
            continue;
        const bool isSharedReverb = std::strncmp(s->id, "reverb_", 7) == 0;
        const bool isSharedDelay = (s->page == virusclassic::ParamPage::PageA) &&
                                   (s->index == 114u || s->index == 115u || s->index == 116u || s->index == 118u) &&
                                   !isSharedReverb;
        if ((isSharedReverb && !isReverbMode) || (isSharedDelay && isReverbMode))
            continue;
        const uint8_t v = static_cast<uint8_t>(std::clamp(juce::roundToInt(midiCc_.valueFor(raw)), 0, 127));
        if (s->page == virusclassic::ParamPage::PageA)
            out256[s->index] = v;
        if (s->page == virusclassic::ParamPage::PageB)
            out256[128u + s->index] = v;
    }
    return true;
}

bool OpenAMVirusClassicProcessor::importSysexFile(const juce::File& file, juce::String* statusOut) {
    juce::MemoryBlock mb;
    if (!file.loadFileAsData(mb) || mb.getSize() < 267) {
        if (statusOut) *statusOut = "Not a valid Virus .syx Single dump";
        setStatusToast("Invalid .syx file");
        return false;
    }
    const auto dumps = virusclassic::parseSingleDumpsFromSysex(
        static_cast<const uint8_t*>(mb.getData()), mb.getSize());
    if (dumps.empty()) {
        if (statusOut) *statusOut = "No Virus Classic Single dumps found";
        setStatusToast("No Virus Singles in .syx");
        return false;
    }
    applySingleDumpBytes(dumps[0].data(), true);
    if (dumps.size() > 1) {
        const int count = std::min<int>(128, static_cast<int>(dumps.size()));
        {
            const juce::SpinLock::ScopedLockType guard(boardLock_);
            for (int i = 0; i < count; ++i)
                board_.writePresetBytes(0, i, dumps[static_cast<size_t>(i)].data());
        }
        rebuildPatchManagerBanks();
    }
    const juce::String msg = "Imported " + juce::String(dumps.size()) + " patch(es) from " + file.getFileName();
    if (statusOut) *statusOut = msg;
    setStatusToast(msg);
    lastSession_.markDirty();
    pushUndoSnapshot("import");
    return true;
}

bool OpenAMVirusClassicProcessor::exportCurrentSingleSysex(const juce::File& file) const {
    std::array<uint8_t, 256> data256{};
    exportSingleDumpBytes(data256);
    const auto syx = virusclassic::buildSingleDumpSysex(
        static_cast<uint8_t>(std::clamp(currentBank_.load(std::memory_order_relaxed), 0, 7) + 1),
        static_cast<uint8_t>(currentProgram_.load(std::memory_order_relaxed) & 127),
        data256.data());
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    auto out = file.createOutputStream();
    if (out == nullptr)
        return false;
    return out->write(syx.data(), syx.size());
}

OpenAMVirusClassicProcessor::UiSnapshot OpenAMVirusClassicProcessor::captureUiSnapshot(bool freezeScope) const {
    UiSnapshot s;
    {
        const juce::SpinLock::ScopedLockType guard(telLock_);
        s = publishedSnap_;
    }
    s.pitchBend = pitchBendNow.load(std::memory_order_relaxed);
    s.modWheel = modWheelNow.load(std::memory_order_relaxed);
    s.heldNotesLo = heldNotesLo.load(std::memory_order_relaxed);
    s.heldNotesHi = heldNotesHi.load(std::memory_order_relaxed);
    s.currentBank = currentBank_.load(std::memory_order_relaxed);
    s.currentProgram = currentProgram_.load(std::memory_order_relaxed);
    s.activeSlot = abSlots_.activeSlot();
    s.usingBundledRom = usingBundledRom_.load(std::memory_order_relaxed);
    if (freezeScope || snapshotFrozen_.load(std::memory_order_relaxed)) {
        for (int i = 0; i < kScopeSize; ++i)
            s.scope[static_cast<size_t>(i)] = 0.55f * std::sin(6.2831853f * 3.0f * float(i) / float(kScopeSize));
    }
    return s;
}

juce::String OpenAMVirusClassicProcessor::getCurrentPatchLabel() const {
    const int bank = std::clamp(currentBank_.load(std::memory_order_relaxed), 0, 8);
    const int prog = std::clamp(currentProgram_.load(std::memory_order_relaxed), 0, 127);
    const juce::String code = juce::String::charToString(kBankLetters[bank]) +
                              juce::String(prog).paddedLeft('0', 3);
    const juce::String nm = const_cast<OpenAMVirusClassicProcessor*>(this)->getProgramName(prog);
    return "[" + code + "] " + nm;
}

void OpenAMVirusClassicProcessor::applyExtendedSettings(const suite::ExtendedSettings& next) {
    extSettings_ = next;
    const auto mode = suite::SafetyLimiter::effectiveMode(next.rt.limiterMode, next.rt.zeroLatencyMode);
    limiter_.setMode(mode);
    limiter_.setCeilingDb(next.rt.limiterCeilingDb);
    limiter_.setMasterVolumeDb(next.rt.masterVolumeDb);
    setLatencySamples(suite::SafetyLimiter::latencyForMode(mode));
    const juce::SpinLock::ScopedLockType guard(boardLock_);
    board_.setTurboMidi(next.rt.turboMidi);
}

std::vector<suite::ParamChoiceItem> OpenAMVirusClassicProcessor::buildParamChoices() const {
    std::vector<suite::ParamChoiceItem> out;
    out.reserve(paramSpecList_.size());
    for (const auto* s : paramSpecList_)
        out.push_back({ s->id, juce::String(s->group) + " / " + s->name });
    return out;
}

void OpenAMVirusClassicProcessor::rebuildPatchManagerBanks() {
    std::vector<suite::BankRecord> banks;
    banks.reserve(10);
    const juce::SpinLock::ScopedLockType guard(boardLock_);
    for (int b = 0; b < 9; ++b) {
        suite::BankRecord rec;
        rec.id = kBankNames[b];
        rec.name = kBankNames[b];
        rec.kind = (b >= 2 && b <= 7) ? suite::BankKind::HardwareRom : suite::BankKind::Factory;
        rec.readOnly = (b >= 2 && b <= 7);
        rec.originalIndex = b;
        rec.patches.reserve(128);
        for (int p = 0; p < 128; ++p) {
            uint8_t raw[256]{};
            if (!board_.readPresetBytes(b, p, raw))
                continue;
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
    if (!userPatches_.empty()) {
        suite::BankRecord ub;
        ub.id = "User";
        ub.name = "User";
        ub.kind = suite::BankKind::User;
        ub.readOnly = false;
        ub.originalIndex = 9;
        for (size_t i = 0; i < userPatches_.size(); ++i) {
            suite::PatchRecord pr;
            pr.uri = "User::" + juce::String(i);
            pr.bankId = "User";
            pr.bankIndex = 9;
            pr.slotIndex = static_cast<int>(i);
            pr.name = userPatchNames_[i];
            pr.nativeCategory = userPatchCats_[i];
            pr.stdCategory = suite::mapNativeCategoryToStandard(pr.nativeCategory);
            pr.contentHash = suite::fnv1a64(userPatches_[i].data(), 256);
            pr.readOnly = false;
            ub.patches.push_back(std::move(pr));
        }
        banks.push_back(std::move(ub));
    }
    patchManager_.setBanks(std::move(banks));
}

bool OpenAMVirusClassicProcessor::loadPatchRecord(const suite::PatchRecord& rec) {
    if (rec.bankIndex >= 0 && rec.bankIndex <= 8) {
        selectBankAndProgram(rec.bankIndex, rec.slotIndex, true);
        return true;
    }
    if (rec.bankIndex == 9 && rec.slotIndex >= 0 && static_cast<size_t>(rec.slotIndex) < userPatches_.size()) {
        return applySingleDumpBytes(userPatches_[static_cast<size_t>(rec.slotIndex)].data(), true);
    }
    return false;
}

bool OpenAMVirusClassicProcessor::saveCurrentPatchToUser(const juce::String& name, const juce::String& category) {
    std::array<uint8_t, 256> dump{};
    exportSingleDumpBytes(dump);
    const juce::String trimmed = name.trim().isEmpty() ? "User Patch" : name.trim();
    for (int i = 0; i < 10; ++i)
        dump[static_cast<size_t>(240 + i)] = (i < trimmed.length()) ? static_cast<uint8_t>(trimmed[i]) : ' ';
    userPatches_.push_back(dump);
    userPatchNames_.push_back(trimmed);
    userPatchCats_.push_back(category.isEmpty() ? "Off" : category);
    rebuildPatchManagerBanks();
    setStatusToast("Saved user patch: " + trimmed);
    lastSession_.markDirty();
    return true;
}

bool OpenAMVirusClassicProcessor::revertCurrentPatch() {
    selectBankAndProgram(currentBank_.load(std::memory_order_relaxed),
                         currentProgram_.load(std::memory_order_relaxed), true);
    setStatusToast("Reverted to stored patch");
    return true;
}

juce::MemoryBlock OpenAMVirusClassicProcessor::capturePatchOnlyState() {
    juce::MemoryBlock mb;
    auto state = apvts_.copyState();
    state.setProperty("bank", currentBank_.load(std::memory_order_relaxed), nullptr);
    state.setProperty("prog", currentProgram_.load(std::memory_order_relaxed), nullptr);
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
    if (!tree.isValid())
        return;

    std::map<juce::String, float> lockedVals;
    if (preserveLocked) {
        for (const auto* s : paramSpecList_) {
            if (midiCc_.isLocked(s->id)) {
                if (auto* p = apvts_.getParameter(s->id))
                    lockedVals[s->id] = p->getValue();
            }
        }
    }
    {
        const auto suppress = lastSession_.suppressMarkingDirty();
        apvts_.replaceState(tree);
        for (const auto& kv : lockedVals) {
            if (auto* p = apvts_.getParameter(kv.first))
                p->setValueNotifyingHost(kv.second);
        }
    }
    const int b = tree.getProperty("bank", currentBank_.load(std::memory_order_relaxed));
    const int p = tree.getProperty("prog", currentProgram_.load(std::memory_order_relaxed));
    currentBank_.store(std::clamp(b, 0, 8), std::memory_order_relaxed);
    currentProgram_.store(std::clamp(p, 0, 127), std::memory_order_relaxed);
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
    const juce::SpinLock::ScopedLockType guard(telLock_);
    statusToast_ = msg;
}

juce::String OpenAMVirusClassicProcessor::getStatusToast() const {
    const juce::SpinLock::ScopedLockType guard(telLock_);
    return statusToast_;
}

void OpenAMVirusClassicProcessor::forceRenderBoardMs(int ms) {
    {
        const juce::SpinLock::ScopedLockType guard(boardLock_);
        drainCmdRingOnAudioThread();
        syncChangedParamsToBoard();
        board_.runMs(ms);
    }
    forceSyncTelemetryNow();
}

void OpenAMVirusClassicProcessor::forceSyncTelemetryNow() {
    virusclassic::VirusClassicBoard::Telemetry hw;
    {
        const juce::SpinLock::ScopedLockType guard(boardLock_);
        hw = board_.captureTelemetry();
    }
    const juce::SpinLock::ScopedLockType tGuard(telLock_);
    std::memcpy(publishedSnap_.lcdLine0, hw.lcdLine0, 17);
    std::memcpy(publishedSnap_.lcdLine1, hw.lcdLine1, 17);
    std::memcpy(publishedSnap_.lcdRaw0, hw.lcdRaw0, 16);
    std::memcpy(publishedSnap_.lcdRaw1, hw.lcdRaw1, 16);
    std::memcpy(publishedSnap_.lcdCgram, hw.lcdCgram, 64);
    publishedSnap_.hasLcdRaw = hw.hasLcdRaw;
    publishedSnap_.ledBits = hw.ledBits;
    publishedSnap_.lfo1LedPwm = hw.lfo1LedPwm;
    publishedSnap_.lfo2LedPwm = hw.lfo2LedPwm;
    publishedSnap_.dspPc = hw.dspPc;
    publishedSnap_.mcuPc = hw.mcuPc;
    publishedSnap_.unknownOps = hw.unknownOps;
    publishedSnap_.dspInsns = hw.dspInsns;
    publishedSnap_.activeVoices = hw.activeVoices;
    publishedSnap_.numBanks = hw.numBanks;
    publishedSnap_.romValid = hw.romValid;
    publishedSnap_.booted = hw.booted;
}

void OpenAMVirusClassicProcessor::getStateInformation(juce::MemoryBlock& destData) {
    juce::ValueTree state = apvts_.copyState();
    midiCc_.writeState(state);

    std::unique_ptr<juce::XmlElement> root(new juce::XmlElement("OpenAMVirusClassicPluginState"));
    root->setAttribute("version", 1);
    root->setAttribute("bank", currentBank_.load(std::memory_order_relaxed));
    root->setAttribute("program", currentProgram_.load(std::memory_order_relaxed));
    root->setAttribute("editorW", savedEditorW_.load(std::memory_order_relaxed));
    root->setAttribute("editorH", savedEditorH_.load(std::memory_order_relaxed));
    if (!usingBundledRom_.load(std::memory_order_relaxed) && customRomPath_.isNotEmpty())
        root->setAttribute("customRomPath", customRomPath_);

    if (auto apvtsXml = state.createXml())
        root->addChildElement(apvtsXml.release());
    if (auto extXml = extSettings_.toXml())
        root->addChildElement(extXml.release());
    if (auto abXml = abSlots_.toXml())
        root->addChildElement(abXml.release());

    // Persist 128 KB battery-backed SRAM (Multi + Bank A + Bank B)
    juce::MemoryBlock nvMb;
    {
        const juce::SpinLock::ScopedLockType guard(boardLock_);
        nvMb.append(board_.nvram.data(), board_.nvram.size());
    }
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
    for (const auto* s : paramSpecList_) {
        if (midiCc_.isLocked(s->id)) {
            prevLockedIds.emplace_back(s->id);
            if (auto* p = apvts_.getParameter(s->id))
                prevLockedVals[s->id] = p->getValue();
        }
    }

    {
        const auto suppress = lastSession_.suppressMarkingDirty();
        const juce::String romPath = root->getStringAttribute("customRomPath");
        if (romPath.isNotEmpty() && juce::File(romPath).existsAsFile())
            loadRomFromFile(juce::File(romPath));

        const juce::String nvB64 = root->getStringAttribute("nvram128k");
        if (nvB64.isNotEmpty()) {
            juce::MemoryBlock nvMb;
            if (nvMb.fromBase64Encoding(nvB64) && nvMb.getSize() == virusclassic::VirusClassicBoard::kNvramSize) {
                const juce::SpinLock::ScopedLockType guard(boardLock_);
                board_.restoreNvramState(static_cast<const uint8_t*>(nvMb.getData()), nvMb.getSize());
            }
        }

        if (auto* apvtsXml = root->getChildByName(apvts_.state.getType())) {
            const auto tree = juce::ValueTree::fromXml(*apvtsXml);
            if (tree.isValid()) {
                apvts_.replaceState(tree);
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
            suite::ExtendedSettings next = extSettings_;
            next.fromXml(extXml);
            applyExtendedSettings(next);
        }
        abSlots_.fromXml(root->getChildByName("OpenAMAbCompare"));

        currentBank_.store(std::clamp(root->getIntAttribute("bank", 0), 0, 8), std::memory_order_relaxed);
        currentProgram_.store(std::clamp(root->getIntAttribute("program", 0), 0, 127), std::memory_order_relaxed);
        savedEditorW_.store(std::clamp(root->getIntAttribute("editorW", kDefaultEditorW), 640, 3840),
                            std::memory_order_relaxed);
        savedEditorH_.store(std::clamp(root->getIntAttribute("editorH", kDefaultEditorH), 260, 2160),
                            std::memory_order_relaxed);
        rebuildPatchManagerBanks();
        {
            const juce::SpinLock::ScopedLockType guard(boardLock_);
            std::fill(lastSentParamVal_.begin(), lastSentParamVal_.end(), -9999);
        }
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
