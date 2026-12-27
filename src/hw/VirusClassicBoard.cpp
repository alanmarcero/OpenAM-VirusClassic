/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-VirusClassic) */
#include "hw/VirusClassicBoard.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace virusclassic {

namespace {

inline float catmullRom(float y0, float y1, float y2, float y3, float t) {
    const float t2 = t * t;
    const float t3 = t2 * t;
    return 0.5f * ((2.0f * y1) +
                   (-y0 + y2) * t +
                   (2.0f * y0 - 5.0f * y1 + 4.0f * y2 - y3) * t2 +
                   (-y0 + 3.0f * y1 - 3.0f * y2 + y3) * t3);
}

inline float sanitizeExtInput(float s) noexcept {
    return std::isfinite(s) ? std::clamp(s, -1.0f, 1.0f) : 0.0f;
}

inline int32_t floatToInt24(float s) noexcept {
    if (!std::isfinite(s))
        return 0;
    const float clamped = std::clamp(s, -1.0f, 0.99999988f);
    return static_cast<int32_t>(clamped * 8388607.0f);
}

inline void formatLcdLine(const uint8_t* ddramRow, char out[17]) noexcept {
    for (size_t i = 0; i < 16; ++i) {
        const uint8_t ch = ddramRow[i];
        out[i] = (ch >= 0x20u && ch <= 0x7Eu) ? static_cast<char>(ch) : ' ';
    }
    out[16] = '\0';
}

inline float flushDenormal(float x) noexcept {
    return (std::abs(x) < 1e-24f) ? 0.0f : x;
}

} // namespace

std::string VirusClassicBoard::LcdState::line(int row) const {
    const size_t base = (row == 0) ? 0x00u : 0x40u;
    char buf[17];
    formatLcdLine(ddram.data() + base, buf);
    return std::string(buf, 16);
}

VirusClassicBoard::VirusClassicBoard()
    : sysRam(kSysRamSize, 0xFF),
      nvram(kNvramSize, 0xFF) {
    pots_.fill(128);
    // Start Master Volume near unity so cold boot is immediately audible.
    pots_[0] = 224;
    wireCallbacks();
    setHostSampleRate(hostSampleRate_);
    reset(false);
}

void VirusClassicBoard::wireCallbacks() {
    mcu.setCodeBus([this](uint16_t addr) -> uint8_t {
        if (!rom.valid || rom.flash.size() != VirusClassicRomImage::kFlashSize)
            return 0xFF;
        if (addr < 0x8000u)
            return rom.flash[addr];
        const uint32_t sector = (mcu.P5 >> 4) & 0x0Fu;
        return rom.flash[sector * VirusClassicRomImage::kSectorSize + (addr & 0x7FFFu)];
    });

    mcu.setXDataBus(
        [this](uint16_t addr) -> uint8_t {
            // HDI08 host port is mapped at 0x0400..0x0407 ONLY when P3.3 is active-low (0).
            if ((addr & 0xFFF8u) == 0x0400u && (mcu.P3 & 0x08u) == 0) {
                const uint8_t v = dsp.hostRead8(static_cast<uint8_t>(addr & 7u));
                hdi08Touched_ = true;
                mcu.setInt0Level(dsp.hostHreqActive());
                return v;
            }
            if (addr < 0x8000u)
                return sysRam[addr];
            const uint32_t bank = (mcu.P5 >> 4) & 3u;
            return nvram[bank * 0x8000u + (addr & 0x7FFFu)];
        },
        [this](uint16_t addr, uint8_t val) {
            if ((addr & 0xFFF8u) == 0x0400u && (mcu.P3 & 0x08u) == 0) {
                dsp.hostWrite8(static_cast<uint8_t>(addr & 7u), val);
                hdi08Touched_ = true;
                mcu.setInt0Level(dsp.hostHreqActive());
                return;
            }
            if (addr < 0x8000u) {
                sysRam[addr] = val;
                return;
            }
            const uint32_t bank = (mcu.P5 >> 4) & 3u;
            nvram[bank * 0x8000u + (addr & 0x7FFFu)] = val;
        });

    mcu.setPort1Callbacks(
        [this]() -> uint8_t {
            // HD44780 busy flag on P1.4 (D7) returns 0 (ready) when RW=1 (P1.6) and E=1 (P1.5).
            if ((mcu.P1 & 0x60u) == 0x60u)
                return 0xEFu;
            return 0xFFu;
        },
        [this](uint8_t val) { handleLcdPortWrite(val); });

    mcu.setPort3Callbacks(
        [this]() -> uint8_t {
            // /INT0 on P3.2 is driven active-low by DSP56362 HDI08 HREQ (polled by Sec0 0x4CEC).
            return dsp.hostHreqActive() ? 0xFBu : 0xFFu;
        },
        nullptr);

    mcu.setPort4Callbacks(
        [this]() -> uint8_t {
            const uint8_t row = mcu.P5 & 0x07u;
            return static_cast<uint8_t>(~switchRows_[row]);
        },
        [this](uint8_t val) {
            if (mcu.P5 & 0x08u)
                ledLatch_ = val;
        });

    mcu.setPort5Write([this](uint8_t val) { handleLedLatchPort5(val); });

    mcu.setAdcCallback([this](uint8_t ch) -> uint8_t {
        // Verified Sec0 0x5236 & 0x5C2A: P3.5 = mux bit 0, P3.4 = mux bit 1.
        const uint8_t mux = static_cast<uint8_t>(((mcu.P3 >> 5) & 1u) | (((mcu.P3 >> 4) & 1u) << 1));
        const size_t idx = (size_t(mux) << 3) | (ch & 7u);
        return pots_[idx & 31u];
    });

    mcu.setUartTxCallback([this](uint8_t byte) {
        if (midiOutFn_)
            midiOutFn_(byte);
    });
    const uint8_t* flashPtr = nullptr;
    if (rom.valid && rom.flash.size() == VirusClassicRomImage::kFlashSize)
        flashPtr = rom.flash.data();
    uint8_t* sysPtr = nullptr;
    if (sysRam.size() >= kSysRamSize)
        sysPtr = sysRam.data();
    uint8_t* nvPtr = nullptr;
    if (nvram.size() >= kNvramSize)
        nvPtr = nvram.data();
    mcu.setFastMemory(flashPtr, sysPtr, nvPtr);
}

