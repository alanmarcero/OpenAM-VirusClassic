/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-VirusClassic) */
#include "ui/VirusClassicLook.h"
#include "ui/VirusClassicLcdFont.h"
#include "hw/VirusClassicHwMap.h"
#include "VirusClassicFonts.h"

#include <algorithm>
#include <cmath>

namespace virusclassic::ui {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kKnobStartRad = -kPi * 0.75f; // -135 deg from 12 o'clock
constexpr float kKnobSweepRad =  kPi * 1.50f; // 270 deg total travel

// Asymmetrical Fatar synth-action black-key center shifts per pitch class
constexpr float kBlackShift[12] = {
    0.0f, -0.09f, 0.0f, 0.09f, 0.0f, 0.0f, -0.10f, 0.0f, 0.0f, 0.0f, 0.10f, 0.0f
};

void drawInvertedPill(juce::Graphics& g, float cx, float cy, float w, float h,
                      const juce::String& text, const juce::Font& font,
                      juce::Colour ink, juce::Colour bg) {
    const auto r = juce::Rectangle<float>(w, h).withCentre({ cx, cy });
    g.setColour(ink);
    g.fillRoundedRectangle(r, 2.0f);
    g.setColour(bg);
    g.setFont(font);
    g.drawText(text, r.expanded(2.0f, 1.0f), juce::Justification::centred, false);
}

void drawBracketLabel(juce::Graphics& g, float x1, float x2, float y,
                      const juce::String& text, const juce::Font& font, bool ticksUp) {
    const float tickDir = ticksUp ? -4.0f : 4.0f;
    const float tw = std::max(28.0f, juce::GlyphArrangement::getStringWidth(font, text) + 10.0f);
    const float mid = 0.5f * (x1 + x2);
    g.setColour(Palette::kInkSoft.withAlpha(0.88f));
    g.drawLine(x1, y + tickDir, x1, y, 1.0f);
    g.drawLine(x2, y + tickDir, x2, y, 1.0f);
    if (mid - 0.5f * tw > x1 + 2.0f) {
        g.drawLine(x1, y, mid - 0.5f * tw, y, 1.0f);
        g.drawLine(mid + 0.5f * tw, y, x2, y, 1.0f);
    }
    g.setFont(font);
    g.setColour(Palette::kInkWhite);
    g.drawText(text, juce::Rectangle<float>(mid - 0.5f * tw - 4.0f, y - 6.0f, tw + 8.0f, 12.0f),
               juce::Justification::centred, false);
}

void drawRearJackLegend(juce::Graphics& g, float cx, float y, float span,
                        const juce::String& top, const juce::String& sub, const Fonts& f) {
    g.setColour(Palette::kInkSoft.withAlpha(0.95f));
    g.setFont(f.cond(9.4f));
    g.drawText(top, juce::Rectangle<float>(cx - span * 0.65f, y, span * 1.3f, 10.5f),
               juce::Justification::centred, false);
    if (sub.isNotEmpty()) {
        const float lineY = y + 12.2f;
        g.setColour(Palette::kInkSoft.withAlpha(0.62f));
        g.drawLine(cx - span * 0.42f, lineY - 2.0f, cx - span * 0.42f, lineY, 0.95f);
        g.drawLine(cx - span * 0.42f, lineY, cx + span * 0.42f, lineY, 0.95f);
        g.drawLine(cx + span * 0.42f, lineY - 2.0f, cx + span * 0.42f, lineY, 0.95f);
        g.setColour(Palette::kInkWhite.withAlpha(0.96f));
        g.setFont(f.cond(8.4f));
        g.drawText(sub, juce::Rectangle<float>(cx - span * 0.7f, lineY + 0.5f, span * 1.4f, 10.0f),
                   juce::Justification::centred, false);
    }
}

void drawLfoSilkscreen(juce::Graphics& g, float baseY, const char* const amtLabels[5], const Fonts& f) {
    // 5 waveform indicators beside SHAPE LEDs
    const float shpY0 = baseY + 36.0f;
    for (int i = 0; i < 4; ++i)
        drawWaveIcon(g, 386.0f, shpY0 + float(i) * 16.0f, 18.0f, 8.0f, i);
    drawInvertedPill(g, 391.0f, shpY0 + 64.0f, 34.0f, 11.0f, "WAVE", f.cond(8.4f),
                     Palette::kInkWhite, Palette::kBurgundyMid);

    // 5 modulation target labels beside AMOUNT LEDs
    g.setFont(f.cond(9.6f));
    g.setColour(Palette::kInkWhite);
    const float amtY0 = baseY + 128.0f;
    for (int i = 0; i < 5; ++i) {
        g.drawText(amtLabels[i], juce::Rectangle<float>(356.0f, amtY0 + float(i) * 16.0f - 6.0f, 82.0f, 12.0f),
                   juce::Justification::centredLeft, false);
    }

    // Subtle RATE PWM LED hairline
    g.setFont(f.cond(8.0f));
    g.setColour(Palette::kInkSoft.withAlpha(0.78f));
    g.drawText("MOD", juce::Rectangle<float>(258.0f, baseY + 21.0f, 32.0f, 9.0f),
               juce::Justification::centred, false);
}

juce::Font makeFont(const juce::Typeface::Ptr& tf, float px) {
    if (tf != nullptr)
        return juce::Font(juce::FontOptions(tf).withHeight(px));
    return juce::Font(juce::FontOptions(px));
}

} // namespace

const std::array<KnobDef, kNumKnobs>& knobDefs() noexcept {
    using S = ScaleKind;
    static const std::array<KnobDef, kNumKnobs> kDefs = {{
        { "master_volume",  hw::kPotMasterVolume,   "MASTER VOLUME",  110.0f,  134.0f, S::Dots0to12 },
        { "definable1",     hw::kPotDefinable1,     "DEFINABLE 1",    110.0f,  236.0f, S::Dots0to12 },
        { "definable2",     hw::kPotDefinable2,     "DEFINABLE 2",    110.0f,  338.0f, S::Dots0to12 },
        { "lfo1_rate",      hw::kPotLfo1Rate,       "RATE",           238.0f,  144.0f, S::Dots0to12 },
        { "lfo2_rate",      hw::kPotLfo2Rate,       "RATE",           238.0f,  368.0f, S::Dots0to12 },
        { "osc1_shape",     hw::kPotOsc1Shape,      "SHAPE",          520.0f,  141.0f, S::WavePulse },
        { "osc1_pw",        hw::kPotOsc1Pw,         "WAVE SEL / PW",  520.0f,  236.0f, S::WaveSelPw },
        { "osc2_shape",     hw::kPotOsc2Shape,      "SHAPE",          648.0f,  141.0f, S::WavePulse },
        { "osc2_semi",      hw::kPotOsc2Semitone,   "SEMITONE",       764.0f,  141.0f, S::Bipolar48 },
        { "osc2_detune",    hw::kPotOsc2Detune,     "DETUNE",         880.0f,  141.0f, S::Dots0to12 },
        { "osc2_pw",        hw::kPotOsc2Pw,         "WAVE SEL / PW",  648.0f,  236.0f, S::WaveSelPw },
        { "osc2_fm_amt",    hw::kPotOsc2FmAmount,   "FM AMOUNT",      880.0f,  236.0f, S::Dots0to12 },
        { "osc_balance",    hw::kPotOscBalance,     "OSC BAL",        1012.0f, 141.0f, S::Balance12 },
        { "sub_osc_vol",    hw::kPotSubOsc,         "SUB OSC",        1012.0f, 240.0f, S::Dots0to12 },
        { "osc_vol",        hw::kPotOscVolume,      "OSC VOL",        1012.0f, 342.0f, S::Bipolar6Sat },
        { "value_dial",     hw::kPotValue,          "VALUE",          1012.0f, 458.0f, S::Dots0to12 },
        { "cutoff1",        hw::kPotCutoff1,        "CUTOFF",         1158.0f, 141.0f, S::Dots0to12 },
        { "resonance1",     hw::kPotResonance,      "RESONANCE",      1295.0f, 141.0f, S::Dots0to12 },
        { "flt_env_amt1",   hw::kPotFltEnvAmount,   "ENV AMOUNT",     1432.0f, 141.0f, S::Dots0to12 },
        { "flt_keyfollow1", hw::kPotFltKeyFollow,   "KEYFOLLOW",      1569.0f, 141.0f, S::Bipolar100 },
        { "flt_balance",    hw::kPotFltBalance,     "FILTER BALANCE", 1706.0f, 141.0f, S::Balance12 },
        { "cutoff2",        hw::kPotCutoff2,        "CUTOFF 2",       1158.0f, 244.0f, S::Bipolar6 },
        { "flt_attack",     hw::kPotFltAttack,      "ATTACK",         1158.0f, 346.0f, S::Dots0to12 },
        { "flt_decay",      hw::kPotFltDecay,       "DECAY",          1295.0f, 346.0f, S::Dots0to12 },
        { "flt_sustain",    hw::kPotFltSustain,     "SUSTAIN",        1432.0f, 346.0f, S::Dots0to12 },
        { "flt_sustain_time", hw::kPotFltSustainTime, "TIME",         1569.0f, 346.0f, S::FallRise },
        { "flt_release",    hw::kPotFltRelease,     "RELEASE",        1706.0f, 346.0f, S::Dots0to12 },
        { "amp_attack",     hw::kPotAmpAttack,      "ATTACK",         1158.0f, 464.0f, S::Dots0to12 },
        { "amp_decay",      hw::kPotAmpDecay,       "DECAY",          1295.0f, 464.0f, S::Dots0to12 },
        { "amp_sustain",    hw::kPotAmpSustain,     "SUSTAIN",        1432.0f, 464.0f, S::Dots0to12 },
        { "amp_sustain_time", hw::kPotAmpSustainTime, "TIME",         1569.0f, 464.0f, S::FallRise },
        { "amp_release",    hw::kPotAmpRelease,     "RELEASE",        1706.0f, 464.0f, S::Dots0to12 }
    }};
    return kDefs;
}

