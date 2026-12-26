/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-VirusClassic) */
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "hw/VirusClassicHwMap.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace virusclassic {

enum class ParamPage : uint8_t {
    PageA = 0x70, // Single bytes 0..127 (also mirrored on MIDI CC 0..127)
    PageB = 0x71, // Single bytes 128..255 (OS 4.90 extensions)
    PageC = 0x72, // Global / Multi parameters (sent on part 0x00)
    PanelPot = 0xFE, // Direct hardware ADC pot (no direct single-dump byte)
    MultiPartVol = 0xFA,
    MultiPartPan = 0xFB
};

inline constexpr uint8_t kPageCSecondOutSel = 45u;
inline constexpr uint8_t kPageCMultiPrgChg = 86u; // 0=Disabled, 1=Enabled
inline constexpr uint8_t kPageCMode = 0x7Au; // 0=Single, 1=MultiSingle, 2=Multi

struct ParamSpec {
    const char* id;
    const char* name;
    const char* group;
    ParamPage page;
    uint8_t index;      // Param byte offset on page (or part 0..15)
    int minVal;
    int maxVal;
    int defaultVal;
    int hwPot;          // hw::PotId 0..31, or -1 if deep-menu only
    bool bipolar;       // Display centered at 64 (-64..+63)
    const char* const* choices;
    int numChoices;
};

struct ParsedSingleDump {
    uint8_t bank = 0;
    uint8_t program = 0;
    std::array<uint8_t, 256> data{};
};

inline constexpr const char* kCategoryNames[17] = {
    "Off", "Lead", "Bass", "Pad", "Decay", "Pluck", "Acid", "Classic",
    "Arpeggiator", "Effects", "Drums", "Percussion", "Input", "Vocoder",
    "Favourites 1", "Favourites 2", "Favourites 3"
};

inline constexpr const char* kFmModeNames[13] = {
    "PosTri", "Tri", "Wave", "Noise",
    "In L", "In L+R", "In R",
    "Aux1 L", "Aux1 L+R", "Aux1 R",
    "Aux2 L", "Aux2 L+R", "Aux2 R"
};

inline constexpr const char* kDelayReverbModeNames[26] = {
    "Off", "Delay", "Reverb", "Rev+Feedb1", "Rev+Feedb2",
    "Delay 2:1", "Delay 4:3", "Delay 4:1", "Delay 8:7",
    "Pattern 1+1", "Pattern 2+1", "Pattern 3+1", "Pattern 4+1", "Pattern 5+1",
    "Pattern 2+3", "Pattern 2+5", "Pattern 3+2", "Pattern 3+3", "Pattern 3+4",
    "Pattern 3+5", "Pattern 4+3", "Pattern 4+5", "Pattern 5+2", "Pattern 5+3",
    "Pattern 5+4", "Pattern 5+5"
};

inline constexpr const char* kReverbTypeNames[4] = {
    "Ambience", "SmallRoom", "LargeRoom", "Hall"
};

// OS 4.90 PageB #84 Phaser Stages is 0-based (0="1 Stage" .. 3="4 Stages" .. 5="6 Stages").
inline constexpr const char* kPhaserModeNames[6] = {
    "1 Stage", "2 Stages", "3 Stages", "4 Stages", "5 Stages", "6 Stages"
};

inline constexpr const char* kSaturationNames[15] = {
    "Off", "Light", "Soft", "Middle", "Hard", "Digital", "Shaper",
    "Rectifier", "BitReduce", "RateReduc", "Rate+Flw",
    "LowPass", "Low+Flw", "HighPass", "High+Flw"
};

inline constexpr const char* kDistortionCurveNames[12] = {
    "Off", "Light", "Soft", "Middle", "Hard", "Digital", "Shaper",
    "Rectifier", "BitReduce", "RateReduc", "LowPass", "HighPass"
};

inline constexpr const char* kFilterModeNames[4] = { "LP", "HP", "BP", "BS" };
inline constexpr const char* kFilterRoutingNames[4] = { "SER 4", "SER 6", "PAR 4", "SPLIT" };
inline constexpr const char* kEnvPolNames[2] = { "Neg", "Pos" };
inline constexpr const char* kKeyModeNames[6] = { "Poly", "Mono 1", "Mono 2", "Mono 3", "Mono 4", "Hold" };
inline constexpr const char* kUnisonModeNames[16] = {
    "Off", "Twin", "3", "4", "5", "6", "7", "8",
    "9", "10", "11", "12", "13", "14", "15", "16"
};
inline constexpr const char* kSmoothModeNames[4] = { "Off", "On", "Auto", "Note" };
inline constexpr const char* kArpModeNames[7] = {
    "Off", "Up", "Down", "Up&Down", "AsPlayed", "Random", "Chord"
};
inline constexpr const char* kLfoShapeBaseNames[6] = { "Sin", "Tri", "Saw", "Sqr", "S&H", "S&G" };
inline constexpr const char* kLfoModeNames[2] = { "Poly", "Mono" };
inline constexpr const char* kLfo3DestNames[7] = {
    "Osc1", "Osc1+2", "Osc2", "Pw1", "Pw1+2", "Pw2", "SyncPhase"
};
inline constexpr const char* kInputModeNames[4] = { "Off", "Dynamic", "Static", "ToFX" };
inline constexpr const char* kInputSelectNames[9] = {
    "In L", "In L+R", "In R", "Aux1 L", "Aux1 L+R", "Aux1 R", "Aux2 L", "Aux2 L+R", "Aux2 R"
};
inline constexpr const char* kSubShapeNames[2] = { "Square", "Triangle" };
inline constexpr const char* kBenderScaleNames[2] = { "Linear", "Exp" };
inline constexpr const char* kOutputSelectNames[10] = {
    "Off", "Out1 L", "Out1 L+R", "Out1 R", "Out2 L", "Out2 L+R", "Out2 R",
    "Out3 L", "Out3 L+R", "Out3 R"
};
inline constexpr const char* kVocoderModeNames[13] = {
    "Off", "Osc", "OscHold", "Noise",
    "In L", "In L+R", "In R",
    "Aux1 L", "Aux1 L+R", "Aux1 R",
    "Aux2 L", "Aux2 L+R", "Aux2 R"
};
inline constexpr const char* kModSourceNames[28] = {
    "Off", "PitchBnd", "ChanPres", "ModWheel", "Breath", "Contr 3", "Foot",
    "Data", "Balance", "Contr 9", "Express", "Contr 12", "Contr 13",
    "Contr 14", "Contr 15", "Contr 16", "HoldPed", "PortaSw", "SostPed",
    "AmpEnv", "FiltEnv", "Lfo 1", "Lfo 2", "Lfo 3", "VeloOn", "VeloOff",
    "Keyflw", "Random"
};
inline constexpr const char* kClockDivNames[17] = {
    "Off", "1/64", "1/32", "1/16", "1/8", "1/4", "1/2", "3/64",
    "3/32", "3/16", "3/8", "1/24", "1/12", "1/6", "1/3", "2/3", "3/4"
};
inline constexpr const char* kLfoClockDivNames[22] = {
    "Off", "1/64", "1/32", "1/16", "1/8", "1/4", "1/2", "3/64",
    "3/32", "3/16", "3/8", "1/24", "1/12", "1/6", "1/3", "2/3", "3/4",
    "1/1", "2/1", "4/1", "8/1", "16/1"
};