void VirusClassicBoard::handleLcdPortWrite(uint8_t val) {
    const bool prevE = (lcd.prevP1 & 0x20u) != 0;
    const bool curE  = (val & 0x20u) != 0;
    lcd.prevP1 = val;
    if (!(prevE && !curE))
        return;
    if ((val & 0x40u) != 0)
        return;

    const bool isData = (val & 0x80u) != 0;
    const uint8_t nib = static_cast<uint8_t>((val >> 1) & 0x0Fu);

    if (!lcd.fourBitMode) {
        if (!isData && nib == 0x02u) {
            lcd.fourBitMode = true;
            lcd.highNibblePending = false;
            return;
        }
        if (!isData && nib == 0x03u)
            return;
        lcd.fourBitMode = true;
    }

    if (!lcd.highNibblePending) {
        lcd.highNibble = nib;
        lcd.highNibblePending = true;
        return;
    }
    lcd.highNibblePending = false;
    const uint8_t full = static_cast<uint8_t>((lcd.highNibble << 4) | nib);
    execLcdByte(full, isData);
}

void VirusClassicBoard::execLcdByte(uint8_t byte, bool isData) {
    if (isData) {
        if (lcd.inCgram) {
            lcd.cgram[lcd.cgramAddr & 0x3Fu] = byte;
            lcd.cgramAddr = static_cast<uint8_t>((lcd.cgramAddr + 1) & 0x3Fu);
            return;
        }
        lcd.ddram[lcd.ddramAddr & 0x7Fu] = byte;
        lcd.ddramAddr = static_cast<uint8_t>((lcd.ddramAddr + (lcd.increment ? 1 : 0x7F)) & 0x7Fu);
        return;
    }

    if (byte == 0x01u) {
        lcd.ddram.fill(0x20);
        lcd.ddramAddr = 0;
        lcd.inCgram = false;
        return;
    }
    if ((byte & 0xFEu) == 0x02u) {
        lcd.ddramAddr = 0;
        lcd.inCgram = false;
        return;
    }
    if ((byte & 0xFCu) == 0x04u) {
        lcd.increment = (byte & 0x02u) != 0;
        return;
    }
    if ((byte & 0xF8u) == 0x08u) {
        lcd.displayOn = (byte & 0x04u) != 0;
        lcd.cursorOn = (byte & 0x02u) != 0;
        lcd.blinkOn = (byte & 0x01u) != 0;
        return;
    }
    if ((byte & 0xC0u) == 0x40u) {
        lcd.cgramAddr = byte & 0x3Fu;
        lcd.inCgram = true;
        return;
    }
    if ((byte & 0x80u) != 0) {
        lcd.ddramAddr = byte & 0x7Fu;
        lcd.inCgram = false;
    }
}

