/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-VirusClassic) */
#pragma once

#include <cstdint>

namespace virusclassic::hw {

// Hardware ADC pot indices (mux[1:0] << 3 | adcCh[2:0]), verified from vcl_490 Sector 1 (0x4ADB..0x4CFB).
enum PotId : int {
    kPotMasterVolume   = 0,
    kPotLfo2Rate       = 1,
    kPotOsc2Pw         = 2,
    kPotOscBalance     = 3,
    kPotCutoff1        = 4,
    kPotResonance      = 5,
    kPotFltDecay       = 6,
    kPotAmpDecay       = 7,
    kPotDefinable2     = 8,
    kPotOsc1Pw         = 9,
    kPotOsc2Detune     = 10,
    kPotOscVolume      = 11,
    kPotFltAttack      = 12,
    kPotFltKeyFollow   = 13,
    kPotFltSustainTime = 14,
    kPotAmpSustainTime = 15,
    kPotDefinable1     = 16,
    kPotOsc1Shape      = 17,
    kPotOsc2Semitone   = 18,
    kPotSubOsc         = 19,
    kPotCutoff2        = 20,
    kPotFltEnvAmount   = 21,
    kPotFltSustain     = 22,
    kPotAmpSustain     = 23,
    kPotLfo1Rate       = 24,
    kPotOsc2Shape      = 25,
    kPotOsc2FmAmount   = 26,
    kPotValue          = 27,
    kPotAmpAttack      = 28,
    kPotFltBalance     = 29,
    kPotFltRelease     = 30,
    kPotAmpRelease     = 31,
};

// Hardware 4x8 tactile switch matrix indices (row * 8 + bit), verified from vcl_490 Sector 1 (0x495B..0x4ADA).
// All 30 Virus Classic switches occupy slots 0..31 with slots 15 and 23 empty.
enum SwitchId : int {
    kSwLfo1Edit      = 0,
    kSwMulti         = 1,
    kSwLfo1EnvMode   = 2,
    kSwLfo2Edit      = 3,
    kSwCtrl          = 4,
    kSwEdit          = 5,
    kSwLfo2EnvMode   = 6,
    kSwEffects       = 7,

    kSwOscEdit       = 8,
    kSwFilterEdit    = 9,
    kSwFilt2Select   = 10,
    kSwSingle        = 11,
    kSwFilt1Select   = 12,
    kSwSync          = 13,
    kSwPartPlus      = 14,

    kSwTransposeDown = 16,
    kSwTransposeUp   = 17,
    kSwLfo2Amount    = 18,
    kSwLfo2Shape     = 19,
    kSwLfo1Amount    = 20,
    kSwLfo1Shape     = 21,
    kSwStore         = 22,

    kSwValueDown     = 24,
    kSwParamPrev     = 25,
    kSwParamNext     = 26,
    kSwValueUp       = 27,
    kSwFilt1Mode     = 28,
    kSwFilt2Mode     = 29,
    kSwFiltRouting   = 30,
    kSwPartMinus     = 31,
};

// Bit offset into VirusClassicBoard::Telemetry::ledBits (7 columns x 8 bits = 56 slots, 51 active LEDs).
constexpr int ledBit(int col, int bit) { return col * 8 + bit; }

// All 51 matrix yellow LED bit positions, verified from vcl_490 Sector 1 (0x45DB..0x495A).
// Plus 2 continuous-PWM yellow LFO Rate LEDs (DSP Timer 1 TCPR1 -> LFO 1, Timer 2 TCPR2 -> LFO 2) = 53 LEDs.
namespace LedBit {
    // 14 switch/mode LEDs (Cols 0..1; slots 14 & 15 empty)
    constexpr int kLfo1Edit       = ledBit(0, 0);
    constexpr int kMulti          = ledBit(0, 1);
    constexpr int kLfo1EnvMode    = ledBit(0, 2);
    constexpr int kLfo2Edit       = ledBit(0, 3);
    constexpr int kCtrl           = ledBit(0, 4);
    constexpr int kEdit           = ledBit(0, 5);
    constexpr int kLfo2EnvMode    = ledBit(0, 6);
    constexpr int kEffects        = ledBit(0, 7);