#define VC_P(id, nm, grp, pg, idx, lo, hi, def, pot, bip) \
    ParamSpec{ id, nm, grp, ParamPage::pg, idx, lo, hi, def, pot, bip, nullptr, 0 }
#define VC_C(id, nm, grp, pg, idx, def, pot, arr) \
    ParamSpec{ id, nm, grp, ParamPage::pg, idx, 0, int(sizeof(arr)/sizeof(arr[0])) - 1, def, pot, false, arr, int(sizeof(arr)/sizeof(arr[0])) }

inline const std::vector<ParamSpec>& paramSpecs() {
    static const std::vector<ParamSpec> kSpecs = {
        // Master & Panel-Only Pots
        VC_P("master_volume",   "Master Volume",   "Master", PanelPot, 0, 0, 127, 112, hw::kPotMasterVolume, false),
        VC_P("value_dial",      "Value",           "Master", PanelPot, 1, 0, 127, 64,  hw::kPotValue, false),
        VC_P("definable1",      "Definable 1",     "Master", PanelPot, 2, 0, 127, 64,  hw::kPotDefinable1, false),
        VC_P("definable2",      "Definable 2",     "Master", PanelPot, 3, 0, 127, 64,  hw::kPotDefinable2, false),
        VC_P("patch_volume",    "Patch Volume",    "Master", PageA, 91,  0, 127, 100, -1, false),
        VC_P("panorama",        "Panorama",        "Master", PageA, 10,  0, 127, 64,  -1, true),
        VC_P("transpose",       "Transpose",       "Master", PageA, 93,  0, 127, 64,  -1, true),
        VC_P("portamento",      "Portamento",      "Master", PageA, 5,   0, 127, 0,   -1, false),
        VC_C("key_mode",        "Key Mode",        "Master", PageA, 94,  0, -1, kKeyModeNames),
        VC_C("smooth_mode",     "Smooth Mode",     "Master", PageB, 25,  2, -1, kSmoothModeNames),
        VC_P("punch_intensity", "Punch",           "Master", PageB, 36,  0, 127, 0,   -1, false),
        VC_P("bender_up",       "Bend Up",         "Master", PageB, 26,  0, 127, 66,  -1, true),
        VC_P("bender_down",     "Bend Down",       "Master", PageB, 27,  0, 127, 62,  -1, true),
        VC_C("bender_scale",    "Bend Scale",      "Master", PageB, 28,  0, -1, kBenderScaleNames),
        VC_C("output_select",   "2nd Out Select",  "Master", PageC, kPageCSecondOutSel, 0, -1, kOutputSelectNames),
        VC_P("second_out_bal",  "2nd Out Balance", "Master", PageB, 58,  0, 127, 0,   -1, false),
        VC_P("soft_knob1_fn",   "Soft Knob 1 Fn",  "Master", PageB, 62,  0, 127, 0,   -1, false),
        VC_P("soft_knob2_fn",   "Soft Knob 2 Fn",  "Master", PageB, 63,  0, 127, 0,   -1, false),
        VC_C("category1",       "Category 1",      "Master", PageB, 123, 0, -1, kCategoryNames),
        VC_C("category2",       "Category 2",      "Master", PageB, 124, 0, -1, kCategoryNames),

        // LFO 1 / 2 / 3 (OS 4.90 verified indices)
        VC_P("lfo1_rate",       "LFO 1 Rate",       "LFO", PageA, 67, 0, 127, 48, hw::kPotLfo1Rate, false),
        VC_P("lfo1_shape",      "LFO 1 Shape",      "LFO", PageA, 68, 0, 67,  0,  -1, false),
        VC_P("lfo1_env_mode",   "LFO 1 Env Mode",   "LFO", PageA, 69, 0, 1,   0,  -1, false),
        VC_C("lfo1_mode",       "LFO 1 Mode",       "LFO", PageA, 70, 0, -1, kLfoModeNames),
        VC_P("lfo1_symmetry",   "LFO 1 Contour",    "LFO", PageA, 71, 0, 127, 64, -1, true),
        VC_P("lfo1_keyfollow",  "LFO 1 Keyfollow",  "LFO", PageA, 72, 0, 127, 0,  -1, false),
        VC_P("lfo1_keytrigger", "LFO 1 Keytrigger", "LFO", PageA, 73, 0, 127, 0,  -1, false),
        VC_P("lfo1_osc1",       "LFO 1 -> Osc 1",   "LFO", PageA, 74, 0, 127, 64, -1, true),
        VC_P("lfo1_osc2",       "LFO 1 -> Osc 2",   "LFO", PageA, 75, 0, 127, 64, -1, true),
        VC_P("lfo1_pw",         "LFO 1 -> PW 1+2",  "LFO", PageA, 76, 0, 127, 64, -1, true),
        VC_P("lfo1_reso",       "LFO 1 -> Reso",    "LFO", PageA, 77, 0, 127, 64, -1, true),
        VC_P("lfo1_flt_gain",   "LFO 1 -> FltGain", "LFO", PageA, 78, 0, 127, 64, -1, true),
        VC_C("lfo1_clock",      "LFO 1 Clock",      "LFO", PageB, 18, 0, -1, kLfoClockDivNames),
        VC_P("lfo1_assign_dst", "LFO 1 Assign Dst", "LFO", PageB, 79, 0, 122, 0,  -1, false),
        VC_P("lfo1_assign_amt", "LFO 1 Assign Amt", "LFO", PageB, 80, 0, 127, 64, -1, true),

        VC_P("lfo2_rate",       "LFO 2 Rate",       "LFO", PageA, 79, 0, 127, 48, hw::kPotLfo2Rate, false),
        VC_P("lfo2_shape",      "LFO 2 Shape",      "LFO", PageA, 80, 0, 67,  0,  -1, false),
        VC_P("lfo2_env_mode",   "LFO 2 Env Mode",   "LFO", PageA, 81, 0, 1,   0,  -1, false),
        VC_C("lfo2_mode",       "LFO 2 Mode",       "LFO", PageA, 82, 0, -1, kLfoModeNames),
        VC_P("lfo2_symmetry",   "LFO 2 Contour",    "LFO", PageA, 83, 0, 127, 64, -1, true),
        VC_P("lfo2_keyfollow",  "LFO 2 Keyfollow",  "LFO", PageA, 84, 0, 127, 0,  -1, false),
        VC_P("lfo2_keytrigger", "LFO 2 Keytrigger", "LFO", PageA, 85, 0, 127, 0,  -1, false),
        VC_P("lfo2_shape12",    "LFO 2 -> Shape12", "LFO", PageA, 86, 0, 127, 64, -1, true),
        VC_P("lfo2_fm",         "LFO 2 -> FM",      "LFO", PageA, 87, 0, 127, 64, -1, true),
        VC_P("lfo2_cutoff1",    "LFO 2 -> Cutoff1", "LFO", PageA, 88, 0, 127, 64, -1, true),
        VC_P("lfo2_cutoff2",    "LFO 2 -> Cutoff2", "LFO", PageA, 89, 0, 127, 64, -1, true),
        VC_P("lfo2_pan",        "LFO 2 -> Pan",     "LFO", PageA, 90, 0, 127, 64, -1, true),
        VC_C("lfo2_clock",      "LFO 2 Clock",      "LFO", PageB, 19, 0, -1, kLfoClockDivNames),
        VC_P("lfo2_assign_dst", "LFO 2 Assign Dst", "LFO", PageB, 81, 0, 122, 0,  -1, false),
        VC_P("lfo2_assign_amt", "LFO 2 Assign Amt", "LFO", PageB, 82, 0, 127, 64, -1, true),

        VC_P("lfo3_rate",       "LFO 3 Rate",       "LFO", PageB, 7,  0, 127, 48, -1, false),
        VC_P("lfo3_shape",      "LFO 3 Shape",      "LFO", PageB, 8,  0, 67,  0,  -1, false),
        VC_C("lfo3_mode",       "LFO 3 Mode",       "LFO", PageB, 9,  0, -1, kLfoModeNames),
        VC_P("lfo3_keyfollow",  "LFO 3 Keyfollow",  "LFO", PageB, 10, 0, 127, 0,  -1, false),
        VC_C("lfo3_dest",       "LFO 3 Dest",       "LFO", PageB, 11, 0, -1, kLfo3DestNames),
        VC_P("lfo3_amt",        "LFO 3 Amount",     "LFO", PageB, 12, 0, 127, 0,  -1, false),
        VC_P("lfo3_fade",       "LFO 3 Fade-In",    "LFO", PageB, 13, 0, 127, 0,  -1, false),
        VC_C("lfo3_clock",      "LFO 3 Clock",      "LFO", PageB, 21, 0, -1, kLfoClockDivNames),

        // Oscillators 1, 2, 3 & Mixer
        VC_P("osc1_shape",      "Osc 1 Shape",      "Oscillators", PageA, 17, 0, 127, 64, hw::kPotOsc1Shape, true),
        VC_P("osc1_pw",         "Osc 1 Wave/PW",    "Oscillators", PageA, 18, 0, 127, 64, hw::kPotOsc1Pw, false),
        VC_P("osc1_wave",       "Osc 1 Wave Sel",   "Oscillators", PageA, 19, 0, 63,  0,  -1, false),
        VC_P("osc1_semi",       "Osc 1 Semitone",   "Oscillators", PageA, 20, 0, 127, 64, -1, true),
        VC_P("osc1_keyfollow",  "Osc 1 Keyfollow",  "Oscillators", PageA, 21, 0, 127, 96, -1, true),
        VC_P("osc2_shape",      "Osc 2 Shape",      "Oscillators", PageA, 22, 0, 127, 64, hw::kPotOsc2Shape, true),
        VC_P("osc2_pw",         "Osc 2 Wave/PW",    "Oscillators", PageA, 23, 0, 127, 64, hw::kPotOsc2Pw, false),
        VC_P("osc2_wave",       "Osc 2 Wave Sel",   "Oscillators", PageA, 24, 0, 63,  0,  -1, false),
        VC_P("osc2_semi",       "Osc 2 Semitone",   "Oscillators", PageA, 25, 0, 127, 64, hw::kPotOsc2Semitone, true),
        VC_P("osc2_detune",     "Osc 2 Detune",     "Oscillators", PageA, 26, 0, 127, 0,  hw::kPotOsc2Detune, false),
        VC_P("osc2_fm_amt",     "Osc 2 FM Amount",  "Oscillators", PageA, 27, 0, 127, 0,  hw::kPotOsc2FmAmount, false),
        VC_P("osc2_sync",       "Osc 2 Sync",       "Oscillators", PageA, 28, 0, 1,   0,  -1, false),
        VC_P("osc2_flt_env",    "Osc 2 FltEnv->Pt", "Oscillators", PageA, 29, 0, 127, 64, -1, true),
        VC_P("osc2_fm_env",     "Osc 2 FltEnv->FM", "Oscillators", PageA, 30, 0, 127, 64, -1, true),
        VC_P("osc2_keyfollow",  "Osc 2 Keyfollow",  "Oscillators", PageA, 31, 0, 127, 96, -1, true),
        VC_C("osc_fm_mode",     "FM Mode",          "Oscillators", PageB, 34, 0, -1, kFmModeNames),
        VC_P("osc_init_phase",  "Osc Init Phase",   "Oscillators", PageB, 35, 0, 127, 0,  -1, false),
        VC_P("osc3_mode",       "Osc 3 Mode",       "Oscillators", PageB, 41, 0, 67,  0,  -1, false),
        VC_P("osc3_vol",        "Osc 3 Volume",     "Oscillators", PageB, 42, 0, 127, 64, -1, false),
        VC_P("osc3_semi",       "Osc 3 Semitone",   "Oscillators", PageB, 43, 0, 127, 64, -1, true),
        VC_P("osc3_detune",     "Osc 3 Detune",     "Oscillators", PageB, 44, 0, 127, 0,  -1, false),

        VC_P("osc_balance",     "Osc Balance",      "Mixer", PageA, 33, 0, 127, 64, hw::kPotOscBalance, true),
        VC_P("sub_osc_vol",     "Sub Oscillator",   "Mixer", PageA, 34, 0, 127, 0,  hw::kPotSubOsc, false),
        VC_C("sub_osc_shape",   "Sub Osc Shape",    "Mixer", PageA, 35, 0, -1, kSubShapeNames),
        VC_P("osc_vol",         "Osc Vol / Sat",    "Mixer", PageA, 36, 0, 127, 64, hw::kPotOscVolume, true),
        VC_P("noise_vol",       "Noise Volume",     "Mixer", PageA, 37, 0, 127, 0,  -1, false),
        VC_P("ringmod_vol",     "Ring Modulator",   "Mixer", PageA, 38, 0, 127, 0,  -1, false),

        // Filters & Filter Envelope
        VC_P("cutoff1",            "Cutoff 1",         "Filters", PageA, 40, 0, 127, 127, hw::kPotCutoff1, false),
        VC_P("cutoff2",            "Cutoff 2",         "Filters", PageA, 41, 0, 127, 64,  hw::kPotCutoff2, true),
        VC_P("resonance1",         "Resonance 1",      "Filters", PageA, 42, 0, 127, 0,   hw::kPotResonance, false),
        VC_P("resonance2",         "Resonance 2",      "Filters", PageA, 43, 0, 127, 0,   -1, false),
        VC_P("flt_env_amt1",       "Filter Env Amt 1", "Filters", PageA, 44, 0, 127, 64,  hw::kPotFltEnvAmount, false),
        VC_P("flt_env_amt2",       "Filter Env Amt 2", "Filters", PageA, 45, 0, 127, 64,  -1, false),
        VC_P("flt_keyfollow1",     "Keyfollow 1",      "Filters", PageA, 46, 0, 127, 64,  hw::kPotFltKeyFollow, true),
        VC_P("flt_keyfollow2",     "Keyfollow 2",      "Filters", PageA, 47, 0, 127, 64,  -1, true),
        VC_P("flt_balance",        "Filter Balance",   "Filters", PageA, 48, 0, 127, 64,  hw::kPotFltBalance, true),
        VC_C("saturation_curve",   "Saturation Curve", "Filters", PageA, 49, 0, -1, kSaturationNames),
        VC_C("flt1_mode",          "Filter 1 Mode",    "Filters", PageA, 51, 0, -1, kFilterModeNames),
        VC_C("flt2_mode",          "Filter 2 Mode",    "Filters", PageA, 52, 0, -1, kFilterModeNames),
        VC_C("flt_routing",        "Filter Routing",   "Filters", PageA, 53, 0, -1, kFilterRoutingNames),
        VC_C("flt1_env_pol",       "Filter 1 Env Pol", "Filters", PageB, 30, 1, -1, kEnvPolNames),
        VC_C("flt2_env_pol",       "Filter 2 Env Pol", "Filters", PageB, 31, 1, -1, kEnvPolNames),
        VC_P("cutoff_link",        "Cutoff 2 Link",    "Filters", PageB, 32, 0, 1,   1,   -1, false),
        VC_P("flt_keyfollow_base", "Keyfollow Base",   "Filters", PageB, 33, 0, 127, 36,  -1, false),
        VC_P("flt_attack",         "Filter Attack",    "Filters", PageA, 54, 0, 127, 0,   hw::kPotFltAttack, false),
        VC_P("flt_decay",          "Filter Decay",     "Filters", PageA, 55, 0, 127, 46,  hw::kPotFltDecay, false),
        VC_P("flt_sustain",        "Filter Sustain",   "Filters", PageA, 56, 0, 127, 64,  hw::kPotFltSustain, false),
        VC_P("flt_sustain_time",   "Filter Sust Time", "Filters", PageA, 57, 0, 127, 64,  hw::kPotFltSustainTime, true),
        VC_P("flt_release",        "Filter Release",   "Filters", PageA, 58, 0, 127, 32,  hw::kPotFltRelease, false),

        // Amplifier Envelope
        VC_P("amp_attack",      "Amp Attack",       "Amplifier", PageA, 59, 0, 127, 0,   hw::kPotAmpAttack, false),
        VC_P("amp_decay",       "Amp Decay",        "Amplifier", PageA, 60, 0, 127, 127, hw::kPotAmpDecay, false),
        VC_P("amp_sustain",     "Amp Sustain",      "Amplifier", PageA, 61, 0, 127, 127, hw::kPotAmpSustain, false),
        VC_P("amp_sustain_time","Amp Sust Time",    "Amplifier", PageA, 62, 0, 127, 64,  hw::kPotAmpSustainTime, true),
        VC_P("amp_release",     "Amp Release",      "Amplifier", PageA, 63, 0, 127, 24,  hw::kPotAmpRelease, false),

        // Unison & External Input
        VC_C("unison_mode",     "Unison Mode",      "Voice", PageA, 97,  0, -1, kUnisonModeNames),
        VC_P("unison_detune",   "Unison Detune",    "Voice", PageA, 98,  0, 127, 32, -1, false),
        VC_P("unison_pan",      "Unison PanSpread", "Voice", PageA, 99,  0, 127, 64, -1, false),
        VC_P("unison_lfo",      "Unison LFO Phase", "Voice", PageA, 100, 0, 127, 64, -1, true),
        VC_C("input_mode",      "Input Mode",       "Voice", PageA, 101, 0, -1, kInputModeNames),
        VC_C("input_select",    "Input Select",     "Voice", PageA, 102, 1, -1, kInputSelectNames),
        VC_P("input_ringmod",   "Input Ringmod",    "Voice", PageB, 99,  0, 127, 0,  -1, false),
        VC_P("input_follower",  "Input Follower",   "Voice", PageB, 38,  0, 1,   0,  -1, false),

        // Reverb & Delay (OS 4.90 shared PageA #114..#118: gated by delay_rev_mode)
        VC_C("delay_rev_mode",  "Delay/Rev Mode",   "FX", PageA, 112, 0, -1, kDelayReverbModeNames),
        VC_P("delay_rev_send",  "Delay/Rev Send",   "FX", PageA, 113, 0, 127, 0,  -1, false),
        VC_P("delay_time",      "Delay Time",       "FX", PageA, 114, 0, 127, 48, -1, false),
        VC_P("delay_feedback",  "Delay Feedback",   "FX", PageA, 115, 0, 127, 32, -1, false),
        VC_P("delay_rate",      "Delay Rate",       "FX", PageA, 116, 0, 127, 16, -1, false),
        VC_P("delay_depth",     "Delay Depth",      "FX", PageA, 117, 0, 127, 12, -1, false),
        VC_C("delay_lfo_shape", "Delay LFO Shape",  "FX", PageA, 118, 0, -1, kLfoShapeBaseNames),
        VC_P("delay_color",     "Delay/Rev Color",  "FX", PageA, 119, 0, 127, 64, -1, true),
        VC_C("delay_clock",     "Delay Clock",      "FX", PageB, 20,  0, -1, kClockDivNames),
        VC_P("reverb_predelay", "Reverb Predelay",  "FX", PageA, 114, 0, 127, 0,  -1, false),
        VC_P("reverb_feedback", "Reverb Feedback",  "FX", PageA, 115, 0, 127, 0,  -1, false),
        VC_P("reverb_decay",    "Reverb Decay",     "FX", PageA, 116, 0, 127, 64, -1, false),
        VC_C("reverb_type",     "Reverb Type",      "FX", PageA, 117, 2, -1, kReverbTypeNames),
        VC_P("reverb_damping",  "Reverb Damping",   "FX", PageA, 118, 0, 127, 64, -1, false),

        // 6-Stage Phaser, Chorus, Analog Boost, Distortion, Vocoder
        VC_C("phaser_mode",      "Phaser Stages",    "FX", PageB, 84,  3, -1, kPhaserModeNames),
        VC_P("phaser_mix",       "Phaser Mix",       "FX", PageB, 85,  0, 127, 0,  -1, false),
        VC_P("phaser_rate",      "Phaser Rate",      "FX", PageB, 86,  0, 127, 32, -1, false),
        VC_P("phaser_depth",     "Phaser Depth",     "FX", PageB, 87,  0, 127, 64, -1, false),
        VC_P("phaser_freq",      "Phaser Frequency", "FX", PageB, 88,  0, 127, 64, -1, false),
        VC_P("phaser_feedback",  "Phaser Feedback",  "FX", PageB, 89,  0, 127, 64, -1, true),
        VC_P("phaser_spread",    "Phaser Spread",    "FX", PageB, 90,  0, 127, 32, -1, false),

        VC_P("chorus_mix",       "Chorus Mix",       "FX", PageA, 105, 0, 127, 0,  -1, false),
        VC_P("chorus_rate",      "Chorus Rate",      "FX", PageA, 106, 0, 127, 48, -1, false),
        VC_P("chorus_depth",     "Chorus Depth",     "FX", PageA, 107, 0, 127, 32, -1, false),
        VC_P("chorus_delay",     "Chorus Delay",     "FX", PageA, 108, 0, 127, 64, -1, false),
        VC_P("chorus_feedback",  "Chorus Feedback",  "FX", PageA, 109, 0, 127, 64, -1, true),
        VC_C("chorus_lfo",       "Chorus LFO Shape", "FX", PageA, 110, 0, -1, kLfoShapeBaseNames),

        VC_P("analog_boost",     "Analog Boost",     "FX", PageB, 97,  0, 127, 0,  -1, false),
        VC_P("analog_boost_tn",  "Analog Boost Tune","FX", PageB, 98,  0, 127, 64, -1, false),
        VC_C("distortion_curve", "Distortion Curve", "FX", PageB, 100, 0, -1, kDistortionCurveNames),
        VC_P("distortion_int",   "Distortion Int",   "FX", PageB, 101, 0, 127, 0,  -1, false),

        VC_C("vocoder_mode",     "Vocoder Mode",     "Vocoder", PageB, 39, 0, -1, kVocoderModeNames),

        // Arpeggiator & Clock
        VC_C("arp_mode",        "Arp Mode",         "Arp", PageB, 1,  0, -1, kArpModeNames),
        VC_P("arp_pattern",     "Arp Pattern",      "Arp", PageB, 2,  0, 63,  0,  -1, false),
        VC_P("arp_octave",      "Arp Octave Range", "Arp", PageB, 3,  0, 3,   0,  -1, false),
        VC_P("arp_hold",        "Arp Hold",         "Arp", PageB, 4,  0, 1,   0,  -1, false),
        VC_P("arp_note_len",    "Arp Note Length",  "Arp", PageB, 5,  0, 127, 64, -1, true),
        VC_P("arp_swing",       "Arp Swing",        "Arp", PageB, 6,  0, 127, 0,  -1, false),
        VC_P("clock_tempo",     "Clock Tempo",      "Arp", PageB, 16, 0, 127, 57, -1, false),
        // Arp Clock runs Off..1/1, the first 18 entries of the LFO clock list.
        ParamSpec{ "arp_clock", "Arp Clock", "Arp", ParamPage::PageB, 17, 0, 17, 4, -1, false, kLfoClockDivNames, 18 },

        // Velocity Modulation (OS 4.90)
        VC_P("vel_osc1_shape",  "Vel -> Osc 1 Shp", "Velocity", PageB, 47, 0, 127, 64, -1, true),
        VC_P("vel_osc2_shape",  "Vel -> Osc 2 Shp", "Velocity", PageB, 48, 0, 127, 64, -1, true),
        VC_P("vel_pw",          "Vel -> PW",        "Velocity", PageB, 49, 0, 127, 64, -1, true),
        VC_P("vel_fm_amt",      "Vel -> FM Amt",    "Velocity", PageB, 50, 0, 127, 64, -1, true),
        VC_P("vel_flt1_env",    "Vel -> Flt 1 Env", "Velocity", PageB, 54, 0, 127, 64, -1, true),
        VC_P("vel_flt2_env",    "Vel -> Flt 2 Env", "Velocity", PageB, 55, 0, 127, 64, -1, true),
        VC_P("vel_reso1",       "Vel -> Reso 1",    "Velocity", PageB, 56, 0, 127, 64, -1, true),
        VC_P("vel_reso2",       "Vel -> Reso 2",    "Velocity", PageB, 57, 0, 127, 64, -1, true),
        VC_P("vel_volume",      "Vel -> Volume",    "Velocity", PageB, 60, 0, 127, 64, -1, true),
        VC_P("vel_panorama",    "Vel -> Panorama",  "Velocity", PageB, 61, 0, 127, 64, -1, true),

        // 3x6 Modulation Matrix (OS 4.90 Assign 1..3)
        VC_C("mod1_src",  "Mod 1 Source", "ModMatrix", PageB, 64, 0, -1, kModSourceNames),
        VC_P("mod1_dst1", "Mod 1 Dest 1", "ModMatrix", PageB, 65, 0, 122, 0,  -1, false),
        VC_P("mod1_amt1", "Mod 1 Amt 1",  "ModMatrix", PageB, 66, 0, 127, 64, -1, true),
        VC_C("mod2_src",  "Mod 2 Source", "ModMatrix", PageB, 67, 0, -1, kModSourceNames),
        VC_P("mod2_dst1", "Mod 2 Dest 1", "ModMatrix", PageB, 68, 0, 122, 0,  -1, false),
        VC_P("mod2_amt1", "Mod 2 Amt 1",  "ModMatrix", PageB, 69, 0, 127, 64, -1, true),
        VC_P("mod2_dst2", "Mod 2 Dest 2", "ModMatrix", PageB, 70, 0, 122, 0,  -1, false),
        VC_P("mod2_amt2", "Mod 2 Amt 2",  "ModMatrix", PageB, 71, 0, 127, 64, -1, true),
        VC_C("mod3_src",  "Mod 3 Source", "ModMatrix", PageB, 72, 0, -1, kModSourceNames),
        VC_P("mod3_dst1", "Mod 3 Dest 1", "ModMatrix", PageB, 73, 0, 122, 0,  -1, false),
        VC_P("mod3_amt1", "Mod 3 Amt 1",  "ModMatrix", PageB, 74, 0, 127, 64, -1, true),
        VC_P("mod3_dst2", "Mod 3 Dest 2", "ModMatrix", PageB, 75, 0, 122, 0,  -1, false),
        VC_P("mod3_amt2", "Mod 3 Amt 2",  "ModMatrix", PageB, 76, 0, 127, 64, -1, true),
        VC_P("mod3_dst3", "Mod 3 Dest 3", "ModMatrix", PageB, 77, 0, 122, 0,  -1, false),
        VC_P("mod3_amt3", "Mod 3 Amt 3",  "ModMatrix", PageB, 78, 0, 127, 64, -1, true),

        // 16-Part Multi Mixer (Vol & Pan)
        VC_P("part01_vol", "Part 1 Vol",  "Multi", MultiPartVol, 0,  0, 127, 100, -1, false),
        VC_P("part02_vol", "Part 2 Vol",  "Multi", MultiPartVol, 1,  0, 127, 100, -1, false),
        VC_P("part03_vol", "Part 3 Vol",  "Multi", MultiPartVol, 2,  0, 127, 100, -1, false),
        VC_P("part04_vol", "Part 4 Vol",  "Multi", MultiPartVol, 3,  0, 127, 100, -1, false),
        VC_P("part05_vol", "Part 5 Vol",  "Multi", MultiPartVol, 4,  0, 127, 100, -1, false),
        VC_P("part06_vol", "Part 6 Vol",  "Multi", MultiPartVol, 5,  0, 127, 100, -1, false),
        VC_P("part07_vol", "Part 7 Vol",  "Multi", MultiPartVol, 6,  0, 127, 100, -1, false),
        VC_P("part08_vol", "Part 8 Vol",  "Multi", MultiPartVol, 7,  0, 127, 100, -1, false),
        VC_P("part09_vol", "Part 9 Vol",  "Multi", MultiPartVol, 8,  0, 127, 100, -1, false),
        VC_P("part10_vol", "Part 10 Vol", "Multi", MultiPartVol, 9,  0, 127, 100, -1, false),
        VC_P("part11_vol", "Part 11 Vol", "Multi", MultiPartVol, 10, 0, 127, 100, -1, false),
        VC_P("part12_vol", "Part 12 Vol", "Multi", MultiPartVol, 11, 0, 127, 100, -1, false),
        VC_P("part13_vol", "Part 13 Vol", "Multi", MultiPartVol, 12, 0, 127, 100, -1, false),
        VC_P("part14_vol", "Part 14 Vol", "Multi", MultiPartVol, 13, 0, 127, 100, -1, false),
        VC_P("part15_vol", "Part 15 Vol", "Multi", MultiPartVol, 14, 0, 127, 100, -1, false),
        VC_P("part16_vol", "Part 16 Vol", "Multi", MultiPartVol, 15, 0, 127, 100, -1, false),
        VC_P("part01_pan", "Part 1 Pan",  "Multi", MultiPartPan, 0,  0, 127, 64,  -1, true),
        VC_P("part02_pan", "Part 2 Pan",  "Multi", MultiPartPan, 1,  0, 127, 64,  -1, true),
        VC_P("part03_pan", "Part 3 Pan",  "Multi", MultiPartPan, 2,  0, 127, 64,  -1, true),
        VC_P("part04_pan", "Part 4 Pan",  "Multi", MultiPartPan, 3,  0, 127, 64,  -1, true),
        VC_P("part05_pan", "Part 5 Pan",  "Multi", MultiPartPan, 4,  0, 127, 64,  -1, true),
        VC_P("part06_pan", "Part 6 Pan",  "Multi", MultiPartPan, 5,  0, 127, 64,  -1, true),
        VC_P("part07_pan", "Part 7 Pan",  "Multi", MultiPartPan, 6,  0, 127, 64,  -1, true),
        VC_P("part08_pan", "Part 8 Pan",  "Multi", MultiPartPan, 7,  0, 127, 64,  -1, true),
        VC_P("part09_pan", "Part 9 Pan",  "Multi", MultiPartPan, 8,  0, 127, 64,  -1, true),
        VC_P("part10_pan", "Part 10 Pan", "Multi", MultiPartPan, 9,  0, 127, 64,  -1, true),
        VC_P("part11_pan", "Part 11 Pan", "Multi", MultiPartPan, 10, 0, 127, 64,  -1, true),
        VC_P("part12_pan", "Part 12 Pan", "Multi", MultiPartPan, 11, 0, 127, 64,  -1, true),
        VC_P("part13_pan", "Part 13 Pan", "Multi", MultiPartPan, 12, 0, 127, 64,  -1, true),
        VC_P("part14_pan", "Part 14 Pan", "Multi", MultiPartPan, 13, 0, 127, 64,  -1, true),
        VC_P("part15_pan", "Part 15 Pan", "Multi", MultiPartPan, 14, 0, 127, 64,  -1, true),
        VC_P("part16_pan", "Part 16 Pan", "Multi", MultiPartPan, 15, 0, 127, 64,  -1, true)
    };
    return kSpecs;
}