void VirusClassicBoard::handleLedLatchPort5(uint8_t val) {
    const bool prevLatch = (prevP5_ & 0x08u) != 0;
    const bool curLatch  = (val & 0x08u) != 0;
    if (curLatch)
        ledLatch_ = mcu.P4;
    if (prevLatch && !curLatch)
        ledLatchFresh_ = true;
    const uint8_t col = val & 0x07u;
    if (!curLatch && ledLatchFresh_ && col < 7) {
        ledCols_[col] = ledLatch_;
        ledLatchFresh_ = false;
    }
    prevP5_ = val;
}

bool VirusClassicBoard::loadRom(const VirusClassicRomImage& image) {
    if (!image.valid || image.flash.size() != VirusClassicRomImage::kFlashSize)
        return false;
    rom = image;
    reset(false);
    return true;
}

void VirusClassicBoard::reset(bool preserveNvram) {
    mcu.reset();
    dsp.reset();
    lcd = LcdState{};
    lcd.ddram.fill(0x20);
    if (!preserveNvram) {
        // Leave sysRam[0x0000..0x23FF] = 0xFF while pre-seeding factory globals (0x2400..0x24FF <- Flash 0x08000)
        // and NVRAM Banks 1/2/3 (Multi / Bank A / Bank B) so cold boot skips interactive reset prompts
        // and loads A000 AutoBendBC into the active edit buffer and DSP.
        sysRam.assign(kSysRamSize, 0xFF);
        nvram.assign(kNvramSize, 0x00);
        if (rom.valid && rom.flash.size() == VirusClassicRomImage::kFlashSize) {
            std::memcpy(nvram.data() + 0x08000u, rom.flash.data() + 0x48000u, 0x8000u); // Bank 1: 128 Multis
            std::memcpy(nvram.data() + 0x10000u, rom.flash.data() + 0x50000u, 0x8000u); // Bank 2: RAM Bank A
            std::memcpy(nvram.data() + 0x18000u, rom.flash.data() + 0x58000u, 0x8000u); // Bank 3: RAM Bank B
            std::memcpy(sysRam.data() + 0x2400u, rom.flash.data() + 0x08000u, 0x0100u); // Factory globals + sentinel
            sysRam[0x7F02u] = 0x00u;
            sysRam[0x7F03u] = 0x00u;
            sysRam[0x7F2Au] = 0x00u;
            sysRam[0x7F2Bu] = 0x00u;
            sysRam[0x7F2Cu] = 0x00u;
            sysRam[0x7F2Du] = 0x00u;
        }
    }
    switchRows_.fill(0);
    ledCols_.fill(0);
    prevP5_ = 0xFF;
    ledLatch_ = 0;
    ledLatchFresh_ = false;
    resamplePhase_ = 0.0;
    mcuFracRem_ = 0;
    mcuOvershoot_ = 0;
    hdi08Touched_ = false;
    std::memset(hist_, 0, sizeof(hist_));
    std::memset(reconState_, 0, sizeof(reconState_));
    std::memset(inAaState_, 0, sizeof(inAaState_));
    std::memset(extInPrev_, 0, sizeof(extInPrev_));
    out2Active_ = false;
    out3Active_ = false;
    booted_ = false;
    const uint8_t* flashPtr = nullptr;
    if (rom.valid && rom.flash.size() == VirusClassicRomImage::kFlashSize)
        flashPtr = rom.flash.data();
    uint8_t* sysPtr = nullptr;
    if (sysRam.size() >= kSysRamSize)
        sysPtr = sysRam.data();
    uint8_t* nvPtr = nullptr;
    if (nvram.size() >= kNvramSize)
        nvPtr = nvram.data();
    mcu.setFastMemory(flashPtr, sysPtr, nvPtr);
}

