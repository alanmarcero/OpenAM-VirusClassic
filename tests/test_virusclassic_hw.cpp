/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-VirusClassic) */
#include "hw/VirusClassicBoard.h"
#include "hw/VirusClassicHwMap.h"
#include "hw/VirusClassicRomLoader.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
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

double measureDftMag(const std::vector<float>& buf, int s0, int s1, double sr, double freqHz) {
    const int n = s1 - s0;
    if (n < 256 || s0 < 0 || s1 > static_cast<int>(buf.size()))
        return 0.0;
    constexpr double kTwoPi = 6.283185307179586476925286766559;
    double re = 0.0, im = 0.0;
    const double w = kTwoPi * freqHz / sr;
    const double invN = kTwoPi / double(n - 1);
    for (int i = 0; i < n; ++i) {
        const double win = 0.5 * (1.0 - std::cos(invN * i));
        const double x = double(buf[static_cast<size_t>(s0 + i)]) * win;
        re += x * std::cos(w * i);
        im -= x * std::sin(w * i);
    }
    return 2.0 * std::hypot(re, im) / (double(n) * 0.5);
}

double measureDftPeakHz(const std::vector<float>& buf, int s0, int s1, double sr, double targetHz) {
    const int n = s1 - s0;
    if (n < 256 || s0 < 0 || s1 > static_cast<int>(buf.size()))
        return 0.0;
    constexpr double kTwoPi = 6.283185307179586476925286766559;
    auto mag = [&](double f) {
        double re = 0.0, im = 0.0;
        const double w = kTwoPi * f / sr;
        const double invN = kTwoPi / double(n - 1);
        for (int i = 0; i < n; ++i) {
            const double win = 0.5 * (1.0 - std::cos(invN * i));
            const double x = double(buf[static_cast<size_t>(s0 + i)]) * win;
            re += x * std::cos(w * i);
            im -= x * std::sin(w * i);
        }
        return std::hypot(re, im);
    };
    double bestF = targetHz, bestM = -1.0;
    for (double f = targetHz - 5.0; f <= targetHz + 5.0; f += 0.25) {
        const double m = mag(f);
        if (m > bestM) { bestM = m; bestF = f; }
    }
    const double center = bestF;
    for (double f = center - 0.30; f <= center + 0.30; f += 0.005) {
        const double m = mag(f);
        if (m > bestM) { bestM = m; bestF = f; }
    }
    return bestF;
}

void sendProgramChange(virusclassic::VirusClassicBoard& board, uint8_t bank0to7, uint8_t prog0to127) {
    const uint8_t msg[5] = { 0xB0u, 0x20u, bank0to7, 0xC0u, prog0to127 };
    board.pushMidiMessage(msg, 5);
}