#undef VC_P
#undef VC_C

inline constexpr bool isReverbDelayMode(int delayRevMode) noexcept {
    return delayRevMode >= 2 && delayRevMode <= 4; // Reverb, Rev+Feedb1, Rev+Feedb2
}

inline constexpr bool isSharedDelayReverbIndex(uint8_t index) noexcept {
    return index >= 114u && index <= 118u;
}

inline bool isSharedReverbParam(const ParamSpec& s) noexcept {
    return s.page == ParamPage::PageA && isSharedDelayReverbIndex(s.index) &&
           std::strncmp(s.id, "reverb_", 7) == 0;
}

inline bool isSharedDelayParam(const ParamSpec& s) noexcept {
    return s.page == ParamPage::PageA && isSharedDelayReverbIndex(s.index) &&
           std::strncmp(s.id, "reverb_", 7) != 0;
}

inline const ParamSpec* findParamSpec(const juce::String& id) {
    for (const auto& s : paramSpecs()) {
        if (id == s.id)
            return &s;
    }
    return nullptr;
}

inline const ParamSpec* findParamSpecForPot(int hwPot) {
    for (const auto& s : paramSpecs()) {
        if (s.hwPot == hwPot)
            return &s;
    }
    return nullptr;
}

// OS 4.90 names destinations 0..116 (ArpPattern). Higher values stay in the host range only.
inline constexpr int kLastModDest = 116;
// The LCD shows an arrow where these names have '>'.
inline constexpr const char* kModDestNames[kLastModDest + 1] = {
    "Off", "PatchVol", "ChannelVol", "Panorama", "Transpose", "Portamento", "Osc1Shape", "Osc1PlsWdh",
    "Osc1WavSel", "Osc1Pitch", "Osc1Keyflw", "Osc2Shape", "Osc2PlsWdh", "Osc2WavSel", "Osc2Pitch",
    "Osc2Detune", "Osc2FmAmt", "Osc2EnvAmt", "FmEnvAmt", "Osc2Keyflw", "OscBalance", "SubOscVol",
    "OscMainVol", "NoiseVol", "Cutoff", "Cutoff2", "Filt1Reso", "Filt2Reso", "Flt1EnvAmt", "Flt2EnvAmt",
    "Flt1Keyflw", "Flt2Keyflw", "FltBalance", "FltAttack", "FltDecay", "FltSustain", "FltSusTime",
    "FltRelease", "AmpAttack", "AmpDecay", "AmpSustain", "AmpSusTime", "AmpRelease", "Lfo1Rate", "Lfo1Cont",
    "Lfo1>Osc1", "Lfo1>Osc2", "Lfo1>PlsWd", "Lfo1>Reso", "Lfo1>FltGn", "Lfo2Rate", "Lfo2Cont", "Lfo2>Shape",
    "Lfo2>Fm", "Lfo2>Cut1", "Lfo2>Cut2", "Lfo2>Pan", "Lfo3Rate", "Lfo3OscAmt", "UniDetune", "UniSpread",
    "UniLfoPhs", "ChorusMix", "ChorusRate", "ChorusDpth", "ChorusDly", "ChorusFeed", "EffectSend",
    "DelayTime", "DelayFeed", "DelayRate", "DelayDepth", "Osc1ShpVel", "Osc2ShpVel", "PlsWhdVel", "FmAmtVel",
    "Flt1EnvVel", "Flt2EnvVel", "Reso1Vel", "Reso2Vel", "AmpVel", "PanVel", "Ass1Amt1", "Ass2Amt1",
    "Ass2Amt2", "Ass3Amt1", "Ass3Amt2", "Ass3Amt3", "OscInitPhs", "PunchInt", "RingMod", "NoiseColor",
    "DelayColor", "ABoostInt", "ABoostTune", "DistInt", "RingmodMix", "Osc3Volume", "Osc3Semi", "Osc3Detune",
    "Lfo1AssAmt", "Lfo2AssAmt", "PhaserMix", "PhaserRate", "PhaserDept", "PhaserFreq", "PhaserFdbk",
    "PhaserSprd", "RevbDecay", "RevDamping", "RevbColor", "RevPredely", "RevFeedbck", "SecBalance",
    "ArpNoteLen", "ArpSwing", "ArpPattern"
};