void VirusClassicBoard::designButterworthLpf(double fc, double sampleRate, BiquadCoeff* out, int stages) noexcept {
    constexpr double kPi = 3.14159265358979323846;
    const double order = 2.0 * static_cast<double>(stages);
    const double w0 = 2.0 * kPi * fc / sampleRate;
    const double cw = std::cos(w0);
    const double sw = std::sin(w0);
    for (int s = 0; s < stages; ++s) {
        const double q = 1.0 / (2.0 * std::cos((2.0 * static_cast<double>(s) + 1.0) * kPi / (2.0 * order)));
        const double alpha = sw / (2.0 * q);
        const double invA0 = 1.0 / (1.0 + alpha);
        out[s].b0 = static_cast<float>(0.5 * (1.0 - cw) * invA0);
        out[s].b1 = static_cast<float>((1.0 - cw) * invA0);
        out[s].b2 = out[s].b0;
        out[s].a1 = static_cast<float>(-2.0 * cw * invA0);
        out[s].a2 = static_cast<float>((1.0 - alpha) * invA0);
    }
}

float VirusClassicBoard::applyBiquadCascade(float x, const BiquadCoeff* coeff, BiquadState* state, int stages) noexcept {
    float v = x;
    for (int s = 0; s < stages; ++s) {
        const auto& cf = coeff[s];
        auto& st = state[s];
        const float y = cf.b0 * v + st.z1;
        st.z1 = flushDenormal(cf.b1 * v - cf.a1 * y + st.z2);
        st.z2 = flushDenormal(cf.b2 * v - cf.a2 * y);
        v = y;
    }
    return v;
}

void VirusClassicBoard::setHostSampleRate(double sampleRate) {
    hostSampleRate_ = (sampleRate > 8000.0 && std::isfinite(sampleRate)) ? sampleRate : 48000.0;
    resampleStep_ = kNativeSampleRate / hostSampleRate_;
    unityRate_ = (std::abs(hostSampleRate_ - kNativeSampleRate) <= 1.0);
    reconEnabled_ = (hostSampleRate_ < kNativeSampleRate - 1.0);
    inAaEnabled_ = (hostSampleRate_ > kNativeSampleRate + 1.0);
    std::memset(reconState_, 0, sizeof(reconState_));
    std::memset(inAaState_, 0, sizeof(inAaState_));
    std::memset(extInPrev_, 0, sizeof(extInPrev_));
    out2Active_ = false;
    out3Active_ = false;
    if (reconEnabled_) {
        const double fc = std::clamp(0.45 * hostSampleRate_, 1000.0, 0.48 * kNativeSampleRate);
        designButterworthLpf(fc, kNativeSampleRate, reconCoeff_, kReconStages);
    }
    if (inAaEnabled_)
        designButterworthLpf(0.45 * kNativeSampleRate, hostSampleRate_, inAaCoeff_, kInAaStages);
}

void VirusClassicBoard::setPotRaw(int potIdx, uint8_t value0to255) {
    if (potIdx >= 0 && potIdx < 32)
        pots_[static_cast<size_t>(potIdx)] = value0to255;
}

uint8_t VirusClassicBoard::getPotRaw(int potIdx) const {
    if (potIdx >= 0 && potIdx < 32)
        return pots_[static_cast<size_t>(potIdx)];
    return 0;
}

void VirusClassicBoard::setSwitch(int switchIdx0to63, bool pressed) {
    if (switchIdx0to63 < 0 || switchIdx0to63 >= 64)
        return;
    const size_t row = static_cast<size_t>((switchIdx0to63 >> 3) & 7);
    const uint8_t mask = static_cast<uint8_t>(1u << (switchIdx0to63 & 7));
    switchRows_[row] = pressed ? static_cast<uint8_t>(switchRows_[row] | mask)
                               : static_cast<uint8_t>(switchRows_[row] & ~mask);
}

bool VirusClassicBoard::getSwitch(int switchIdx0to63) const {
    if (switchIdx0to63 < 0 || switchIdx0to63 >= 64)
        return false;
    const size_t row = static_cast<size_t>((switchIdx0to63 >> 3) & 7);
    const uint8_t mask = static_cast<uint8_t>(1u << (switchIdx0to63 & 7));
    return (switchRows_[row] & mask) != 0;
}

void VirusClassicBoard::pushMidiByte(uint8_t byte) {
    (void)mcu.queueUartRx(byte);
}

void VirusClassicBoard::pushMidiMessage(const uint8_t* bytes, size_t len) {
    if (!bytes || len == 0)
        return;
    // Reject whole message when it cannot fit so multi-byte MIDI/SysEx frames are never truncated.
    const size_t freeBytes = (Sab80c535::kUartQueueCap - 1u) - mcu.pendingRxCount();
    if (len > freeBytes) {
        mcu.uartRxDropped += static_cast<uint64_t>(len);
        return;
    }
    for (size_t i = 0; i < len; ++i)
        (void)mcu.queueUartRx(bytes[i]);
}