const std::array<SwitchDef, kNumSwitches>& switchDefs() noexcept {
    namespace L = hw::LedBit;
    static const std::array<SwitchDef, kNumSwitches> kDefs = {{
        { hw::kSwTransposeDown, "-",  "",       "",        90.0f,   458.0f, -1 },
        { hw::kSwTransposeUp,   "+",  "",       "",        130.0f,  458.0f, -1 },
        { hw::kSwLfo1Shape,     "",   "SHAPE",  "",        316.0f,  140.0f, -1 },
        { hw::kSwLfo1Edit,      "",   "EDIT",   "",        218.0f,  240.0f, L::kLfo1Edit },
        { hw::kSwLfo1EnvMode,   "",   "ENV",    "MODE",    258.0f,  240.0f, L::kLfo1EnvMode },
        { hw::kSwLfo1Amount,    "",   "AMOUNT", "",        298.0f,  240.0f, -1 },
        { hw::kSwLfo2Shape,     "",   "SHAPE",  "",        316.0f,  364.0f, -1 },
        { hw::kSwLfo2Edit,      "",   "EDIT",   "",        218.0f,  464.0f, L::kLfo2Edit },
        { hw::kSwLfo2EnvMode,   "",   "ENV",    "MODE",    258.0f,  464.0f, L::kLfo2EnvMode },
        { hw::kSwLfo2Amount,    "",   "AMOUNT", "",        298.0f,  464.0f, -1 },
        { hw::kSwOscEdit,       "",   "EDIT",   "",        744.0f,  240.0f, L::kOscEdit },
        { hw::kSwSync,          "",   "SYNC",   "",        784.0f,  240.0f, L::kSync },
        { hw::kSwStore,         "",   "STORE",  "",        480.0f,  458.0f, -1 },
        { hw::kSwEffects,       "",   "EFFECTS","",        546.0f,  458.0f, L::kEffects },
        { hw::kSwCtrl,          "",   "CTRL",   "",        586.0f,  458.0f, L::kCtrl },
        { hw::kSwEdit,          "",   "EDIT",   "",        626.0f,  458.0f, L::kEdit },
        { hw::kSwMulti,         "",   "MULTI",  "",        694.0f,  458.0f, L::kMulti },
        { hw::kSwSingle,        "",   "SINGLE", "",        734.0f,  458.0f, L::kSingle },
        { hw::kSwPartMinus,     "-",  "",       "",        826.0f,  316.0f, -1 },
        { hw::kSwPartPlus,      "+",  "",       "",        866.0f,  316.0f, -1 },
        { hw::kSwParamPrev,     "<",  "",       "",        826.0f,  386.0f, -1 },
        { hw::kSwParamNext,     ">",  "",       "",        866.0f,  386.0f, -1 },
        { hw::kSwValueDown,     "-",  "",       "",        826.0f,  458.0f, -1 },
        { hw::kSwValueUp,       "+",  "",       "",        866.0f,  458.0f, -1 },
        { hw::kSwFilterEdit,    "",   "EDIT",   "",        1258.0f, 246.0f, L::kFilterEdit },
        { hw::kSwFilt1Mode,     "",   "FILT 1", "MODE",    1298.0f, 246.0f, -1 },
        { hw::kSwFilt2Mode,     "",   "FILT 2", "MODE",    1450.0f, 246.0f, -1 },
        { hw::kSwFiltRouting,   "",   "FILTER", "ROUTING", 1490.0f, 246.0f, -1 },
        { hw::kSwFilt1Select,   "",   "FILT 1", "",        1680.0f, 246.0f, L::kFilt1Select },
        { hw::kSwFilt2Select,   "",   "FILT 2", "",        1720.0f, 246.0f, L::kFilt2Select }
    }};
    return kDefs;
}

const std::array<LedDef, kNumMatrixLeds>& matrixLedDefs() noexcept {
    namespace L = hw::LedBit;
    constexpr float rS = 4.1f;
    constexpr float rM = 3.9f;
    static const std::array<LedDef, kNumMatrixLeds> kDefs = {{
        // 5 Transpose LEDs
        { L::kTransposeM2,    70.0f,   424.0f, rS },
        { L::kTransposeM1,    90.0f,   424.0f, rS },
        { L::kTranspose0,     110.0f,  424.0f, rS },
        { L::kTransposeP1,    130.0f,  424.0f, rS },
        { L::kTransposeP2,    150.0f,  424.0f, rS },
        // 14 dedicated switch/mode LEDs
        { L::kLfo1Edit,       218.0f,  215.0f, rS },
        { L::kLfo1EnvMode,    258.0f,  215.0f, rS },
        { L::kLfo2Edit,       218.0f,  439.0f, rS },
        { L::kLfo2EnvMode,    258.0f,  439.0f, rS },
        { L::kOscEdit,        744.0f,  215.0f, rS },
        { L::kSync,           784.0f,  215.0f, rS },
        { L::kEffects,        546.0f,  433.0f, rS },
        { L::kCtrl,           586.0f,  433.0f, rS },
        { L::kEdit,           626.0f,  433.0f, rS },
        { L::kMulti,          694.0f,  433.0f, rS },
        { L::kSingle,         734.0f,  433.0f, rS },
        { L::kFilterEdit,     1258.0f, 221.0f, rS },
        { L::kFilt1Select,    1680.0f, 221.0f, rS },
        { L::kFilt2Select,    1720.0f, 221.0f, rS },
        // 5 LFO 1 Shape LEDs
        { L::kLfo1Sin,        358.0f,  108.0f, rM },
        { L::kLfo1Tri,        358.0f,  124.0f, rM },
        { L::kLfo1Saw,        358.0f,  140.0f, rM },
        { L::kLfo1Rect,       358.0f,  156.0f, rM },
        { L::kLfo1Wave,       358.0f,  172.0f, rM },
        // 5 LFO 1 Amount LEDs
        { L::kLfo1AmtOsc1,    344.0f,  200.0f, rM },
        { L::kLfo1AmtOsc2,    344.0f,  216.0f, rM },
        { L::kLfo1AmtPw12,    344.0f,  232.0f, rM },
        { L::kLfo1AmtReso12,  344.0f,  248.0f, rM },
        { L::kLfo1AmtAssign,  344.0f,  264.0f, rM },
        // 5 LFO 2 Shape LEDs
        { L::kLfo2Sin,        358.0f,  332.0f, rM },
        { L::kLfo2Tri,        358.0f,  348.0f, rM },
        { L::kLfo2Saw,        358.0f,  364.0f, rM },
        { L::kLfo2Rect,       358.0f,  380.0f, rM },
        { L::kLfo2Wave,       358.0f,  396.0f, rM },
        // 5 LFO 2 Amount LEDs
        { L::kLfo2AmtShape12, 344.0f,  424.0f, rM },
        { L::kLfo2AmtFilter1, 344.0f,  440.0f, rM },
        { L::kLfo2AmtFilter2, 344.0f,  456.0f, rM },
        { L::kLfo2AmtPan,     344.0f,  472.0f, rM },
        { L::kLfo2AmtAssign,  344.0f,  488.0f, rM },
        // 4 Filter 1 Mode LEDs (left of LP/HP/BP/BS)
        { L::kFilt1Lp,        1342.0f, 220.0f, rM },
        { L::kFilt1Hp,        1342.0f, 238.0f, rM },
        { L::kFilt1Bp,        1342.0f, 256.0f, rM },
        { L::kFilt1Bs,        1342.0f, 274.0f, rM },
        // 4 Filter 2 Mode LEDs (right of LP/HP/BP/BS)
        { L::kFilt2Lp,        1406.0f, 220.0f, rM },
        { L::kFilt2Hp,        1406.0f, 238.0f, rM },
        { L::kFilt2Bp,        1406.0f, 256.0f, rM },
        { L::kFilt2Bs,        1406.0f, 274.0f, rM },
        // 4 Filter Routing LEDs
        { L::kRouteSer4,      1536.0f, 220.0f, rM },
        { L::kRouteSer6,      1536.0f, 238.0f, rM },
        { L::kRoutePar4,      1536.0f, 256.0f, rM },
        { L::kRouteSplit,     1536.0f, 274.0f, rM }
    }};
    return kDefs;
}

const std::array<ZoneDef, 6>& zoneDefs() noexcept {
    static const std::array<ZoneDef, 6> kDefs = {{
        { 182.0f,  72.0f,  266.0f, 217.0f, 76.0f,  15.0f, "LFO 1" },
        { 182.0f,  295.0f, 266.0f, 222.0f, 76.0f,  15.0f, "LFO 2" },
        { 460.0f,  72.0f,  478.0f, 217.0f, 146.0f, 15.0f, "OSCILLATORS" },
        { 950.0f,  72.0f,  124.0f, 326.0f, 58.0f,  15.0f, "MIX" },
        { 1088.0f, 72.0f,  692.0f, 326.0f, 96.0f,  15.0f, "FILTERS" },
        { 1088.0f, 404.0f, 692.0f, 113.0f, 118.0f, 14.0f, "AMPLIFIER" }
    }};
    return kDefs;
}

juce::Point<float> lfo1RateLedPos() noexcept { return { 274.0f, 108.0f }; }
juce::Point<float> lfo2RateLedPos() noexcept { return { 274.0f, 332.0f }; }

Fonts::Fonts()
    : condBold(juce::Typeface::createSystemTypefaceFor(
          virusclassicfonts::ArchivoCondensedBold_ttf, virusclassicfonts::ArchivoCondensedBold_ttfSize)),
      semiBold(juce::Typeface::createSystemTypefaceFor(
          virusclassicfonts::ArchivoSemiCondensedBold_ttf, virusclassicfonts::ArchivoSemiCondensedBold_ttfSize)),
      sansBold(juce::Typeface::createSystemTypefaceFor(
          virusclassicfonts::JostSemiBold_ttf, virusclassicfonts::JostSemiBold_ttfSize)),
      display(juce::Typeface::createSystemTypefaceFor(
          virusclassicfonts::MichromaRegular_ttf, virusclassicfonts::MichromaRegular_ttfSize)),
      mono(juce::Typeface::createSystemTypefaceFor(
          virusclassicfonts::JetBrainsMonoMedium_ttf, virusclassicfonts::JetBrainsMonoMedium_ttfSize)) {}

juce::Font Fonts::cond(float px) const   { return makeFont(condBold, px); }
juce::Font Fonts::label(float px) const  { return makeFont(semiBold, px); }
juce::Font Fonts::header(float px) const { return makeFont(sansBold, px); }
juce::Font Fonts::brand(float px) const  { return makeFont(display, px); }
juce::Font Fonts::code(float px) const   { return makeFont(mono, px); }

