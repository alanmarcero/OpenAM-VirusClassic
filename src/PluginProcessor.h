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
#include "suite/ExtendedSettings.h"
#include "suite/LastSessionState.h"
#include "suite/MidiCcMapping.h"
#include "suite/ParameterUndo.h"
#include "suite/PatchBankManager.h"
#include "suite/SafetyLimiter.h"
#include "suite/StandaloneAudioBridge.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

class OpenAMVirusClassicProcessor final : public juce::AudioProcessor {
public:
    static constexpr int kScopeSize = 256;
    static constexpr int kDefaultEditorW = 1440;
    static constexpr int kDefaultEditorH = 595;

    struct UiSnapshot {
        char lcdLine0[17]{};
        char lcdLine1[17]{};
        uint8_t lcdRaw0[16]{};
        uint8_t lcdRaw1[16]{};
        uint8_t lcdCgram[64]{};
        bool hasLcdRaw = false;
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
    void releaseResources() override {}
    void reset() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "OpenAM-VirusClassic"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 4.0; }

    int getNumPrograms() override { return 128; }
    int getCurrentProgram() override { return currentProgram_.load(std::memory_order_relaxed); }
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& newName) override;

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // Lock-free UI -> audio-thread commands
    void sendUiNoteOn(int midiNote, int velocity, int channel = 0);
    void sendUiNoteOff(int midiNote, int channel = 0);
    void sendUiPitchWheel(float normMinus1To1, int channel = 0);
    void sendUiModWheel(float norm0To1, int channel = 0);
    void sendUiAftertouch(float norm0To1, int channel = 0);
    void setPanelSwitch(int switchId, bool pressed);
    void setPanelPotDirect(int potId, uint8_t raw0to255);
    void selectBankAndProgram(int bank0to8, int prog0to127, bool preserveLocked = true);
    void stepProgram(int delta);
    void triggerRandomSound();
    void triggerInitSound();
    void uiPanic();
    void clearClip();

    // ROM & SysEx I/O (runs boot outside audio lock, swaps atomically)
    bool loadRomFromFile(const juce::File& file, juce::String* statusOut = nullptr);
    bool loadRomFromMidPair(const juce::File& firstMid, const juce::File& secondMid, juce::String* statusOut = nullptr);
    bool restoreBundledRom(juce::String* statusOut = nullptr);
    bool isUsingBundledRom() const noexcept { return usingBundledRom_.load(std::memory_order_relaxed); }
    juce::String getRomSummary() const;
    juce::String getRomSourceLabel() const;

    bool importSysexFile(const juce::File& file, juce::String* statusOut = nullptr);
    bool exportCurrentSingleSysex(const juce::File& file) const;
    bool exportSingleDumpBytes(std::array<uint8_t, 256>& out256) const;
    bool applySingleDumpBytes(const uint8_t in256[256], bool preserveLocked = true);

    // Preset / Suite helpers
    UiSnapshot captureUiSnapshot(bool freezeScope = false) const;
    juce::String getCurrentPatchLabel() const;
    juce::AudioProcessorValueTreeState& apvts() noexcept { return apvts_; }
    MidiCcMapping& midiCc() noexcept { return midiCc_; }
    const suite::ExtendedSettings& getExtendedSettings() const noexcept { return extSettings_; }
    void applyExtendedSettings(const suite::ExtendedSettings& next);
    suite::MtsEspClient& mtsClient() noexcept { return mtsEsp_; }
    suite::PatchBankManager& patchManager() noexcept { return patchManager_; }
    std::vector<suite::ParamChoiceItem> buildParamChoices() const;
    void rebuildPatchManagerBanks();
    bool loadPatchRecord(const suite::PatchRecord& rec);
    bool saveCurrentPatchToUser(const juce::String& name, const juce::String& category);
    bool revertCurrentPatch();
    bool performUndo();
    bool performRedo();
    bool canUndo() const noexcept { return undo_.canUndo(); }
    bool canRedo() const noexcept { return undo_.canRedo(); }
    void pushUndoSnapshot(const juce::String& groupTag = {});
    void selectAbSlot(int slot);
    void copyActiveAbSlot();
    int abActiveSlot() const noexcept { return abSlots_.activeSlot(); }
    void setStatusToast(const juce::String& msg);
    juce::String getStatusToast() const;

    // Deterministic telemetry snapshot override for headless UI renders (not used in normal audio)
    void setSnapshotFrozen(bool frozen) noexcept { snapshotFrozen_.store(frozen, std::memory_order_relaxed); }
    void forceRenderBoardMs(int ms);
    void forceSyncTelemetryNow();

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
            Panic,
            ResetControllers
        } type = Type::Panic;
        uint8_t a = 0;
        uint8_t b = 0;
        uint8_t c = 0;
        int16_t i16 = 0;
    };

    static constexpr int kCmdRingCapacity = 2048;
    static constexpr int kChunkSize = 512;

    bool enqueueCmd(const UiCmd& cmd) noexcept;
    void drainCmdRingOnAudioThread() noexcept;
    void syncChangedParamsToBoard() noexcept;
    void sendParamToBoard(const virusclassic::ParamSpec& spec, int value, uint8_t activePart) noexcept;
    void handleIncomingMidiOnAudioThread(const juce::MidiBuffer& midi) noexcept;
    void trackHeldNote(int channel, int note, bool isOn) noexcept;
    void releaseTrackedNotesLocked(int channelOrNeg1) noexcept;
    void publishTelemetryOnAudioThread(uint64_t dAct, uint64_t dIdl, float hostCpuPct, int numSamples) noexcept;
    void applyEditBufferToApvts(const uint8_t data256[256], bool preserveLocked);
    void captureCurrentEditBuffer(uint8_t out256[256]) const;
    juce::MemoryBlock capturePatchOnlyState();
    void restorePatchOnlyState(const juce::MemoryBlock& data, bool preserveLocked);
    void reassertLockedParams();
    bool installBootedBoard(virusclassic::VirusClassicBoard&& fresh, const juce::String& label, bool bundled);

    juce::AudioProcessorValueTreeState apvts_;
    MidiCcMapping midiCc_;
    suite::ExtendedSettings extSettings_;
    suite::MtsEspClient mtsEsp_;
    suite::PatchBankManager patchManager_{ "OpenAM-VirusClassic" };
    suite::SafetyLimiter limiter_;
    suite::AbCompareSlots abSlots_;
    suite::StateUndoManager undo_;

    std::vector<const virusclassic::ParamSpec*> paramSpecList_;
    std::vector<std::atomic<float>*> paramRawList_;
    std::vector<int> lastSentParamVal_;
    std::vector<std::array<uint8_t, 256>> userPatches_;
    std::vector<juce::String> userPatchNames_;
    std::vector<juce::String> userPatchCats_;

    juce::AbstractFifo cmdFifo_{ kCmdRingCapacity };
    std::array<UiCmd, kCmdRingCapacity> cmdRing_{};

    mutable juce::SpinLock boardLock_;
    virusclassic::VirusClassicBoard board_;
    double sampleRate_ = 48000.0;
    std::array<float, kChunkSize> monoScratchR_{};
    std::array<float, kChunkSize> out2ScratchL_{};
    std::array<float, kChunkSize> out2ScratchR_{};
    std::array<float, kChunkSize> out3ScratchL_{};
    std::array<float, kChunkSize> out3ScratchR_{};
    std::array<float, kChunkSize> extScratchL_{};
    std::array<float, kChunkSize> extScratchR_{};
    // 5 Hz AC-coupling DC blocker modeling analog DAC output jacks (6 output channels).
    float dcR_ = 0.999345f;
    float dcX_[6]{};
    float dcY_[6]{};
    std::array<uint64_t, 16> activeNotesChLo_{};
    std::array<uint64_t, 16> activeNotesChHi_{};
    uint64_t prevDspInsns_ = 0;
    uint64_t prevDspIdle_ = 0;
    int telemetryDecim_ = 0;
    bool paramsInitialized_ = false;
    bool pendingReassertLocks_ = false;

    mutable juce::SpinLock telLock_;
    UiSnapshot publishedSnap_;
    std::array<float, kScopeSize> scopeRing_{};
    int scopeWritePos_ = 0;
    juce::String romSourceLabel_{ "Bundled OS 4.90 Build 061" };
    juce::String romSummary_{ "Bundled Access Virus Classic OS 4.90 Build 061 (CRC32 a202e443)" };
    juce::String customRomPath_;
    juce::String statusToast_;

    std::atomic<int> currentBank_{ 0 };
    std::atomic<int> currentProgram_{ 0 };
    std::atomic<bool> usingBundledRom_{ true };
    std::atomic<bool> snapshotFrozen_{ false };
    std::atomic<bool> inProgramSync_{ false };
    std::atomic<int> savedEditorW_{ kDefaultEditorW };
    std::atomic<int> savedEditorH_{ kDefaultEditorH };
    std::array<uint8_t, 256> savedEditBuffer_{};

    // Declared LAST per LastSessionState lifetime contract (destroyed first via shutdown()).
    suite::LastSessionState lastSession_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenAMVirusClassicProcessor)
};