void VirusClassicBoard::stepOneNativeFrame(int32_t extInL, int32_t extInR, float out6[6]) {
    // 1 native audio frame at 46,875 Hz = 21.3333 SAB 80C535 machine cycles (64/3)
    // and ~2,160..2,304 DSP56362 instructions (108 MHz boot -> 100-101 MHz runtime).
    const uint32_t totalMcu = 21u + ((mcuFracRem_ + 1u >= 3u) ? 1u : 0u);
    mcuFracRem_ = (mcuFracRem_ + 1u) % 3u;

    const uint32_t halfMcu = totalMcu >> 1;
    const uint32_t remMcu  = totalMcu - halfMcu;
    const int dspPerHalf = ((dsp.pctl & 0xFFu) >= 0x68u || dsp.pctl == 0) ? 1152 : 1080;

    auto runInterleavedHalf = [&](uint32_t mcuBudget, bool isLeft, int32_t extSample) {
        dsp.beginEsaiSlot(isLeft, extSample);
        uint32_t mcuDone = mcuOvershoot_;
        int dspDone = 0;
        while (mcuDone < mcuBudget) {
            hdi08Touched_ = false;
            mcuDone += static_cast<uint32_t>(mcu.step());
            if (hdi08Touched_ && !dsp.hdi08.booting && dspDone < dspPerHalf) {
                const int slice = std::min(64, dspPerHalf - dspDone);
                dsp.runInstructions(slice);
                dspDone += slice;
                mcu.setInt0Level(dsp.hostHreqActive());
            }
        }
        mcuOvershoot_ = mcuDone - mcuBudget;
        if (!dsp.hdi08.booting && dspDone < dspPerHalf) {
            dsp.runInstructions(dspPerHalf - dspDone);
            mcu.setInt0Level(dsp.hostHreqActive());
        }
        dsp.latchEsaiTx(isLeft);
    };

    runInterleavedHalf(halfMcu, true, extInL);
    runInterleavedHalf(remMcu, false, extInR);

    constexpr float kScale = 1.0f / 8388608.0f;
    out6[0] = static_cast<float>(dsp.esai.out1[0]) * kScale;
    out6[1] = static_cast<float>(dsp.esai.out1[1]) * kScale;
    out6[2] = static_cast<float>(dsp.esai.out2[0]) * kScale;
    out6[3] = static_cast<float>(dsp.esai.out2[1]) * kScale;
    out6[4] = static_cast<float>(dsp.esai.out3[0]) * kScale;
    out6[5] = static_cast<float>(dsp.esai.out3[1]) * kScale;
}

bool VirusClassicBoard::boot(int maxMs) {
    if (!rom.valid)
        return false;

    const int framesPerMs = 47;
    float scratch[6]{};
    for (int ms = 0; ms < maxMs; ++ms) {
        for (int f = 0; f < framesPerMs; ++f)
            stepOneNativeFrame(0, 0, scratch);

        const std::string l0 = lcd.line(0);
        const std::string l1 = lcd.line(1);
        const auto isBankChar = [](char c) {
            return (c >= 'A' && c <= 'H') || (c >= 'a' && c <= 'h') || c == 'M' || c == 'm';
        };
        const bool hasPatchTitle = (l0.find("AutoBend") != std::string::npos) ||
                                   (l1.find("AutoBend") != std::string::npos) ||
                                   (l0.size() >= 6 && isBankChar(l0[2]) && l0[3] >= '0' && l0[3] <= '9') ||
                                   (l0.size() >= 4 && isBankChar(l0[0]) && l0[1] >= '0' && l0[1] <= '9' &&
                                    l0[2] >= '0' && l0[2] <= '9');
        if (!dsp.hdi08.booting && dsp.esai.txWriteCount > 64 && hasPatchTitle) {
            runMs(80);
            booted_ = true;
            return true;
        }
    }
    booted_ = (!dsp.hdi08.booting && dsp.esai.txWriteCount > 0);
    return booted_;
}

void VirusClassicBoard::runMs(int ms) {
    if (!rom.valid || ms <= 0)
        return;
    const long long frames = std::llround(double(ms) * kNativeSampleRate / 1000.0);
    float scratch[6]{};
    for (long long i = 0; i < frames; ++i)
        stepOneNativeFrame(0, 0, scratch);
}