    constexpr int kOscEdit        = ledBit(1, 0);
    constexpr int kFilterEdit     = ledBit(1, 1);
    constexpr int kFilt2Select    = ledBit(1, 2);
    constexpr int kSingle         = ledBit(1, 3);
    constexpr int kFilt1Select    = ledBit(1, 4);
    constexpr int kSync           = ledBit(1, 5);

    // 5 Transpose LEDs (-2, -1, 0, +1, +2)
    constexpr int kTransposeM2    = ledBit(2, 0);
    constexpr int kTransposeM1    = ledBit(2, 7);
    constexpr int kTranspose0     = ledBit(3, 0);
    constexpr int kTransposeP1    = ledBit(3, 7);
    constexpr int kTransposeP2    = ledBit(2, 3);

    // 5 LFO 1 Shape LEDs (Sin, Tri, Saw, Rect, Wave)
    constexpr int kLfo1Sin        = ledBit(5, 5);
    constexpr int kLfo1Tri        = ledBit(5, 7);
    constexpr int kLfo1Saw        = ledBit(4, 7);
    constexpr int kLfo1Rect       = ledBit(4, 5);
    constexpr int kLfo1Wave       = ledBit(4, 0);

    // 5 LFO 1 Amount target LEDs (Osc 1, Osc 2, PW 1+2, Reso 1+2, Assign)
    constexpr int kLfo1AmtOsc1    = ledBit(2, 2);
    constexpr int kLfo1AmtOsc2    = ledBit(4, 2);
    constexpr int kLfo1AmtPw12    = ledBit(4, 1);
    constexpr int kLfo1AmtReso12  = ledBit(4, 4);
    constexpr int kLfo1AmtAssign  = ledBit(5, 6);

    // 5 LFO 2 Shape LEDs (Sin, Tri, Saw, Rect, Wave)
    constexpr int kLfo2Sin        = ledBit(4, 6);
    constexpr int kLfo2Tri        = ledBit(4, 3);
    constexpr int kLfo2Saw        = ledBit(3, 1);
    constexpr int kLfo2Rect       = ledBit(2, 5);
    constexpr int kLfo2Wave       = ledBit(3, 5);

    // 5 LFO 2 Amount target LEDs (Shape 1+2, Filter 1, Filter 2, Pan, Assign)
    constexpr int kLfo2AmtShape12 = ledBit(2, 1);
    constexpr int kLfo2AmtFilter1 = ledBit(3, 6);
    constexpr int kLfo2AmtFilter2 = ledBit(2, 6);
    constexpr int kLfo2AmtPan     = ledBit(3, 4);
    constexpr int kLfo2AmtAssign  = ledBit(2, 4);

    // 4 Filter 1 Mode LEDs (LP, HP, BP, BS)
    constexpr int kFilt1Lp        = ledBit(5, 1);
    constexpr int kFilt1Hp        = ledBit(6, 1);
    constexpr int kFilt1Bp        = ledBit(3, 3);
    constexpr int kFilt1Bs        = ledBit(6, 3);

    // 4 Filter 2 Mode LEDs (LP, HP, BP, BS)
    constexpr int kFilt2Lp        = ledBit(5, 0);
    constexpr int kFilt2Hp        = ledBit(3, 2);
    constexpr int kFilt2Bp        = ledBit(5, 3);
    constexpr int kFilt2Bs        = ledBit(6, 0);

    // 4 Filter Routing LEDs (SER 4, SER 6, PAR 4, SPLIT)
    constexpr int kRouteSer4      = ledBit(5, 2);
    constexpr int kRouteSer6      = ledBit(6, 2);
    constexpr int kRoutePar4      = ledBit(5, 4);
    constexpr int kRouteSplit     = ledBit(6, 4);
} // namespace LedBit

inline bool isLedLit(uint64_t ledBits, int bitIdx) {
    if (bitIdx < 0 || bitIdx >= 56)
        return false;
    return ((ledBits >> bitIdx) & 1ULL) != 0;
}

} // namespace virusclassic::hw