void testSiliconPrimitives() {
    // 1. SAB 80C535 256-byte IRAM stack above 0x7F
    virusclassic::Sab80c535 cpu;
    static const uint8_t prog[] = {
        0x75, 0x81, 0x7F, // MOV SP, #0x7F
        0x12, 0x00, 0x08, // LCALL 0x0008
        0x80, 0xFE,       // SJMP $
        0x74, 0x5A,       // MOV A, #0x5A
        0x22              // RET
    };
    cpu.setCodeBus([](uint16_t a) { return (a < sizeof(prog)) ? prog[a] : 0x00; });
    for (int i = 0; i < 6; ++i) cpu.step();
    check(cpu.ACC == 0x5Au && cpu.PC == 0x0006u && cpu.SP == 0x7Fu,
          "SAB 80C535 256-byte IRAM stack (SP=0x7F -> 0x80/0x81) works");

    // 2. DSP56362 unified SRAM, PFLUSHUN/DEBUG no-ops, and non-inverted TCPR PWM polarity
    virusclassic::Dsp56362Virus dsp;
    dsp.writeX(0x029000u, 0xABCDEFu);
    check(dsp.readP(0x029000u) == 0xABCDEFu && dsp.readY(0x029000u) == 0xABCDEFu,
          "DSP56362 unified 128K SRAM ($020000..$03FFFF) shared across P/X/Y");
    dsp.hdi08.booting = false;
    dsp.writeP(0x0100u, 0x000002u); // PFLUSHUN
    dsp.writeP(0x0101u, 0x000200u); // DEBUG
    dsp.pc = 0x0100u;
    dsp.runInstructions(2);
    check(dsp.unknownOpCount == 0 && dsp.pc == 0x0102u,
          "DSP56362 PFLUSHUN (0x000002) and DEBUG (0x000200) execute cleanly");

    dsp.timers[1].tcsr = 0x001277u;
    dsp.timers[1].tcpr = 0xFFFFFFu;
    check(dsp.getTimerPwmDuty(1) < 0.001f, "TCPR = 0xFFFFFF maps to 0% LED brightness");
    dsp.timers[1].tcpr = 0xFFE000u;
    check(dsp.getTimerPwmDuty(1) > 0.999f, "TCPR = 0xFFE000 maps to 100% LED brightness");

    // Regression: SAB 80C535 JBC RI -> MOV A, SBUF in turboMidi must not clobber SBUF_rx
    {
        virusclassic::Sab80c535 u;
        static const uint8_t uprog[] = {
            0x78, 0x30,             // 00: MOV R0, #0x30
            0x75, 0x98, 0x50,       // 02: MOV SCON, #0x50 (REN=1)
            0x75, 0xA8, 0x90,       // 05: MOV IEN0, #0x90 (EA|ES)
            0x80, 0xFE,             // 08: SJMP $
            0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, // 0A..22
            0xC0, 0xD0, 0xC0, 0xE0, 0xC0, 0x82, 0xC0, 0x83, 0xC0, 0xF0, // 23..2C
            0x10, 0x98, 0x0B,       // 2D: JBC RI, +0x0B -> 0x3B
            0xD0, 0xF0, 0xD0, 0x83, 0xD0, 0x82, 0xD0, 0xE0, 0xD0, 0xD0, 0x32, // 30..3A RETI
            0xE5, 0x99,             // 3B: MOV A, SBUF
            0xF6,                   // 3D: MOV @R0, A
            0x08,                   // 3E: INC R0
            0x80, 0xEF              // 3F: SJMP 0x30
        };
        u.setCodeBus([](uint16_t a) { return (a < sizeof(uprog)) ? uprog[a] : 0x00; });
        u.setTurboMidi(true);
        u.queueUartRx(0x90);
        u.queueUartRx(0x3C);
        u.queueUartRx(0x7F);
        for (int i = 0; i < 400; ++i) u.step();
        check(u.iram[0x30] == 0x90 && u.iram[0x31] == 0x3C && u.iram[0x32] == 0x7F,
              "SAB 80C535 turboMidi preserves unread SBUF_rx across JBC RI -> MOV A, SBUF");
    }

    // Regression: DSP56362 REG_A2 sign-extension, MOVE L:$10, A10 preserves A2, SR_S1 limiting, unloaded ROM zero-fill
    {
        virusclassic::Dsp56362Virus d;
        d.hdi08.booting = false;
        d.a = static_cast<int64_t>(~0ULL << 48); // A2 = 0xFF
        d.writeP(0, 0x200000u | (0x0Au << 13) | (0x04u << 8)); // MOVE A2, X0
        d.pc = 0;
        d.runInstructions(1);
        check(d.x0 == 0xFFFFFFu, "DSP56362 REG_A2 sign-extends 8-bit extension to 24 bits");

        d.a = static_cast<int64_t>(~0ULL << 48);
        d.writeX(0x10, 0x123456u);
        d.writeY(0x10, 0x789ABCu);
        d.writeP(1, 0x409000u); // MOVE L:$10, A10
        d.pc = 1;
        d.runInstructions(1);
        const bool a10Ok = (((d.a >> 48) & 0xFF) == 0xFF) &&
                           (((d.a >> 24) & 0xFFFFFF) == 0x123456) &&
                           ((d.a & 0xFFFFFF) == 0x789ABC);
        check(a10Ok, "DSP56362 MOVE L:$10, A10 preserves A2 extension byte");

        d.sr |= virusclassic::Dsp56362Virus::SR_S1;
        d.a = 0x0040000000000000LL;
        d.writeP(2, 0x200000u | (0x0Eu << 13) | (0x04u << 8)); // MOVE A, X0
        d.pc = 2;
        d.runInstructions(1);
        check(d.x0 == 0x7FFFFFu && (d.sr & virusclassic::Dsp56362Virus::SR_L) != 0,
              "DSP56362 SR_S1 scale-up saturates +0x40000000000000 to +0x7FFFFF without sign flip");

        // RND and MACR 56-bit overflow must set V and sticky L
        d.sr = 0x0300u;
        d.a = 0x007FFFFFFFFFFFFELL;
        d.writeP(3, 0x200011u); // RND A
        d.pc = 3;
        d.step();
        const bool rndStepOk = (d.a == -0x0080000000000000LL) &&
                               ((d.sr & (virusclassic::Dsp56362Virus::SR_V | virusclassic::Dsp56362Virus::SR_L)) ==
                                (virusclassic::Dsp56362Virus::SR_V | virusclassic::Dsp56362Virus::SR_L));
        d.sr = 0x0300u;
        d.a = 0x007FFFFFFFFFFFFELL;
        d.x0 = 0x7FFFFFu;
        d.writeP(4, 0x200083u); // MACR +X0, X0, A
        d.pc = 4;
        d.runInstructions(1);
        const bool macrRunOk = ((d.sr & (virusclassic::Dsp56362Virus::SR_V | virusclassic::Dsp56362Virus::SR_L)) ==
                                (virusclassic::Dsp56362Virus::SR_V | virusclassic::Dsp56362Virus::SR_L));
        check(rndStepOk && macrRunOk, "DSP56362 RND and MACR set V|L on 56-bit overflow");

        // Wave 2C regressions: NN/NR, CMPM -2^55, ADC src=-1 C=1, DIV neg divisor, S0/S1 RND
        bool nnNrOk = true;
        d.writeP(5, 0x0E4050u); // JNN $50
        d.writeP(6, 0x0EC050u); // JNR $50
        for (int mask = 0; mask < 8; ++mask) {
            const uint32_t ccr = ((mask & 1) ? virusclassic::Dsp56362Virus::SR_Z : 0u)
                               | ((mask & 2) ? virusclassic::Dsp56362Virus::SR_U : 0u)
                               | ((mask & 4) ? virusclassic::Dsp56362Virus::SR_E : 0u);
            const bool nr = (mask & 1) || (!(mask & 2) && !(mask & 4));
            d.sr = 0x0300u | ccr; d.pc = 5; d.runInstructions(1); if ((d.pc == 0x50u) != !nr) nnNrOk = false;
            d.sr = 0x0300u | ccr; d.pc = 6; d.runInstructions(1); if ((d.pc == 0x50u) != nr) nnNrOk = false;
        }
        check(nnNrOk, "DSP56362 NN/NR condition codes match DSP56300FM");
        d.writeP(7, 0x200007u); d.a = -0x0080000000000000LL; d.b = 0; d.sr = 0x0300u; d.pc = 7; d.step();
        check((d.sr & (virusclassic::Dsp56362Virus::SR_V | virusclassic::Dsp56362Virus::SR_L)) == (virusclassic::Dsp56362Virus::SR_V | virusclassic::Dsp56362Virus::SR_L), "DSP56362 CMPM -2^55 sets V|L");
        d.writeP(8, 0x200021u); d.a = 0x1000000LL; d.x1 = 0xFFFFFFu; d.x0 = 0xFFFFFFu; d.sr = 0x0301u; d.pc = 8; d.step();
        check((d.sr & virusclassic::Dsp56362Virus::SR_C) != 0u, "DSP56362 ADC sets carry when X=-1, C=1");
        d.writeP(9, 0x018040u); d.a = 0x00100000000000LL; d.x0 = 0xA00000u; d.sr = 0x0300u; d.pc = 9; d.step();
        check((d.sr & virusclassic::Dsp56362Virus::SR_C) == 0u, "DSP56362 DIV clears C when result bit 55 is set");
        d.a = 0x00000001000000LL; d.sr = 0x0300u | virusclassic::Dsp56362Virus::SR_S0; d.pc = 3; d.step();
        const bool rndS0 = (d.a == 0);
        d.a = 0x00000000500000LL; d.sr = 0x0300u | virusclassic::Dsp56362Virus::SR_S1; d.pc = 3; d.step();
        check(rndS0 && d.a == 0x00000000800000LL, "DSP56362 RND respects SR_S0/SR_S1");

        // EXTRACT sign-extends beyond bit 55 when offset + width > 56
        d.writeP(0x134, 0x0C1801u); // EXTRACT #CO, A, B
        d.writeP(0x135, (42u << 12) | 52u);
        d.a = static_cast<int64_t>(0xFFD3462A3BFAC261ULL << 8) >> 8;
        d.b = 0; d.sr = 0x0300u; d.pc = 0x134; d.step();
        check(d.b == -3LL, "DSP56362 EXTRACT sign-extends across bit 55 when offset+width > 56");

        // Wave 3B regressions: MOVE A, L:$10 48-bit saturation; E/U under SR_S0/SR_S1
        d.writeP(0x144, 0x481000u); d.writeP(0x145, 0x000000u);
        d.a = 0x0123456789ABCDELL; d.sr = 0x0300u; d.pc = 0x144; d.runInstructions(1);
        const bool lPos = (d.readX(0x10) == 0x7FFFFFu && d.readY(0x10) == 0xFFFFFFu && (d.sr & virusclassic::Dsp56362Virus::SR_L) != 0u);
        d.a = -0x0123456789ABCDELL; d.sr = 0x0300u; d.pc = 0x144; d.step();
        const bool lNeg = (d.readX(0x10) == 0x800000u && d.readY(0x10) == 0x000000u && (d.sr & virusclassic::Dsp56362Virus::SR_L) != 0u);
        check(lPos && lNeg, "DSP56362 MOVE A, L:$10 performs 48-bit saturation on overflow");
        d.writeP(0x146, 0x200003u); d.writeP(0x147, 0x000000u);
        d.a = 1LL << 46; d.sr = 0x0300u | virusclassic::Dsp56362Virus::SR_S0; d.pc = 0x146; d.runInstructions(1);
        const bool euS0 = (d.sr & (virusclassic::Dsp56362Virus::SR_E | virusclassic::Dsp56362Virus::SR_U)) == virusclassic::Dsp56362Virus::SR_U;
        d.a = 1LL << 46; d.sr = 0x0300u | virusclassic::Dsp56362Virus::SR_S1; d.pc = 0x146; d.step();
        const bool euS1 = (d.sr & (virusclassic::Dsp56362Virus::SR_E | virusclassic::Dsp56362Virus::SR_U)) == virusclassic::Dsp56362Virus::SR_E;
        check(euS0 && euS1, "DSP56362 E/U flags shift with SR_S0/SR_S1 scaling modes");

        // Wave 4A regression: ADDL/SUBL intermediate left-shift overflow sets V|L
        d.writeP(0x148, 0x200012u); d.writeP(0x149, 0x000000u); // ADDL B, A
        d.writeP(0x14A, 0x200016u); d.writeP(0x14B, 0x000000u); // SUBL B, A
        d.a = 0x0040000000000000LL; d.b = 0; d.sr = 0x0300u; d.pc = 0x148; d.step();
        const bool addlStep = (d.a == -0x0080000000000000LL) &&
            ((d.sr & (virusclassic::Dsp56362Virus::SR_V | virusclassic::Dsp56362Virus::SR_L)) == (virusclassic::Dsp56362Virus::SR_V | virusclassic::Dsp56362Virus::SR_L));
        d.a = 0x0040000000000000LL; d.b = 0; d.sr = 0x0300u; d.pc = 0x148; d.runInstructions(1);
        const bool addlRun = (d.a == -0x0080000000000000LL) &&
            ((d.sr & (virusclassic::Dsp56362Virus::SR_V | virusclassic::Dsp56362Virus::SR_L)) == (virusclassic::Dsp56362Virus::SR_V | virusclassic::Dsp56362Virus::SR_L));
        d.a = -0x0040000000000001LL; d.b = 0; d.sr = 0x0300u; d.pc = 0x14A; d.runInstructions(1);
        const bool sublRun = ((d.sr & (virusclassic::Dsp56362Virus::SR_V | virusclassic::Dsp56362Virus::SR_L)) == (virusclassic::Dsp56362Virus::SR_V | virusclassic::Dsp56362Virus::SR_L));
        check(addlStep && addlRun && sublRun, "DSP56362 ADDL/SUBL set V|L on intermediate left-shift overflow");

        // Sab80c535 ORL/ANL C, bit must always fetch operand byte (no short-circuit)
        uint8_t scRom[8] = { 0x72, 0x00, 0x82, 0x00, 0xA0, 0x00, 0xB0, 0x00 };
        virusclassic::Sab80c535 sc;
        sc.setCodeBus([&](uint16_t addr) { return scRom[addr & 7]; });
        sc.reset(); sc.PC = 0; sc.PSW = 0x80; sc.step(); const bool pc1 = (sc.PC == 2);
        sc.PSW = 0x00; sc.step(); const bool pc2 = (sc.PC == 4);
        sc.PSW = 0x80; sc.step(); const bool pc3 = (sc.PC == 6);
        sc.PSW = 0x00; sc.step(); const bool pc4 = (sc.PC == 8);
        check(pc1 && pc2 && pc3 && pc4, "Sab80c535 ORL/ANL C, bit always consumes operand byte");

        virusclassic::VirusClassicBoard empty;
        float z[4] = { 1.0f, -2.0f, 3.0f, -4.0f };
        empty.renderHostBlock(z, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, 0);
        empty.renderHostBlock(z, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, -3);
        empty.renderHostBlock(z, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, 4);
        check(z[0] == 0.0f && z[1] == 0.0f && z[2] == 0.0f && z[3] == 0.0f,
              "VirusClassicBoard::renderHostBlock zero-fills without ROM and guards non-positive counts");

        // Regression: timerHalfTick 64-bit wrap across 0xFFFFFFFF does not stall or lose ticks.
        d.reset(); d.hdi08.booting = false;
        d.timers[0].tcsr = 0x01u;
        d.timers[0].tcr = 100u;
        d.timerHalfTick = 0xFFFFFFFFULL;
        d.halted = true;
        d.runInstructions(10);
        check(d.timerHalfTick == 0x100000009ULL && d.timers[0].tcr == 105u,
              "DSP56362 timerHalfTick wraps across 0xFFFFFFFF without stall (odd start)");
        d.timers[0].tcr = 200u;
        d.timerHalfTick = 0xFFFFFFFEULL;
        d.runInstructions(10);
        check(d.timerHalfTick == 0x100000008ULL && d.timers[0].tcr == 205u,
              "DSP56362 timerHalfTick wraps across 0xFFFFFFFE without stall (even start)");

        // Regression: halted-state timer continues advancing across compare match when TCIE=0.
        d.reset(); d.hdi08.booting = false;
        d.timers[0].tcsr = 0x01u;
        d.timers[0].tcr = 0u;
        d.timers[0].tcpr = 10u;
        d.halted = true;
        d.runInstructions(100);
        check(d.timers[0].tcr == 50u && (d.timers[0].tcsr & (1u << 21)) != 0u,
              "DSP56362 halted timer progresses past compare with TCIE=0");

        // VC-P1-03: DSP56362 Triple Timer TCSR bit 21 (0x200000) is TCF and bit 20 (0x100000) is TOF.
        bool timerBitsOk = true;
        for (int ti = 0; ti < 3; ++ti) {
            const uint32_t base = 0xFFFF8Cu - static_cast<uint32_t>(ti) * 4u;
            const uint32_t tcprAddr = base + 1u;
            const uint32_t tlrAddr  = base + 2u;
            const uint32_t tcsrAddr = base + 3u;
            d.reset();
            d.hdi08.booting = false;
            d.halted = true;
            d.writeX(tlrAddr, 0xFFFFFCu);
            d.writeX(tcprAddr, 0xFFFFFEu);
            d.writeX(tcsrAddr, 0x000007u); // TCIE | TOIE | TE
            d.runInstructions(4);          // 2 ticks: 0xFFFFFC -> 0xFFFFFE (compare)
            const uint32_t sCmp = d.readX(tcsrAddr);
            const auto& t = d.timers[static_cast<size_t>(ti)];
            timerBitsOk = timerBitsOk &&
                          (sCmp & 0x200000u) != 0u && (sCmp & 0x100000u) == 0u &&
                          t.cmpIrqPending && !t.ovfIrqPending;
            d.runInstructions(4);          // 2 ticks: 0xFFFFFE -> 0x000000 (overflow)
            const uint32_t sOvf = d.readX(tcsrAddr);
            timerBitsOk = timerBitsOk &&
                          (sOvf & 0x200000u) != 0u && (sOvf & 0x100000u) != 0u &&
                          t.cmpIrqPending && t.ovfIrqPending;
            d.writeX(tcsrAddr, 0x200007u); // W1C TCF only
            const uint32_t sClrCmp = d.readX(tcsrAddr);
            timerBitsOk = timerBitsOk &&
                          (sClrCmp & 0x200000u) == 0u && (sClrCmp & 0x100000u) != 0u &&
                          !t.cmpIrqPending && t.ovfIrqPending;
            d.writeX(tcsrAddr, 0x100007u); // W1C TOF only
            const uint32_t sClrOvf = d.readX(tcsrAddr);
            timerBitsOk = timerBitsOk &&
                          (sClrOvf & 0x200000u) == 0u && (sClrOvf & 0x100000u) == 0u &&
                          !t.cmpIrqPending && !t.ovfIrqPending;
        }
        check(timerBitsOk, "DSP56362 Timer 0/1/2 TCSR uses bit 21 for TCF and bit 20 for TOF with W1C");

        // Regression: DO/DOR/REP use 24-bit LC in native mode and 16-bit LC when SR.SC (bit 13) is set.
        auto checkLc = [&](uint32_t w0, uint32_t w1, uint32_t x0Val, bool scMode) {
            d.reset(); d.hdi08.booting = false;
            d.writeP(0x100, w0); d.writeP(0x101, w1);
            d.writeP(0x102, 0u); d.writeP(0x103, 0u);
            d.x0 = x0Val;
            d.sr = scMode ? (0x0300u | (1u << 13)) : 0x0300u;
            d.pc = 0x100;
            d.runInstructions(1);
            return d.lc;
        };
        check(checkLc(0x06C420u, 0u, 0x010002u, false) == 0x010002u &&
                  checkLc(0x06C420u, 0u, 0x010002u, true) == 0x000002u &&
                  checkLc(0x06C400u, 0x103u, 0x010005u, false) == 0x010005u &&
                  checkLc(0x06C400u, 0x103u, 0x010005u, true) == 0x000005u &&
                  checkLc(0x06C410u, 0x003u, 0x010007u, false) == 0x010007u &&
                  checkLc(0x06C410u, 0x003u, 0x010007u, true) == 0x000007u,
              "DSP56362 REP/DO/DOR use 24-bit LC in native mode and 16-bit LC in SR.SC mode");

        // Regression: DSP56362 CMPU sets SR_N from bit 47 of (uD48 - uS48), preserves S/L/E/U, masks ggg != 0 to 24 bits.
        {
            using Dsp = virusclassic::Dsp56362Virus;
            constexpr uint32_t kKeep = Dsp::SR_S | Dsp::SR_L | Dsp::SR_E | Dsp::SR_U;
            d.reset();
            d.hdi08.booting = false;
            d.writeP(0x150u, 0x0C1FF0u); // CMPU B, A
            d.writeP(0x151u, 0x0C1FF8u); // CMPU X0, A
            d.writeP(0x152u, 0x000000u);

            d.a = 0x0000900000000000LL;
            d.b = 0;
            d.sr = 0x0300u | kKeep | Dsp::SR_V | Dsp::SR_C | Dsp::SR_Z;
            d.pc = 0x150u;
            d.step();
            const bool cmpGtBit47 = (d.sr == (0x0300u | kKeep | Dsp::SR_N));

            d.a = 0x0000100000000000LL;
            d.b = 0x0000A00000000000LL;
            d.sr = 0x0300u | kKeep | Dsp::SR_V | Dsp::SR_N | Dsp::SR_Z;
            d.pc = 0x150u;
            d.runInstructions(1);
            const bool cmpLtNoBit47 = (d.sr == (0x0300u | kKeep | Dsp::SR_C));

            d.a = 0x0000100000000000LL;
            d.b = 0x0000200000000000LL;
            d.sr = 0x0300u | kKeep | Dsp::SR_V | Dsp::SR_Z;
            d.pc = 0x150u;
            d.step();
            const bool cmpLtBit47 = (d.sr == (0x0300u | kKeep | Dsp::SR_C | Dsp::SR_N));

            d.a = 0x007F123456789ABCLL;
            d.b = 0x0000123456789ABCLL;
            d.sr = 0x0300u | kKeep | Dsp::SR_V | Dsp::SR_C | Dsp::SR_N;
            d.pc = 0x150u;
            d.step();
            const bool cmpEqIgnoreExt = (d.sr == (0x0300u | kKeep | Dsp::SR_Z));

            d.x0 = 0xFF800000u;
            d.a = 0x0000800000000000LL;
            d.sr = 0x0300u | kKeep | Dsp::SR_V | Dsp::SR_C | Dsp::SR_N;
            d.pc = 0x151u;
            d.step();
            const bool cmpMask24 = (d.sr == (0x0300u | kKeep | Dsp::SR_Z));

            check(cmpGtBit47 && cmpLtNoBit47 && cmpLtBit47 && cmpEqIgnoreExt && cmpMask24,
                  "DSP56362 CMPU computes SR_N from bit 47 of 48-bit diff, keeps S/L/E/U, masks 24-bit source");
        }

        // Regression: DSP56362 BCLR/BSET/BCHG/BTST targeting SR copies prior bit n to SR_C before modifying bit n.
        {
            d.reset();
            d.hdi08.booting = false;
            d.writeP(0x161u, 0x000000u);
            auto runSrBit = [&](uint32_t op, uint32_t initSr, bool viaRun) {
                d.writeP(0x160u, op);
                d.sr = initSr;
                d.pc = 0x160u;
                if (viaRun)
                    d.runInstructions(1);
                if (!viaRun)
                    d.step();
                return d.sr;
            };
            const bool srBitOk =
                runSrBit(0x0AF944u, 0x0310u, false) == 0x0301u && // BCLR #4, SR (1 -> 0, C=1)
                runSrBit(0x0AF944u, 0x0301u, true)  == 0x0300u && // BCLR #4, SR (0 -> 0, C=0)
                runSrBit(0x0AF964u, 0x0301u, false) == 0x0310u && // BSET #4, SR (0 -> 1, C=0)
                runSrBit(0x0AF964u, 0x0310u, true)  == 0x0311u && // BSET #4, SR (1 -> 1, C=1)
                runSrBit(0x0BF944u, 0x0310u, false) == 0x0301u && // BCHG #4, SR (1 -> 0, C=1)
                runSrBit(0x0AF940u, 0x0301u, false) == 0x0300u && // BCLR #0, SR -> C=0
                runSrBit(0x0AF960u, 0x0300u, true)  == 0x0301u && // BSET #0, SR -> C=1
                runSrBit(0x0BF940u, 0x0301u, false) == 0x0300u && // BCHG #0, SR -> C=0
                runSrBit(0x0BF940u, 0x0300u, true)  == 0x0301u && // BCHG #0, SR -> C=1
                runSrBit(0x0BF964u, 0x0310u, false) == 0x0311u;   // BTST #4, SR -> C=1, bit 4 kept
            check(srBitOk, "DSP56362 BCLR/BSET/BCHG/BTST #n, SR preserves D[n]->C and modifies bit n");
        }

        // Regression: DSP56362 AGU modifier Table 4-2 (linear, reverse-carry, modulo, multi-wrap, reserved -> linear).
        {
            d.reset();
            d.hdi08.booting = false;
            d.writeP(0x170u, 0x204800u); // MOVE (R0)+N0
            d.writeP(0x171u, 0x000000u);
            auto checkMod = [&](uint32_t mVal, uint32_t rStart, uint32_t nDelta, uint32_t expected) {
                d.m[0] = mVal; d.r[0] = rStart; d.n[0] = nDelta; d.pc = 0x170u; d.step();
                const bool stepOk = (d.r[0] == expected);
                d.m[0] = mVal; d.r[0] = rStart; d.n[0] = nDelta; d.pc = 0x170u; d.runInstructions(1);
                return stepOk && (d.r[0] == expected);
            };
            const bool modOk =
                checkMod(0x12FFFFu, 0x000010u, 5u,       0x000015u) && // $XXFFFF linear
                checkMod(0x000000u, 0x058000u, 0x008000u, 0x054000u) && // $XX0000 16-bit reverse-carry
                checkMod(0x000004u, 0x000003u, 3u,       0x000001u) && // $XX0001..$XX7FFF modulo 5
                checkMod(0x008007u, 0x000015u, 12u,      0x000011u) && // $XX8001..$XXBFFF multi-wrap (k=3)
                checkMod(0x00BFFFu, 0x007FFEu, 4u,       0x004002u) && // multi-wrap boundary (k=14)
                checkMod(0x008000u, 0x000010u, 5u,       0x000015u) && // reserved 0x8000 -> linear
                checkMod(0x008002u, 0x000012u, 3u,       0x000015u) && // reserved non-(2^k-1) -> linear
                checkMod(0x00C000u, 0x004000u, 5u,       0x004005u) && // reserved 0xC000 -> linear
                checkMod(0x00FFFEu, 0x007FFEu, 5u,       0x008003u) && // reserved 0xFFFE -> linear
                checkMod(0x008000u, 0xFFFFFEu, 5u,       0x000003u);   // reserved linear wraps at 24 bits
            check(modOk, "DSP56362 updateAddrReg matches Table 4-2 and treats reserved M as linear");
        }

        // Regression: SAB 80C535 Timer 2 T2PS (fosc/12 vs fosc/24) and T2I (0=stop, 1=timer, 2=counter, 3=gated).
        {
            virusclassic::Sab80c535 t2;
            std::array<uint8_t, 64> code{};
            bool pinHigh = true;
            t2.setCodeBus([&](uint16_t a) -> uint8_t { return (a < code.size()) ? code[a] : 0x00u; });
            t2.setPort1Callbacks([&]() -> uint8_t { return pinHigh ? 0xFFu : 0x7Fu; }, nullptr);
            auto t2Val = [&]() -> uint16_t { return static_cast<uint16_t>((uint16_t(t2.TH2) << 8) | t2.TL2); };
            auto stepNops = [&](int count) {
                for (int i = 0; i < count; ++i) t2.step();
            };
            auto execMovT2Con = [&](uint8_t val) {
                code.fill(0x00u);
                code[0] = 0x75u; code[1] = 0xC8u; code[2] = val; // MOV T2CON, #val (2 cycles)
                t2.PC = 0u;
                t2.step();
            };

            // Stopped (T2I=0) with T2PS=0 and T2PS=1
            t2.T2CON = 0x00u; stepNops(4);
            t2.T2CON = 0x80u; stepNops(4);
            const bool stopOk = (t2Val() == 0u);

            // Timer mode (T2I=1), T2PS=0 (fosc/12)
            t2.reset(); t2.T2CON = 0x01u; stepNops(5);
            const bool tmr12Ok = (t2Val() == 5u);

            // Timer mode (T2I=1), T2PS=1 (fosc/24) with odd-cycle remainder carry & auto-reload
            t2.reset(); code.fill(0x00u); t2.T2CON = 0x81u;
            stepNops(1); const bool p1 = (t2Val() == 0u);
            stepNops(1); const bool p2 = (t2Val() == 1u);
            stepNops(1); const bool p3 = (t2Val() == 1u);
            stepNops(2); const bool p5 = (t2Val() == 2u);
            code[t2.PC] = 0x80u; code[t2.PC + 1u] = 0x00u; // SJMP $+2 (2 cycles)
            t2.step(); const bool p7 = (t2Val() == 3u);
            code.fill(0x00u);
            stepNops(1); const bool p8 = (t2Val() == 4u);
            t2.T2CON = 0x91u; t2.CRCH = 0xFFu; t2.CRCL = 0xFEu; t2.TH2 = 0xFFu; t2.TL2 = 0xFFu; t2.IRCON = 0u;
            stepNops(1); const bool preOvf = (t2Val() == 0xFFFFu && (t2.IRCON & 0x40u) == 0u);
            stepNops(1); const bool postOvf = (t2Val() == 0xFFFEu && (t2.IRCON & 0x40u) != 0u);
            const bool tmr24Ok = p1 && p2 && p3 && p5 && p7 && p8 && preOvf && postOvf;

            // Event counter mode (T2I=2): P1.7/T2 1->0 falling edge, unaffected by T2PS, no spurious enable edge
            t2.reset(); pinHigh = true; execMovT2Con(0x02u);
            stepNops(1); const bool c0 = (t2Val() == 0u);
            pinHigh = false; stepNops(1); const bool c1 = (t2Val() == 1u);
            stepNops(1); const bool c1Hold = (t2Val() == 1u);
            pinHigh = true; stepNops(1); const bool c1Rise = (t2Val() == 1u);
            pinHigh = false; stepNops(1); const bool c2 = (t2Val() == 2u);
            t2.T2CON = 0x82u;
            pinHigh = true; stepNops(1); pinHigh = false; stepNops(1); const bool c3Ps = (t2Val() == 3u);
            execMovT2Con(0x00u); pinHigh = false; execMovT2Con(0x02u); stepNops(1);
            const bool c3NoSpurious = (t2Val() == 3u);
            const bool cntOk = c0 && c1 && c1Hold && c1Rise && c2 && c3Ps && c3NoSpurious;

            // Gated timer mode (T2I=3): counts only while P1.7/T2 is HIGH, preserving fosc/24 remainder across pause
            t2.reset(); code.fill(0x00u); pinHigh = true; t2.T2CON = 0x03u;
            stepNops(3); const bool g3 = (t2Val() == 3u);
            pinHigh = false; stepNops(4); const bool g3Low = (t2Val() == 3u);
            pinHigh = true; stepNops(2); const bool g5 = (t2Val() == 5u);
            t2.reset(); pinHigh = true; t2.T2CON = 0x83u;
            stepNops(1); pinHigh = false; stepNops(3); const bool g24Hold = (t2Val() == 0u);
            pinHigh = true; stepNops(1); const bool g24Carry = (t2Val() == 1u);
            const bool gateOk = g3 && g3Low && g5 && g24Hold && g24Carry;

            // reset() clears t2PrescaleRem_ and restores t2PrevPinHigh_ = true
            t2.reset(); pinHigh = false; t2.T2CON = 0x02u; stepNops(1);
            t2.T2CON = 0x81u; stepNops(1);
            t2.reset(); t2.T2CON = 0x81u; stepNops(1);
            const bool rstRemOk = (t2Val() == 0u);
            t2.reset(); pinHigh = false; t2.T2CON = 0x02u; stepNops(1);
            const bool rstPinOk = (t2Val() == 1u);

            check(stopOk && tmr12Ok && tmr24Ok && cntOk && gateOk && rstRemOk && rstPinOk,
                  "SAB 80C535 Timer 2 honors T2PS prescaler, T2I modes 0..3, and reset()");
        }
    }
}