void VirusClassicBoard::renderHostBlock(float* out1L, float* out1R,
                                        float* out2L, float* out2R,
                                        float* out3L, float* out3R,
                                        const float* extInL, const float* extInR,
                                        int numSamples) {
    if (numSamples <= 0)
        return;
    if (!rom.valid) {
        const size_t bytes = static_cast<size_t>(numSamples) * sizeof(float);
        if (out1L) std::memset(out1L, 0, bytes);
        if (out1R) std::memset(out1R, 0, bytes);
        if (out2L) std::memset(out2L, 0, bytes);
        if (out2R) std::memset(out2R, 0, bytes);
        if (out3L) std::memset(out3L, 0, bytes);
        if (out3R) std::memset(out3R, 0, bytes);
        return;
    }

    const bool wantOut2 = (out2L != nullptr || out2R != nullptr);
    const bool wantOut3 = (out3L != nullptr || out3R != nullptr);
    if (wantOut2 && !out2Active_) {
        std::memset(hist_[2], 0, sizeof(hist_[2]) * 2u);
        std::memset(reconState_[2], 0, sizeof(reconState_[2]) * 2u);
    }
    if (wantOut3 && !out3Active_) {
        std::memset(hist_[4], 0, sizeof(hist_[4]) * 2u);
        std::memset(reconState_[4], 0, sizeof(reconState_[4]) * 2u);
    }
    out2Active_ = wantOut2;
    out3Active_ = wantOut3;

    if (unityRate_) {
        for (int i = 0; i < numSamples; ++i) {
            const int32_t inL = extInL ? floatToInt24(extInL[i]) : 0;
            const int32_t inR = extInR ? floatToInt24(extInR[i]) : 0;
            float frame[6]{};
            stepOneNativeFrame(inL, inR, frame);
            for (int c = 0; c < 6; ++c) {
                if (c >= 2 && c <= 3 && !wantOut2)
                    continue;
                if (c >= 4 && !wantOut3)
                    continue;
                const float v = flushDenormal(frame[c]);
                hist_[c][0] = hist_[c][1];
                hist_[c][1] = hist_[c][2];
                hist_[c][2] = hist_[c][3];
                hist_[c][3] = v;
            }
            if (out1L) out1L[i] = hist_[0][3];
            if (out1R) out1R[i] = hist_[1][3];
            if (out2L) out2L[i] = hist_[2][3];
            if (out2R) out2R[i] = hist_[3][3];
            if (out3L) out3L[i] = hist_[4][3];
            if (out3R) out3R[i] = hist_[5][3];
        }
        return;
    }

    const bool doRecon = reconEnabled_;
    const bool doInAa = inAaEnabled_;
    const double invStep = 1.0 / resampleStep_;
    for (int i = 0; i < numSamples; ++i) {
        const float rawL = extInL ? sanitizeExtInput(extInL[i]) : 0.0f;
        const float rawR = extInR ? sanitizeExtInput(extInR[i]) : 0.0f;
        float filtL = rawL;
        if (doInAa && extInL)
            filtL = applyBiquadCascade(rawL, inAaCoeff_, inAaState_[0], kInAaStages);
        float filtR = rawR;
        if (doInAa && extInR)
            filtR = applyBiquadCascade(rawR, inAaCoeff_, inAaState_[1], kInAaStages);

        resamplePhase_ += resampleStep_;
        while (resamplePhase_ >= 1.0) {
            resamplePhase_ -= 1.0;
            float alpha = 0.0f;
            if (doInAa)
                alpha = std::clamp(static_cast<float>(resamplePhase_ * invStep), 0.0f, 1.0f);
            const int32_t inL = floatToInt24(doInAa ? (filtL + alpha * (extInPrev_[0] - filtL)) : filtL);
            const int32_t inR = floatToInt24(doInAa ? (filtR + alpha * (extInPrev_[1] - filtR)) : filtR);
            float frame[6]{};
            stepOneNativeFrame(inL, inR, frame);
            for (int c = 0; c < 6; ++c) {
                if (c >= 2 && c <= 3 && !wantOut2)
                    continue;
                if (c >= 4 && !wantOut3)
                    continue;
                float v = frame[c];
                if (doRecon)
                    v = applyBiquadCascade(frame[c], reconCoeff_, reconState_[c], kReconStages);
                hist_[c][0] = hist_[c][1];
                hist_[c][1] = hist_[c][2];
                hist_[c][2] = hist_[c][3];
                hist_[c][3] = flushDenormal(v);
            }
        }
        extInPrev_[0] = filtL;
        extInPrev_[1] = filtR;

        const float frac = static_cast<float>(resamplePhase_);
        if (out1L) out1L[i] = flushDenormal(catmullRom(hist_[0][0], hist_[0][1], hist_[0][2], hist_[0][3], frac));
        if (out1R) out1R[i] = flushDenormal(catmullRom(hist_[1][0], hist_[1][1], hist_[1][2], hist_[1][3], frac));
        if (out2L) out2L[i] = flushDenormal(catmullRom(hist_[2][0], hist_[2][1], hist_[2][2], hist_[2][3], frac));
        if (out2R) out2R[i] = flushDenormal(catmullRom(hist_[3][0], hist_[3][1], hist_[3][2], hist_[3][3], frac));
        if (out3L) out3L[i] = flushDenormal(catmullRom(hist_[4][0], hist_[4][1], hist_[4][2], hist_[4][3], frac));
        if (out3R) out3R[i] = flushDenormal(catmullRom(hist_[5][0], hist_[5][1], hist_[5][2], hist_[5][3], frac));
    }
}

