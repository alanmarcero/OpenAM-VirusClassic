/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-VirusClassic) */
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>

#include "VirusClassicParams.h"
#include "hw/VirusClassicBoard.h"
#include "hw/VirusClassicHwMap.h"
#include "hw/VirusClassicRomLoader.h"
#include "suite/AbSlots.h"
#include "suite/AnalogUnisonEnsemble.h"
#include "suite/ExtendedSettings.h"
#include "suite/LastSessionState.h"
#include "suite/LockFreeQueue.h"
#include "suite/MidiCcMapping.h"
#include "suite/MidiOutFramer.h"
#include "suite/ParameterUndo.h"
#include "suite/PatchBankManager.h"
#include "suite/SafetyLimiter.h"
#include "suite/StandaloneAudioBridge.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

class OpenAMVirusClassicProcessor final : public juce::AudioProcessor,
                                          private juce::AsyncUpdater {
public:
    static constexpr int kScopeSize = 256;
    static constexpr int kDefaultEditorW = 1440;
    static constexpr int kDefaultEditorH = 632;

    struct UiSnapshot {
        char lcdLine0[17]{};
        char lcdLine1[17]{};
        uint8_t lcdRaw0[16]{};
        uint8_t lcdRaw1[16]{};
        uint8_t lcdCgram[64]{};
        bool hasLcdRaw = false;
        uint8_t editBuffer[256]{};
        bool hasEditBuffer = false;
        uint8_t multiPartVol[16]{};
        uint8_t multiPartPan[16]{};
        bool hasMultiParts = false;
        uint64_t ledBits = 0;
        float lfo1LedPwm = 0.0f;
        float lfo2LedPwm = 0.0f;
        float pitchBend = 0.0f;
        float modWheel = 0.0f;
        uint64_t heldNotesLo = 0;
        uint64_t heldNotesHi = 0;
        float outPeak[6]{};
        float limiterGrDb = 0.0f;
        bool clipped = false;
        float dspLoadPct = 0.0f;
        float hostCpuPct = 0.0f;
        int activeVoices = 0;
        uint32_t dspPc = 0;
        uint16_t mcuPc = 0;
        uint32_t unknownOps = 0;
        uint64_t dspInsns = 0;
        uint8_t numBanks = 8;
        int currentBank = 0;
        int currentProgram = 0;
        int activeSlot = 0;
        bool usingBundledRom = true;
        bool romValid = true;
        bool booted = true;
        std::array<float, kScopeSize> scope{};
    };

    OpenAMVirusClassicProcessor();
    ~OpenAMVirusClassicProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void reset() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "OpenAM-VirusClassic"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    // Release 127 with chorus, phaser and the delay at send, time and feedback 127 falls below -60 dB
    // about 720 s after note-off, plus 10%. Reverb decay 127 does not decay, so no tail covers it.
    double getTailLengthSeconds() const override { return 793.0; }

    int getNumPrograms() override { return 128; }
    int getCurrentProgram() override { return currentProgram_.load(std::memory_order_relaxed); }
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& newName) override;

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // Thread-safe UI/host -> audio-thread commands (audio thread is wait-free sole consumer)
    void sendUiNoteOn(int midiNote, int velocity, int channel = 0);
    void sendUiNoteOff(int midiNote, int channel = 0);
    void sendUiPitchWheel(float normMinus1To1, int channel = 0);
    void sendUiModWheel(float norm0To1, int channel = 0);
    void sendUiAftertouch(float norm0To1, int channel = 0);
    void setPanelSwitch(int switchId, bool pressed);
    void setPanelPotDirect(int potId, uint8_t raw0to255);
    void selectBankAndProgram(int bank0to8, int prog0to127, bool preserveLocked = true);
    void stepProgram(int delta);
    void mutatePatch(float amount01);
    void triggerRandomSound();
    void triggerInitSound();
    void uiPanic();
    void clearClip();

    // ROM & SysEx I/O (runs boot outside audio lock, swaps board pointer atomically)
    bool loadRomFromFile(const juce::File& file, juce::String* statusOut = nullptr);
    bool loadRomFromMidPair(const juce::File& firstMid, const juce::File& secondMid, juce::String* statusOut = nullptr);
    bool restoreBundledRom(juce::String* statusOut = nullptr);
    bool isUsingBundledRom() const noexcept { return usingBundledRom_.load(std::memory_order_relaxed); }
    juce::String getRomSummary() const;
    juce::String getRomSourceLabel() const;

    bool importSysexFile(const juce::File& file, juce::String* statusOut = nullptr);
    bool exportCurrentSingleSysex(const juce::File& file) const;
    bool exportCurrentMultiSysex(const juce::File& file) const;
    void syncLiveEditBufferToApvts(const UiSnapshot& snap);
    bool exportPatchPackZip(const juce::File& destZip, const juce::String& bankId = {});
    bool exportSingleDumpBytes(std::array<uint8_t, 256>& out256) const;
    bool applySingleDumpBytes(const uint8_t in256[256], bool preserveLocked = true);

    // Preset / Suite helpers
    UiSnapshot captureUiSnapshot(bool freezeScope = false) const;
    juce::String getCurrentPatchLabel() const;
    juce::AudioProcessorValueTreeState& apvts() noexcept { return apvts_; }
    MidiCcMapping& midiCc() noexcept { return midiCc_; }
    suite::ExtendedSettings getExtendedSettings() const;
    void applyExtendedSettings(const suite::ExtendedSettings& next);
    suite::MtsEspClient& mtsClient() noexcept { return mtsEsp_; }
    suite::PatchBankManager& patchManager() noexcept { return patchManager_; }
    std::vector<suite::ParamChoiceItem> buildParamChoices() const;
    void rebuildPatchManagerBanks();
    bool loadPatchRecord(const suite::PatchRecord& rec);
    bool saveCurrentPatchToUser(const juce::String& name, const juce::String& category);
    bool saveCurrentPatchToUserBank(const juce::String& name, const juce::String& category, const juce::String& bankId);
    bool createUserPatchBank(const juce::String& name);
    bool renameUserPatchBank(const juce::String& bankId, const juce::String& newName);
    bool duplicateUserPatchBank(const juce::String& bankId);
    bool deleteUserPatchBank(const juce::String& bankId);
    juce::File getUserBanksRoot() const;
    void setUserBanksRoot(const juce::File& dir);
    bool revertCurrentPatch();
    bool performUndo();
    bool performRedo();
    bool canUndo() const noexcept { return undo_.canUndo(); }
    bool canRedo() const noexcept { return undo_.canRedo(); }
    bool isSyncingParams() const noexcept { return (paramSyncSeq_.load(std::memory_order_acquire) & 1u) != 0u; }
    void pushUndoSnapshot(const juce::String& groupTag = {});
    void selectAbSlot(int slot);
    void copyActiveAbSlot();
    int abActiveSlot() const noexcept { return abSlots_.activeSlot(); }
    void setStatusToast(const juce::String& msg);
    juce::String getStatusToast() const;
    uint64_t getStatusToastSeq() const noexcept { return statusToastSeq_.load(std::memory_order_acquire); }
    uint64_t getPatchLabelSeq() const noexcept { return patchLabelSeq_.load(std::memory_order_acquire); }

    // Deterministic telemetry snapshot override for headless UI renders (not used in normal audio)
    void setSnapshotFrozen(bool frozen) noexcept { snapshotFrozen_.store(frozen, std::memory_order_relaxed); }
    void forceRenderBoardMs(int ms);
    void forceSyncTelemetryNow();
    bool hasPendingLockReassertForTest() const noexcept;
    void captureCurrentEditBufferForTest(uint8_t out256[256]) const;
    uint8_t readSysRamByteForTest(size_t offset) const noexcept;

    int savedEditorWidth() const noexcept { return savedEditorW_.load(std::memory_order_relaxed); }
    int savedEditorHeight() const noexcept { return savedEditorH_.load(std::memory_order_relaxed); }
    void setSavedEditorSize(int w, int h) noexcept {
        savedEditorW_.store(w, std::memory_order_relaxed);
        savedEditorH_.store(h, std::memory_order_relaxed);
    }

    // Read-only hardware telemetry atomics (relaxed)
    std::atomic<float> pitchBendNow{ 0.0f };
    std::atomic<float> modWheelNow{ 0.0f };
    std::atomic<uint64_t> heldNotesLo{ 0 };
    std::atomic<uint64_t> heldNotesHi{ 0 };
    std::atomic<bool> isPanelSwitchDown[32]{};

    juce::MidiKeyboardState keyboardState;