VirusClassicLookAndFeel::VirusClassicLookAndFeel() {
    setColour(juce::PopupMenu::backgroundColourId, juce::Colour(0xFF14151Au));
    setColour(juce::PopupMenu::textColourId, juce::Colour(0xFFF3F4F6u));
    setColour(juce::PopupMenu::highlightedBackgroundColourId, juce::Colour(0xFFB52020u));
    setColour(juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
    setColour(juce::ComboBox::backgroundColourId, juce::Colour(0xFF1A090Cu));
    setColour(juce::ComboBox::outlineColourId, Palette::kDrawerBorder);
    setColour(juce::ComboBox::textColourId, juce::Colours::white);
    setColour(juce::ComboBox::arrowColourId, Palette::kInkSoft);
    setColour(juce::TextButton::buttonColourId, juce::Colour(0xFF22242Bu));
    setColour(juce::TextButton::buttonOnColourId, Palette::kRedMid);
    setColour(juce::TextButton::textColourOffId, Palette::kInkSoft);
    setColour(juce::TextButton::textColourOnId, juce::Colours::white);
    setColour(juce::Label::textColourId, Palette::kInkSoft);
    setColour(juce::Slider::textBoxTextColourId, juce::Colour(0xFFFFE98Au));
    setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour(juce::TooltipWindow::backgroundColourId, juce::Colour(0xFF15161Bu));
    setColour(juce::TooltipWindow::textColourId, juce::Colours::white);
    setColour(juce::TooltipWindow::outlineColourId, Palette::kRedMid);
}

void VirusClassicLookAndFeel::drawPopupMenuBackground(juce::Graphics& g, int width, int height) {
    const auto r = juce::Rectangle<float>(0.0f, 0.0f, float(width), float(height));
    g.setColour(juce::Colour(0xFF14151Au));
    g.fillRoundedRectangle(r, 4.0f);
    g.setColour(juce::Colour(0xFF542024u));
    g.drawRoundedRectangle(r.reduced(0.5f), 4.0f, 1.0f);
}

void VirusClassicLookAndFeel::drawPopupMenuItem(juce::Graphics& g, const juce::Rectangle<int>& area,
                                                bool isSeparator, bool isActive, bool isHighlighted, bool isTicked,
                                                bool hasSubMenu, const juce::String& text,
                                                const juce::String& shortcutKeyText,
                                                const juce::Drawable* /*icon*/, const juce::Colour* textColourToUse) {
    if (isSeparator) {
        const auto r = area.reduced(8, 0).toFloat();
        g.setColour(juce::Colour(0xFF332024u));
        g.fillRect(r.getX(), r.getCentreY(), r.getWidth(), 1.0f);
        return;
    }
    const auto r = area.reduced(3, 1).toFloat();
    if (isHighlighted && isActive) {
        g.setColour(juce::Colour(0xFFB52020u));
        g.fillRoundedRectangle(r, 3.0f);
    }
    const juce::Colour fg = (textColourToUse != nullptr)
        ? *textColourToUse
        : (isActive ? juce::Colours::white : juce::Colour(0xFF7B7D85u));
    if (isTicked) {
        juce::Path tick;
        const float tx = r.getX() + 7.0f;
        const float ty = r.getCentreY();
        tick.startNewSubPath(tx, ty);
        tick.lineTo(tx + 3.0f, ty + 3.5f);
        tick.lineTo(tx + 8.5f, ty - 4.0f);
        g.setColour(Palette::kLedAura);
        g.strokePath(tick, juce::PathStrokeType(1.8f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));
    }
    g.setColour(fg);
    g.setFont(juce::Font(juce::FontOptions(13.0f)));
    auto textArea = r.withTrimmedLeft(22.0f).withTrimmedRight(hasSubMenu ? 18.0f : 8.0f);
    g.drawFittedText(text, textArea.toNearestInt(), juce::Justification::centredLeft, 1);
    if (shortcutKeyText.isNotEmpty()) {
        g.setColour(fg.withAlpha(0.65f));
        g.drawFittedText(shortcutKeyText, textArea.toNearestInt(), juce::Justification::centredRight, 1);
    }
    if (hasSubMenu) {
        juce::Path tri;
        const float ax = r.getRight() - 9.0f;
        const float ay = r.getCentreY();
        tri.addTriangle(ax - 3.0f, ay - 3.5f, ax + 2.5f, ay, ax - 3.0f, ay + 3.5f);
        g.setColour(fg.withAlpha(0.85f));
        g.fillPath(tri);
    }
}

void VirusClassicLookAndFeel::drawRotarySlider(juce::Graphics& g, int x, int y, int width, int height,
                                               float sliderPos, float rotaryStartAngle, float rotaryEndAngle,
                                               juce::Slider& slider) {
    const float diam = std::min(float(width), float(height)) - 8.0f;
    if (diam <= 8.0f)
        return;
    const float cx = float(x) + 0.5f * float(width);
    const float cy = float(y) + 0.5f * float(height);
    const float arcR = 0.5f * diam + 2.5f;

    juce::Path bgArc;
    bgArc.addCentredArc(cx, cy, arcR, arcR, 0.0f, rotaryStartAngle, rotaryEndAngle, true);
    g.setColour(juce::Colour(0xFF1A070Au));
    g.strokePath(bgArc, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const float angle = rotaryStartAngle + sliderPos * (rotaryEndAngle - rotaryStartAngle);
    juce::Path fgArc;
    fgArc.addCentredArc(cx, cy, arcR, arcR, 0.0f, rotaryStartAngle, angle, true);
    g.setColour(Palette::kLedAura.withAlpha(0.88f));
    g.strokePath(fgArc, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    drawFlutedKnob(g, cx, cy, diam, sliderPos, slider.isMouseOverOrDragging(), slider.hasKeyboardFocus(false));
}

void VirusClassicLookAndFeel::drawComboBox(juce::Graphics& g, int width, int height, bool isButtonDown,
                                           int /*buttonX*/, int /*buttonY*/, int /*buttonW*/, int /*buttonH*/,
                                           juce::ComboBox& box) {
    const auto r = juce::Rectangle<float>(0.0f, 0.0f, float(width), float(height)).reduced(0.5f);
    g.setColour(isButtonDown ? juce::Colour(0xFF280C10u) : juce::Colour(0xFF1A080Bu));
    g.fillRoundedRectangle(r, 3.0f);
    g.setColour(box.isMouseOver() ? Palette::kRedLit : Palette::kDrawerBorder);
    g.drawRoundedRectangle(r, 3.0f, 1.0f);
    juce::Path tri;
    const float ax = r.getRight() - 9.0f;
    const float ay = r.getCentreY();
    tri.addTriangle(ax - 3.5f, ay - 2.0f, ax + 3.5f, ay - 2.0f, ax, ay + 2.5f);
    g.setColour(Palette::kInkSoft);
    g.fillPath(tri);
}

void VirusClassicLookAndFeel::drawButtonBackground(juce::Graphics& g, juce::Button& button,
                                                   const juce::Colour& backgroundColour,
                                                   bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) {
    const auto r = button.getLocalBounds().toFloat().reduced(0.5f);
    juce::Colour base = backgroundColour;
    if (shouldDrawButtonAsDown)
        base = base.brighter(0.16f);
    if (shouldDrawButtonAsHighlighted && !shouldDrawButtonAsDown)
        base = base.brighter(0.08f);
    g.setColour(base);
    g.fillRoundedRectangle(r, 3.0f);
    g.setColour(button.getToggleState() ? Palette::kLedAura.withAlpha(0.80f) : juce::Colour(0xFF363A46u));
    g.drawRoundedRectangle(r, 3.0f, 1.0f);
}

void VirusClassicLookAndFeel::drawLabel(juce::Graphics& g, juce::Label& label) {
    const auto r = label.getLocalBounds().toFloat().reduced(0.5f);
    if (dynamic_cast<juce::Slider*>(label.getParentComponent()) != nullptr) {
        g.setColour(juce::Colour(0x660B0204u));
        g.fillRoundedRectangle(r, 2.2f);
        g.setColour(Palette::kDrawerBorder.withAlpha(0.55f));
        g.drawRoundedRectangle(r, 2.2f, 0.7f);
        g.setColour(label.findColour(juce::Label::textColourId));
        g.setFont(juce::Font(juce::FontOptions(10.8f)));
        g.drawFittedText(label.getText(), label.getLocalBounds().reduced(2, 0), juce::Justification::centred, 1);
        return;
    }
    juce::LookAndFeel_V4::drawLabel(g, label);
}

bool isBlackKey(int midiNote) noexcept {
    const int pc = ((midiNote % 12) + 12) % 12;
    return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
}

juce::Rectangle<float> whiteKeyRect(int whiteIdx, juce::Rectangle<float> keybed) noexcept {
    const float ww = keybed.getWidth() / float(kNumWhiteKeys);
    return { keybed.getX() + float(whiteIdx) * ww, keybed.getY(), ww, keybed.getHeight() };
}

juce::Rectangle<float> blackKeyRect(int midiNote, juce::Rectangle<float> keybed) noexcept {
    const float ww = keybed.getWidth() / float(kNumWhiteKeys);
    int whitesBefore = 0;
    for (int n = kKeyLow; n < midiNote; ++n) {
        if (!isBlackKey(n))
            ++whitesBefore;
    }
    const int pc = ((midiNote % 12) + 12) % 12;
    const float bw = ww * 0.59f;
    const float bh = keybed.getHeight() * 0.625f;
    const float cx = keybed.getX() + (float(whitesBefore) + kBlackShift[pc]) * ww;
    return { cx - 0.5f * bw, keybed.getY(), bw, bh };
}

int hitTestKeybed(juce::Point<float> pt, juce::Rectangle<float> keybed) noexcept {
    if (!keybed.contains(pt))
        return -1;
    // Black keys sit above white keys and must be tested first
    for (int n = kKeyLow; n <= kKeyHigh; ++n) {
        if (isBlackKey(n) && blackKeyRect(n, keybed).contains(pt))
            return n;
    }
    int wIdx = 0;
    for (int n = kKeyLow; n <= kKeyHigh; ++n) {
        if (isBlackKey(n))
            continue;
        if (whiteKeyRect(wIdx, keybed).contains(pt))
            return n;
        ++wIdx;
    }
    return -1;
}

void drawMahoganyWood(juce::Graphics& g, juce::Rectangle<float> r, bool horizontal, int64_t seed) {
    juce::Graphics::ScopedSaveState ss(g);
    g.reduceClipRegion(r.toNearestInt());

    juce::ColourGradient base = horizontal
        ? juce::ColourGradient(Palette::kWoodLit, r.getX(), r.getY(),
                               Palette::kWoodDeep, r.getX(), r.getBottom(), false)
        : juce::ColourGradient(Palette::kWoodLit, r.getX(), r.getY(),
                               Palette::kWoodDeep, r.getRight(), r.getY(), false);
    base.addColour(0.28, Palette::kWoodMid.brighter(0.10f));
    base.addColour(0.68, Palette::kWoodMid.darker(0.22f));
    g.setGradientFill(base);
    g.fillRect(r);

    // Deterministic layered reddish-mahogany cathedral grain ribbons and dark pores
    juce::Random rng(seed);
    const int strands = horizontal ? 26 : 38;
    for (int i = 0; i < strands; ++i) {
        const float frac = (float(i) + rng.nextFloat()) / float(strands);
        const float freq = 0.008f + rng.nextFloat() * 0.018f;
        const float amp = (horizontal ? 1.4f : 2.2f) * (0.4f + rng.nextFloat() * 0.8f);
        const float phase = rng.nextFloat() * kTwoPi;
        const bool dark = (i % 3) != 0;
        g.setColour(dark ? juce::Colour(0xFF1A0704u).withAlpha(0.16f + rng.nextFloat() * 0.22f)
                         : juce::Colour(0xFF9C4E2Eu).withAlpha(0.10f + rng.nextFloat() * 0.14f));
        juce::Path p;
        const int steps = 28;
        for (int s = 0; s <= steps; ++s) {
            const float t = float(s) / float(steps);
            const float px = horizontal ? (r.getX() + t * r.getWidth())
                                        : (r.getX() + frac * r.getWidth() + std::sin(t * r.getHeight() * freq + phase) * amp);
            const float py = horizontal ? (r.getY() + frac * r.getHeight() + std::sin(t * r.getWidth() * freq + phase) * amp)
                                        : (r.getY() + t * r.getHeight());
            if (s == 0) p.startNewSubPath(px, py);
            if (s > 0)  p.lineTo(px, py);
        }
        g.strokePath(p, juce::PathStrokeType(0.8f + rng.nextFloat() * 1.4f));
    }

    // Subtle satin oil specular bevel following 11 o'clock light
    if (horizontal) {
        g.setColour(juce::Colour(0xFFD2865Au).withAlpha(0.32f));
        g.fillRect(r.getX(), r.getY() + 1.0f, r.getWidth(), 1.8f);
        g.setColour(juce::Colours::black.withAlpha(0.45f));
        g.fillRect(r.getX(), r.getY(), r.getWidth(), 1.0f);
        g.fillRect(r.getX(), r.getBottom() - 2.0f, r.getWidth(), 2.0f);
        return;
    }
    g.setColour(juce::Colour(0xFFCC7E52u).withAlpha(0.24f));
    g.fillRect(r.getX() + 1.5f, r.getY(), 2.0f, r.getHeight());
    g.setColour(juce::Colours::black.withAlpha(0.42f));
    g.fillRect(r.getRight() - 2.5f, r.getY(), 2.5f, r.getHeight());
    g.fillRect(r.getX(), r.getY(), r.getWidth(), 1.2f);
}

void drawPowderRedSteel(juce::Graphics& g, juce::Rectangle<float> r, int64_t seed) {
    juce::Graphics::ScopedSaveState ss(g);
    g.reduceClipRegion(r.toNearestInt());

    juce::ColourGradient grad(Palette::kRedLit, r.getX(), r.getY(),
                              Palette::kRedShade, r.getRight(), r.getBottom(), false);
    grad.addColour(0.32, Palette::kRedMid.brighter(0.08f));
    grad.addColour(0.70, Palette::kRedMid.darker(0.10f));
    g.setGradientFill(grad);
    g.fillRect(r);

    // Subtle overhead studio softbox sheen from 11 o'clock
    juce::ColourGradient sheen(juce::Colour(0xFFFF6E66u).withAlpha(0.14f), r.getX() + r.getWidth() * 0.28f, r.getY() + 40.0f,
                               juce::Colours::transparentBlack, r.getX() + r.getWidth() * 0.28f, r.getBottom() + 120.0f, true);
    g.setGradientFill(sheen);
    g.fillRect(r);

    // Fixed-seed Isla-grade powder-coat steel micro-grain
    juce::Random rng(seed);
    constexpr int kSpecks = 14000;
    for (int i = 0; i < kSpecks; ++i) {
        const float sx = r.getX() + rng.nextFloat() * r.getWidth();
        const float sy = r.getY() + rng.nextFloat() * r.getHeight();
        const float sz = (i & 3) == 0 ? 1.5f : 1.0f;
        g.setColour((i & 1) == 0 ? juce::Colours::black.withAlpha(0.042f)
                                 : juce::Colour(0xFFFFC8C4u).withAlpha(0.032f));
        g.fillRect(sx, sy, sz, sz);
    }

    // Folded-steel top specular chamfer and side cheek occlusion
    g.setColour(juce::Colour(0xFFFF9A94u).withAlpha(0.36f));
    g.fillRect(r.getX(), r.getY(), r.getWidth(), 2.0f);
    g.setColour(juce::Colours::black.withAlpha(0.28f));
    g.fillRect(r.getX(), r.getBottom() - 2.0f, r.getWidth(), 2.0f);

    juce::ColourGradient leftOcc(juce::Colours::black.withAlpha(0.32f), r.getX(), r.getCentreY(),
                                 juce::Colours::transparentBlack, r.getX() + 16.0f, r.getCentreY(), false);
    g.setGradientFill(leftOcc);
    g.fillRect(r.withWidth(18.0f));

    juce::ColourGradient rightOcc(juce::Colours::black.withAlpha(0.28f), r.getRight(), r.getCentreY(),
                                  juce::Colours::transparentBlack, r.getRight() - 16.0f, r.getCentreY(), false);
    g.setGradientFill(rightOcc);
    g.fillRect(r.withLeft(r.getRight() - 18.0f));
}

void drawNotchedZone(juce::Graphics& g, float x, float y, float w, float h,
                     float tabW, float tabH, const char* title, const Fonts& f) {
    const float cr = 7.0f;
    const float slopeW = 18.0f;
    const float yDrop = y + tabH;
    const float xRight = x + w;
    const float yBot = y + h;
    const float xTabEnd = x + tabW;

    juce::Path p;
    p.startNewSubPath(x, y + cr);
    p.quadraticTo(x, y, x + cr, y);
    p.lineTo(xTabEnd, y);
    // Smooth authentic Virus Classic curved-tab notch dropping into the body border
    p.cubicTo(xTabEnd + slopeW * 0.45f, y, xTabEnd + slopeW * 0.45f, yDrop, xTabEnd + slopeW, yDrop);
    p.lineTo(xRight - cr, yDrop);
    p.quadraticTo(xRight, yDrop, xRight, yDrop + cr);
    p.lineTo(xRight, yBot - cr);
    p.quadraticTo(xRight, yBot, xRight - cr, yBot);
    p.lineTo(x + cr, yBot);
    p.quadraticTo(x, yBot, x, yBot - cr);
    p.closeSubPath();

    // Subtle inset catch-light below-right + deep burgundy silkscreen zone fill
    g.setColour(juce::Colour(0xFFFF8880u).withAlpha(0.20f));
    g.fillPath(p, juce::AffineTransform::translation(0.9f, 1.2f));

    juce::ColourGradient fill(Palette::kBurgundyTop, x, y, Palette::kBurgundyBot, x + w * 0.4f, yBot, false);
    fill.addColour(0.45, Palette::kBurgundyMid);
    g.setGradientFill(fill);
    g.fillPath(p);

    {
        juce::Graphics::ScopedSaveState ss(g);
        g.reduceClipRegion(p);
        g.setColour(juce::Colours::black.withAlpha(0.32f));
        g.strokePath(p, juce::PathStrokeType(2.2f), juce::AffineTransform::translation(1.0f, 1.3f));
    }
    g.setColour(juce::Colour(0xFF280407u).withAlpha(0.62f));
    g.strokePath(p, juce::PathStrokeType(1.1f));

    // Crisp pure-white section header inside the raised top-left tab
    g.setColour(Palette::kInkWhite);
    g.setFont(f.label(11.6f));
    g.drawText(title, juce::Rectangle<float>(x + 9.0f, y + 1.5f, tabW - 6.0f, tabH + 1.0f),
               juce::Justification::centredLeft, false);
}

void drawChassisScrew(juce::Graphics& g, float cx, float cy, float r) {
    g.setColour(juce::Colours::black.withAlpha(0.42f));
    g.fillEllipse(cx - r + 0.8f, cy - r + 1.0f, r * 2.0f, r * 2.0f);
    juce::ColourGradient head(juce::Colour(0xFF3E4048u), cx - r * 0.6f, cy - r * 0.6f,
                              juce::Colour(0xFF141519u), cx + r * 0.7f, cy + r * 0.7f, false);
    g.setGradientFill(head);
    g.fillEllipse(cx - r, cy - r, r * 2.0f, r * 2.0f);
    g.setColour(juce::Colours::black.withAlpha(0.78f));
    g.drawLine(cx - r * 0.55f, cy, cx + r * 0.55f, cy, 1.1f);
    g.drawLine(cx, cy - r * 0.55f, cx, cy + r * 0.55f, 1.1f);
    g.setColour(juce::Colours::white.withAlpha(0.22f));
    g.drawEllipse(cx - r + 0.4f, cy - r + 0.4f, (r - 0.4f) * 2.0f, (r - 0.4f) * 2.0f, 0.7f);
}

void drawWaveIcon(juce::Graphics& g, float cx, float cy, float w, float h, int kind) {
    const float x0 = cx - 0.5f * w;
    const float hh = 0.5f * h;
    juce::Path p;
    if (kind == 0) {
        for (int i = 0; i <= 12; ++i) {
            const float t = float(i) / 12.0f;
            const float px = x0 + t * w;
            const float py = cy - std::sin(t * kTwoPi) * hh;
            if (i == 0) p.startNewSubPath(px, py);
            if (i > 0)  p.lineTo(px, py);
        }
    }
    if (kind == 1) {
        p.startNewSubPath(x0, cy);
        p.lineTo(x0 + w * 0.25f, cy - hh);
        p.lineTo(x0 + w * 0.75f, cy + hh);
        p.lineTo(x0 + w, cy);
    }
    if (kind == 2) {
        p.startNewSubPath(x0, cy + hh);
        p.lineTo(x0 + w * 0.92f, cy - hh);
        p.lineTo(x0 + w * 0.92f, cy + hh);
    }
    if (kind == 3) {
        p.startNewSubPath(x0, cy + hh);
        p.lineTo(x0, cy - hh);
        p.lineTo(x0 + w * 0.50f, cy - hh);
        p.lineTo(x0 + w * 0.50f, cy + hh);
        p.lineTo(x0 + w, cy + hh);
    }
    g.setColour(Palette::kInkWhite);
    g.strokePath(p, juce::PathStrokeType(1.35f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));
}

void drawKnobScale(juce::Graphics& g, float cx, float cy, float diam, ScaleKind kind,
                   const char* label, const Fonts& f) {
    const float r = 0.5f * diam;
    const float dotR = r + 6.4f;
    const bool bipolar = (kind == ScaleKind::Bipolar48 || kind == ScaleKind::Bipolar100 ||
                          kind == ScaleKind::Balance12 || kind == ScaleKind::Bipolar6 ||
                          kind == ScaleKind::Bipolar6Sat || kind == ScaleKind::FallRise ||
                          kind == ScaleKind::WavePulse);

    // 11 calibrated radial dots (matching real Virus Classic 0..12 dial markings)
    for (int i = 0; i <= 10; ++i) {
        const float frac = float(i) / 10.0f;
        const float ang = kKnobStartRad + frac * kKnobSweepRad;
        const float sx = std::sin(ang);
        const float sy = -std::cos(ang);
        const bool major = (i == 0 || i == 10 || (bipolar && i == 5));
        g.setColour(Palette::kInkWhite.withAlpha(major ? 0.98f : 0.78f));
        if (major) {
            const float outerR = (i == 5) ? (r + 7.2f) : (r + 8.6f);
            g.drawLine(cx + sx * (r + 3.4f), cy + sy * (r + 3.4f),
                       cx + sx * outerR, cy + sy * outerR, 1.45f);
            continue;
        }
        g.fillEllipse(cx + sx * dotR - 1.15f, cy + sy * dotR - 1.15f, 2.3f, 2.3f);
    }

    // End/center scale legends offset cleanly clear of adjacent radial dots
    const auto miniFont = f.cond(7.8f);
    g.setFont(miniFont);
    g.setColour(Palette::kInkSoft.withAlpha(0.95f));
    const float lx = cx - r - 15.0f;
    const float rx = cx + r + 15.0f;
    const float ey = cy + r * 0.77f;
    auto drawEnd = [&](const char* left, const char* mid, const char* right) {
        if (left[0] != '\0')
            g.drawText(left, juce::Rectangle<float>(lx - 20.0f, ey - 5.0f, 28.0f, 10.0f),
                       juce::Justification::centredRight, false);
        if (mid[0] != '\0')
            g.drawText(mid, juce::Rectangle<float>(cx - 16.0f, cy - r - 15.8f, 32.0f, 9.0f),
                       juce::Justification::centred, false);
        if (right[0] != '\0')
            g.drawText(right, juce::Rectangle<float>(rx - 8.0f, ey - 5.0f, 28.0f, 10.0f),
                       juce::Justification::centredLeft, false);
    };

    if (kind == ScaleKind::Dots0to12)   drawEnd("0", "", "12");
    if (kind == ScaleKind::WaveSelPw)   drawEnd("0", "", "12");
    if (kind == ScaleKind::Bipolar48)   drawEnd("-48", "0", "+48");
    if (kind == ScaleKind::Bipolar100)  drawEnd("-100", "0", "+100");
    if (kind == ScaleKind::Balance12)   drawEnd("1", "1+2", "2");
    if (kind == ScaleKind::Bipolar6)    drawEnd("-6", "0", "+6");
    if (kind == ScaleKind::FallRise)    drawEnd("FALL", "0", "RISE");
    if (kind == ScaleKind::WavePulse) {
        drawInvertedPill(g, cx - r - 11.0f, ey, 26.0f, 10.0f, "WAVE", f.cond(7.4f),
                         Palette::kInkWhite, Palette::kBurgundyMid);
        drawWaveIcon(g, cx, cy - r - 11.4f, 11.0f, 5.2f, 2);
        drawWaveIcon(g, cx + r + 12.0f, ey, 11.0f, 5.5f, 3);
    }
    if (kind == ScaleKind::Bipolar6Sat) {
        drawEnd("-6", "0", "+6");
        // Stop saturation arc at +106 deg so it clears the +6 label cleanly
        juce::Path satArc;
        satArc.addCentredArc(cx, cy, r + 11.6f, r + 11.6f, 0.0f, 0.16f, kPi * 0.59f, true);
        g.setColour(Palette::kInkWhite.withAlpha(0.90f));
        g.strokePath(satArc, juce::PathStrokeType(1.45f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setFont(f.cond(7.4f));
        g.drawText("SAT", juce::Rectangle<float>(cx + r + 4.0f, cy - r - 9.0f, 26.0f, 9.0f),
                   juce::Justification::centredLeft, false);
    }

    // Crisp pure-white main knob legend directly underneath
    const float labelY = cy + r + 8.5f;
    if (kind == ScaleKind::WaveSelPw) {
        drawInvertedPill(g, cx - 12.0f, labelY + 5.0f, 44.0f, 11.0f, "WAVE SEL", f.cond(8.4f),
                         Palette::kInkWhite, Palette::kBurgundyMid);
        g.setColour(Palette::kInkWhite);
        g.setFont(f.cond(9.8f));
        g.drawText("/ PW", juce::Rectangle<float>(cx + 11.0f, labelY - 1.0f, 28.0f, 12.0f),
                   juce::Justification::centredLeft, false);
        return;
    }
    g.setColour(Palette::kInkWhite);
    g.setFont(f.cond(10.0f));
    g.drawText(label, juce::Rectangle<float>(cx - 56.0f, labelY - 1.0f, 112.0f, 12.5f),
               juce::Justification::centred, false);
}

void drawFlutedKnob(juce::Graphics& g, float cx, float cy, float diam, float norm01,
                    bool hovered, bool focused) {
    const float v = std::clamp(norm01, 0.0f, 1.0f);
    const float ang = kKnobStartRad + v * kKnobSweepRad;
    const float r = 0.5f * diam;

    // Grounded 11 o'clock cast shadow falling down-right
    g.setColour(juce::Colours::black.withAlpha(0.26f));
    g.fillEllipse(cx - r + 5.5f, cy - r + 8.0f, diam + 2.0f, diam + 2.0f);
    g.setColour(juce::Colours::black.withAlpha(0.48f));
    g.fillEllipse(cx - r + 2.4f, cy - r + 3.8f, diam, diam);

    // Optional refined hover/focus halo
    if (hovered || focused) {
        g.setColour(focused ? Palette::kLedAura.withAlpha(0.82f) : Palette::kInkWhite.withAlpha(0.32f));
        g.drawEllipse(cx - r - 2.0f, cy - r - 2.0f, diam + 4.0f, diam + 4.0f, focused ? 1.8f : 1.2f);
    }

    // 8-flute scalloped satin-black skirt rotating smoothly with angle
    juce::Path skirt;
    constexpr int kSegs = 64;
    constexpr int kFlutes = 8;
    for (int i = 0; i <= kSegs; ++i) {
        const float a = float(i) * kTwoPi / float(kSegs);
        const float scallop = 0.5f + 0.5f * std::cos(float(kFlutes) * (a - ang));
        const float rad = r * (0.91f + 0.09f * scallop);
        const float px = cx + std::sin(a) * rad;
        const float py = cy - std::cos(a) * rad;
        if (i == 0) skirt.startNewSubPath(px, py);
        if (i > 0)  skirt.lineTo(px, py);
    }
    skirt.closeSubPath();

    juce::ColourGradient skirtGrad(juce::Colour(0xFF2D2F37u), cx - r * 0.7f, cy - r * 0.8f,
                                   juce::Colour(0xFF0A0B0Eu), cx + r * 0.7f, cy + r * 0.8f, false);
    g.setGradientFill(skirtGrad);
    g.fillPath(skirt);
    // Subtle machined groove shading inside the 8 flute valleys + crest catch-light on 11 o'clock side
    for (int i = 0; i < kFlutes; ++i) {
        const float crestA = ang + (float(i) * kTwoPi / float(kFlutes));
        const float valleyA = crestA + (kPi / float(kFlutes));
        const float lightDot = -(std::sin(crestA) * kLightX - std::cos(crestA) * kLightY);
        if (lightDot > 0.1f) {
            g.setColour(juce::Colours::white.withAlpha(0.16f * lightDot));
            g.drawLine(cx + std::sin(crestA) * (r * 0.80f), cy - std::cos(crestA) * (r * 0.80f),
                       cx + std::sin(crestA) * (r * 0.97f), cy - std::cos(crestA) * (r * 0.97f), 1.4f);
        }
        g.setColour(juce::Colours::black.withAlpha(0.38f));
        g.drawLine(cx + std::sin(valleyA) * (r * 0.78f), cy - std::cos(valleyA) * (r * 0.78f),
                   cx + std::sin(valleyA) * (r * 0.90f), cy - std::cos(valleyA) * (r * 0.90f), 1.2f);
    }
    g.setColour(juce::Colours::white.withAlpha(0.11f));
    g.strokePath(skirt, juce::PathStrokeType(0.8f));

    // Tapered matte body collar
    const float bodyR = r * 0.78f;
    juce::ColourGradient bodyGrad(juce::Colour(0xFF333640u), cx - bodyR * 0.6f, cy - bodyR * 0.75f,
                                  juce::Colour(0xFF101116u), cx + bodyR * 0.6f, cy + bodyR * 0.75f, false);
    g.setGradientFill(bodyGrad);
    g.fillEllipse(cx - bodyR, cy - bodyR, bodyR * 2.0f, bodyR * 2.0f);

    // Concave satin-charcoal top cap (inverted shading: dark top-left, lit bottom-right inside dish)
    const float capR = r * 0.65f;
    juce::ColourGradient capGrad(juce::Colour(0xFF16171Cu), cx - capR * 0.65f, cy - capR * 0.65f,
                                 juce::Colour(0xFF30333Cu), cx + capR * 0.65f, cy + capR * 0.65f, false);
    g.setGradientFill(capGrad);
    g.fillEllipse(cx - capR, cy - capR, capR * 2.0f, capR * 2.0f);
    g.setColour(juce::Colours::white.withAlpha(0.14f));
    g.drawEllipse(cx - capR, cy - capR, capR * 2.0f, capR * 2.0f, 0.75f);

    // Crisp inlaid white pointer bar
    const float sx = std::sin(ang);
    const float sy = -std::cos(ang);
    const float p0 = r * 0.16f;
    const float p1 = r * 0.88f;
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    g.drawLine(cx + sx * p0 + 0.7f, cy + sy * p0 + 0.9f,
               cx + sx * p1 + 0.7f, cy + sy * p1 + 0.9f, 3.3f);
    g.setColour(Palette::kKnobPointer);
    g.drawLine(cx + sx * p0, cy + sy * p0, cx + sx * p1, cy + sy * p1, 2.7f);
}

void drawTactileSwitch(juce::Graphics& g, float cx, float cy, float w, float h,
                       bool pressed, bool hovered, const char* capText, const Fonts& f) {
    // Soft cast shadow beneath switch housing + recessed well
    const auto well = juce::Rectangle<float>(w + 2.0f, h + 2.0f).withCentre({ cx, cy });
    g.setColour(juce::Colours::black.withAlpha(0.32f));
    g.fillRoundedRectangle(well.translated(1.5f, 2.4f), 3.8f);
    g.setColour(juce::Colours::white.withAlpha(0.12f));
    g.fillRoundedRectangle(well.translated(0.6f, 0.9f), 3.6f);
    g.setColour(Palette::kBtnWell);
    g.fillRoundedRectangle(well, 3.6f);

    const float inset = pressed ? 2.4f : 1.5f;
    const auto cap = well.reduced(inset).translated(pressed ? 0.5f : 0.0f, pressed ? 0.8f : 0.0f);
    const juce::Colour topC = hovered ? Palette::kBtnTop.brighter(0.14f) : Palette::kBtnTop;
    const juce::Colour botC = pressed ? juce::Colour(0xFF141519u) : Palette::kBtnMid.darker(0.28f);
    juce::ColourGradient grad(topC, cap.getX(), cap.getY(), botC, cap.getRight(), cap.getBottom(), false);
    g.setGradientFill(grad);
    g.fillRoundedRectangle(cap, 2.6f);

    g.setColour(juce::Colours::white.withAlpha(pressed ? 0.10f : 0.28f));
    g.drawLine(cap.getX() + 2.0f, cap.getY() + 0.8f, cap.getRight() - 2.0f, cap.getY() + 0.8f, 1.0f);
    g.drawLine(cap.getX() + 0.8f, cap.getY() + 2.0f, cap.getX() + 0.8f, cap.getBottom() - 2.0f, 0.9f);
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    g.drawRoundedRectangle(cap, 2.6f, 0.9f);

    if (capText != nullptr && capText[0] != '\0') {
        g.setColour(Palette::kInkWhite.withAlpha(0.92f));
        g.setFont(f.header(14.5f));
        g.drawText(capText, cap.translated(0.0f, -0.5f), juce::Justification::centred, false);
    }
}

void drawYellowLed(juce::Graphics& g, float cx, float cy, float r, float brightness01) {
    const float b = std::clamp(brightness01, 0.0f, 1.0f);

    // Tier 3: warm amber-gold chassis light spill illuminating surrounding burgundy/red steel
    if (b > 0.01f) {
        const float spillR = r * 4.8f;
        juce::ColourGradient spill(Palette::kLedSpill.withAlpha(0.36f * b), cx, cy,
                                   juce::Colours::transparentBlack, cx + spillR, cy, true);
        g.setGradientFill(spill);
        g.fillEllipse(cx - spillR, cy - spillR, spillR * 2.0f, spillR * 2.0f);

        // Tier 2: vivid golden-yellow radial aura
        const float auraR = r * 2.45f;
        juce::ColourGradient aura(Palette::kLedAura.withAlpha(0.78f * b), cx, cy,
                                  juce::Colours::transparentBlack, cx + auraR, cy, true);
        g.setGradientFill(aura);
        g.fillEllipse(cx - auraR, cy - auraR, auraR * 2.0f, auraR * 2.0f);
    }

    // Dark recessed LED bezel collar
    g.setColour(juce::Colour(0xFF15120Cu));
    g.fillEllipse(cx - r - 0.9f, cy - r - 0.9f, (r + 0.9f) * 2.0f, (r + 0.9f) * 2.0f);

    // Dome body smoothly interpolating from olive-amber unlit to saturated yellow lit
    const juce::Colour domeInner = Palette::kLedUnlit.interpolatedWith(juce::Colour(0xFFFFEE2Au), b);
    const juce::Colour domeOuter = juce::Colour(0xFF2D270Au).interpolatedWith(juce::Colour(0xFFD49200u), b);
    juce::ColourGradient dome(domeInner, cx - r * 0.25f, cy - r * 0.30f, domeOuter, cx + r, cy + r, true);
    g.setGradientFill(dome);
    g.fillEllipse(cx - r, cy - r, r * 2.0f, r * 2.0f);

    // Tier 1: incandescent cream-white core when lit
    if (b > 0.01f) {
        const float coreR = r * 0.72f;
        juce::ColourGradient core(Palette::kLedCore.withAlpha(0.95f * b), cx - r * 0.16f, cy - r * 0.18f,
                                  Palette::kLedAura.withAlpha(0.0f), cx + coreR, cy + coreR, true);
        g.setGradientFill(core);
        g.fillEllipse(cx - coreR, cy - coreR, coreR * 2.0f, coreR * 2.0f);
    }

    // 11 o'clock specular pinpoint on the glass dome
    g.setColour(juce::Colours::white.withAlpha(0.50f + 0.35f * b));
    g.fillEllipse(cx - r * 0.42f, cy - r * 0.46f, r * 0.38f, r * 0.30f);
}

void drawLm16255Lcd(juce::Graphics& g, juce::Rectangle<float> bezel,
                    juce::Rectangle<float> surround, juce::Rectangle<float> glass,
                    const char* line0, const char* line1,
                    const uint8_t* raw0, const uint8_t* raw1, const uint8_t* cgram) {
    // Subtle chartreuse bounce light on surrounding red panel
    juce::ColourGradient glow(Palette::kLcdMid.withAlpha(0.16f), bezel.getCentreX(), bezel.getCentreY(),
                              juce::Colours::transparentBlack, bezel.getX() - 22.0f, bezel.getY() - 18.0f, true);
    g.setGradientFill(glow);
    g.fillRoundedRectangle(bezel.expanded(18.0f), 14.0f);

    // Glossy jet-black outer bezel
    g.setColour(juce::Colours::black.withAlpha(0.45f));
    g.fillRoundedRectangle(bezel.translated(1.5f, 2.5f), 5.0f);
    g.setColour(Palette::kLcdBezel);
    g.fillRoundedRectangle(bezel, 5.0f);
    g.setColour(juce::Colours::white.withAlpha(0.20f));
    g.drawRoundedRectangle(bezel.reduced(0.5f), 5.0f, 1.0f);

    // Recessed silver-taupe inner surround frame
    juce::ColourGradient surGrad(Palette::kLcdSurround.brighter(0.10f), surround.getX(), surround.getY(),
                                 Palette::kLcdSurround.darker(0.25f), surround.getRight(), surround.getBottom(), false);
    g.setGradientFill(surGrad);
    g.fillRoundedRectangle(surround, 3.0f);
    g.setColour(juce::Colours::black.withAlpha(0.60f));
    g.fillRoundedRectangle(glass.expanded(2.0f), 2.5f);

    // Radiant 2x16 green-yellow LM16255 backlight
    juce::Graphics::ScopedSaveState ss(g);
    g.reduceClipRegion(glass.toNearestInt());

    juce::ColourGradient bg(Palette::kLcdCenter, glass.getCentreX(), glass.getCentreY(),
                            Palette::kLcdEdge, glass.getX() - 8.0f, glass.getY() - 8.0f, true);
    bg.addColour(0.55, Palette::kLcdMid);
    g.setGradientFill(bg);
    g.fillRect(glass);

    // Inner recessed bezel shadow (heavier top and left from 11 o'clock light)
    juce::ColourGradient topSh(juce::Colours::black.withAlpha(0.32f), glass.getX(), glass.getY(),
                               juce::Colours::transparentBlack, glass.getX(), glass.getY() + 7.5f, false);
    g.setGradientFill(topSh);
    g.fillRect(glass.withHeight(8.0f));
    juce::ColourGradient leftSh(juce::Colours::black.withAlpha(0.24f), glass.getX(), glass.getY(),
                                juce::Colours::transparentBlack, glass.getX() + 6.5f, glass.getY(), false);
    g.setGradientFill(leftSh);
    g.fillRect(glass.withWidth(7.0f));

    // 2x16 character 5x7 dot matrix (plus HD44780 CGRAM 0x00..0x0F custom glyphs) with polarizer shadow
    const float padX = 11.0f;
    const float padY = 7.5f;
    const float cellW = (glass.getWidth() - 2.0f * padX) / 16.0f;
    const float cellH = (glass.getHeight() - 2.0f * padY) / 2.0f;
    const float dotPitchX = (cellW - 2.6f) / 5.0f;
    const float dotPitchY = (cellH - 3.2f) / 8.0f;
    const float dotSzX = dotPitchX * 0.82f;
    const float dotSzY = dotPitchY * 0.82f;

    const char* lines[2] = { (line0 != nullptr) ? line0 : "", (line1 != nullptr) ? line1 : "" };
    const uint8_t* raws[2] = { raw0, raw1 };
    const bool useRaw = (raw0 != nullptr && raw1 != nullptr && cgram != nullptr);
    for (int row = 0; row < 2; ++row) {
        const float cy0 = glass.getY() + padY + float(row) * cellH + 0.8f;
        bool ended = false;
        for (int col = 0; col < 16; ++col) {
            uint8_t ch = static_cast<uint8_t>(' ');
            if (useRaw) {
                ch = raws[row][col];
            }
            if (!useRaw) {
                if (lines[row][col] == '\0')
                    ended = true;
                ch = ended ? static_cast<uint8_t>(' ') : static_cast<uint8_t>(lines[row][col]);
            }
            const bool isCgram = useRaw && (ch < 0x10u);
            const uint8_t* glyph = isCgram ? nullptr : lcdGlyph5x7(ch);
            const uint8_t* cgRows = isCgram ? (cgram + size_t(ch & 7u) * 8u) : nullptr;
            const float cx0 = glass.getX() + padX + float(col) * cellW + 1.2f;
            for (int gx = 0; gx < 5; ++gx) {
                const float dx = cx0 + float(gx) * dotPitchX;
                for (int gy = 0; gy < 8; ++gy) {
                    const float dy = cy0 + float(gy) * dotPitchY;
                    const bool on = isCgram
                        ? (((cgRows[gy] >> (4 - gx)) & 1u) != 0u)
                        : (gy < 7 && ((glyph[gx] >> gy) & 1u) != 0u);
                    if (on) {
                        g.setColour(juce::Colour(0xFF052205u).withAlpha(0.24f));
                        g.fillRect(dx + 0.55f, dy + 0.75f, dotSzX, dotSzY);
                        g.setColour(juce::Colour(0xFF052205u).withAlpha(0.96f));
                        g.fillRect(dx, dy, dotSzX, dotSzY);
                        continue;
                    }
                    if (gy < 7) {
                        g.setColour(Palette::kLcdPixelOn.withAlpha(0.11f));
                        g.fillRect(dx, dy, dotSzX, dotSzY);
                    }
                }
            }
        }
    }

    // Crisp diagonal smoked-glass specular reflection
    juce::Path glare;
    glare.startNewSubPath(glass.getX(), glass.getY());
    glare.lineTo(glass.getX() + glass.getWidth() * 0.56f, glass.getY());
    glare.lineTo(glass.getX() + glass.getWidth() * 0.24f, glass.getBottom());
    glare.lineTo(glass.getX(), glass.getBottom());
    glare.closeSubPath();
    juce::ColourGradient glareGrad(juce::Colours::white.withAlpha(0.15f), glass.getX(), glass.getY(),
                                   juce::Colours::white.withAlpha(0.0f), glass.getX() + 90.0f, glass.getBottom(), false);
    g.setGradientFill(glareGrad);
    g.fillPath(glare);

    // Faint inner backlight edge glow along bottom-right glass recess
    g.setColour(juce::Colour(0xFFD8FF7Au).withAlpha(0.22f));
    g.drawLine(glass.getX() + 1.0f, glass.getBottom() - 0.8f, glass.getRight() - 1.0f, glass.getBottom() - 0.8f, 1.0f);
    g.drawLine(glass.getRight() - 0.8f, glass.getY() + 1.0f, glass.getRight() - 0.8f, glass.getBottom() - 1.0f, 1.0f);
}

void drawRibbedWheel(juce::Graphics& g, juce::Rectangle<float> slot,
                     float norm01, bool isPitch, bool dragging, const char* label, const Fonts& f) {
    const float v = std::clamp(norm01, 0.0f, 1.0f);
    const auto outer = slot.expanded(4.0f);

    // Recessed matte-charcoal bezel + crimson-felt-lined Fatar wheel trough
    g.setColour(juce::Colours::white.withAlpha(0.11f));
    g.fillRoundedRectangle(outer.translated(0.8f, 1.2f), 5.0f);
    g.setColour(juce::Colour(0xFF060608u));
    g.fillRoundedRectangle(outer, 5.0f);
    g.setColour(Palette::kFeltRed.darker(0.15f));
    g.fillRoundedRectangle(slot, 3.8f);
    g.setColour(juce::Colour(0xFF050507u));
    g.fillRoundedRectangle(slot.reduced(2.4f), 3.0f);

    {
        juce::Graphics::ScopedSaveState ss(g);
        juce::Path clip;
        clip.addRoundedRectangle(slot.reduced(2.6f), 2.8f);
        g.reduceClipRegion(clip);

        const auto drum = slot.reduced(5.2f, 3.0f);
        juce::ColourGradient vert(juce::Colour(0xFF0B0C0Fu), drum.getX(), drum.getY(),
                                  juce::Colour(0xFF090A0Du), drum.getX(), drum.getBottom(), false);
        vert.addColour(0.24, juce::Colour(0xFF262830u));
        vert.addColour(0.46, juce::Colour(0xFF3E414Bu));
        vert.addColour(0.75, juce::Colour(0xFF1D1F25u));
        g.setGradientFill(vert);
        g.fillRoundedRectangle(drum, 2.8f);

        juce::ColourGradient horiz(juce::Colours::white.withAlpha(0.12f), drum.getX(), drum.getCentreY(),
                                   juce::Colours::black.withAlpha(0.46f), drum.getRight(), drum.getCentreY(), false);
        g.setGradientFill(horiz);
        g.fillRoundedRectangle(drum, 2.8f);

        // Machined horizontal rubber traction ribs rotating smoothly with wheel throw
        const float travelAngle = (v - 0.5f) * 1.15f;
        for (int i = -13; i <= 13; ++i) {
            const float a = float(i) * 0.11f - travelAngle;
            if (std::abs(a) > 1.38f)
                continue;
            const float ry = drum.getCentreY() + std::sin(a) * drum.getHeight() * 0.48f;
            const float cosA = std::cos(a);
            g.setColour(juce::Colours::black.withAlpha(0.50f * cosA));
            g.fillRect(drum.getX() + 1.2f, ry, drum.getWidth() - 2.4f, 1.3f);
            g.setColour(juce::Colours::white.withAlpha(0.09f * cosA));
            g.fillRect(drum.getX() + 1.2f, ry + 1.3f, drum.getWidth() - 2.4f, 0.9f);
        }

        // Recessed concave thumb notch with crisp white Virus kb Fatar index stripe
        const float stripeY = drum.getBottom() - drum.getHeight() * (0.16f + 0.68f * v);
        const auto scoop = juce::Rectangle<float>(drum.getWidth() - 2.0f, 15.0f).withCentre({ drum.getCentreX(), stripeY });
        juce::ColourGradient sGrad(juce::Colour(0xFF070709u), scoop.getX(), scoop.getY(),
                                   juce::Colour(0xFF454852u), scoop.getX(), scoop.getBottom(), false);
        g.setGradientFill(sGrad);
        g.fillRoundedRectangle(scoop, 2.8f);

        const auto bar = juce::Rectangle<float>(drum.getWidth() - 7.0f, 3.8f).withCentre({ drum.getCentreX(), stripeY });
        g.setColour(dragging ? juce::Colours::white : juce::Colour(0xFFECEEF2u));
        g.fillRoundedRectangle(bar, 1.5f);
    }

    // Side calibration ticks (center detent on PITCH, 5 range ticks on MOD)
    g.setColour(Palette::kInkSoft.withAlpha(0.70f));
    if (isPitch) {
        const float cy = slot.getCentreY();
        g.fillRect(slot.getX() - 10.0f, cy - 0.8f, 5.0f, 1.6f);
        g.fillRect(slot.getRight() + 5.0f, cy - 0.8f, 5.0f, 1.6f);
    }
    if (!isPitch) {
        for (int i = 0; i <= 4; ++i) {
            const float ty = slot.getBottom() - slot.getHeight() * (0.16f + 0.68f * float(i) / 4.0f);
            const float tw = (i == 0 || i == 4) ? 5.5f : 3.2f;
            g.fillRect(slot.getRight() + 5.0f, ty - 0.6f, tw, 1.2f);
        }
    }

    g.setColour(Palette::kInkWhite);
    g.setFont(f.label(11.0f));
    g.drawText(label, juce::Rectangle<float>(slot.getX() - 16.0f, slot.getBottom() + 9.0f,
                                             slot.getWidth() + 32.0f, 14.0f),
               juce::Justification::centred, false);
}

void drawKeybed(juce::Graphics& g, juce::Rectangle<float> keybed, juce::Rectangle<float> felt,
                uint64_t heldLo, uint64_t heldHi) {
    auto isHeld = [heldLo, heldHi](int note) -> bool {
        if (note < 0 || note > 127)
            return false;
        if (note < 64)
            return ((heldLo >> static_cast<uint64_t>(note)) & 1ULL) != 0ULL;
        return ((heldHi >> static_cast<uint64_t>(note - 64)) & 1ULL) != 0ULL;
    };

    g.setColour(juce::Colour(0xFF0A0A0Cu));
    g.fillRect(keybed.expanded(2.0f, 0.0f));

    // Sculpted warm-ivory Fatar white keys (49 keys: 29 white C2..C6)
    int wIdx = 0;
    for (int n = kKeyLow; n <= kKeyHigh; ++n) {
        if (isBlackKey(n))
            continue;
        const bool held = isHeld(n);
        const auto wr = whiteKeyRect(wIdx++, keybed);
        const auto body = wr.reduced(0.9f, 0.0f).withTrimmedBottom(held ? 0.0f : 2.5f);
        const float lipH = held ? 8.5f : 12.0f;
        const auto topFace = body.withTrimmedBottom(lipH);
        const auto lip = body.withTop(body.getBottom() - lipH);

        juce::ColourGradient tg(held ? Palette::kKeyIvoryBot.darker(0.08f) : Palette::kKeyIvoryTop,
                                topFace.getX(), topFace.getY(),
                                held ? Palette::kKeyIvoryLip.darker(0.10f) : Palette::kKeyIvoryBot,
                                topFace.getX(), topFace.getBottom(), false);
        g.setGradientFill(tg);
        g.fillRoundedRectangle(topFace, 2.2f);

        juce::ColourGradient lg(held ? Palette::kKeyIvoryLip.darker(0.18f) : Palette::kKeyIvoryLip,
                                lip.getX(), lip.getY(),
                                juce::Colour(0xFFA9A194u), lip.getX(), lip.getBottom(), false);
        g.setGradientFill(lg);
        g.fillRoundedRectangle(lip, 2.2f);

        // Crisp subtle bevel, front-edge gloss, and neighbor occlusion when depressed
        g.setColour(juce::Colours::white.withAlpha(held ? 0.20f : 0.65f));
        g.fillRect(topFace.getX() + 0.5f, topFace.getY(), 1.2f, topFace.getHeight());
        g.setColour(juce::Colours::white.withAlpha(held ? 0.14f : 0.46f));
        g.fillRect(topFace.getX() + 1.5f, topFace.getBottom() - 1.1f, topFace.getWidth() - 3.0f, 1.0f);
        g.setColour(juce::Colours::black.withAlpha(held ? 0.24f : 0.14f));
        g.fillRect(topFace.getRight() - 1.2f, topFace.getY(), 1.2f, topFace.getHeight());

        if (held) {
            g.setColour(Palette::kKeyActive.withAlpha(0.72f));
            g.fillRoundedRectangle(topFace.getX() + 5.0f, topFace.getBottom() - 7.5f,
                                   topFace.getWidth() - 10.0f, 4.2f, 2.0f);
        }
    }

    // Glossy piano-black Fatar sharp keys with asymmetrical SHIFT[12] offsets
    for (int n = kKeyLow; n <= kKeyHigh; ++n) {
        if (!isBlackKey(n))
            continue;
        const bool held = isHeld(n);
        const auto br = blackKeyRect(n, keybed);

        // Grounded 11 o'clock cast shadow falling right-down onto adjacent ivory keys
        g.setColour(juce::Colours::black.withAlpha(held ? 0.22f : 0.42f));
        g.fillRoundedRectangle(br.translated(held ? 2.0f : 4.2f, held ? 2.5f : 5.5f), 2.8f);

        const auto outer = br.translated(0.0f, held ? 2.0f : 0.0f);
        juce::ColourGradient skirt(juce::Colour(0xFF1F2127u), outer.getX(), outer.getY(),
                                   juce::Colour(0xFF07080Au), outer.getRight(), outer.getBottom(), false);
        g.setGradientFill(skirt);
        g.fillRoundedRectangle(outer, 2.6f);

        const auto cap = outer.reduced(3.0f, 1.5f).withTrimmedBottom(held ? 7.0f : 11.0f);
        juce::ColourGradient capGrad(held ? juce::Colour(0xFF3E3B30u) : juce::Colour(0xFF343740u),
                                     cap.getX(), cap.getY(),
                                     juce::Colour(0xFF121317u), cap.getRight(), cap.getBottom(), false);
        g.setGradientFill(capGrad);
        g.fillRoundedRectangle(cap, 2.0f);

        g.setColour(juce::Colours::white.withAlpha(0.18f));
        g.fillRect(cap.getX() + 1.0f, cap.getY() + 1.0f, 1.4f, cap.getHeight() - 2.0f);

        if (held) {
            g.setColour(Palette::kKeyActive.withAlpha(0.82f));
            g.fillRoundedRectangle(cap.getX() + 3.0f, cap.getBottom() - 6.0f,
                                   cap.getWidth() - 6.0f, 3.6f, 1.5f);
        }
    }

    // Deep crimson keybed felt dust strip tucked beneath the horizontal mahogany rail
    juce::ColourGradient feltGrad(Palette::kFeltRed.darker(0.35f), felt.getX(), felt.getY(),
                                  Palette::kFeltRed, felt.getX(), felt.getBottom(), false);
    g.setGradientFill(feltGrad);
    g.fillRect(felt);

    // Rich overhang shadow cast by the horizontal mahogany rail onto felt and key tops
    juce::ColourGradient overhang(juce::Colours::black.withAlpha(0.68f), keybed.getX(), keybed.getY(),
                                  juce::Colours::transparentBlack, keybed.getX(), keybed.getY() + 26.0f, false);
    overhang.addColour(0.30, juce::Colours::black.withAlpha(0.32f));
    g.setGradientFill(overhang);
    g.fillRect(keybed.withHeight(28.0f));
}

void drawStaticControlDeck(juce::Graphics& g, const Fonts& f) {
    // 1. Continuous full-depth oiled dark mahogany end cheeks
    drawMahoganyWood(g, Rects::leftCheek(), false, 104729);
    drawMahoganyWood(g, Rects::rightCheek(), false, 1299709);

    // 2. Bright crimson powder-coated steel faceplate
    drawPowderRedSteel(g, Rects::controlDeck(), 490061);

    // 3. Subtle recessed anodized chassis screws
    drawChassisScrew(g, 49.0f,   46.0f,  3.6f);
    drawChassisScrew(g, 1791.0f, 46.0f,  3.6f);
    drawChassisScrew(g, 49.0f,   567.0f, 3.6f);
    drawChassisScrew(g, 1791.0f, 567.0f, 3.6f);

    // 4. Top-left brand mark + subtitle
    g.setColour(Palette::kInkWhite);
    g.setFont(f.brand(15.5f));
    g.drawText("OPENAM", juce::Rectangle<float>(68.0f, 40.0f, 130.0f, 22.0f),
               juce::Justification::centredLeft, false);
    g.setFont(f.cond(9.6f));
    g.setColour(Palette::kInkSoft.withAlpha(0.92f));
    g.drawText("ADVANCED SIMULATED ANALOG SYNTHESIZER", juce::Rectangle<float>(196.0f, 45.0f, 310.0f, 14.0f),
               juce::Justification::centredLeft, false);

    // 5. Rear top-edge I/O jack silkscreen legends (including MIDI THRU)
    drawRearJackLegend(g, 608.0f,  41.0f, 52.0f,  "MIDI THRU", "", f);
    drawRearJackLegend(g, 672.0f,  41.0f, 52.0f,  "MIDI OUT",  "", f);
    drawRearJackLegend(g, 732.0f,  41.0f, 48.0f,  "MIDI IN",   "", f);
    drawRearJackLegend(g, 870.0f,  41.0f, 140.0f, "L / PHONES        R / MONO", "OUTPUT 1", f);
    drawRearJackLegend(g, 1022.0f, 41.0f, 82.0f,  "L          R", "OUTPUT 2", f);
    drawRearJackLegend(g, 1142.0f, 41.0f, 82.0f,  "L          R", "OUTPUT 3", f);
    drawRearJackLegend(g, 1286.0f, 41.0f, 96.0f,  "L          R", "EXTERNAL IN", f);
    drawRearJackLegend(g, 1528.0f, 41.0f, 54.0f,  "12V DC",    "", f);
    drawRearJackLegend(g, 1618.0f, 41.0f, 54.0f,  "ON / OFF",  "", f);

    // 6. Six deep-burgundy notched/curved-tab section zones
    for (const auto& z : zoneDefs())
        drawNotchedZone(g, z.x, z.y, z.w, z.h, z.tabW, z.tabH, z.title, f);

    // 7. OSCILLATORS internal 1 | 2 hairline divider and corner indices
    g.setColour(Palette::kInkSoft.withAlpha(0.45f));
    g.drawLine(584.0f, 94.0f, 584.0f, 276.0f, 1.0f);
    g.setColour(Palette::kInkWhite);
    g.setFont(f.label(13.0f));
    g.drawText("1", juce::Rectangle<float>(472.0f, 92.0f, 18.0f, 16.0f), juce::Justification::centredLeft, false);
    g.drawText("2", juce::Rectangle<float>(594.0f, 92.0f, 18.0f, 16.0f), juce::Justification::centredLeft, false);

    // 8. LFO 1 & LFO 2 internal wave/amount silkscreen
    static constexpr const char* kLfo1Amt[5] = { "OSC 1", "OSC 2", "PW 1+2", "RESO 1+2", "ASSIGN" };
    static constexpr const char* kLfo2Amt[5] = { "SHAPE 1+2", "FILTER 1", "FILTER 2", "PAN", "ASSIGN" };
    drawLfoSilkscreen(g, 72.0f, kLfo1Amt, f);
    drawLfoSilkscreen(g, 296.0f, kLfo2Amt, f);

    // 9. TRANSPOSE numeric header and PANIC bracket
    static constexpr const char* kTransLabels[5] = { "-2", "-1", "0", "+1", "+2" };
    g.setFont(f.cond(9.6f));
    g.setColour(Palette::kInkWhite);
    for (int i = 0; i < 5; ++i) {
        g.drawText(kTransLabels[i], juce::Rectangle<float>(58.0f + float(i) * 20.0f, 405.0f, 24.0f, 11.0f),
                   juce::Justification::centred, false);
    }
    g.setFont(f.cond(10.0f));
    g.drawText("TRANSPOSE", juce::Rectangle<float>(62.0f, 478.0f, 96.0f, 12.0f), juce::Justification::centred, false);
    drawBracketLabel(g, 82.0f, 138.0f, 498.0f, "PANIC", f.cond(8.4f), true);

    // 10. Under-LCD divided VIRUS | CLASSIC model badge
    g.setColour(Palette::kInkWhite);
    g.setFont(f.brand(19.0f));
    g.drawText("VIRUS", juce::Rectangle<float>(466.0f, 391.0f, 144.0f, 24.0f),
               juce::Justification::centredRight, false);
    g.fillRect(618.0f, 393.0f, 1.8f, 19.0f);
    g.setFont(f.header(17.0f).withExtraKerningFactor(0.12f));
    g.drawText("CLASSIC", juce::Rectangle<float>(628.0f, 392.0f, 152.0f, 22.0f),
               juce::Justification::centredLeft, false);

    // 11. Center bottom combo brackets (RANDOM, DEMO, MULTISINGLE)
    drawBracketLabel(g, 568.0f, 644.0f, 498.0f, "DEMO", f.cond(8.4f), true);
    drawBracketLabel(g, 672.0f, 756.0f, 498.0f, "MULTISINGLE", f.cond(8.4f), true);
    g.setFont(f.cond(7.8f));
    g.setColour(Palette::kInkSoft.withAlpha(0.80f));
    g.drawText("RANDOM", juce::Rectangle<float>(454.0f, 428.0f, 52.0f, 10.0f), juce::Justification::centred, false);

    // 12. Center right dual-button labels and VALUE hairline link
    g.setColour(Palette::kInkWhite);
    g.setFont(f.cond(9.8f));
    g.drawText("PART", juce::Rectangle<float>(804.0f, 336.0f, 84.0f, 12.0f), juce::Justification::centred, false);
    g.drawText("PARAMETER", juce::Rectangle<float>(804.0f, 406.0f, 84.0f, 12.0f), juce::Justification::centred, false);
    g.drawText("VALUE", juce::Rectangle<float>(804.0f, 478.0f, 84.0f, 12.0f), juce::Justification::centred, false);
    g.setColour(Palette::kInkSoft.withAlpha(0.55f));
    g.drawLine(890.0f, 458.0f, 964.0f, 458.0f, 1.0f);

    // 13. FILTERS twin mode column, routing labels, SELECT elbow bracket, and FILTER ENVELOPE bar
    static constexpr const char* kFltModes[4] = { "LP", "HP", "BP", "BS" };
    static constexpr const char* kRoutes[4] = { "SER 4", "SER 6", "PAR 4", "SPLIT" };
    g.setColour(Palette::kInkWhite);
    g.setFont(f.cond(9.6f));
    for (int i = 0; i < 4; ++i) {
        const float y = 220.0f + float(i) * 18.0f;
        g.drawText(kFltModes[i], juce::Rectangle<float>(1352.0f, y - 6.0f, 44.0f, 12.0f),
                   juce::Justification::centred, false);
        g.drawText(kRoutes[i], juce::Rectangle<float>(1548.0f, y - 6.0f, 64.0f, 12.0f),
                   juce::Justification::centredLeft, false);
    }
    g.setFont(f.cond(8.6f));
    g.setColour(Palette::kInkSoft.withAlpha(0.90f));
    g.drawText("FILTER MODE", juce::Rectangle<float>(1330.0f, 200.0f, 88.0f, 11.0f),
               juce::Justification::centred, false);

    // Elbow bracket connecting RESONANCE, ENV AMOUNT, KEYFOLLOW down to SELECT FILT 1/2
    g.setColour(Palette::kInkSoft.withAlpha(0.74f));
    const float brY = 192.0f;
    g.drawLine(1295.0f, brY, 1700.0f, brY, 1.1f);
    g.drawLine(1295.0f, brY - 5.0f, 1295.0f, brY, 1.1f);
    g.drawLine(1432.0f, brY - 5.0f, 1432.0f, brY, 1.1f);
    g.drawLine(1569.0f, brY - 5.0f, 1569.0f, brY, 1.1f);
    g.drawLine(1700.0f, brY, 1700.0f, 206.0f, 1.1f);
    g.setColour(Palette::kInkWhite);
    g.setFont(f.cond(9.0f));
    g.drawText("SELECT", juce::Rectangle<float>(1658.0f, 277.0f, 84.0f, 11.0f),
               juce::Justification::centred, false);

    // Subtle FILTER ENVELOPE rule between row 2 and row 3
    drawBracketLabel(g, 1116.0f, 1748.0f, 296.0f, "FILTER ENVELOPE", f.cond(8.6f), false);

    // 14. All 32 calibrated knob scales & labels
    for (const auto& k : knobDefs())
        drawKnobScale(g, k.cx, k.cy, kKnobDiam, k.scale, k.label, f);

    // 15. Switch labels below each tactile switch
    g.setColour(Palette::kInkWhite);
    g.setFont(f.cond(9.2f));
    for (const auto& sw : switchDefs()) {
        if (sw.label[0] == '\0')
            continue;
        g.drawText(sw.label, juce::Rectangle<float>(sw.cx - 24.0f, sw.cy + 19.0f, 48.0f, 10.5f),
                   juce::Justification::centred, false);
        if (sw.label2[0] != '\0') {
            g.drawText(sw.label2, juce::Rectangle<float>(sw.cx - 24.0f, sw.cy + 28.5f, 48.0f, 10.0f),
                       juce::Justification::centred, false);
        }
    }

    // 15b. Recessed lower hardware architecture plaque & ANALOG UNISON burgundy zone
    {
        const auto plaque = Rects::archPlaque();
        juce::ColourGradient pg(Palette::kBurgundyMid.darker(0.25f), plaque.getX(), plaque.getY(),
                                Palette::kBurgundyBot.darker(0.35f), plaque.getX(), plaque.getBottom(), false);
        g.setGradientFill(pg);
        g.fillRoundedRectangle(plaque, 4.5f);
        g.setColour(juce::Colours::black.withAlpha(0.55f));
        g.drawRoundedRectangle(plaque, 4.5f, 1.2f);
        g.setColour(Palette::kInkSoft.withAlpha(0.22f));
        g.drawRoundedRectangle(plaque.reduced(1.0f), 4.0f, 0.7f);
        drawChassisScrew(g, plaque.getX() + 14.0f, plaque.getCentreY(), 2.8f);
        drawChassisScrew(g, plaque.getRight() - 14.0f, plaque.getCentreY(), 2.8f);
        g.setColour(Palette::kInkSoft.withAlpha(0.84f));
        g.setFont(f.cond(10.0f));
        g.drawText("MOTOROLA DSP56362 @ 100 MHz   |   SIEMENS SAB 80C535-N @ 12 MHz   |   46.875 kHz / 24-VOICE MULTITIMBRAL ENGINE   |   OS 4.90",
                   plaque.reduced(28.0f, 0.0f), juce::Justification::centred, false);

        const auto uz = Rects::unisonZone();
        juce::ColourGradient ug(Palette::kBurgundyTop, uz.getX(), uz.getY(),
                                Palette::kBurgundyBot, uz.getX(), uz.getBottom(), false);
        g.setGradientFill(ug);
        g.fillRoundedRectangle(uz, 5.0f);
        g.setColour(juce::Colours::black.withAlpha(0.52f));
        g.drawRoundedRectangle(uz, 5.0f, 1.3f);
        g.setColour(Palette::kInkWhite.withAlpha(0.20f));
        g.drawRoundedRectangle(uz.reduced(1.0f), 4.4f, 0.8f);
        drawChassisScrew(g, uz.getRight() - 13.0f, uz.getCentreY(), 2.8f);
        g.setColour(Palette::kInkWhite);
        g.setFont(f.label(11.4f));
        g.drawText("ANALOG UNISON", juce::Rectangle<float>(1116.0f, uz.getY(), 112.0f, uz.getHeight()),
                   juce::Justification::centredLeft, false);
    }

    // 16. Signature continuous Virus kb horizontal mahogany rail with contoured satin sheen & miter seams
    const auto rail = Rects::woodRail();
    drawMahoganyWood(g, rail, true, 777103);
    g.setColour(juce::Colour(0xFFE5A47Au).withAlpha(0.18f));
    g.fillRect(rail.getX(), rail.getY() + 4.0f, rail.getWidth(), 3.0f);
    g.setColour(juce::Colours::black.withAlpha(0.52f));
    g.fillRect(rail.getX(), rail.getY(), 1.8f, rail.getHeight());
    g.fillRect(rail.getRight() - 1.8f, rail.getY(), 1.8f, rail.getHeight());
    g.setColour(juce::Colour(0xFFE5A47Au).withAlpha(0.24f));
    g.fillRect(rail.getX() - 1.2f, rail.getY() + 1.0f, 1.0f, rail.getHeight() - 2.0f);
    g.fillRect(rail.getRight() + 0.2f, rail.getY() + 1.0f, 1.0f, rail.getHeight() - 2.0f);

    // 17. Lower Virus kb performance deck + recessed left-hand wheel bay
    const auto perf = Rects::perfDeck();
    g.setColour(juce::Colour(0xFF0E0E11u));
    g.fillRect(perf);
    const auto bay = Rects::wheelBay();
    juce::ColourGradient bayGrad(Palette::kWheelBay.brighter(0.08f), bay.getX(), bay.getY(),
                                 Palette::kWheelBay.darker(0.32f), bay.getRight(), bay.getBottom(), false);
    g.setGradientFill(bayGrad);
    g.fillRoundedRectangle(bay, 4.0f);
    g.setColour(juce::Colours::black.withAlpha(0.65f));
    g.drawRoundedRectangle(bay, 4.0f, 1.4f);
    g.setColour(juce::Colours::white.withAlpha(0.08f));
    g.drawLine(bay.getX() + 4.0f, bay.getBottom() - 1.0f, bay.getRight() - 4.0f, bay.getBottom() - 1.0f, 1.0f);

    // Subtle mahogany overhang shadow across the wheel bay top
    juce::ColourGradient baySh(juce::Colours::black.withAlpha(0.55f), perf.getX(), perf.getY(),
                               juce::Colours::transparentBlack, perf.getX(), perf.getY() + 18.0f, false);
    g.setGradientFill(baySh);
    g.fillRect(perf.withWidth(250.0f).withHeight(18.0f));

    // 18. Bottom beveled metal chassis lip
    const auto lip = Rects::bottomLip();
    juce::ColourGradient lipGrad(juce::Colour(0xFF282930u), lip.getX(), lip.getY(),
                                 juce::Colour(0xFF0B0B0Eu), lip.getX(), lip.getBottom(), false);
    g.setGradientFill(lipGrad);
    g.fillRect(lip);
}

} // namespace virusclassic::ui
