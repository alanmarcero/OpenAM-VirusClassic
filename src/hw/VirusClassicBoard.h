/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-VirusClassic) */
#pragma once

#include "hw/Dsp56362Virus.h"
#include "hw/Sab80c535.h"
#include "hw/VirusClassicRomLoader.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace virusclassic {

// Complete Virus Classic hardware board:
// Siemens SAB 80C535-N (12 MHz) + Motorola DSP56362 (108 MHz boot / 100-101 MHz runtime)
// + 512 KB AM29F040 Flash + 32 KB system RAM + 128 KB battery-backed SRAM (4 x 32 KB banks)
// + 4-bit HD44780/LM16255 2x16 LCD + 4x8 switch matrix (30 switches) + 7x8 LED matrix (51 LEDs)
// + 2 continuous-PWM Timer 1/2 GPIOD LFO Rate LEDs + 4x8 ADC pot mux (32 pots)
// + 46,875 Hz native audio -> host rate Catmull-Rom cubic resampler.
class VirusClassicBoard {
public:
    static constexpr double kNativeSampleRate = 46875.0; // 12 MHz / 256
    static constexpr size_t kSysRamSize       = 32768;
    static constexpr size_t kNvramSize        = 131072;  // 4 x 32 KB SRAM banks

    struct LcdState {
        std::array<uint8_t, 128> ddram{};
        std::array<uint8_t, 64>  cgram{};
        uint8_t ddramAddr = 0;
        uint8_t cgramAddr = 0;
        bool inCgram = false;
        bool fourBitMode = true;
        bool highNibblePending = false;
        uint8_t highNibble = 0;
        uint8_t prevP1 = 0xFF;
        bool displayOn = true;
        bool cursorOn = false;
        bool blinkOn = false;
        bool increment = true;

        std::string line(int row) const;
    };

    struct Telemetry {
        char lcdLine0[17]{};
        char lcdLine1[17]{};
        uint8_t lcdRaw0[16]{};
        uint8_t lcdRaw1[16]{};
        uint8_t lcdCgram[64]{};
        bool hasLcdRaw = false;
        uint64_t ledBits = 0;       // 56 bits = 7 cols x 8 bits (51 active yellow matrix LEDs)
        float lfo1LedPwm = 0.0f;    // Continuous DSP Timer 1 (TCPR1 / GPIOD.0) PWM
        float lfo2LedPwm = 0.0f;    // Continuous DSP Timer 2 (TCPR2 / GPIOD.1) PWM
        uint32_t dspPc = 0;
        uint16_t mcuPc = 0;
        uint64_t dspInsns = 0;
        uint64_t dspIdleInsns = 0;
        uint64_t mcuCycles = 0;
        uint32_t unknownOps = 0;
        uint32_t esaiFrames = 0;
        uint8_t activeVoices = 0;
        uint8_t numBanks = 0;       // mcu.iram[0x72]: 8 in 1,024-patch OS 4.90 mode
        bool romValid = false;
        bool booted = false;
    };

    using MidiOutFn = std::function<void(uint8_t byte)>;

    VirusClassicBoard();

    bool loadRom(const VirusClassicRomImage& image);
    void reset(bool preserveNvram = true);
    bool boot(int maxMs = 12000);
    // Copy complete booted silicon state from another instance and re-wire bus callbacks.
    void copyStateFrom(const VirusClassicBoard& src);
    // Lazy once-per-process cold-booted board on the bundled OS 4.90 ROM for fast plugin instantiation.
    static const VirusClassicBoard& bundledBootedTemplate();

    void setHostSampleRate(double sampleRate);
    double getHostSampleRate() const { return hostSampleRate_; }
    void setMidiOutCallback(MidiOutFn fn) { midiOutFn_ = std::move(fn); }
    void setTurboMidi(bool turbo) { mcu.setTurboMidi(turbo); }

    // Panel inputs (32 analog pots 0..255, 30 matrix switches across slots 0..31)
    void setPotRaw(int potIdx, uint8_t value0to255);
    uint8_t getPotRaw(int potIdx) const;
    void setSwitch(int switchIdx0to63, bool pressed);
    bool getSwitch(int switchIdx0to63) const;

