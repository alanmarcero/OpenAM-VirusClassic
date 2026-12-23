/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-VirusClassic) */
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <cstdint>

namespace virusclassic::ui {

// Calibrated 1840x808 panoramic Virus Classic Keyboard geometry
constexpr float kBaseW = 1840.0f;
constexpr float kBaseH = 808.0f;
constexpr float kTopBarH = 34.0f;
constexpr float kDrawerH = 276.0f;
constexpr int kKeyLow = 36;  // C2
constexpr int kKeyHigh = 84; // C6 (49 keys = 29 white + 20 black)
constexpr int kNumWhiteKeys = 29;
constexpr int kNumKnobs = 32;
constexpr int kNumUnisonKnobs = 3;
constexpr int kNumSwitches = 30;
constexpr int kNumMatrixLeds = 51;
constexpr float kKnobDiam = 56.0f;
constexpr float kUnisonKnobDiam = 28.0f;
constexpr float kSwitchW = 36.0f;
constexpr float kSwitchH = 32.0f;

// Shared panel region rectangles in 1840x808 logical units
namespace Rects {
    inline juce::Rectangle<float> topBar()         { return { 0.0f,    0.0f,   1840.0f, 34.0f  }; }
    inline juce::Rectangle<float> leftCheek()      { return { 0.0f,    34.0f,  38.0f,   774.0f }; }
    inline juce::Rectangle<float> rightCheek()     { return { 1802.0f, 34.0f,  38.0f,   774.0f }; }
    inline juce::Rectangle<float> controlDeck()    { return { 38.0f,   34.0f,  1764.0f, 542.0f }; }
    inline juce::Rectangle<float> archPlaque()     { return { 182.0f,  526.0f, 892.0f,  40.0f  }; }
    inline juce::Rectangle<float> unisonZone()     { return { 1088.0f, 524.0f, 692.0f,  44.0f  }; }
    inline juce::Rectangle<float> unisonOnBtn()    { return { 1232.0f, 533.0f, 68.0f,   26.0f  }; }
    inline juce::Rectangle<float> unisonModelBtn() { return { 1308.0f, 533.0f, 104.0f,  26.0f  }; }
    inline juce::Point<float> unisonLedPos()       { return { 1104.0f, 546.0f }; }
    inline juce::Point<float> unisonKnobCenter(int idx) {
        static constexpr float kCx[3] = { 1440.0f, 1550.0f, 1664.0f };
        return { kCx[idx < 0 ? 0 : (idx > 2 ? 2 : idx)], 546.0f };
    }
    inline juce::Rectangle<float> woodRail()       { return { 38.0f,   576.0f, 1764.0f, 24.0f  }; }
    inline juce::Rectangle<float> perfDeck()       { return { 38.0f,   600.0f, 1764.0f, 202.0f }; }
    inline juce::Rectangle<float> wheelBay()       { return { 46.0f,   608.0f, 234.0f,  188.0f }; }
    inline juce::Rectangle<float> pitchWheel()     { return { 86.0f,   632.0f, 50.0f,   132.0f }; }
    inline juce::Rectangle<float> modWheel()       { return { 178.0f,  632.0f, 50.0f,   132.0f }; }
    inline juce::Rectangle<float> keybed()         { return { 292.0f,  600.0f, 1500.0f, 196.0f }; }
    inline juce::Rectangle<float> keybedFelt()     { return { 292.0f,  600.0f, 1500.0f, 8.0f   }; }
    inline juce::Rectangle<float> bottomLip()      { return { 38.0f,   802.0f, 1764.0f, 6.0f   }; }
    inline juce::Rectangle<float> lcdBezel()       { return { 462.0f,  296.0f, 318.0f,  88.0f  }; }
    inline juce::Rectangle<float> lcdSurround()    { return { 468.0f,  302.0f, 306.0f,  76.0f  }; }
    inline juce::Rectangle<float> lcdGlass()       { return { 484.0f,  312.0f, 274.0f,  56.0f  }; }
} // namespace Rects

// Unified 11 o'clock studio light direction (45 deg elevation)
constexpr float kLightX = -0.354f;
constexpr float kLightY = -0.612f;
constexpr float kLightZ =  0.707f;

// Calibrated 2003/2004 Virus Classic + 1999 Virus kb palette
namespace Palette {
    inline const juce::Colour kTopBarBg      { 0xFF121317u };
    inline const juce::Colour kTopBarSurface { 0xFF1C1E24u };
    inline const juce::Colour kTopBarBorder  { 0xFF2D303Au };
    inline const juce::Colour kRedLit        { 0xFFD02B27u };
    inline const juce::Colour kRedMid        { 0xFFB4211Eu };
    inline const juce::Colour kRedShade      { 0xFF8E1517u };
    inline const juce::Colour kBurgundyTop   { 0xFF6B1119u };
    inline const juce::Colour kBurgundyMid   { 0xFF560C12u };
    inline const juce::Colour kBurgundyBot   { 0xFF3F070Cu };
    inline const juce::Colour kWoodLit       { 0xFF703621u };
    inline const juce::Colour kWoodMid       { 0xFF4A2215u };
    inline const juce::Colour kWoodDeep      { 0xFF250F09u };
    inline const juce::Colour kInkWhite      { 0xFFFFFFFFu };
    inline const juce::Colour kInkSoft       { 0xFFF0E4E4u };
    inline const juce::Colour kKnobSkirt     { 0xFF141519u };
    inline const juce::Colour kKnobCap       { 0xFF24262Cu };
    inline const juce::Colour kKnobPointer   { 0xFFF8F9FBu };
    inline const juce::Colour kBtnWell       { 0xFF0A0A0Du };
    inline const juce::Colour kBtnTop        { 0xFF32343Cu };
    inline const juce::Colour kBtnMid        { 0xFF22242Au };
    inline const juce::Colour kLedUnlit      { 0xFF5D5218u };
    inline const juce::Colour kLedCore       { 0xFFFFFDE4u };
    inline const juce::Colour kLedAura       { 0xFFFFE800u };
    inline const juce::Colour kLedSpill      { 0xFFFFB814u };
    inline const juce::Colour kLcdBezel      { 0xFF0A0B0Eu };
    inline const juce::Colour kLcdSurround   { 0xFF635E56u };
    inline const juce::Colour kLcdCenter     { 0xFFC0FF4Eu };
    inline const juce::Colour kLcdMid        { 0xFF98F216u };
    inline const juce::Colour kLcdEdge       { 0xFF6BC006u };
    inline const juce::Colour kLcdPixelOn    { 0xFF072C07u };
    inline const juce::Colour kWheelBay      { 0xFF1A191Cu };
    inline const juce::Colour kFeltRed       { 0xFF820C12u };
    inline const juce::Colour kKeyIvoryTop   { 0xFFF6F3EDu };
    inline const juce::Colour kKeyIvoryBot   { 0xFFEAE5DCu };
    inline const juce::Colour kKeyIvoryLip   { 0xFFCFC8BCu };
    inline const juce::Colour kKeyActive     { 0xFFFFE26Au };
    inline const juce::Colour kDrawerBg      { 0xFF180C0Eu };
    inline const juce::Colour kDrawerCard    { 0xFF3A0A0Fu };
    inline const juce::Colour kDrawerBorder  { 0xFF7B1B22u };
} // namespace Palette

enum class ScaleKind : uint8_t {
    Dots0to12,
    WavePulse,
    WaveSelPw,
    Bipolar48,
    Bipolar100,
    Balance12,
    Bipolar6,
    Bipolar6Sat,
    FallRise
};

struct KnobDef {
    const char* paramId;
    int hwPot;
    const char* label;
    float cx;
    float cy;
    ScaleKind scale;
};

struct SwitchDef {
    int hwSwitch;
    const char* capText;
    const char* label;
    const char* label2;
    float cx;
    float cy;
    int ledBit; // -1 if switch has no dedicated LED directly above it
};

struct LedDef {
    int bitIdx;
    float cx;
    float cy;
    float radius;
};

struct ZoneDef {
    float x;
    float y;
    float w;
    float h;
    float tabW;
    float tabH;
    const char* title;
};

const std::array<KnobDef, kNumKnobs>& knobDefs() noexcept;
const std::array<SwitchDef, kNumSwitches>& switchDefs() noexcept;
const std::array<LedDef, kNumMatrixLeds>& matrixLedDefs() noexcept;
const std::array<ZoneDef, 6>& zoneDefs() noexcept;
juce::Point<float> lfo1RateLedPos() noexcept;
juce::Point<float> lfo2RateLedPos() noexcept;

struct Fonts {
    juce::Typeface::Ptr condBold;
    juce::Typeface::Ptr semiBold;
    juce::Typeface::Ptr sansBold;
    juce::Typeface::Ptr display;
    juce::Typeface::Ptr mono;