inline int boardValueFor(const ParamSpec& s, int v) {
    const int clamped = std::clamp(v, s.minVal, s.maxVal);
    return (s.minVal == 0 && s.maxVal == 122) ? std::min(clamped, kLastModDest) : clamped;
}

inline juce::String formatParamValue(const ParamSpec& s, int v) {
    const int clamped = std::clamp(v, s.minVal, s.maxVal);
    if (s.choices != nullptr && clamped >= 0 && clamped < s.numChoices)
        return s.choices[clamped];
    if (std::strcmp(s.id, "osc3_mode") == 0) {
        static constexpr const char* kOsc3Base[6] = { "Off", "Slave", "Saw", "Pulse", "Sin", "Tri" };
        if (clamped < 6)
            return kOsc3Base[clamped];
        return "Wave " + juce::String(clamped - 3);
    }
    if (std::strcmp(s.id, "clock_tempo") == 0)
        return juce::String(clamped + 63) + " BPM";
    if (std::strcmp(s.id, "arp_swing") == 0)
        return juce::String(50.0 + clamped * 25.0 / 127.0, 1) + "%";
    if (std::strcmp(s.id, "arp_octave") == 0)
        return juce::String(clamped + 1);
    // The OS 4.90 note table runs C-2..G8, so middle C (60) is C3.
    if (std::strcmp(s.id, "flt_keyfollow_base") == 0)
        return juce::MidiMessage::getMidiNoteName(clamped, true, true, 3);
    // OS 4.90 shows Sin, Tri, then Wave 3 to 64.
    if (std::strcmp(s.id, "osc1_wave") == 0 || std::strcmp(s.id, "osc2_wave") == 0)
        return (clamped < 2) ? juce::String(kLfoShapeBaseNames[clamped]) : ("Wave " + juce::String(clamped + 1));
    if (std::strcmp(s.id, "lfo1_shape") == 0 || std::strcmp(s.id, "lfo2_shape") == 0
        || std::strcmp(s.id, "lfo3_shape") == 0)
        return (clamped < 6) ? juce::String(kLfoShapeBaseNames[clamped]) : ("Wave " + juce::String(clamped - 3));
    if (s.minVal == 0 && s.maxVal == 122)
        return kModDestNames[std::min(clamped, kLastModDest)];
    if (s.bipolar) {
        const int signedV = clamped - 64;
        return (signedV > 0) ? ("+" + juce::String(signedV)) : juce::String(signedV);
    }
    if (s.minVal == 0 && s.maxVal == 1)
        return (clamped != 0) ? "On" : "Off";
    return juce::String(clamped);
}