    // MIDI In (31,250 baud UART into SAB 80C535)
    void pushMidiByte(uint8_t byte);
    void pushMidiMessage(const uint8_t* bytes, size_t len);

    // Run native emulation for `ms` milliseconds.
    void runMs(int ms);

    // Render `numSamples` stereo frames at host sample rate (OUT 1 main + optional OUT 2/3 & EXT IN).
    void renderHostBlock(float* out1L, float* out1R,
                         float* out2L, float* out2R,
                         float* out3L, float* out3R,
                         const float* extInL, const float* extInR,
                         int numSamples);

    // Read any of the 1,024 Single presets (bank 0..7 = A..H, prog 0..127) or 128 Multi presets (bank 8).
    bool readPresetBytes(int bankIdx0to8, int program0to127, uint8_t out256[256]) const;
    // Write a 256-byte Single into RAM Bank A (0), RAM Bank B (1), or Multi RAM (8).
    bool writePresetBytes(int bankIdx, int program0to127, const uint8_t in256[256]);
    // Read the live Single edit buffer (sysRam[0..255]).
    bool readEditBuffer(uint8_t out256[256]) const;

    // Battery-backed SRAM persistence (128 KB NVRAM + 32 KB system/global RAM).
    std::vector<uint8_t> captureNvramState() const;
    bool restoreNvramState(const uint8_t* data, size_t size);

    Telemetry captureTelemetry() const;
    bool isBooted() const { return booted_; }

    VirusClassicRomImage rom;
    Sab80c535 mcu;
    Dsp56362Virus dsp;
    LcdState lcd;
    std::vector<uint8_t> sysRam; // 32 KB (0x0000..0x7FFF)
    std::vector<uint8_t> nvram;  // 128 KB (4 x 32 KB SRAM banks at 0x8000..0xFFFF)

private:
    void wireCallbacks();
    void handleLcdPortWrite(uint8_t val);
    void execLcdByte(uint8_t byte, bool isData);
    void handleLedLatchPort5(uint8_t val);
    void stepOneNativeFrame(int32_t extInL, int32_t extInR, float out6[6]);

    double hostSampleRate_ = 48000.0;
    double resampleStep_ = kNativeSampleRate / 48000.0;
    double resamplePhase_ = 0.0;
    uint32_t mcuFracRem_ = 0;
    uint32_t mcuOvershoot_ = 0;

    // 4-point history per channel for zero-alloc Catmull-Rom cubic resampling
    // plus cascaded Butterworth LPFs for output reconstruction and EXT IN anti-aliasing.
    struct BiquadCoeff {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
    };
    struct BiquadState {
        float z1 = 0.0f, z2 = 0.0f;
    };
    static constexpr int kReconStages = 2; // 4th-order Butterworth output reconstruction LPF
    static constexpr int kInAaStages  = 4; // 8th-order Butterworth EXT IN anti-aliasing LPF
    static void designButterworthLpf(double fc, double sampleRate, BiquadCoeff* out, int stages) noexcept;
    static float applyBiquadCascade(float x, const BiquadCoeff* coeff, BiquadState* state, int stages) noexcept;
    BiquadCoeff reconCoeff_[kReconStages]{};
    BiquadState reconState_[6][kReconStages]{};
    BiquadCoeff inAaCoeff_[kInAaStages]{};
    BiquadState inAaState_[2][kInAaStages]{};
    float extInPrev_[2]{};
    bool reconEnabled_ = false;
    bool inAaEnabled_ = false;
    bool unityRate_ = false;
    bool out2Active_ = false;
    bool out3Active_ = false;
    float hist_[6][4]{};
    bool booted_ = false;

    std::array<uint8_t, 32> pots_{};
    std::array<uint8_t, 8> switchRows_{};
    std::array<uint8_t, 7> ledCols_{};
    uint8_t prevP5_ = 0xFF;
    uint8_t ledLatch_ = 0;
    bool ledLatchFresh_ = false;
    bool hdi08Touched_ = false;
    MidiOutFn midiOutFn_;
};

} // namespace virusclassic