    Fonts();
    juce::Font cond(float px) const;
    juce::Font label(float px) const;
    juce::Font header(float px) const;
    juce::Font brand(float px) const;
    juce::Font code(float px) const;
};

class VirusClassicLookAndFeel final : public juce::LookAndFeel_V4 {
public:
    VirusClassicLookAndFeel();
    void drawPopupMenuBackground(juce::Graphics& g, int width, int height) override;
    void drawPopupMenuItem(juce::Graphics& g, const juce::Rectangle<int>& area,
                           bool isSeparator, bool isActive, bool isHighlighted, bool isTicked,
                           bool hasSubMenu, const juce::String& text, const juce::String& shortcutKeyText,
                           const juce::Drawable* icon, const juce::Colour* textColourToUse) override;
    void drawRotarySlider(juce::Graphics& g, int x, int y, int width, int height,
                          float sliderPos, float rotaryStartAngle, float rotaryEndAngle,
                          juce::Slider& slider) override;
    void drawComboBox(juce::Graphics& g, int width, int height, bool isButtonDown,
                      int buttonX, int buttonY, int buttonW, int buttonH,
                      juce::ComboBox& box) override;
    void drawButtonBackground(juce::Graphics& g, juce::Button& button,
                              const juce::Colour& backgroundColour,
                              bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override;
    void drawLabel(juce::Graphics& g, juce::Label& label) override;
};

// Pure static hardware rendering helpers (all coordinates in 1840x760 panel units)
bool isBlackKey(int midiNote) noexcept;
juce::Rectangle<float> whiteKeyRect(int whiteIdx, juce::Rectangle<float> keybed) noexcept;
juce::Rectangle<float> blackKeyRect(int midiNote, juce::Rectangle<float> keybed) noexcept;
int hitTestKeybed(juce::Point<float> pt, juce::Rectangle<float> keybed) noexcept;

void drawMahoganyWood(juce::Graphics& g, juce::Rectangle<float> r, bool horizontal, int64_t seed);
void drawPowderRedSteel(juce::Graphics& g, juce::Rectangle<float> r, int64_t seed);
void drawNotchedZone(juce::Graphics& g, float x, float y, float w, float h,
                     float tabW, float tabH, const char* title, const Fonts& f);
void drawChassisScrew(juce::Graphics& g, float cx, float cy, float r);
void drawWaveIcon(juce::Graphics& g, float cx, float cy, float w, float h, int kind); // 0=sin,1=tri,2=saw,3=rect
void drawKnobScale(juce::Graphics& g, float cx, float cy, float diam, ScaleKind kind,
                   const char* label, const Fonts& f);
void drawFlutedKnob(juce::Graphics& g, float cx, float cy, float diam, float norm01,
                    bool hovered, bool focused);
void drawTactileSwitch(juce::Graphics& g, float cx, float cy, float w, float h,
                       bool pressed, bool hovered, const char* capText, const Fonts& f);
void drawYellowLed(juce::Graphics& g, float cx, float cy, float r, float brightness01);
void drawLm16255Lcd(juce::Graphics& g, juce::Rectangle<float> bezel,
                    juce::Rectangle<float> surround, juce::Rectangle<float> glass,
                    const char* line0, const char* line1,
                    const uint8_t* raw0 = nullptr, const uint8_t* raw1 = nullptr,
                    const uint8_t* cgram = nullptr);
void drawRibbedWheel(juce::Graphics& g, juce::Rectangle<float> slot,
                     float norm01, bool isPitch, bool dragging, const char* label, const Fonts& f);
void drawKeybed(juce::Graphics& g, juce::Rectangle<float> keybed, juce::Rectangle<float> felt,
                uint64_t heldLo, uint64_t heldHi);
void drawStaticControlDeck(juce::Graphics& g, const Fonts& f);

} // namespace virusclassic::ui