inline juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout() {
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    std::map<juce::String, std::unique_ptr<juce::AudioProcessorParameterGroup>> groups;
    std::vector<juce::String> order;

    for (const auto& s : paramSpecs()) {
        const juce::String gName(s.group);
        if (groups.find(gName) == groups.end()) {
            groups[gName] = std::make_unique<juce::AudioProcessorParameterGroup>(
                gName.toLowerCase(), gName, " ");
            order.push_back(gName);
        }
        const ParamSpec* specPtr = &s;
        if (s.choices != nullptr && s.numChoices > 1) {
            juce::StringArray arr;
            for (int i = 0; i < s.numChoices; ++i)
                arr.add(s.choices[i]);
            groups[gName]->addChild(std::make_unique<juce::AudioParameterChoice>(
                juce::ParameterID{ s.id, 1 }, s.name, arr, s.defaultVal));
            continue;
        }
        juce::AudioParameterIntAttributes attrs;
        attrs = attrs.withStringFromValueFunction(
            [specPtr](int val, int) { return formatParamValue(*specPtr, val); });
        // Typed text that matches a shown value gets that value. Unsigned bipolar integers also match "+N".
        attrs = attrs.withValueFromStringFunction([specPtr](const juce::String& text) {
            const auto typed = text.trim();
            for (int v = specPtr->minVal; v <= specPtr->maxVal; ++v)
                if (formatParamValue(*specPtr, v).equalsIgnoreCase(typed))
                    return v;
            if (specPtr->bipolar && typed.isNotEmpty() && !typed.startsWithChar('+') && !typed.startsWithChar('-')) {
                const juce::String plusTyped = "+" + typed;
                for (int v = specPtr->minVal; v <= specPtr->maxVal; ++v)
                    if (formatParamValue(*specPtr, v).equalsIgnoreCase(plusTyped))
                        return v;
            }
            return std::clamp(typed.getIntValue(), specPtr->minVal, specPtr->maxVal);
        });
        groups[gName]->addChild(std::make_unique<juce::AudioParameterInt>(
            juce::ParameterID{ s.id, 1 }, s.name, s.minVal, s.maxVal, s.defaultVal, attrs));
    }

    for (const auto& gName : order)
        layout.add(std::move(groups[gName]));

    auto unisonGroup = std::make_unique<juce::AudioProcessorParameterGroup>(
        "analog_unison", "Analog Unison", " | ");
    unisonGroup->addChild(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{ "openam_unison_on", 1 }, "Analog Unison", false));
    unisonGroup->addChild(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{ "openam_unison_model", 1 }, "Unison Model",
        juce::StringArray{ "Classic", "Analog 60%", "Analog Full" }, 1));
    unisonGroup->addChild(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{ "openam_unison_voices", 1 }, "Unison Voices", 2, 12, 4));
    unisonGroup->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "openam_unison_detune", 1 }, "Unison Detune",
        juce::NormalisableRange<float>(0.0f, 50.0f, 0.1f), 14.0f,
        juce::AudioParameterFloatAttributes().withLabel("ct")
            .withValueFromStringFunction([](const juce::String& s) {
                return std::clamp(s.trim().trimCharactersAtEnd(" ctCT").getFloatValue(), 0.0f, 50.0f);
            })));
    unisonGroup->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "openam_unison_spread", 1 }, "Unison Spread",
        juce::NormalisableRange<float>(0.0f, 100.0f, 0.1f), 75.0f,
        juce::AudioParameterFloatAttributes().withLabel("%")
            .withValueFromStringFunction([](const juce::String& s) {
                return std::clamp(s.trim().trimCharactersAtEnd(" %").getFloatValue(), 0.0f, 100.0f);
            })));
    unisonGroup->addChild(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{ "openam_unison_body", 1 }, "Unison Body Anchor", true));
    unisonGroup->addChild(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{ "openam_unison_vintage", 1 }, "Unison Vintage Trim", true));
    layout.add(std::move(unisonGroup));
    return layout;
}