bool VirusClassicBoard::readPresetBytes(int bankIdx0to8, int program0to127, uint8_t out256[256]) const {
    if (!out256 || bankIdx0to8 < 0 || bankIdx0to8 > 8 || program0to127 < 0 || program0to127 >= 128)
        return false;
    const size_t off = static_cast<size_t>(program0to127) * 256u;
    if (bankIdx0to8 == 0) {
        if (nvram.size() < 0x18000u) return false;
        std::memcpy(out256, nvram.data() + 0x10000u + off, 256u);
        return true;
    }
    if (bankIdx0to8 == 1) {
        if (nvram.size() < 0x20000u) return false;
        std::memcpy(out256, nvram.data() + 0x18000u + off, 256u);
        return true;
    }
    if (bankIdx0to8 == 8) {
        if (nvram.size() < 0x10000u) return false;
        std::memcpy(out256, nvram.data() + 0x08000u + off, 256u);
        return true;
    }
    if (!rom.valid || rom.flash.size() != VirusClassicRomImage::kFlashSize)
        return false;
    const size_t secBase = size_t(8 + bankIdx0to8) * VirusClassicRomImage::kSectorSize;
    std::memcpy(out256, rom.flash.data() + secBase + off, 256u);
    return true;
}

bool VirusClassicBoard::writePresetBytes(int bankIdx, int program0to127, const uint8_t in256[256]) {
    if (!in256 || program0to127 < 0 || program0to127 >= 128)
        return false;
    const size_t off = static_cast<size_t>(program0to127) * 256u;
    if (bankIdx == 0 && nvram.size() >= 0x18000u) {
        std::memcpy(nvram.data() + 0x10000u + off, in256, 256u);
        return true;
    }
    if (bankIdx == 1 && nvram.size() >= 0x20000u) {
        std::memcpy(nvram.data() + 0x18000u + off, in256, 256u);
        return true;
    }
    if (bankIdx == 8 && nvram.size() >= 0x10000u) {
        std::memcpy(nvram.data() + 0x08000u + off, in256, 256u);
        return true;
    }
    return false;
}

bool VirusClassicBoard::readEditBuffer(uint8_t out256[256]) const {
    if (!out256 || !booted_ || sysRam.size() < 256u)
        return false;
    std::memcpy(out256, sysRam.data(), 256u);
    return true;
}

void VirusClassicBoard::copyStateFrom(const VirusClassicBoard& src) {
    if (&src == this)
        return;
    const MidiOutFn savedMidiOut = midiOutFn_;
    rom = src.rom;
    mcu = src.mcu;
    dsp = src.dsp;
    lcd = src.lcd;
    sysRam = src.sysRam;
    nvram = src.nvram;
    setHostSampleRate(src.hostSampleRate_);
    resamplePhase_ = src.resamplePhase_;
    mcuFracRem_ = src.mcuFracRem_;
    mcuOvershoot_ = src.mcuOvershoot_;
    std::memcpy(hist_, src.hist_, sizeof(hist_));
    std::memcpy(reconState_, src.reconState_, sizeof(reconState_));
    std::memcpy(inAaState_, src.inAaState_, sizeof(inAaState_));
    std::memcpy(extInPrev_, src.extInPrev_, sizeof(extInPrev_));
    out2Active_ = src.out2Active_;
    out3Active_ = src.out3Active_;
    booted_ = src.booted_;
    pots_ = src.pots_;
    switchRows_ = src.switchRows_;
    ledCols_ = src.ledCols_;
    prevP5_ = src.prevP5_;
    ledLatch_ = src.ledLatch_;
    ledLatchFresh_ = src.ledLatchFresh_;
    hdi08Touched_ = false;
    midiOutFn_ = savedMidiOut;
    wireCallbacks();
}