private:
    struct UiCmd {
        enum class Type : uint8_t {
            NoteOn,
            NoteOff,
            PitchWheel,
            ModWheel,
            Aftertouch,
            PotDirect,
            SwitchSet,
            SelectBankProg,
            ParamChange,
            SendPendingSysex,
            Panic,
            ResetControllers
        } type = Type::Panic;
        uint8_t a = 0;
        uint8_t b = 0;
        uint8_t c = 0;
        int16_t i16 = 0;
    };

    class ScopedParamSync final {
    public:
        ScopedParamSync(OpenAMVirusClassicProcessor& owner, uint8_t mode);
        ~ScopedParamSync();
        ScopedParamSync(const ScopedParamSync&) = delete;
        ScopedParamSync& operator=(const ScopedParamSync&) = delete;

    private:
        OpenAMVirusClassicProcessor& owner_;
    };

    static constexpr int kCmdRingCapacity = 2048;
    static constexpr size_t kSysexRingCapacity = 16;
    static constexpr int kChunkSize = 512;
    static constexpr int kNumHwBanks = 9;
    static constexpr size_t kBankBytes = 128u * 256u;
    static constexpr uint8_t kSyncModeAdopt = 0u;
    static constexpr uint8_t kSyncModeFlush = 1u;
    static constexpr int kUnsetLastSent = -9999;
    static constexpr int kKeepLastSent = -9998;

    void handleAsyncUpdate() override;
    void wireMidiOutCallback(virusclassic::VirusClassicBoard& target);
    bool enqueueCmd(const UiCmd& cmd) noexcept;
    bool enqueueSysex267(const uint8_t frame[267], bool ensureSingleMode) noexcept;
    bool sendPageCSysexLocked(uint8_t param, uint8_t value) noexcept;
    int msToSamplesLocked(int ms) const noexcept;
    void resetMultiPcStateLocked() noexcept;
    void startUiMultiProgramChangeLocked(int prog) noexcept;
    void advanceMultiPcLocked(int numSamples) noexcept;
    void advanceSwitchDwellLocked(int numSamples) noexcept;
    void sendSingleModeIfMultiLocked() noexcept;
    void sendBankAndProgramToBoardLocked(int bank, int prog, bool reassertLocks) noexcept;
    void drainCmdRingOnAudioThread() noexcept;
    void applyPendingHostProgramLocked() noexcept;
    void syncChangedParamsToBoard() noexcept;
    void sendParamToBoard(const virusclassic::ParamSpec& spec, int value, uint8_t activePart) noexcept;
    void handleIncomingMidiOnAudioThread(const juce::MidiBuffer& midi, const suite::RtSettings& rt) noexcept;
    void trackHeldNote(int channel, int note, bool isOn) noexcept;
    void releaseTrackedNotesLocked(int channelOrNeg1) noexcept;
    void publishTelemetryLocked(uint64_t dAct, uint64_t dIdl, float hostCpuPct, bool updateLoad) noexcept;
    void applyEditBufferToApvts(const uint8_t data256[256], bool preserveLocked);
    void syncGlobalOutputSelectToApvts(const virusclassic::VirusClassicBoard& src);
    void captureCurrentEditBuffer(uint8_t out256[256]) const;
    void applyBankAndProgramUiState(int bank, int prog, bool preserveLocked, bool sendToBoard);
    juce::MemoryBlock capturePatchOnlyState();
    void restorePatchOnlyState(const juce::MemoryBlock& data, bool preserveLocked);
    bool applyExtendedSettingsInternal(const suite::ExtendedSettings& next);
    std::array<uint8_t, 256> captureEditBufferSnapshot(int bank) const;
    void restoreEditBufferAndLabel(int bank, int prog, const juce::String& ebB64, const juce::String& userName);
    bool loadRomFromFileInternal(const juce::File& file, juce::String* statusOut, bool rebuildBanks);
    bool installBootedBoard(std::unique_ptr<virusclassic::VirusClassicBoard> fresh,
                            const juce::String& label, bool bundled, bool rebuildBanks);
    void snapshotAllBanksFromBoard(const virusclassic::VirusClassicBoard& src);
    void storeRamBanksToCache(const uint8_t* bank8Ptr, const uint8_t* bank0Ptr, const uint8_t* bank1Ptr);
    void refreshRamBanksFromBoard();
    void updateCachedRamPreset(int bank0or1or8, int prog0to127, const uint8_t data256[256]);
    bool readCachedPresetBytes(int bank0to8, int prog0to127, uint8_t out256[256]) const;
    juce::String lookupProgramName(int bank0to8, int prog0to127) const;
    void rebuildPatchManagerBanksInternal(bool refreshRam);
    bool loadSingleDumpRecord(const uint8_t data256[256], const suite::PatchRecord& rec,
                              const juce::String& label, bool preserveLocked);
    void clearUserPatchLabel() noexcept;
    void setUserPatchLabel(const juce::String& name);
    int readCurrentDelayRevMode(int fallback) const noexcept;
    void overlayApvtsOntoEditBuffer(std::array<uint8_t, 256>& out256) const;

    juce::AudioProcessorValueTreeState apvts_;
    MidiCcMapping midiCc_;
    suite::ExtendedSettings extSettings_;
    mutable std::mutex settingsPublishMutex_;
    mutable suite::TripleBuffer<suite::RtSettings> rtSettings_;
    suite::MtsEspClient mtsEsp_;
    suite::PatchBankManager patchManager_{ "OpenAM-VirusClassic" };
    suite::AnalogUnisonEnsemble analogUnison_;
    suite::SafetyLimiter limiter_;
    suite::AbCompareSlots abSlots_;
    suite::StateUndoManager undo_;

    const MidiCcMapping::Entry* ccUnisonOn_ = nullptr;
    const MidiCcMapping::Entry* ccUnisonModel_ = nullptr;
    const MidiCcMapping::Entry* ccUnisonVoices_ = nullptr;
    const MidiCcMapping::Entry* ccUnisonDetune_ = nullptr;
    const MidiCcMapping::Entry* ccUnisonSpread_ = nullptr;
    const MidiCcMapping::Entry* ccUnisonBody_ = nullptr;
    const MidiCcMapping::Entry* ccUnisonVintage_ = nullptr;

    std::vector<const virusclassic::ParamSpec*> paramSpecList_;
    std::vector<std::atomic<float>*> paramRawList_;
    std::vector<const MidiCcMapping::Entry*> paramCcEntryList_;
    int delayRevModeIdx_ = -1;
    int outputSelectIdx_ = -1;

    // Owned exclusively by the boardLock_-protected audio thread after construction.
    std::vector<int> lastSentParamVal_;
    std::vector<int> adoptScratch_;
    size_t reassertCursor_ = 0;

    // Lock-free seqlock synchronization between message-thread APVTS updates and audio-thread sync.
    struct ParamDirtyListener final : juce::AudioProcessorParameter::Listener {
        std::atomic<uint64_t>* seq = nullptr;
        void parameterValueChanged(int, float) override {
            if (seq != nullptr)
                seq->fetch_add(1u, std::memory_order_relaxed);
        }
        void parameterGestureChanged(int, bool) override {}
    };

    std::recursive_mutex paramSyncMutex_;
    int paramSyncDepth_ = 0;
    uint8_t paramSyncPendingMode_ = kSyncModeAdopt;
    std::atomic<uint32_t> paramSyncSeq_{ 0 }; // odd = message thread mutating APVTS
    std::atomic<uint8_t> paramSyncMode_{ kSyncModeAdopt };
    std::atomic<uint32_t> lastConsumedSyncSeq_{ 0 };
    uint32_t lastObservedSyncSeq_ = 0;
    std::atomic<uint64_t> paramDirtySeq_{ 1 };
    uint64_t lastObservedDirtySeq_ = 0;
    uint32_t lastObservedCcRev_ = 0;
    ParamDirtyListener paramDirtyListener_{};
    std::unique_ptr<std::atomic<int>[]> syncSnapshotVals_;

    juce::File userBanksRoot_;
    bool ownsTempUserBanksRoot_ = false;

    mutable std::mutex bankCacheMutex_;
    std::vector<uint8_t> bankCache_;
    std::array<bool, kNumHwBanks> bankCacheValid_{};

    // Multi-producer guarded command FIFO + paired 267-byte SysEx ring (audio thread is sole wait-free consumer).
    juce::SpinLock cmdProdLock_;
    juce::AbstractFifo cmdFifo_{ kCmdRingCapacity };
    std::array<UiCmd, kCmdRingCapacity> cmdRing_{};
    suite::SpscRing<std::array<uint8_t, 267>, kSysexRingCapacity> sysexRing_;
    std::atomic<int> pendingAudioHostProgram_{ -1 };
    std::atomic<int> pendingUiHostProgram_{ -1 };

    mutable juce::SpinLock boardLock_;
    std::unique_ptr<virusclassic::VirusClassicBoard> board_;
    double sampleRate_ = 48000.0;
    std::atomic<double> atomicSampleRate_{ 48000.0 };
    std::array<float, kChunkSize> monoScratchR_{};
    std::array<float, kChunkSize> extScratchL_{};
    std::array<float, kChunkSize> extScratchR_{};
    // 5 Hz AC-coupling DC blocker modeling analog DAC output jacks (6 output channels).
    float dcR_ = 0.999345f;
    float dcX_[6]{};
    float dcY_[6]{};
    struct AuxDelayLine {
        std::array<float, suite::SafetyLimiter::kRingSize> l{};
        std::array<float, suite::SafetyLimiter::kRingSize> r{};
        int pos = 0;

        void reset() noexcept {
            l.fill(0.0f);
            r.fill(0.0f);
            pos = 0;
        }

        void process(float* left, float* right, int numSamples) noexcept {
            constexpr int kDelay = suite::SafetyLimiter::kLookaheadSamples;
            constexpr int kSize = suite::SafetyLimiter::kRingSize;
            constexpr int kMask = suite::SafetyLimiter::kRingMask;
            for (int i = 0; i < numSamples; ++i) {
                l[static_cast<size_t>(pos)] = left[i];
                r[static_cast<size_t>(pos)] = right[i];
                const int readPos = (pos + kSize - kDelay) & kMask;
                left[i] = l[static_cast<size_t>(readPos)];
                right[i] = r[static_cast<size_t>(readPos)];
                pos = (pos + 1) & kMask;
            }
        }
    };
    std::array<AuxDelayLine, 2> auxDelay_{};
    bool prevAuxDelayLookahead_ = false;
    std::array<uint64_t, 16> activeNotesChLo_{};
    std::array<uint64_t, 16> activeNotesChHi_{};
    int telemetryDecim_ = 0;
    float smoothedDspLoadPct_ = 0.0f;
    float smoothedHostCpuPct_ = 0.0f;
    float smoothedPeaks_[6]{};
    std::atomic<float> outPeakNow_[6]{};
    enum class MultiPcState : uint8_t { Idle, WaitMode, WaitEnable, WaitPc, WaitRestore };

    bool paramsInitialized_ = false;
    bool pendingReassertLocks_ = false;
    bool boardInMultiMode_ = false;
    MultiPcState multiPcState_ = MultiPcState::Idle;
    int multiPcSamplesLeft_ = 0;
    int multiPcTargetProg_ = -1;
    bool multiPcRestoreAfter_ = false;
    bool lastTurboMidi_ = true;
    std::array<int, 32> switchHoldSamples_{};
    std::array<bool, 32> switchPendingRelease_{};
    int lastLcdBank_ = -1;
    int lastLcdProg_ = -1;
    std::array<uint8_t, 256> lastSyncedBoardEdit_{};
    bool hasLastSyncedBoardEdit_ = false;
    std::array<uint8_t, 32> lastSyncedMultiParts_{};
    std::atomic<bool> hasLastSyncedMultiParts_{ false };
    std::atomic<bool> pendingEditCommit_{ false };

    suite::MidiOutFramer<8192> midiOutFramer_;
    juce::MidiBuffer midiOut_;
    size_t midiOutBytesUsed_ = 0;
    bool captureMidiOut_ = false;
    bool midiOutWasEnabled_ = true;
    int midiOutSamplePos_ = 0;

    mutable std::mutex snapReadMutex_;
    mutable suite::TripleBuffer<UiSnapshot> snapBuf_;
    std::array<float, kScopeSize> scopeRing_{};
    int scopeWritePos_ = 0;

    // Non-RT string metadata lock (never acquired on the audio thread).
    mutable juce::SpinLock telLock_;
    juce::String romSourceLabel_{ "Bundled OS 4.90 Build 061" };
    juce::String romSummary_{ "Bundled Virus Classic OS 4.90 Build 061 (CRC32 a202e443)" };
    juce::String customRomPath_;
    juce::String statusToast_;
    juce::String activeUserPatchName_;
    std::atomic<uint64_t> statusToastSeq_{ 0 };
    std::atomic<uint64_t> patchLabelSeq_{ 0 };
    std::atomic<bool> usingUserPatchLabel_{ false };

    std::atomic<int> currentBank_{ 0 };
    std::atomic<int> currentProgram_{ 0 };
    std::atomic<bool> usingBundledRom_{ true };
    std::atomic<bool> snapshotFrozen_{ false };
    std::atomic<int> savedEditorW_{ kDefaultEditorW };
    std::atomic<int> savedEditorH_{ kDefaultEditorH };

    mutable juce::SpinLock editBufLock_;
    std::array<uint8_t, 256> savedEditBuffer_{};
    juce::MidiBuffer deferredMidi_;
    bool bypassReleased_ = false;

    // Declared LAST per LastSessionState lifetime contract (destroyed first via shutdown()).
    suite::LastSessionState lastSession_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenAMVirusClassicProcessor)
};