inline bool isVirusParamChangeSysex(const uint8_t* data, size_t size) noexcept {
    if (data == nullptr || size != 11u)
        return false;
    return data[0] == 0xF0u && data[1] == 0x00u && data[2] == 0x20u &&
           data[3] == 0x33u && data[4] == 0x01u && data[10] == 0xF7u &&
           (data[6] == static_cast<uint8_t>(ParamPage::PageA) ||
            data[6] == static_cast<uint8_t>(ParamPage::PageB) ||
            data[6] == static_cast<uint8_t>(ParamPage::PageC));
}

// Build an 11-byte Virus SysEx parameter change (F0 00 20 33 01 <dev> <page> <part> <param> <val> F7).
// Virus B/Classic protocol uses header F0 00 20 33 01 <devId=0x10 omni> <cmd> ...
inline int buildParamChangeSysex(ParamPage page, uint8_t part, uint8_t param, uint8_t value, uint8_t out[11]) noexcept {
    if (out == nullptr || (page != ParamPage::PageA && page != ParamPage::PageB && page != ParamPage::PageC))
        return 0;
    out[0] = 0xF0u;
    out[1] = 0x00u;
    out[2] = 0x20u;
    out[3] = 0x33u;
    out[4] = 0x01u;
    out[5] = 0x10u; // Omni device ID
    out[6] = static_cast<uint8_t>(page);
    out[7] = static_cast<uint8_t>(part & 0x7Fu);
    out[8] = static_cast<uint8_t>(param & 0x7Fu);
    out[9] = static_cast<uint8_t>(value & 0x7Fu);
    out[10] = 0xF7u;
    return 11;
}