const VirusClassicBoard& VirusClassicBoard::bundledBootedTemplate() {
    static const VirusClassicBoard kTemplate = []() {
        VirusClassicBoard b;
        VirusClassicRomImage img;
        if (VirusClassicRomLoader::loadBundledRom(img) && img.valid) {
            b.loadRom(img);
            b.boot(12000);
        }
        return b;
    }();
    return kTemplate;
}

std::vector<uint8_t> VirusClassicBoard::captureNvramState() const {
    if (nvram.size() < kNvramSize || sysRam.size() < kSysRamSize)
        return {};
    std::vector<uint8_t> blob(kNvramSize + kSysRamSize);
    std::memcpy(blob.data(), nvram.data(), kNvramSize);
    std::memcpy(blob.data() + kNvramSize, sysRam.data(), kSysRamSize);
    return blob;
}

bool VirusClassicBoard::restoreNvramState(const uint8_t* data, size_t size) {
    if (!data || nvram.size() < kNvramSize)
        return false;
    if (size == kNvramSize) {
        std::memcpy(nvram.data(), data, kNvramSize);
        return true;
    }
    if (size == kNvramSize + kSysRamSize && sysRam.size() >= kSysRamSize) {
        std::memcpy(nvram.data(), data, kNvramSize);
        std::memcpy(sysRam.data(), data + kNvramSize, kSysRamSize);
        return true;
    }
    return false;
}

VirusClassicBoard::Telemetry VirusClassicBoard::captureTelemetry() const {
    Telemetry t;
    formatLcdLine(lcd.ddram.data() + 0x00u, t.lcdLine0);
    formatLcdLine(lcd.ddram.data() + 0x40u, t.lcdLine1);
    std::memcpy(t.lcdRaw0, lcd.ddram.data() + 0x00u, 16);
    std::memcpy(t.lcdRaw1, lcd.ddram.data() + 0x40u, 16);
    std::memcpy(t.lcdCgram, lcd.cgram.data(), 64);
    t.hasLcdRaw = true;

    // Verified vcl_490 Sec0 0x51C4: TF0 ISR reads 7 LED column bytes from sysRam[0x7F6D + col * 10].
    uint64_t bits = 0;
    for (int col = 0; col < 7; ++col) {
        const size_t addr = 0x7F6Du + size_t(col) * 10u;
        const uint8_t b = (addr < sysRam.size()) ? sysRam[addr] : ledCols_[static_cast<size_t>(col)];
        bits |= (uint64_t(b) << (col * 8));
    }
    t.ledBits = bits;
    // Verified vcl_490: Timer 1 (TCPR1 -> GPIOD.0) = LFO 1 Rate LED; Timer 2 (TCPR2 -> GPIOD.1) = LFO 2 Rate LED.
    t.lfo1LedPwm = dsp.getTimerPwmDuty(1);
    t.lfo2LedPwm = dsp.getTimerPwmDuty(2);
    t.dspPc = dsp.pc;
    t.mcuPc = mcu.PC;
    t.dspInsns = dsp.totalInsns;
    t.dspIdleInsns = dsp.idleInsns;
    t.mcuCycles = mcu.totalCycles;
    t.unknownOps = dsp.unknownOpCount;
    t.esaiFrames = dsp.esaiFrameCount;
    // Verified vcl_490: X:$02DA9A holds the active voice loop count scanned by P:$00014D.
    const uint32_t vc = (dsp.extRam.size() > (0x02DA9Au - Dsp56362Virus::kExtBase))
                      ? dsp.extRam[0x02DA9Au - Dsp56362Virus::kExtBase]
                      : 0u;
    t.activeVoices = static_cast<uint8_t>(std::min<uint32_t>(vc, 24u));
    t.numBanks = mcu.iram[0x72];
    t.romValid = rom.valid;
    t.booted = booted_;
    return t;
}

} // namespace virusclassic