void testRealRomBringUp(const std::string& romPath, bool sweepAll1024, bool probePanel) {
    virusclassic::VirusClassicRomImage rom;
    check(virusclassic::VirusClassicRomLoader::loadFromFile(romPath, rom) && rom.valid,
          "Loaded Virus Classic OS 4.90 Build 061 ROM: " + romPath);
    if (!rom.valid)
        return;

    virusclassic::VirusClassicBoard board;
    board.loadRom(rom);
    const auto tBoot0 = std::chrono::steady_clock::now();
    const bool booted = board.boot(12000);
    const double bootWallMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tBoot0).count();
    const auto tel = board.captureTelemetry();

    std::cout << "[INFO] Boot=" << booted
              << " wallMs=" << bootWallMs
              << " mcuPC=0x" << std::hex << tel.mcuPc
              << " dspPC=0x" << tel.dspPc
              << " wordsFromHost=" << std::dec << board.dsp.hdi08.wordsFromHost
              << " wordsToHost=" << board.dsp.hdi08.wordsToHost
              << " dspInsns=" << tel.dspInsns
              << " idleInsns=" << board.dsp.idleInsns
              << " unknownOps=" << tel.unknownOps
              << " numBanks=" << int(tel.numBanks) << "\n";
    std::cout << "[INFO] LCD[0]: '" << tel.lcdLine0 << "' | LCD[1]: '" << tel.lcdLine1 << "'\n";

    check(booted, "Virus Classic board cold-booted cleanly");
    check(tel.unknownOps == 0, "Zero unknown DSP56362 opcodes executed");
    check(std::string(tel.lcdLine0).find("A000") != std::string::npos ||
          std::string(tel.lcdLine1).find("AutoBend") != std::string::npos ||
          std::string(tel.lcdLine0).find("AutoBend") != std::string::npos,
          "LCD cold-booted directly onto A000 AutoBendBC without interactive prompt");
    check(tel.numBanks == 8, "1,024-patch mode enabled (iram[0x72] == 8)");

    // Verify SRAM Bank A, Bank B, and Multi initialized cleanly without bank aliasing.
    check(std::memcmp(board.nvram.data() + 0x10000 + 240, "AutoBendBC", 10) == 0,
          "SRAM Bank A initialized with 'AutoBendBC'");
    check(std::memcmp(board.nvram.data() + 0x18000 + 240, "AndromdaHS", 10) == 0,
          "SRAM Bank B initialized with 'AndromdaHS' (no bank aliasing)");
    check(std::memcmp(board.nvram.data() + 0x08000 + 4, "Sequencer ", 10) == 0,
          "SRAM Multi initialized with 'Sequencer '");

    // Clone cold-booted board cleanly via copyStateFrom() to verify fast instantiation (< 50 ms)
    // and keep a reverb-free board for precision MasterVolume & A4 = 440.0 Hz tuning checks.
    virusclassic::VirusClassicBoard pristineBoard;
    pristineBoard.copyStateFrom(board);
    virusclassic::VirusClassicBoard cleanBoard;
    const auto tc0 = std::chrono::steady_clock::now();
    cleanBoard.copyStateFrom(board);
    const double cloneMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tc0).count();
    std::cout << "[INFO] copyStateFrom() wallMs=" << cloneMs << "\n";
    check(cloneMs < 50.0 && cleanBoard.isBooted(), "copyStateFrom() clones booted board in < 50 ms");

    // Benchmark 0-voice idle, 12-note lush chord on A000 AutoBendBC.
    board.setHostSampleRate(48000.0);
    board.setPotRaw(virusclassic::hw::kPotMasterVolume, 240);
    board.runMs(40);
    {
        std::vector<float> tmpL(24000, 0.0f), tmpR(24000, 0.0f);
        const uint64_t act0 = board.dsp.totalInsns, idl0 = board.dsp.idleInsns;
        const auto ti0 = std::chrono::steady_clock::now();
        board.renderHostBlock(tmpL.data(), tmpR.data(), nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, 24000);
        const double idleWall = std::chrono::duration<double>(std::chrono::steady_clock::now() - ti0).count();
        const uint64_t dAct = board.dsp.totalInsns - act0, dIdl = board.dsp.idleInsns - idl0;
        const double idleCpuPct = idleWall / 0.5 * 100.0;
        const double idleDspPct = 100.0 * double(dAct) / std::max(1.0, double(dAct + dIdl));
        std::cout << "[INFO] Idle (0 voices) CPU=" << idleCpuPct << "% dspLoad=" << idleDspPct << "%\n";
        check(idleDspPct < 10.0, "Idle DSP56362 silicon load stays below 10%");
#if defined(__SANITIZE_THREAD__)
        constexpr bool kRunningUnderTsan = true;
#elif defined(__has_feature)
 #if __has_feature(thread_sanitizer)
        constexpr bool kRunningUnderTsan = true;
 #else
        constexpr bool kRunningUnderTsan = false;
 #endif
#else
        constexpr bool kRunningUnderTsan = false;
#endif
        const bool isSharedCiVm = std::getenv("CI") != nullptr || std::getenv("GITHUB_ACTIONS") != nullptr;
        const double maxIdleCpuPct = isSharedCiVm ? 40.0 : 25.0;
        if (kRunningUnderTsan)
            std::cout << "[INFO] Skipping idle wall-clock CPU check under ThreadSanitizer overhead\n";
        if (!kRunningUnderTsan)
            check(idleCpuPct < maxIdleCpuPct, "Idle single-core CPU stays well below real-time");
    }

    // Trigger a 12-note lush chord across 2 octaves on A000 AutoBendBC and benchmark real-time CPU load.
    static constexpr uint8_t kChord[] = { 48, 52, 55, 59, 60, 64, 67, 71, 72, 76, 79, 83 };
    for (uint8_t note : kChord) {
        const uint8_t on[3] = { 0x90u, note, 108u };
        board.pushMidiMessage(on, 3);
    }

    constexpr int kBenchSamples = 24000; // 0.50 s at 48 kHz
    std::vector<float> o1L(kBenchSamples, 0.0f), o1R(kBenchSamples, 0.0f);
    std::vector<float> o2L(kBenchSamples, 0.0f), o2R(kBenchSamples, 0.0f);
    std::vector<float> o3L(kBenchSamples, 0.0f), o3R(kBenchSamples, 0.0f);
    float minPwm1 = 2.0f, maxPwm1 = -1.0f;
    float minPwm2 = 2.0f, maxPwm2 = -1.0f;

    const uint64_t actC0 = board.dsp.totalInsns, idlC0 = board.dsp.idleInsns;
    const auto t0 = std::chrono::steady_clock::now();
    for (int off = 0; off < kBenchSamples; off += 256) {
        const int n = std::min(256, kBenchSamples - off);
        board.renderHostBlock(o1L.data() + off, o1R.data() + off,
                              o2L.data() + off, o2R.data() + off,
                              o3L.data() + off, o3R.data() + off,
                              nullptr, nullptr, n);
        const float p1 = board.dsp.getTimerPwmDuty(1);
        const float p2 = board.dsp.getTimerPwmDuty(2);
        minPwm1 = std::min(minPwm1, p1); maxPwm1 = std::max(maxPwm1, p1);
        minPwm2 = std::min(minPwm2, p2); maxPwm2 = std::max(maxPwm2, p2);
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double wallSec = std::chrono::duration<double>(t1 - t0).count();
    const double cpuPct = (wallSec / 0.5) * 100.0;
    const uint64_t dActC = board.dsp.totalInsns - actC0, dIdlC = board.dsp.idleInsns - idlC0;

    float peak = 0.0f;
    bool finite = true;
    for (size_t i = 0; i < o1L.size(); ++i) {
        if (!std::isfinite(o1L[i]) || !std::isfinite(o1R[i])) finite = false;
        peak = std::max(peak, std::max(std::abs(o1L[i]), std::abs(o1R[i])));
    }
    std::cout << "[INFO] 12-note chord peak=" << peak
              << " LFO1_PWM=[" << minPwm1 << ".." << maxPwm1 << "]"
              << " LFO2_PWM=[" << minPwm2 << ".." << maxPwm2 << "]"
              << " CPU=" << cpuPct << "% (" << (wallSec * 1000.0) << " ms for 500 ms audio)"
              << " dspLoad=" << (100.0 * double(dActC) / std::max(1.0, double(dActC + dIdlC))) << "%"
              << " unknownOps=" << board.dsp.unknownOpCount << "\n";

    check(finite && peak > 0.02f && peak <= 2.5f, "MIDI playback produces non-silent bounded audio");
    check((maxPwm1 - minPwm1) > 0.01f || (maxPwm2 - minPwm2) > 0.01f,
          "DSP56362 TCPR1/TCPR2 LFO Rate LED PWM updates dynamically");
    check(board.dsp.unknownOpCount == 0, "Zero unknown opcodes during polyphonic DSP audio");

    for (uint8_t note : kChord) {
        const uint8_t offMsg[3] = { 0x80u, note, 0u };
        board.pushMidiMessage(offMsg, 3);
    }
    board.runMs(150);

    // Verify MasterVolume and Cutoff ADC pot mux mapping (P3.5/P3.4).
    board.setPotRaw(virusclassic::hw::kPotCutoff1, 40);
    board.runMs(40);
    board.setPotRaw(virusclassic::hw::kPotCutoff1, 210);
    board.runMs(60);
    const auto potTel = board.captureTelemetry();
    std::cout << "[INFO] After Cutoff pot turn LCD: '" << potTel.lcdLine0 << "' | '" << potTel.lcdLine1 << "'\n";
    check(std::string(potTel.lcdLine0).find("Cutoff") != std::string::npos ||
          std::string(potTel.lcdLine1).find("Cutoff") != std::string::npos,
          "ADC pot mux maps pot 4 directly to Filter Cutoff");

    // On the clean cloned board, select A127 (' - START -' init sawtooth) for MasterVolume & A4 = 440.0 Hz tests.
    sendProgramChange(cleanBoard, 0, 127);
    cleanBoard.runMs(200);
    const uint8_t soloOsc1[] = {
        0xB0u, 112u, 0u,  // Delay/Reverb Mode = Off
        0xB0u, 113u, 0u,  // Delay/Reverb Send = 0
        0xB0u, 33u, 0u,   // Osc Balance = full Osc 1
        0xB0u, 34u, 0u,   // Sub Osc Volume = 0
        0xB0u, 105u, 0u,  // Chorus Mix = 0
        0xB0u, 40u, 127u  // Cutoff 1 open
    };
    cleanBoard.pushMidiMessage(soloOsc1, sizeof(soloOsc1));
    cleanBoard.runMs(80);

    // Verify MasterVolume pot changes output level cleanly (allowing 260 ms for 8051 ADC smoothing).
    auto measureNotePeak = [&](uint8_t masterPot) {
        cleanBoard.setPotRaw(virusclassic::hw::kPotMasterVolume, masterPot);
        cleanBoard.runMs(260);
        const uint8_t on[3] = { 0x90u, 60u, 100u };
        const uint8_t off[3] = { 0x80u, 60u, 0u };
        cleanBoard.pushMidiMessage(on, 3);
        std::vector<float> l(4800, 0.0f), r(4800, 0.0f);
        cleanBoard.renderHostBlock(l.data(), r.data(), nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, 4800);
        cleanBoard.pushMidiMessage(off, 3);
        cleanBoard.runMs(80);
        float pk = 0.0f;
        for (size_t i = 0; i < l.size(); ++i) pk = std::max(pk, std::max(std::abs(l[i]), std::abs(r[i])));
        return pk;
    };
    cleanBoard.setHostSampleRate(48000.0);
    const float pkQuiet = measureNotePeak(64);
    const float pkLoud  = measureNotePeak(240);
    std::cout << "[INFO] MasterVolume pot peak: raw=64 -> " << pkQuiet << ", raw=240 -> " << pkLoud << "\n";
    check(pkLoud > pkQuiet * 3.0f && pkLoud > 0.05f, "MasterVolume ADC pot scales output level");

    // Verify resampler pitch tracking (< 0.25 cents across 44.1 / 48 / 96 kHz vs native 46,875 Hz) on a held A4,
    // plus absolute A4 = 440.0 Hz within the genuine Virus Classic +/-3 cent per-voice analog slop.
    const uint8_t a4On[3] = { 0x90u, 69u, 100u };
    const uint8_t a4Off[3] = { 0x80u, 69u, 0u };
    cleanBoard.setHostSampleRate(46875.0);
    cleanBoard.pushMidiMessage(a4On, 3);
    double refHz = 0.0;
    for (double sr : { 46875.0, 44100.0, 48000.0, 96000.0 }) {
        cleanBoard.setHostSampleRate(sr);
        const int total = static_cast<int>(sr * 0.45);
        std::vector<float> bufL(static_cast<size_t>(total), 0.0f);
        std::vector<float> bufR(static_cast<size_t>(total), 0.0f);
        cleanBoard.renderHostBlock(bufL.data(), bufR.data(), nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, total);
        const double hz = measureDftPeakHz(bufL, static_cast<int>(sr * 0.08), static_cast<int>(sr * 0.42), sr, 440.0);
        if (sr == 46875.0)
            refHz = hz;
        const double driftCents = (refHz > 10.0) ? (1200.0 * std::log2(hz / refHz)) : 9999.0;
        const double absCents = 1200.0 * std::log2(hz / 440.0);
        std::cout << "[INFO] A4 @ " << sr << " Hz: " << hz << " Hz (abs=" << absCents
                  << " c, resamplerDrift=" << driftCents << " c)\n";
        check(std::abs(driftCents) < 0.25, "Resampler pitch drift < 0.25 cents at " + std::to_string(int(sr)) + " Hz");
        check(std::abs(absCents) < 4.0, "A4 absolute pitch within Virus analog tolerance at " + std::to_string(int(sr)) + " Hz");
    }
    cleanBoard.pushMidiMessage(a4Off, 3);
    cleanBoard.runMs(60);

    // Verify 24-voice polyphony + OS 4.90 features (Reverb, Phaser, Osc 3, LFO 3) via verified SysEx/CC stay finite & audible.
    board.setHostSampleRate(48000.0);
    const uint8_t fxOn[] = {
        0xF0u, 0x00u, 0x20u, 0x33u, 0x01u, 0x10u, 0x71u, 0x40u, 41u, 2u, 0xF7u,  // Page B: Osc 3 = Saw
        0xF0u, 0x00u, 0x20u, 0x33u, 0x01u, 0x10u, 0x71u, 0x40u, 42u, 90u, 0xF7u, // Osc 3 Vol
        0xF0u, 0x00u, 0x20u, 0x33u, 0x01u, 0x10u, 0x71u, 0x40u, 7u, 64u, 0xF7u,  // LFO 3 Rate
        0xB0u, 112u, 2u,   // Delay/Reverb Mode = Reverb
        0xB0u, 113u, 80u,  // Reverb Send
        0xB0u, 116u, 90u,  // Reverb Decay Time
        0xB0u, 117u, 3u,   // Reverb Type = Hall
        0xF0u, 0x00u, 0x20u, 0x33u, 0x01u, 0x10u, 0x71u, 0x40u, 84u, 5u, 0xF7u,  // Phaser 6-stage (0-based)
        0xF0u, 0x00u, 0x20u, 0x33u, 0x01u, 0x10u, 0x71u, 0x40u, 85u, 80u, 0xF7u  // Phaser Mix
    };
    board.pushMidiMessage(fxOn, sizeof(fxOn));
    board.runMs(40);
    board.setTurboMidi(true);
    for (int i = 0; i < 24; ++i) {
        const uint8_t on[3] = { 0x90u, static_cast<uint8_t>(36 + i * 2), 96u };
        board.pushMidiMessage(on, 3);
    }
    board.setTurboMidi(false);
    std::vector<float> s24L(12000, 0.0f), s24R(12000, 0.0f);
    const auto ts0 = std::chrono::steady_clock::now();
    board.renderHostBlock(s24L.data(), s24R.data(), nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, 12000);
    const double s24Cpu = std::chrono::duration<double>(std::chrono::steady_clock::now() - ts0).count() / 0.25 * 100.0;
    float s24Pk = 0.0f;
    bool s24Fin = true;
    for (size_t i = 0; i < s24L.size(); ++i) {
        if (!std::isfinite(s24L[i]) || !std::isfinite(s24R[i])) s24Fin = false;
        s24Pk = std::max(s24Pk, std::max(std::abs(s24L[i]), std::abs(s24R[i])));
    }
    std::cout << "[INFO] 24-voice + Reverb/Phaser/Osc3/Lfo3 peak=" << s24Pk << " CPU=" << s24Cpu << "%\n";
    check(s24Fin && s24Pk > 0.05f && s24Pk <= 2.5f, "24-voice + Reverb/Phaser/Osc3/Lfo3 renders cleanly");

    // Regression: turboMidi=true delivers Note-On, PC 127, and 267-byte Single Dump SysEx cleanly
    {
        virusclassic::VirusClassicBoard tb;
        tb.copyStateFrom(pristineBoard);
        tb.setTurboMidi(true);
        tb.setHostSampleRate(44100.0);
        const uint8_t on[3] = { 0x90u, 60u, 127u };
        tb.pushMidiMessage(on, 3);
        std::vector<float> tL(22050, 0.0f), tR(22050, 0.0f);
        tb.renderHostBlock(tL.data(), tR.data(), nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, 22050);
        float tPk = 0.0f;
        for (float v : tL) tPk = std::max(tPk, std::abs(v));
        sendProgramChange(tb, 0, 127);
        tb.runMs(180);
        const bool loadedStart = std::string(tb.captureTelemetry().lcdLine0).find("START") != std::string::npos;
        uint8_t syx[267]{};
        syx[0] = 0xF0u; syx[1] = 0x00u; syx[2] = 0x20u; syx[3] = 0x33u; syx[4] = 0x01u;
        syx[5] = 0x10u; syx[6] = 0x10u; syx[7] = 0x00u; syx[8] = 0x40u;
        uint32_t sum = syx[5] + syx[6] + syx[7] + syx[8];
        for (int i = 0; i < 256; ++i) {
            uint8_t b = tb.sysRam[static_cast<size_t>(i)] & 0x7Fu;
            if (i >= 240 && i < 250) b = static_cast<uint8_t>("TurboTest "[i - 240]);
            syx[9 + i] = b;
            sum += b;
        }
        syx[265] = static_cast<uint8_t>(sum & 0x7Fu);
        syx[266] = 0xF7u;
        tb.pushMidiMessage(syx, sizeof(syx));
        tb.runMs(100);
        const auto st = tb.captureTelemetry();
        const bool syxOk = std::string(st.lcdLine0).find("TurboTest") != std::string::npos ||
                           std::string(st.lcdLine1).find("TurboTest") != std::string::npos;
        check(tPk > 0.02f && loadedStart && syxOk,
              "turboMidi=true receives Note-On, Program Change A127, and 267-byte Single Dump SysEx");
    }

    // Regression: MCU clock drift (~0% over 46,875 native frames = 1,000,000 machine cycles).
    {
        virusclassic::VirusClassicBoard mb;
        mb.copyStateFrom(pristineBoard);
        mb.setHostSampleRate(46875.0);
        const uint64_t c0 = mb.mcu.totalCycles;
        std::vector<float> zL(46875, 0.0f), zR(46875, 0.0f);
        mb.renderHostBlock(zL.data(), zR.data(), nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, 46875);
        const uint64_t dc = mb.mcu.totalCycles - c0;
        const double driftPct = std::abs(double(dc) - 1000000.0) / 1000000.0 * 100.0;
        check(driftPct < 0.01, "SAB 80C535 MCU clock drift < 0.01% over 1 s native (got " +
                                   std::to_string(dc) + " cycles)");
    }

    // Regression: Stereo L/R polarity and 0-sample skew across OUT 1/2/3 plus EXT IN L->L / R->R.
    {
        virusclassic::VirusClassicBoard sb;
        sb.copyStateFrom(pristineBoard);
        sb.setHostSampleRate(46875.0);
        sb.setTurboMidi(true);
        sendProgramChange(sb, 0, 127);
        sb.runMs(180);
        const uint8_t dry[] = {
            0xB0u, 112u, 0u, 0xB0u, 113u, 0u, 0xB0u, 33u, 0u,
            0xB0u, 34u, 0u, 0xB0u, 105u, 0u, 0xB0u, 40u, 127u, 0xB0u, 10u, 64u
        };
        sb.pushMidiMessage(dry, sizeof(dry));
        sb.runMs(60);
        const uint8_t on[3] = { 0x90u, 60u, 120u };
        sb.pushMidiMessage(on, 3);
        constexpr int kN = 2048;
        std::vector<float> o1L(kN), o1R(kN), o2L(kN), o2R(kN), o3L(kN), o3R(kN);
        sb.renderHostBlock(o1L.data(), o1R.data(), o2L.data(), o2R.data(), o3L.data(), o3R.data(),
                           nullptr, nullptr, kN);
        auto peakOf = [](const std::vector<float>& v) {
            float m = 0.0f;
            for (float x : v) m = std::max(m, std::abs(x));
            return m;
        };
        float d0 = 0.0f, d1 = 0.0f;
        for (int i = 1; i < kN; ++i) {
            d0 = std::max(d0, std::abs(o1L[static_cast<size_t>(i)] - o1R[static_cast<size_t>(i)]));
            d1 = std::max(d1, std::abs(o1L[static_cast<size_t>(i)] - o1R[static_cast<size_t>(i - 1)]));
        }
        check(peakOf(o1L) > 0.05f && d0 < 1e-4f && d1 > 0.02f,
              "OUT 1 dry center has 0-sample L/R skew");

        auto sendSyx = [&](uint8_t page, uint8_t part, uint8_t idx, uint8_t val) {
            const uint8_t m[11] = { 0xF0u, 0x00u, 0x20u, 0x33u, 0x01u, 0x10u, page, part, idx, val, 0xF7u };
            sb.pushMidiMessage(m, 11);
        };
        const uint8_t panL[3] = { 0xB0u, 10u, 0u };
        const uint8_t panR[3] = { 0xB0u, 10u, 127u };
        const uint8_t panC[3] = { 0xB0u, 10u, 64u };
        sb.pushMidiMessage(panL, 3); sb.runMs(100);
        sb.renderHostBlock(o1L.data(), o1R.data(), nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, kN);
        const bool out1LeftOk = (peakOf(o1L) > 0.05f && peakOf(o1R) < 1e-3f);
        sb.pushMidiMessage(panR, 3); sb.runMs(100);
        sb.renderHostBlock(o1L.data(), o1R.data(), nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, kN);
        const bool out1RightOk = (peakOf(o1R) > 0.05f && peakOf(o1L) < 1e-3f);
        check(out1LeftOk && out1RightOk, "OUT 1 pan polarity is L->L and R->R");

        sb.pushMidiMessage(panC, 3);
        sendSyx(0x71u, 0x40u, 58u, 127u); // SecondOut Balance = 127
        auto routeAndRender = [&](uint8_t sel) {
            sendSyx(0x72u, 0x00u, 45u, sel);
            sb.runMs(40);
            sb.renderHostBlock(o1L.data(), o1R.data(), o2L.data(), o2R.data(), o3L.data(), o3R.data(),
                               nullptr, nullptr, kN);
        };
        routeAndRender(4u); const bool o2LOnly = (peakOf(o2L) > 0.05f && peakOf(o2R) < 1e-3f);
        routeAndRender(6u); const bool o2ROnly = (peakOf(o2R) > 0.05f && peakOf(o2L) < 1e-3f);
        routeAndRender(5u);
        float d2 = 0.0f;
        for (int i = 0; i < kN; ++i) d2 = std::max(d2, std::abs(o2L[static_cast<size_t>(i)] - o2R[static_cast<size_t>(i)]));
        routeAndRender(7u); const bool o3LOnly = (peakOf(o3L) > 0.05f && peakOf(o3R) < 1e-3f);
        routeAndRender(9u); const bool o3ROnly = (peakOf(o3R) > 0.05f && peakOf(o3L) < 1e-3f);
        routeAndRender(8u);
        float d3 = 0.0f;
        for (int i = 0; i < kN; ++i) d3 = std::max(d3, std::abs(o3L[static_cast<size_t>(i)] - o3R[static_cast<size_t>(i)]));
        check(o2LOnly && o2ROnly && d2 < 1e-4f && o3LOnly && o3ROnly && d3 < 1e-4f,
              "OUT 2 and OUT 3 polarity and 0-sample L/R skew via PageC #45");

        // EXT IN L->L / R->R
        const uint8_t off[3] = { 0x80u, 60u, 0u };
        sb.pushMidiMessage(off, 3);
        sendSyx(0x72u, 0x00u, 45u, 0u);
        const uint8_t extCfg[6] = { 0xB0u, 101u, 3u, 0xB0u, 102u, 1u }; // Input=ToFX, Select=L+R
        sb.pushMidiMessage(extCfg, sizeof(extCfg));
        sb.runMs(120);
        std::vector<float> inSine(kN), inZero(kN, 0.0f);
        for (int i = 0; i < kN; ++i)
            inSine[static_cast<size_t>(i)] = 0.5f * std::sin(6.2831853f * 1000.0f * float(i) / 46875.0f);
        sb.renderHostBlock(o1L.data(), o1R.data(), nullptr, nullptr, nullptr, nullptr, inSine.data(), inZero.data(), kN);
        const bool extL = (peakOf(o1L) > 0.1f && peakOf(o1R) < 1e-3f);
        sb.runMs(30);
        sb.renderHostBlock(o1L.data(), o1R.data(), nullptr, nullptr, nullptr, nullptr, inZero.data(), inSine.data(), kN);
        const bool extR = (peakOf(o1R) > 0.1f && peakOf(o1L) < 1e-3f);
        check(extL && extR, "EXT IN routes L->L and R->R without swap");

        // VC-P1-04: EXT IN anti-aliasing LPF suppresses >23,437.5 Hz tones when downsampling.
        auto measureExtTone = [&](double hostSr, double inHz, double probeHz) {
            constexpr int kAaN = 4096;
            sb.runMs(30);
            sb.setHostSampleRate(hostSr);
            std::vector<float> aaInL(kAaN), aaInZ(kAaN, 0.0f), aaOutL(kAaN), aaOutR(kAaN);
            for (int i = 0; i < kAaN; ++i)
                aaInL[static_cast<size_t>(i)] =
                    0.5f * static_cast<float>(std::sin(6.283185307179586 * inHz * double(i) / hostSr));
            sb.renderHostBlock(aaOutL.data(), aaOutR.data(), nullptr, nullptr, nullptr, nullptr,
                               aaInL.data(), aaInZ.data(), kAaN);
            return std::pair<double, float>{
                measureDftMag(aaOutL, kAaN / 2, kAaN, hostSr, probeHz),
                peakOf(aaOutR)
            };
        };
        const auto [refNative, bleedNative] = measureExtTone(46875.0, 1000.0, 1000.0);
        const auto [ref96, bleed96] = measureExtTone(96000.0, 1000.0, 1000.0);
        const auto [alias96, aliasBleed96] = measureExtTone(96000.0, 30000.0, 16875.0);
        const double atten96Db = 20.0 * std::log10(std::max(1e-9, alias96 / std::max(1e-9, ref96)));
        const double relGain96Db = 20.0 * std::log10(std::max(1e-9, ref96 / std::max(1e-9, refNative)));
        check(std::abs(relGain96Db) < 0.25 && bleedNative < 1e-3f && bleed96 < 1e-3f &&
                  aliasBleed96 < 1e-3f && atten96Db < -30.0,
              "EXT IN at 96 kHz matches native 1 kHz gain (rel=" + std::to_string(relGain96Db) +
                  " dB) and suppresses 30 kHz alias at 16,875 Hz (atten=" + std::to_string(atten96Db) + " dB)");

        const auto [ref48, bleed48] = measureExtTone(48000.0, 1000.0, 1000.0);
        const double relGain48Db = 20.0 * std::log10(std::max(1e-9, ref48 / std::max(1e-9, refNative)));
        check(std::abs(relGain48Db) < 0.25 && bleed48 < 1e-3f,
              "EXT IN at 48 kHz matches native 1 kHz gain with stereo separation (rel=" +
                  std::to_string(relGain48Db) + " dB)");
    }

    // Regression: Multi-mode enter/exit (PageC part=0 0x7A=2/0), live Single Dump checksum,
    // live CC/SysEx edits in readEditBuffer, and boot() on lowercase edited patch without timeout.
    {
        virusclassic::VirusClassicBoard eb;
        eb.copyStateFrom(pristineBoard);
        std::vector<uint8_t> dumpTx;
        eb.setMidiOutCallback([&](uint8_t byte) { if (byte != 0xFEu) dumpTx.push_back(byte); });
        const uint8_t req[10] = { 0xF0u, 0x00u, 0x20u, 0x33u, 0x01u, 0x10u, 0x30u, 0x01u, 0x00u, 0xF7u };
        eb.pushMidiMessage(req, 10);
        eb.runMs(350);
        uint32_t ckSum = 0;
        if (dumpTx.size() >= 267u) {
            for (size_t i = 5u; i < 265u; ++i) ckSum += dumpTx[i];
        }
        check(dumpTx.size() == 267u && dumpTx[0] == 0xF0u && dumpTx[6] == 0x10u &&
                  dumpTx[9] == 0x07u && dumpTx[265] == (ckSum & 0x7Fu) && dumpTx[266] == 0xF7u,
              "Live OS 4.90 Single Dump matches 267-byte sum[5..264]&0x7F checksum formula");
        eb.setMidiOutCallback(nullptr);

        eb.setTurboMidi(true);
        const uint8_t toMulti[11] = { 0xF0u, 0x00u, 0x20u, 0x33u, 0x01u, 0x10u, 0x72u, 0x00u, 0x7Au, 0x02u, 0xF7u };
        const uint8_t toSingle[11] = { 0xF0u, 0x00u, 0x20u, 0x33u, 0x01u, 0x10u, 0x72u, 0x00u, 0x7Au, 0x00u, 0xF7u };
        eb.pushMidiMessage(toMulti, 11);
        eb.runMs(200);
        const auto tm = eb.captureTelemetry();
        const bool inMulti = virusclassic::hw::isLedLit(tm.ledBits, virusclassic::hw::LedBit::kMulti) &&
                             !virusclassic::hw::isLedLit(tm.ledBits, virusclassic::hw::LedBit::kSingle) &&
                             eb.sysRam[0x7F02u] == 2u;
        eb.pushMidiMessage(toSingle, 11);
        eb.runMs(200);
        const auto ts = eb.captureTelemetry();
        const bool backSingle = !virusclassic::hw::isLedLit(ts.ledBits, virusclassic::hw::LedBit::kMulti) &&
                                virusclassic::hw::isLedLit(ts.ledBits, virusclassic::hw::LedBit::kSingle) &&
                                eb.sysRam[0x7F02u] == 0u;
        check(inMulti && backSingle, "Multi-mode enter/exit via PageC part=0 0x7A=2/0 updates LEDs and sysRam[0x7F02]");

        const uint8_t cc[3] = { 0xB0u, 40u, 77u };
        eb.pushMidiMessage(cc, 3);
        const uint8_t syxLfo3[11] = { 0xF0u, 0x00u, 0x20u, 0x33u, 0x01u, 0x10u, 0x71u, 0x40u, 12u, 91u, 0xF7u };
        eb.pushMidiMessage(syxLfo3, 11);
        eb.runMs(120);
        std::array<uint8_t, 256> editBuf{};
        check(eb.readEditBuffer(editBuf.data()) && editBuf[40] == 77u && editBuf[128 + 12] == 91u,
              "Live CC and PageB SysEx edits update readEditBuffer (sysRam[0..255])");

        eb.reset(true);
        const bool rebootOk = eb.boot(12000);
        const auto rt = eb.captureTelemetry();
        check(rebootOk && rt.esaiFrames < 500000u && std::string(rt.lcdLine0).find("a0") != std::string::npos,
              "boot() on lowercase edited patch ('a0') completes early without timeout");
    }

    if (sweepAll1024) {
        std::cout << "\n=== Sweeping all 1,024 Single Presets (Banks A..H) ===\n";
        board.setHostSampleRate(48000.0);
        board.setTurboMidi(true);
        int nonFiniteCount = 0;
        int silentCount = 0;
        std::vector<float> sL(1024, 0.0f), sR(1024, 0.0f);
        for (uint8_t bank = 0; bank < 8; ++bank) {
            for (uint8_t prog = 0; prog < 128; ++prog) {
                sendProgramChange(board, bank, prog);
                board.runMs(18);
                const uint8_t on[3] = { 0x90u, 60u, 110u };
                const uint8_t off[3] = { 0x80u, 60u, 0u };
                board.pushMidiMessage(on, 3);
                board.renderHostBlock(sL.data(), sR.data(), nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, 1024);
                board.pushMidiMessage(off, 3);
                float pk = 0.0f;
                for (size_t i = 0; i < sL.size(); ++i) {
                    if (!std::isfinite(sL[i]) || !std::isfinite(sR[i])) { ++nonFiniteCount; break; }
                    pk = std::max(pk, std::max(std::abs(sL[i]), std::abs(sR[i])));
                }
                if (pk < 1e-5f) ++silentCount;
            }
        }
        std::cout << "[INFO] 1,024-preset sweep: nonFinite=" << nonFiniteCount
                  << " quietOn21ms=" << silentCount
                  << " unknownOps=" << board.dsp.unknownOpCount << "\n";
        check(nonFiniteCount == 0, "All 1,024 Single presets render with 0 NaNs/Infs");
        check(board.dsp.unknownOpCount == 0, "Zero unknown DSP56362 opcodes across all 1,024 presets");
    }

    if (probePanel) {
        std::cout << "\n=== Probing Hardware Pot Map (32 ADC channels) ===\n";
        for (int p = 0; p < 32; ++p) {
            board.setPotRaw(p, 40);
            board.runMs(30);
            board.setPotRaw(p, 210);
            board.runMs(50);
            const auto t = board.captureTelemetry();
            std::cout << "  POT[" << p << "]: '" << t.lcdLine0 << "' | '" << t.lcdLine1 << "'\n";
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    std::cout << "=== OpenAM-VirusClassic Hardware Bring-Up Tests ===\n";
    testSiliconPrimitives();

    bool sweepAll = false;
    bool probePanel = false;
    std::string romPath;
    for (int i = 1; i < argc; ++i) {
        const std::string arg(argv[i]);
        if (arg == "--sweep-1024") { sweepAll = true; continue; }
        if (arg == "--probe-panel") { probePanel = true; continue; }
        if (romPath.empty()) romPath = arg;
    }
    if (romPath.empty())
        romPath = virusclassic::VirusClassicRomLoader::findDefaultRomPath();

    if (!romPath.empty())
        testRealRomBringUp(romPath, sweepAll, probePanel);
    if (romPath.empty())
        std::cout << "[INFO] No external Virus Classic OS 4.90 ROM provided; ran self-contained silicon primitive tests only.\n";

    std::cout << "=== HW Tests: " << (gFailures == 0 ? "ALL PASSED" : "FAILED")
              << " (" << gFailures << " failure(s)) ===\n";
    return (gFailures == 0) ? 0 : 1;
}