inline uint8_t computeSingleDumpChecksum(const uint8_t frame267[267]) noexcept {
    uint32_t sum = 0;
    for (size_t i = 5u; i < 265u; ++i)
        sum += frame267[i];
    return static_cast<uint8_t>(sum & 0x7Fu);
}

// Build a 267-byte Virus SysEx dump frame (0x10=Single, 0x11=Multi) with checksum.
inline std::vector<uint8_t> buildDumpSysex(uint8_t cmdByte, uint8_t bankByte, uint8_t program,
                                           const uint8_t data256[256]) {
    if (data256 == nullptr)
        return {};
    std::vector<uint8_t> out(267, 0);
    out[0] = 0xF0u;
    out[1] = 0x00u;
    out[2] = 0x20u;
    out[3] = 0x33u;
    out[4] = 0x01u;
    out[5] = 0x10u; // Omni device ID
    out[6] = static_cast<uint8_t>(cmdByte & 0x7Fu);
    out[7] = static_cast<uint8_t>(bankByte & 0x7Fu);
    out[8] = static_cast<uint8_t>(program & 0x7Fu);
    for (size_t i = 0u; i < 256u; ++i)
        out[9u + i] = static_cast<uint8_t>(data256[i] & 0x7Fu);
    out[265] = computeSingleDumpChecksum(out.data());
    out[266] = 0xF7u;
    return out;
}

// Build a 267-byte Virus Single Dump preserving byte[0] (0x07 for OS 4.90) and all reserved bytes.
inline std::vector<uint8_t> buildSingleDumpSysex(uint8_t bankByte, uint8_t program, const uint8_t data256[256]) {
    return buildDumpSysex(0x10u, bankByte, program, data256);
}

// Build a 267-byte Virus Multi Dump (cmd 0x11; bank 0x00=edit, 0x01=Multi RAM bank).
inline std::vector<uint8_t> buildMultiDumpSysex(uint8_t bankByte, uint8_t program, const uint8_t data256[256]) {
    return buildDumpSysex(0x11u, bankByte, program, data256);
}

// Extract one or more 267-byte Virus Single dumps (including Virus A/B ver <= 0x07) with checksum validation.
inline std::vector<ParsedSingleDump> parseSingleDumpsWithAddressFromSysex(const uint8_t* data, size_t size) {
    std::vector<ParsedSingleDump> dumps;
    if (data == nullptr || size < 267u)
        return dumps;
    size_t i = 0u;
    while (i + 267u <= size) {
        if (data[i] != 0xF0u) {
            ++i;
            continue;
        }
        const uint8_t* frame = data + i;
        const bool headerOk = (frame[1] == 0x00u && frame[2] == 0x20u &&
                               frame[3] == 0x33u && frame[4] == 0x01u &&
                               frame[6] == 0x10u && frame[266] == 0xF7u);
        if (!headerOk) {
            ++i;
            continue;
        }
        bool sevenBitOk = true;
        for (size_t k = 5u; k < 266u; ++k) {
            if ((frame[k] & 0x80u) != 0u) {
                sevenBitOk = false;
                break;
            }
        }
        if (!sevenBitOk || frame[265] != computeSingleDumpChecksum(frame)) {
            ++i;
            continue;
        }
        const uint8_t ver = frame[9];
        if (ver <= 0x07u) {
            ParsedSingleDump parsed;
            parsed.bank = static_cast<uint8_t>(frame[7] & 0x7Fu);
            parsed.program = static_cast<uint8_t>(frame[8] & 0x7Fu);
            std::memcpy(parsed.data.data(), frame + 9u, 256u);
            dumps.push_back(parsed);
        }
        i += 267u;
    }
    return dumps;
}

inline std::vector<std::array<uint8_t, 256>> parseSingleDumpsFromSysex(const uint8_t* data, size_t size) {
    const auto withAddr = parseSingleDumpsWithAddressFromSysex(data, size);
    std::vector<std::array<uint8_t, 256>> dumps;
    dumps.reserve(withAddr.size());
    for (const auto& entry : withAddr)
        dumps.push_back(entry.data);
    return dumps;
}

inline juce::String extractSingleName(const uint8_t data256[256]) {
    if (data256 == nullptr)
        return {};
    char buf[11]{};
    for (int i = 0; i < 10; ++i) {
        const uint8_t c = static_cast<uint8_t>(data256[240 + i] & 0x7Fu);
        buf[i] = (c >= 0x20u && c <= 0x7Eu) ? static_cast<char>(c) : ' ';
    }
    return juce::String(buf).trim();
}

inline juce::String extractMultiName(const uint8_t data256[256]) {
    if (data256 == nullptr)
        return {};
    char buf[11]{};
    for (int i = 0; i < 10; ++i) {
        const uint8_t c = static_cast<uint8_t>(data256[4 + i] & 0x7Fu);
        buf[i] = (c >= 0x20u && c <= 0x7Eu) ? static_cast<char>(c) : ' ';
    }
    return juce::String(buf).trim();
}

inline juce::String categoryNameForByte(uint8_t cat) {
    const uint8_t masked = static_cast<uint8_t>(cat & 0x7Fu);
    if (masked < 17u)
        return kCategoryNames[masked];
    return "Off";
}

inline uint8_t categoryByteForName(const juce::String& name) {
    const auto trimmed = name.trim();
    for (uint8_t i = 0u; i < 17u; ++i) {
        if (trimmed.equalsIgnoreCase(kCategoryNames[i]))
            return i;
    }
    return 0u;
}

} // namespace virusclassic
