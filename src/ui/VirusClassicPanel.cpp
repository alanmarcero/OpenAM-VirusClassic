/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-VirusClassic) */
#include "ui/VirusClassicPanel.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>

namespace virusclassic::ui {

namespace {

struct QwertyEntry { int keyCode; int midiNote; };
// 25-key 1:1 QWERTY layout covering C3..C5 (MIDI 48..72); intentionally excludes ','
constexpr QwertyEntry kQwertyMap[25] = {
    { 'Z', 48 }, { 'S', 49 }, { 'X', 50 }, { 'D', 51 }, { 'C', 52 },
    { 'V', 53 }, { 'G', 54 }, { 'B', 55 }, { 'H', 56 }, { 'N', 57 },
    { 'J', 58 }, { 'M', 59 },
    { 'Q', 60 }, { '2', 61 }, { 'W', 62 }, { '3', 63 }, { 'E', 64 },
    { 'R', 65 }, { '5', 66 }, { 'T', 67 }, { '6', 68 }, { 'Y', 69 },
    { '7', 70 }, { 'U', 71 }, { 'I', 72 }
};

constexpr const char* kDeepTabNames[6] = {
    "OSC / FM / VOICE", "LFO & ARP", "REV / DLY / MOD", "EQ / VOCODER", "MOD MATRIX", "MULTI 1-16"
};

bool snapshotsDiffer(const OpenAMVirusClassicProcessor::UiSnapshot& a,
                     const OpenAMVirusClassicProcessor::UiSnapshot& b, bool siliconOpen) noexcept {
    if (std::memcmp(a.lcdLine0, b.lcdLine0, 16) != 0 || std::memcmp(a.lcdLine1, b.lcdLine1, 16) != 0)
        return true;
    if (a.hasLcdRaw != b.hasLcdRaw ||
        (a.hasLcdRaw && (std::memcmp(a.lcdRaw0, b.lcdRaw0, 16) != 0 || std::memcmp(a.lcdRaw1, b.lcdRaw1, 16) != 0)))
        return true;
    if (a.ledBits != b.ledBits || a.heldNotesLo != b.heldNotesLo || a.heldNotesHi != b.heldNotesHi)
        return true;
    if (a.currentBank != b.currentBank || a.currentProgram != b.currentProgram || a.activeSlot != b.activeSlot)
        return true;
    if (a.clipped != b.clipped || a.usingBundledRom != b.usingBundledRom)
        return true;
    if (std::abs(a.lfo1LedPwm - b.lfo1LedPwm) > 0.005f || std::abs(a.lfo2LedPwm - b.lfo2LedPwm) > 0.005f)
        return true;
    if (std::abs(a.pitchBend - b.pitchBend) > 0.001f || std::abs(a.modWheel - b.modWheel) > 0.001f)
        return true;
    for (int i = 0; i < 6; ++i) {
        if (std::abs(a.outPeak[i] - b.outPeak[i]) > 0.004f)
            return true;
    }
    if (siliconOpen && (a.dspPc != b.dspPc || a.activeVoices != b.activeVoices ||
                        std::abs(a.dspLoadPct - b.dspLoadPct) > 0.2f ||
                        std::abs(a.hostCpuPct - b.hostCpuPct) > 0.2f))
        return true;
    return false;
}

void drawStereoMeter(juce::Graphics& g, juce::Rectangle<float> r, float pkL, float pkR, bool clipped) {
    g.setColour(juce::Colour(0xFF0A0B0Eu));
    g.fillRoundedRectangle(r, 2.5f);
    g.setColour(Palette::kTopBarBorder);
    g.drawRoundedRectangle(r, 2.5f, 0.8f);

    const float barW = r.getWidth() - 10.0f;
    const float barH = 0.5f * (r.getHeight() - 7.0f);
    auto drawBar = [&](float y, float peak) {
        const float norm = std::clamp(std::sqrt(std::max(0.0f, peak)), 0.0f, 1.0f);
        const float fillW = barW * norm;
        g.setColour(juce::Colour(0xFF1A1D24u));
        g.fillRect(r.getX() + 3.0f, y, barW, barH);
        if (fillW > 0.5f) {
            juce::ColourGradient mg(juce::Colour(0xFF42D65Bu), r.getX() + 3.0f, y,
                                    juce::Colour(0xFFFF3A30u), r.getX() + 3.0f + barW, y, false);
            mg.addColour(0.72, Palette::kLedAura);
            g.setGradientFill(mg);
            g.fillRect(r.getX() + 3.0f, y, fillW, barH);
        }
    };
    drawBar(r.getY() + 2.5f, pkL);
    drawBar(r.getY() + 4.5f + barH, pkR);
    g.setColour(clipped ? juce::Colour(0xFFFF2B2Bu) : juce::Colour(0xFF2A1416u));
    g.fillRoundedRectangle(r.getRight() - 5.0f, r.getY() + 2.5f, 3.0f, r.getHeight() - 5.0f, 1.0f);
}

void drawMeterBarHorizontal(juce::Graphics& g, juce::Rectangle<float> r, float frac, juce::Colour col) {
    g.setColour(juce::Colour(0xFF120608u));
    g.fillRoundedRectangle(r, 2.5f);
    g.setColour(Palette::kDrawerBorder.withAlpha(0.7f));
    g.drawRoundedRectangle(r, 2.5f, 0.8f);
    const float fw = (r.getWidth() - 2.0f) * std::clamp(frac, 0.0f, 1.0f);
    if (fw > 0.5f) {
        g.setColour(col);
        g.fillRoundedRectangle(r.getX() + 1.0f, r.getY() + 1.0f, fw, r.getHeight() - 2.0f, 2.0f);
    }
}

} // namespace

// Hold-to-repeat + scroll-wheel patch stepper button
class VirusClassicPanel::StepButton final : public juce::TextButton, private juce::Timer {
public:
    StepButton(const juce::String& text, int delta, std::function<void(int)> onStep)
        : juce::TextButton(text), delta_(delta), onStep_(std::move(onStep)) {}
    ~StepButton() override { stopTimer(); }

    void mouseDown(const juce::MouseEvent& e) override {
        juce::TextButton::mouseDown(e);
        if (onStep_)
            onStep_(delta_);
        startTimer(360);
    }
    void mouseUp(const juce::MouseEvent& e) override {
        stopTimer();
        juce::TextButton::mouseUp(e);
    }
    void mouseExit(const juce::MouseEvent& e) override {
        stopTimer();
        juce::TextButton::mouseExit(e);
    }
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& w) override {
        if (onStep_ && std::abs(w.deltaY) > 0.01f)
            onStep_(w.deltaY > 0.0f ? 1 : -1);
    }

private:
    void timerCallback() override {
        if (!isMouseButtonDown()) {
            stopTimer();
            return;
        }
        startTimer(90);
        if (onStep_)
            onStep_(delta_);
    }

    int delta_ = 1;
    std::function<void(int)> onStep_;
};

// Deep Edit rotary slider enforcing the unified right-click / Alt-click 3-item menu
class VirusClassicPanel::DeepParamSlider final : public juce::Slider {
public:
    DeepParamSlider(VirusClassicPanel& owner, juce::String paramId)
        : juce::Slider(juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow),
          owner_(owner), paramId_(std::move(paramId)) {
        setTextBoxIsEditable(false);
        setTextBoxStyle(juce::Slider::TextBoxBelow, true, 50, 12);
        setRotaryParameters(-2.3561945f, 2.3561945f, true);
    }

    void mouseDown(const juce::MouseEvent& e) override {
        if (VirusClassicPanel::isMenuTrigger(e)) {
            owner_.showParamContextMenu(paramId_, e.getScreenPosition());
            return;
        }
        juce::Slider::mouseDown(e);
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (VirusClassicPanel::isMenuTrigger(e))
            return;
        juce::Slider::mouseDrag(e);
    }
    void mouseDoubleClick(const juce::MouseEvent& e) override {
        if (VirusClassicPanel::isMenuTrigger(e))
            return;
        juce::Slider::mouseDoubleClick(e);
    }

private:
    VirusClassicPanel& owner_;
    juce::String paramId_;
};

// Deep Edit combo box enforcing the unified right-click / Alt-click 3-item menu
class VirusClassicPanel::DeepParamCombo final : public juce::ComboBox {
public:
    DeepParamCombo(VirusClassicPanel& owner, juce::String paramId)
        : owner_(owner), paramId_(std::move(paramId)) {}

    void mouseDown(const juce::MouseEvent& e) override {
        if (VirusClassicPanel::isMenuTrigger(e)) {
            owner_.showParamContextMenu(paramId_, e.getScreenPosition());
            return;
        }
        juce::ComboBox::mouseDown(e);
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (VirusClassicPanel::isMenuTrigger(e))
            return;
        juce::ComboBox::mouseDrag(e);
    }
    void mouseDoubleClick(const juce::MouseEvent& e) override {
        if (VirusClassicPanel::isMenuTrigger(e))
            return;
        juce::ComboBox::mouseDoubleClick(e);
    }

private:
    VirusClassicPanel& owner_;
    juce::String paramId_;
};

VirusClassicPanel::VirusClassicPanel(OpenAMVirusClassicProcessor& processor, Callbacks cb)
    : processor_(processor), cb_(std::move(cb)) {
    setOpaque(true);
    setLookAndFeel(&laf_);
    setWantsKeyboardFocus(false);
    buildTopBarControls();
    for (int i = 0; i < 6; ++i) {
        deepTabBtns_[static_cast<size_t>(i)].setButtonText(kDeepTabNames[i]);
        deepTabBtns_[static_cast<size_t>(i)].setClickingTogglesState(false);
        deepTabBtns_[static_cast<size_t>(i)].onClick = [this, i]() { setDeepEditTab(i); };
        addChildComponent(deepTabBtns_[static_cast<size_t>(i)]);
    }
    randomBtn_.setTooltip("Randomize patch parameters (locked parameters stay preserved)");
    randomBtn_.onClick = [this]() { processor_.triggerRandomSound(); };
    addChildComponent(randomBtn_);
    initBtn_.setTooltip("Load A127 - START - initial patch");
    initBtn_.onClick = [this]() { processor_.triggerInitSound(); };
    addChildComponent(initBtn_);

    refreshFromProcessor();
    startTimerHz(30);
}

VirusClassicPanel::~VirusClassicPanel() {
    stopTimer();
    juce::PopupMenu::dismissAllActiveMenus();
    releaseAllPerformanceInputs();
    for (auto& c : deepCards_) {
        c.sliderAtts.clear();
        c.comboAtts.clear();
        c.widgets.clear();
    }
    deepCards_.clear();
    setLookAndFeel(nullptr);
}

int VirusClassicPanel::desiredLogicalHeight() const noexcept {
    return (drawerMode_ == DrawerMode::None) ? static_cast<int>(kBaseH)
                                             : static_cast<int>(kBaseH + kDrawerH);
}

void VirusClassicPanel::buildTopBarControls() {
    static constexpr const char* kShortBanks[9] = {
        "BANK A", "BANK B", "BANK C", "BANK D", "BANK E", "BANK F", "BANK G", "BANK H", "MULTI"
    };
    for (int i = 0; i < 9; ++i)
        bankBox_.addItem(kShortBanks[i], i + 1);
    bankBox_.setSelectedId(1, juce::dontSendNotification);
    bankBox_.setTooltip("Select Single Bank A-H (1,024 presets) or Multi (128 presets)");
    bankBox_.onChange = [this]() {
        const int b = bankBox_.getSelectedId() - 1;
        if (b >= 0 && b <= 8)
            processor_.selectBankAndProgram(b, processor_.getCurrentProgram(), true);
    };
    addAndMakeVisible(bankBox_);

    prevBtn_ = std::make_unique<StepButton>("<", -1, [this](int d) { processor_.stepProgram(d); });
    nextBtn_ = std::make_unique<StepButton>(">", +1, [this](int d) { processor_.stepProgram(d); });
    prevBtn_->setTooltip("Previous patch (hold to repeat or scroll wheel)");
    nextBtn_->setTooltip("Next patch (hold to repeat or scroll wheel)");
    addAndMakeVisible(*prevBtn_);
    addAndMakeVisible(*nextBtn_);

    patchBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xFF191B21u));
    patchBtn_.setColour(juce::TextButton::textColourOffId, Palette::kLcdCenter);
    patchBtn_.setTooltip("Open Patch & Bank Browser (1,024 Singles + 128 Multis + User)");
    patchBtn_.onClick = [this]() { if (cb_.onOpenBrowser) cb_.onOpenBrowser(); };
    addAndMakeVisible(patchBtn_);

    romBtn_.setTooltip("Load custom Virus Classic OS 4.90 ROM or restore bundled firmware");
    romBtn_.onClick = [this]() { showRomMenu(); };
    addAndMakeVisible(romBtn_);

    importBtn_.setTooltip("Import Virus Classic .syx Single dump or bank");
    importBtn_.onClick = [this]() { if (cb_.onImportSyx) cb_.onImportSyx(); };
    addAndMakeVisible(importBtn_);

    exportBtn_.setTooltip("Export current Single patch as 267-byte .syx");
    exportBtn_.onClick = [this]() { if (cb_.onExportSyx) cb_.onExportSyx(); };
    addAndMakeVisible(exportBtn_);

    abABtn_.setTooltip("Compare Slot A");
    abABtn_.onClick = [this]() { processor_.selectAbSlot(0); updateTopBarReadouts(); };
    addAndMakeVisible(abABtn_);

    abBBtn_.setTooltip("Compare Slot B");
    abBBtn_.onClick = [this]() { processor_.selectAbSlot(1); updateTopBarReadouts(); };
    addAndMakeVisible(abBBtn_);

    abCopyBtn_.setTooltip("Copy active A/B slot to inactive slot");
    abCopyBtn_.onClick = [this]() { processor_.copyActiveAbSlot(); };
    addAndMakeVisible(abCopyBtn_);

    undoBtn_.setTooltip("Undo last patch edit (Cmd/Ctrl+Z)");
    undoBtn_.onClick = [this]() { processor_.performUndo(); updateTopBarReadouts(); };
    addAndMakeVisible(undoBtn_);

    redoBtn_.setTooltip("Redo patch edit (Cmd/Ctrl+Shift+Z)");
    redoBtn_.onClick = [this]() { processor_.performRedo(); updateTopBarReadouts(); };
    addAndMakeVisible(redoBtn_);

    deepBtn_.setTooltip("Toggle collapsible Deep OS 4.90 Editor (Osc 3, FM, Reverb, Phaser, EQ, Vocoder, Mod Matrix)");
    deepBtn_.onClick = [this]() {
        setDrawerMode(drawerMode_ == DrawerMode::DeepEdit ? DrawerMode::None : DrawerMode::DeepEdit);
    };
    addAndMakeVisible(deepBtn_);

    siliconBtn_.setTooltip("Toggle live SAB 80C535 + DSP56362 Silicon Inspector & Oscilloscope");
    siliconBtn_.onClick = [this]() {
        setDrawerMode(drawerMode_ == DrawerMode::Silicon ? DrawerMode::None : DrawerMode::Silicon);
    };
    addAndMakeVisible(siliconBtn_);

    settingsBtn_.setTooltip("Open Extended Settings (Audio/MIDI, Engine, Tuning, MIDI Learn, ROM)");
    settingsBtn_.onClick = [this]() { if (cb_.onOpenSettings) cb_.onOpenSettings(); };
    addAndMakeVisible(settingsBtn_);

    panicBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xFF7A1418u));
    panicBtn_.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
    panicBtn_.setTooltip("MIDI Panic: All Notes Off & release stuck inputs (Esc)");
    panicBtn_.onClick = [this]() {
        releaseAllPerformanceInputs();
        processor_.uiPanic();
    };
    addAndMakeVisible(panicBtn_);
}

void VirusClassicPanel::showRomMenu() {
    juce::PopupMenu menu;
    menu.setLookAndFeel(&laf_);
    menu.addSectionHeader(processor_.getRomSummary());
    menu.addItem(1, "Load Custom ROM (.zip / .mid / .bin)...");
    menu.addItem(2, "Load ROM .mid Pair (first + second)...");
    menu.addSeparator();
    menu.addItem(3, "Restore Bundled OS 4.90 Build 061 ROM", !processor_.isUsingBundledRom(), processor_.isUsingBundledRom());

    const auto area = romBtn_.getScreenBounds();
    menu.showMenuAsync(
        juce::PopupMenu::Options().withTargetScreenArea(area).withDeletionCheck(*this),
        [this, safe = juce::Component::SafePointer<VirusClassicPanel>(this)](int res) {
            if (safe == nullptr || res == 0)
                return;
            if (res == 1 && cb_.onLoadRomFile) cb_.onLoadRomFile();
            if (res == 2 && cb_.onLoadRomPair) cb_.onLoadRomPair();
            if (res == 3) processor_.restoreBundledRom();
        });
}

void VirusClassicPanel::setDrawerMode(DrawerMode mode) {
    if (drawerMode_ == mode)
        return;
    drawerMode_ = mode;
    deepBtn_.setToggleState(drawerMode_ == DrawerMode::DeepEdit, juce::dontSendNotification);
    siliconBtn_.setToggleState(drawerMode_ == DrawerMode::Silicon, juce::dontSendNotification);
    if (drawerMode_ == DrawerMode::DeepEdit)
        rebuildDeepEditCards();
    if (drawerMode_ != DrawerMode::DeepEdit) {
        for (auto& c : deepCards_) {
            c.sliderAtts.clear();
            c.comboAtts.clear();
            c.widgets.clear();
        }
        deepCards_.clear();
    }
    const bool showDeep = (drawerMode_ == DrawerMode::DeepEdit);
    for (auto& b : deepTabBtns_)
        b.setVisible(showDeep);
    randomBtn_.setVisible(showDeep);
    initBtn_.setVisible(showDeep);
    if (cb_.onLayoutChanged)
        cb_.onLayoutChanged();
    resized();
    repaint();
}

void VirusClassicPanel::setDeepEditTab(int tabIdx) {
    deepTab_ = std::clamp(tabIdx, 0, 5);
    if (drawerMode_ == DrawerMode::DeepEdit) {
        rebuildDeepEditCards();
        resized();
        repaint();
    }
}

void VirusClassicPanel::rebuildDeepEditCards() {
    for (auto& c : deepCards_) {
        c.sliderAtts.clear();
        c.comboAtts.clear();
        c.widgets.clear();
    }
    deepCards_.clear();

    struct CardSpec {
        const char* title;
        float weight;
        std::vector<const char*> ids;
    };
    std::vector<CardSpec> specs;
    if (deepTab_ == 0) {
        specs = {
            { "OSC 3 & PHASE", 1.10f, { "osc3_mode", "osc3_vol", "osc3_semi", "osc3_detune", "osc_init_phase",
                                        "osc1_wave", "osc2_wave", "osc1_semi", "osc1_keyfollow", "osc2_keyfollow" } },
            { "FM & SATURATION", 0.90f, { "osc_fm_mode", "osc2_flt_env", "osc2_fm_env", "sub_osc_shape",
                                          "noise_vol", "ringmod_vol", "saturation_curve", "resonance2" } },
            { "UNISON & INPUT", 0.90f, { "unison_mode", "unison_detune", "unison_pan", "unison_lfo",
                                         "input_mode", "input_select", "input_ringmod", "input_follower" } },
            { "VOICE & MASTER", 1.35f, { "key_mode", "pure_tuning", "smooth_mode", "output_select",
                                         "patch_volume", "panorama", "portamento", "punch_intensity",
                                         "bender_up", "bender_down", "bender_scale", "soft_knob1_fn", "soft_knob2_fn" } }
        };
    }
    if (deepTab_ == 1) {
        specs = {
            { "LFO 1", 1.25f, { "lfo1_shape", "lfo1_mode", "lfo1_clock", "lfo1_symmetry", "lfo1_keyfollow",
                                "lfo1_keytrigger", "lfo1_osc1", "lfo1_osc2", "lfo1_pw", "lfo1_reso",
                                "lfo1_flt_gain", "lfo1_assign_dst", "lfo1_assign_amt" } },
            { "LFO 2", 1.25f, { "lfo2_shape", "lfo2_mode", "lfo2_clock", "lfo2_symmetry", "lfo2_keyfollow",
                                "lfo2_keytrigger", "lfo2_shape12", "lfo2_fm", "lfo2_cutoff1", "lfo2_cutoff2",
                                "lfo2_pan", "lfo2_assign_dst", "lfo2_assign_amt" } },
            { "LFO 3", 0.85f, { "lfo3_rate", "lfo3_shape", "lfo3_mode", "lfo3_clock",
                                "lfo3_keyfollow", "lfo3_dest", "lfo3_amt", "lfo3_fade" } },
            { "ARPEGGIATOR", 0.85f, { "arp_mode", "arp_pattern", "arp_octave", "arp_hold",
                                      "arp_clock", "arp_note_len", "arp_swing", "clock_tempo" } }
        };
    }
    if (deepTab_ == 2) {
        specs = {
            { "REVERB & DELAY (27 MODES)", 1.05f, { "delay_rev_mode", "delay_rev_send", "delay_time", "delay_feedback",
                                                    "delay_rate", "delay_depth", "delay_lfo_shape", "delay_color", "delay_clock" } },
            { "REVERB & FILTER 2", 1.00f, { "reverb_type", "reverb_decay", "reverb_damping", "reverb_predelay",
                                            "flt_env_amt2", "flt_keyfollow2", "flt1_mode", "flt2_mode", "flt_routing" } },
            { "6-STAGE PHASER", 0.90f, { "phaser_mode", "phaser_mix", "phaser_rate", "phaser_depth",
                                         "phaser_freq", "phaser_feedback", "phaser_spread" } },
            { "CHORUS & ANALOG BOOST", 0.95f, { "chorus_mix", "chorus_rate", "chorus_depth", "chorus_delay",
                                                "chorus_feedback", "chorus_lfo", "analog_boost", "analog_boost_tn" } }
        };
    }
    if (deepTab_ == 3) {
        specs = {
            { "3-BAND EQ / BASSCIRCUIT (14 MODES)", 1.0f, { "eq_mode", "eq_low_freq", "eq_low_gain", "eq_mid_freq",
                                                            "eq_mid_gain", "eq_mid_q", "eq_high_freq", "eq_high_gain" } },
            { "32-BAND VOCODER", 1.0f, { "vocoder_mode", "vocoder_mod_off", "vocoder_mod_spd", "vocoder_mod_q",
                                         "vocoder_balance", "vocoder_spec", "vocoder_atk", "vocoder_rel" } }
        };
    }
    if (deepTab_ == 4) {
        specs = {
            { "ASSIGN 1", 1.0f, { "mod1_src", "mod1_dst1", "mod1_amt1" } },
            { "ASSIGN 2", 1.25f, { "mod2_src", "mod2_dst1", "mod2_amt1", "mod2_dst2", "mod2_amt2" } },
            { "ASSIGN 3", 1.0f, { "mod3_src", "mod3_dst1", "mod3_amt1" } },
            { "ASSIGN 4", 1.0f, { "mod4_src", "mod4_dst1", "mod4_amt1" } },
            { "ASSIGN 5", 1.0f, { "mod5_src", "mod5_dst1", "mod5_amt1" } },
            { "ASSIGN 6", 1.0f, { "mod6_src", "mod6_dst1", "mod6_amt1" } }
        };
    }
    if (deepTab_ == 5) {
        for (int p = 1; p <= 16; ++p) {
            static const char* kVol[16] = {
                "part01_vol","part02_vol","part03_vol","part04_vol","part05_vol","part06_vol","part07_vol","part08_vol",
                "part09_vol","part10_vol","part11_vol","part12_vol","part13_vol","part14_vol","part15_vol","part16_vol"
            };
            static const char* kPan[16] = {
                "part01_pan","part02_pan","part03_pan","part04_pan","part05_pan","part06_pan","part07_pan","part08_pan",
                "part09_pan","part10_pan","part11_pan","part12_pan","part13_pan","part14_pan","part15_pan","part16_pan"
            };
            static const char* kCh[16] = {
                "P1","P2","P3","P4","P5","P6","P7","P8","P9","P10","P11","P12","P13","P14","P15","P16"
            };
            specs.push_back({ kCh[p - 1], 1.0f, { kVol[p - 1], kPan[p - 1] } });
        }
    }

    float totalW = 0.0f;
    for (const auto& cs : specs)
        totalW += cs.weight;
    const float marginX = 48.0f;
    const float gap = (deepTab_ == 5) ? 6.0f : 12.0f;
    const float availW = kBaseW - 2.0f * marginX - gap * float(std::max<size_t>(1, specs.size()) - 1);
    float curX = marginX;
    const float cardY = kBaseH + 40.0f;
    const float cardH = kDrawerH - 52.0f;

    for (const auto& cs : specs) {
        const float cw = availW * (cs.weight / std::max(0.01f, totalW));
        DeepCard card;
        card.title = cs.title;
        card.bounds = { curX, cardY, cw, cardH };
        curX += cw + gap;

        // Place combos across top row(s) and rotary dials cleanly in a 2-row grid below
        std::vector<const ParamSpec*> combos;
        std::vector<const ParamSpec*> knobs;
        for (const char* id : cs.ids) {
            const auto* ps = findParamSpec(id);
            if (ps == nullptr)
                continue;
            if (ps->choices != nullptr && ps->numChoices > 1) {
                combos.push_back(ps);
                continue;
            }
            knobs.push_back(ps);
        }

        const float innerX = card.bounds.getX() + 10.0f;
        const float innerW = card.bounds.getWidth() - 20.0f;
        float nextY = card.bounds.getY() + 26.0f;

        auto shortCaption = [this](const char* rawName) -> juce::String {
            juce::String s(rawName);
            s = s.replace("Osc 2 FltEnv->Pt", "Flt->Pitch")
                 .replace("Osc 2 FltEnv->FM", "Flt->FM")
                 .replace("Unison PanSpread", "Pan Spread")
                 .replace("Unison LFO Phase", "LFO Phase")
                 .replace("Unison Detune", "Detune")
                 .replace("Input Ringmod", "In Ringmod")
                 .replace("Input Follower", "In Follower")
                 .replace("Soft Knob 1 Fn", "Soft 1")
                 .replace("Soft Knob 2 Fn", "Soft 2")
                 .replace("Patch Volume", "Patch Vol")
                 .replace("Panorama", "Pan")
                 .replace("Filter Env Amt 2", "Env Amt 2")
                 .replace("Analog Boost Tune", "Boost Tune")
                 .replace("Chorus LFO Shape", "LFO Shape")
                 .replace("Delay Rate / Pred", "Rate / Pred")
                 .replace("Delay/Rev Send", "Send")
                 .replace("Delay/Rev Color", "Color")
                 .replace("Delay LFO Shape", "LFO Shape")
                 .replace("Noise Volume", "Noise Vol")
                 .replace("Ring Modulator", "Ring Mod")
                 .replace("Osc 3 Semitone", "Osc 3 Semi")
                 .replace("Osc 1 Semitone", "Osc 1 Semi")
                 .replace("Osc 1 Keyfollow", "Osc 1 Keyf")
                 .replace("Osc 2 Keyfollow", "Osc 2 Keyf")
                 .replace("Voc Spectral Bal", "Spectral Bal")
                 .replace("Arp Octave Range", "Octaves")
                 .replace("Arp Note Length", "Note Len");
            if (deepTab_ == 5) {
                if (s.endsWith("Vol")) return "VOL";
                if (s.endsWith("Pan")) return "PAN";
            }
            return s;
        };

        if (!combos.empty()) {
            const int nC = static_cast<int>(combos.size());
            const int cCols = (deepTab_ == 4) ? 1
                            : (nC <= 3 && innerW >= 240.0f ? nC : (innerW > 420.0f ? 3 : 2));
            const int cRows = (nC + cCols - 1) / cCols;
            const float cellW = (nC == 1 && deepTab_ != 4) ? std::min(innerW, 190.0f) : (innerW / float(cCols));
            const float rowH = (deepTab_ == 4 && cRows >= 3) ? 38.0f : 33.0f;
            for (int i = 0; i < nC; ++i) {
                const auto* ps = combos[static_cast<size_t>(i)];
                const int col = i % cCols;
                const int row = i / cCols;
                const float x = innerX + float(col) * cellW + 2.0f;
                const float y = nextY + float(row) * rowH;
                auto cbWidget = std::make_unique<DeepParamCombo>(*this, ps->id);
                for (int c = 0; c < ps->numChoices; ++c)
                    cbWidget->addItem(ps->choices[c], c + 1);
                cbWidget->setBounds(juce::roundToInt(x), juce::roundToInt(y + 10.0f),
                                    juce::roundToInt(cellW - 4.0f), 20);
                addAndMakeVisible(*cbWidget);
                auto att = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
                    processor_.apvts(), ps->id, *cbWidget);
                card.captions.emplace_back(shortCaption(ps->name));
                card.captionRects.push_back({ x, y, cellW - 4.0f, 10.0f });
                card.widgets.push_back(std::move(cbWidget));
                card.comboAtts.push_back(std::move(att));
            }
            nextY += float(cRows) * rowH + 6.0f;
        }

        if (!knobs.empty()) {
            const float remH = card.bounds.getBottom() - nextY - 10.0f;
            int kRows = (deepTab_ == 5 || (deepTab_ == 4 && knobs.size() == 1)) ? static_cast<int>(knobs.size())
                      : ((static_cast<int>(knobs.size()) > 5 && remH >= 108.0f) ? 2 : 1);
            kRows = std::clamp(kRows, 1, 2);
            const int kCols = (static_cast<int>(knobs.size()) + kRows - 1) / kRows;
            const float cellW = innerW / float(kCols);
            const float cellH = remH / float(kRows);
            for (size_t i = 0; i < knobs.size(); ++i) {
                const auto* ps = knobs[i];
                const int col = static_cast<int>(i) % kCols;
                const int row = static_cast<int>(i) / kCols;
                const float x = innerX + float(col) * cellW;
                const float y = nextY + float(row) * cellH;
                auto sl = std::make_unique<DeepParamSlider>(*this, ps->id);
                sl->setScrollWheelEnabled(scrollWheelEnabled_);
                const int sw = juce::roundToInt(std::min(cellW - 4.0f, (cellH >= 72.0f) ? 66.0f : ((cellH >= 64.0f) ? 62.0f : 56.0f)));
                const int sh = juce::roundToInt(std::min(cellH - 13.0f, (cellH >= 72.0f) ? 56.0f : ((cellH >= 64.0f) ? 52.0f : 47.0f)));
                const int knobY = juce::roundToInt(y + 12.0f + 0.5f * std::max(0.0f, cellH - 13.0f - float(sh)));
                sl->setBounds(juce::roundToInt(x + 0.5f * (cellW - float(sw))), knobY,
                              std::max(34, sw), std::max(32, sh));
                addAndMakeVisible(*sl);
                auto att = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
                    processor_.apvts(), ps->id, *sl);
                card.captions.emplace_back(shortCaption(ps->name));
                // Anchor caption directly above each rotary dial instead of floating at cell top
                card.captionRects.push_back({ x + 1.0f, float(knobY) - 12.5f, cellW - 2.0f, 11.0f });
                card.widgets.push_back(std::move(sl));
                card.sliderAtts.push_back(std::move(att));
            }
        }
        deepCards_.push_back(std::move(card));
    }

    for (int i = 0; i < 6; ++i)
        deepTabBtns_[static_cast<size_t>(i)].setToggleState(i == deepTab_, juce::dontSendNotification);
}

juce::PopupMenu VirusClassicPanel::buildParamContextMenu(const juce::String& paramId, std::vector<float>& outValues) {
    juce::PopupMenu menu;
    menu.setLookAndFeel(&laf_);
    auto& cc = processor_.midiCc();
    cc.addLockMenuItem(menu, paramId, 1);

    juce::PopupMenu ccSub;
    ccSub.setLookAndFeel(&laf_);
    cc.addMenuItems(ccSub, paramId, 10000);
    menu.addSubMenu("CC Assignment", ccSub);

    juce::PopupMenu valSub;
    valSub.setLookAndFeel(&laf_);
    cc.addValueMenuItems(valSub, paramId, outValues, 20000);
    menu.addSubMenu("Value", valSub);
    return menu;
}

void VirusClassicPanel::showParamContextMenu(const juce::String& paramId, juce::Point<int> screenPos) {
    std::vector<float> values;
    auto menu = buildParamContextMenu(paramId, values);
    const juce::Rectangle<int> anchor(screenPos.x, screenPos.y, 1, 1);
    menu.showMenuAsync(
        juce::PopupMenu::Options().withTargetScreenArea(anchor).withDeletionCheck(*this),
        [this, id = paramId, vals = std::move(values),
         safe = juce::Component::SafePointer<VirusClassicPanel>(this)](int sel) {
            if (safe == nullptr || sel == 0)
                return;
            auto& cc = processor_.midiCc();
            if (cc.applyLockMenuItem(id, sel, 1))
                return;
            if (cc.applyMenuItem(id, sel, 10000))
                return;
            if (cc.applyValueMenuItem(id, sel, vals, 20000))
                processor_.pushUndoSnapshot("menu");
        });
}

bool VirusClassicPanel::syncQwertyKeys(const std::function<bool(int)>& isKeyDown, juce::ModifierKeys mods) {
    const bool suppressNewOn = mods.isCommandDown() || mods.isCtrlDown() || mods.isAltDown();
    bool changed = false;
    for (const auto& entry : kQwertyMap) {
        const bool down = isKeyDown ? isKeyDown(entry.keyCode) : false;
        const bool wasDown = qwertyHeld_[static_cast<size_t>(entry.midiNote)];
        if (down && !wasDown) {
            if (suppressNewOn)
                continue;
            qwertyHeld_[static_cast<size_t>(entry.midiNote)] = true;
            processor_.sendUiNoteOn(entry.midiNote, 104, 0);
            changed = true;
            continue;
        }
        if (!down && wasDown) {
            qwertyHeld_[static_cast<size_t>(entry.midiNote)] = false;
            processor_.sendUiNoteOff(entry.midiNote, 0);
            changed = true;
        }
    }
    return changed;
}

void VirusClassicPanel::releaseAllPerformanceInputs() {
    if (knobGestureOpen_ && dragKnob_ >= 0 && dragKnob_ < kNumKnobs) {
        if (auto* p = processor_.apvts().getParameter(knobDefs()[static_cast<size_t>(dragKnob_)].paramId))
            p->endChangeGesture();
    }
    knobGestureOpen_ = false;
    dragKnob_ = -1;

    if (pressedSwitch_ >= 0 && pressedSwitch_ < kNumSwitches)
        processor_.setPanelSwitch(switchDefs()[static_cast<size_t>(pressedSwitch_)].hwSwitch, false);
    pressedSwitch_ = -1;

    if (draggingPitch_) {
        draggingPitch_ = false;
        processor_.sendUiPitchWheel(0.0f, 0);
    }
    draggingMod_ = false;

    if (mouseKeyNote_ >= 0) {
        processor_.sendUiNoteOff(mouseKeyNote_, 0);
        mouseKeyNote_ = -1;
    }

    for (size_t n = 0; n < qwertyHeld_.size(); ++n) {
        if (!qwertyHeld_[n])
            continue;
        qwertyHeld_[n] = false;
        processor_.sendUiNoteOff(static_cast<int>(n), 0);
    }
    repaint();
}

void VirusClassicPanel::setInjectedSnapshot(const OpenAMVirusClassicProcessor::UiSnapshot& snap) {
    hasInjectedSnap_ = true;
    snap_ = snap;
    updateTopBarReadouts();
    repaint();
}

void VirusClassicPanel::clearInjectedSnapshot() {
    hasInjectedSnap_ = false;
    refreshFromProcessor();
}

void VirusClassicPanel::refreshFromProcessor() {
    if (hasInjectedSnap_)
        return;
    snap_ = processor_.captureUiSnapshot(false);
    updateTopBarReadouts();
    repaint();
}

void VirusClassicPanel::updateTopBarReadouts() {
    const int bank = std::clamp(snap_.currentBank, 0, 8);
    if (bankBox_.getSelectedId() != bank + 1)
        bankBox_.setSelectedId(bank + 1, juce::dontSendNotification);
    const juce::String lbl = processor_.getCurrentPatchLabel();
    if (patchBtn_.getButtonText() != lbl)
        patchBtn_.setButtonText(lbl);
    abABtn_.setToggleState(snap_.activeSlot == 0, juce::dontSendNotification);
    abBBtn_.setToggleState(snap_.activeSlot == 1, juce::dontSendNotification);
    undoBtn_.setEnabled(processor_.canUndo());
    redoBtn_.setEnabled(processor_.canRedo());
}

void VirusClassicPanel::timerCallback() {
    if (hasInjectedSnap_)
        return;
    const auto toast = processor_.getStatusToast();
    bool toastChanged = false;
    if (toast.isNotEmpty() && toast != lastToast_) {
        lastToast_ = toast;
        toastTicks_ = 90;
        toastChanged = true;
    }
    if (toastTicks_ > 0 && --toastTicks_ == 0)
        toastChanged = true;

    const auto next = processor_.captureUiSnapshot(false);
    const bool diff = snapshotsDiffer(snap_, next, drawerMode_ == DrawerMode::Silicon);
    if (!diff && !toastChanged)
        return;
    snap_ = next;
    updateTopBarReadouts();
    repaint();
}

void VirusClassicPanel::ensureStaticCache(float physicalScale) {
    // Key strictly by g.getInternalContext().getPhysicalPixelScaleFactor() without re-multiplying transform
    const float clamped = std::clamp(physicalScale, 0.5f, 3.0f);
    if (staticCache_.isValid() && std::abs(clamped - cachedScale_) < 0.02f)
        return;
    const int pw = std::max(1, static_cast<int>(std::ceil(kBaseW * clamped)));
    const int ph = std::max(1, static_cast<int>(std::ceil(kBaseH * clamped)));
    staticCache_ = juce::Image(juce::Image::ARGB, pw, ph, true);
    cachedScale_ = clamped;
    juce::Graphics cg(staticCache_);
    cg.addTransform(juce::AffineTransform::scale(clamped));
    drawStaticControlDeck(cg, fonts_);
}

void VirusClassicPanel::paintTopBar(juce::Graphics& g) {
    const auto r = Rects::topBar();
    juce::ColourGradient bg(juce::Colour(0xFF17181Du), 0.0f, 0.0f, juce::Colour(0xFF0E0F13u), 0.0f, r.getBottom(), false);
    g.setGradientFill(bg);
    g.fillRect(r);
    g.setColour(Palette::kRedLit.withAlpha(0.50f));
    g.fillRect(0.0f, r.getBottom() - 1.0f, r.getWidth(), 1.0f);

    // Compact badge on left
    g.setColour(Palette::kRedLit);
    g.fillEllipse(12.0f, 12.0f, 10.0f, 10.0f);
    g.setColour(Palette::kLedAura);
    g.fillEllipse(15.0f, 15.0f, 4.0f, 4.0f);
    g.setColour(Palette::kInkWhite);
    g.setFont(fonts_.brand(10.8f));
    g.drawText("OPENAM-VIRUSCLASSIC", juce::Rectangle<float>(28.0f, 0.0f, 224.0f, r.getHeight()),
               juce::Justification::centredLeft, false);

    if (toastTicks_ > 0 && lastToast_.isNotEmpty()) {
        g.setColour(Palette::kLcdCenter.withAlpha(0.90f));
        g.setFont(fonts_.cond(11.0f));
        g.drawText(lastToast_, juce::Rectangle<float>(622.0f, 0.0f, 360.0f, r.getHeight()),
                   juce::Justification::centredLeft, true);
    }
    if (toastTicks_ <= 0) {
        g.setColour(Palette::kInkSoft.withAlpha(0.48f));
        g.setFont(fonts_.cond(10.5f));
        g.drawText("OS 4.90.061  |  24V / 16-PART  |  1,024 SINGLES",
                   juce::Rectangle<float>(622.0f, 0.0f, 360.0f, r.getHeight()),
                   juce::Justification::centredLeft, false);
    }

    drawStereoMeter(g, meterRect_, snap_.outPeak[0], snap_.outPeak[1], snap_.clipped);
}

void VirusClassicPanel::paintSiliconInspector(juce::Graphics& g, juce::Rectangle<float> area) {
    const float gap = 14.0f;
    const float cw = (area.getWidth() - 3.0f * gap) * 0.25f;
    auto cardRect = [&](int idx) {
        return juce::Rectangle<float>(area.getX() + float(idx) * (cw + gap), area.getY(), cw, area.getHeight());
    };
    auto drawCardFrame = [&](int idx, const char* title) {
        const auto cr = cardRect(idx);
        const float tw = juce::GlyphArrangement::getStringWidth(fonts_.label(11.6f), title) + 26.0f;
        drawNotchedZone(g, cr.getX(), cr.getY(), cr.getWidth(), cr.getHeight(),
                        std::clamp(tw, 80.0f, cr.getWidth() - 32.0f), 17.0f, title, fonts_);
        return cr.withTrimmedTop(24.0f).reduced(14.0f, 8.0f);
    };

    // Card 0: SAB 80C535-N MCU
    {
        const auto r = drawCardFrame(0, "SAB 80C535-N  (12 MHz)");
        g.setFont(fonts_.code(12.2f));
        g.setColour(Palette::kInkSoft);
        float y = r.getY() + 6.0f;
        auto row = [&](const juce::String& k, const juce::String& v, juce::Colour vc = Palette::kInkWhite) {
            g.setColour(Palette::kInkSoft.withAlpha(0.70f));
            g.drawText(k, juce::Rectangle<float>(r.getX(), y, 130.0f, 20.0f), juce::Justification::centredLeft, false);
            g.setColour(vc);
            g.drawText(v, juce::Rectangle<float>(r.getX() + 132.0f, y, r.getWidth() - 132.0f, 20.0f),
                       juce::Justification::centredLeft, true);
            y += 23.0f;
        };
        row("MCU PC", "0x" + juce::String::toHexString(static_cast<int>(snap_.mcuPc)).paddedLeft('0', 4).toUpperCase());
        row("ROM Source", snap_.usingBundledRom ? "Bundled vcl_490 (a202e443)" : "Custom ROM", Palette::kLcdCenter);
        row("Memory", "512 KB Flash | 128 KB SRAM");
        row("Boot / Banks", juce::String(snap_.booted ? "READY" : "BOOT") + "  |  " + juce::String(snap_.numBanks) + " Banks");
        row("Active Slot", processor_.getCurrentPatchLabel());
        row("LCD Row 0", "[" + juce::String::fromUTF8(snap_.lcdLine0, 16) + "]", Palette::kLcdCenter);
        row("LCD Row 1", "[" + juce::String::fromUTF8(snap_.lcdLine1, 16) + "]", Palette::kLcdCenter);
    }

    // Card 1: DSP56362
    {
        const auto r = drawCardFrame(1, "DSP56362  (108 / 100 MHz)");
        g.setFont(fonts_.code(12.2f));
        float y = r.getY() + 6.0f;
        auto row = [&](const juce::String& k, const juce::String& v, juce::Colour vc = Palette::kInkWhite) {
            g.setColour(Palette::kInkSoft.withAlpha(0.70f));
            g.drawText(k, juce::Rectangle<float>(r.getX(), y, 136.0f, 19.0f), juce::Justification::centredLeft, false);
            g.setColour(vc);
            g.drawText(v, juce::Rectangle<float>(r.getX() + 138.0f, y, r.getWidth() - 138.0f, 19.0f),
                       juce::Justification::centredLeft, false);
            y += 22.0f;
        };
        row("DSP PC", "P:$" + juce::String::toHexString(static_cast<int>(snap_.dspPc)).paddedLeft('0', 6).toUpperCase());
        row("Active Voices", juce::String(snap_.activeVoices) + " / 24", Palette::kLedAura);
        row("Unknown Ops", juce::String(snap_.unknownOps), snap_.unknownOps == 0 ? Palette::kLcdCenter : juce::Colours::red);
        row("DSP Load", juce::String(snap_.dspLoadPct, 1) + "%  (Host " + juce::String(snap_.hostCpuPct, 1) + "%)");
        drawMeterBarHorizontal(g, { r.getX(), y + 2.0f, r.getWidth(), 10.0f }, snap_.dspLoadPct / 100.0f, Palette::kLedAura);
        y += 20.0f;
        g.setColour(Palette::kInkSoft.withAlpha(0.75f));
        g.setFont(fonts_.cond(10.0f));
        g.drawText("LFO 1 PWM (TCPR1)", juce::Rectangle<float>(r.getX(), y, 140.0f, 13.0f), juce::Justification::centredLeft, false);
        drawMeterBarHorizontal(g, { r.getX() + 142.0f, y + 2.0f, r.getWidth() - 142.0f, 9.0f }, snap_.lfo1LedPwm, Palette::kLedAura);
        y += 18.0f;
        g.setColour(Palette::kInkSoft.withAlpha(0.75f));
        g.drawText("LFO 2 PWM (TCPR2)", juce::Rectangle<float>(r.getX(), y, 140.0f, 13.0f), juce::Justification::centredLeft, false);
        drawMeterBarHorizontal(g, { r.getX() + 142.0f, y + 2.0f, r.getWidth() - 142.0f, 9.0f }, snap_.lfo2LedPwm, Palette::kLedAura);
    }

    // Card 2: ESAI 24-bit Outputs
    {
        const auto r = drawCardFrame(2, "ESAI 24-BIT OUT  (46,875 Hz)");
        const char* names[3] = { "OUT 1 (MAIN)", "OUT 2 (AUX A)", "OUT 3 (AUX B)" };
        float y = r.getY() + 10.0f;
        for (int b = 0; b < 3; ++b) {
            g.setColour(Palette::kInkWhite);
            g.setFont(fonts_.label(11.0f));
            g.drawText(names[b], juce::Rectangle<float>(r.getX(), y, 140.0f, 14.0f), juce::Justification::centredLeft, false);
            g.setFont(fonts_.code(10.8f));
            g.setColour(Palette::kInkSoft.withAlpha(0.8f));
            g.drawText("L " + juce::String(snap_.outPeak[b * 2], 2) + "  R " + juce::String(snap_.outPeak[b * 2 + 1], 2),
                       juce::Rectangle<float>(r.getX() + 150.0f, y, r.getWidth() - 150.0f, 14.0f),
                       juce::Justification::centredRight, false);
            drawStereoMeter(g, { r.getX(), y + 17.0f, r.getWidth(), 22.0f },
                            snap_.outPeak[b * 2], snap_.outPeak[b * 2 + 1], b == 0 && snap_.clipped);
            y += 48.0f;
        }
        g.setColour(Palette::kInkSoft.withAlpha(0.75f));
        g.setFont(fonts_.code(11.2f));
        g.drawText("Limiter GR: " + juce::String(snap_.limiterGrDb, 2) + " dB",
                   juce::Rectangle<float>(r.getX(), y + 4.0f, r.getWidth(), 18.0f),
                   juce::Justification::centredLeft, false);
    }

    // Card 3: Live Oscilloscope
    {
        const auto r = drawCardFrame(3, "OSCILLOSCOPE  (OUT 1 L+R)");
        const auto scope = r.reduced(2.0f, 8.0f);
        g.setColour(juce::Colour(0xFF0A1408u));
        g.fillRoundedRectangle(scope, 4.0f);
        g.setColour(Palette::kLcdMid.withAlpha(0.28f));
        g.drawRoundedRectangle(scope, 4.0f, 1.0f);
        g.setColour(Palette::kLcdMid.withAlpha(0.14f));
        g.drawLine(scope.getX(), scope.getCentreY(), scope.getRight(), scope.getCentreY(), 1.0f);
        for (int i = 1; i < 4; ++i) {
            const float gx = scope.getX() + scope.getWidth() * float(i) * 0.25f;
            g.drawLine(gx, scope.getY(), gx, scope.getBottom(), 0.8f);
            if (i != 2) {
                const float gy = scope.getY() + scope.getHeight() * float(i) * 0.25f;
                g.setColour(Palette::kLcdMid.withAlpha(0.08f));
                g.drawLine(scope.getX(), gy, scope.getRight(), gy, 0.7f);
                g.setColour(Palette::kLcdMid.withAlpha(0.14f));
            }
        }

        juce::Path trace;
        const int n = OpenAMVirusClassicProcessor::kScopeSize;
        for (int i = 0; i < n; ++i) {
            const float x = scope.getX() + 3.0f + (scope.getWidth() - 6.0f) * float(i) / float(n - 1);
            const float s = std::clamp(snap_.scope[static_cast<size_t>(i)], -1.0f, 1.0f);
            const float y = scope.getCentreY() - s * (scope.getHeight() * 0.42f);
            if (i == 0) trace.startNewSubPath(x, y);
            if (i > 0)  trace.lineTo(x, y);
        }
        g.setColour(Palette::kLcdMid.withAlpha(0.28f));
        g.strokePath(trace, juce::PathStrokeType(4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(Palette::kLcdCenter);
        g.strokePath(trace, juce::PathStrokeType(1.7f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(Palette::kLcdMid.withAlpha(0.45f));
        g.setFont(fonts_.code(8.8f));
        g.drawText("+1.0", juce::Rectangle<float>(scope.getX() + 5.0f, scope.getY() + 2.0f, 36.0f, 11.0f),
                   juce::Justification::centredLeft, false);
        g.drawText(" 0.0", juce::Rectangle<float>(scope.getX() + 5.0f, scope.getCentreY() - 11.0f, 36.0f, 11.0f),
                   juce::Justification::centredLeft, false);
        g.drawText("-1.0", juce::Rectangle<float>(scope.getX() + 5.0f, scope.getBottom() - 13.0f, 36.0f, 11.0f),
                   juce::Justification::centredLeft, false);
    }
}

void VirusClassicPanel::paintDrawer(juce::Graphics& g) {
    if (drawerMode_ == DrawerMode::None)
        return;
    const auto drawer = juce::Rectangle<float>(0.0f, kBaseH, kBaseW, kDrawerH);
    drawMahoganyWood(g, { 0.0f, kBaseH, 38.0f, kDrawerH }, false, 104729);
    drawMahoganyWood(g, { 1802.0f, kBaseH, 38.0f, kDrawerH }, false, 1299709);

    const auto inner = juce::Rectangle<float>(38.0f, kBaseH, 1764.0f, kDrawerH);
    juce::ColourGradient bg(Palette::kRedShade.darker(0.28f), inner.getX(), inner.getY(),
                            Palette::kDrawerBg, inner.getX(), inner.getBottom(), false);
    g.setGradientFill(bg);
    g.fillRect(inner);
    g.setColour(Palette::kRedLit.withAlpha(0.45f));
    g.fillRect(inner.getX(), inner.getY(), inner.getWidth(), 1.5f);

    if (drawerMode_ == DrawerMode::Silicon) {
        paintSiliconInspector(g, { 48.0f, kBaseH + 14.0f, kBaseW - 96.0f, kDrawerH - 28.0f });
        return;
    }

    for (const auto& card : deepCards_) {
        const float textW = juce::GlyphArrangement::getStringWidth(fonts_.label(11.6f), card.title) + 24.0f;
        const float tabW = std::clamp(textW, 42.0f, card.bounds.getWidth() - 26.0f);
        drawNotchedZone(g, card.bounds.getX(), card.bounds.getY(), card.bounds.getWidth(), card.bounds.getHeight(),
                        tabW, 17.0f, card.title.toRawUTF8(), fonts_);
        g.setColour(Palette::kInkSoft.withAlpha(0.92f));
        g.setFont(fonts_.cond(8.4f));
        for (size_t i = 0; i < card.captions.size(); ++i)
            g.drawText(card.captions[i].toUpperCase(), card.captionRects[i], juce::Justification::centred, true);
    }
}

void VirusClassicPanel::paint(juce::Graphics& g) {
    ensureStaticCache(g.getInternalContext().getPhysicalPixelScaleFactor());
    g.drawImage(staticCache_, 0, 0, static_cast<int>(kBaseW), static_cast<int>(kBaseH),
                0, 0, staticCache_.getWidth(), staticCache_.getHeight());

    paintTopBar(g);

    // 1. Live 2x16 green-yellow LM16255 LCD (with genuine HD44780 CGRAM glyphs when live)
    drawLm16255Lcd(g, Rects::lcdBezel(), Rects::lcdSurround(), Rects::lcdGlass(), snap_.lcdLine0, snap_.lcdLine1,
                   snap_.hasLcdRaw ? snap_.lcdRaw0 : nullptr,
                   snap_.hasLcdRaw ? snap_.lcdRaw1 : nullptr,
                   snap_.hasLcdRaw ? snap_.lcdCgram : nullptr);

    // 2. All 30 beveled tactile switches
    const auto& switches = switchDefs();
    for (int i = 0; i < kNumSwitches; ++i) {
        const auto& sw = switches[static_cast<size_t>(i)];
        const bool down = (i == pressedSwitch_) ||
                          (sw.hwSwitch >= 0 && sw.hwSwitch < 32 &&
                           processor_.isPanelSwitchDown[sw.hwSwitch].load(std::memory_order_relaxed));
        drawTactileSwitch(g, sw.cx, sw.cy, kSwitchW, kSwitchH, down, i == hoverSwitch_, sw.capText, fonts_);
    }

    // 3. All 32 satin-black fluted knobs
    const auto& knobs = knobDefs();
    for (int i = 0; i < kNumKnobs; ++i) {
        const auto& k = knobs[static_cast<size_t>(i)];
        const bool learning = processor_.midiCc().isLearning(k.paramId);
        drawFlutedKnob(g, k.cx, k.cy, kKnobDiam, knobNormValue(i), i == hoverKnob_, learning || i == dragKnob_);
    }

    // 4. All 51 steady yellow matrix LEDs + 2 continuous DSP Timer 1/2 PWM LFO Rate LEDs (= 53 yellow LEDs)
    for (const auto& led : matrixLedDefs())
        drawYellowLed(g, led.cx, led.cy, led.radius, hw::isLedLit(snap_.ledBits, led.bitIdx) ? 1.0f : 0.0f);
    const auto l1 = lfo1RateLedPos();
    const auto l2 = lfo2RateLedPos();
    drawYellowLed(g, l1.x, l1.y, 4.3f, reducedMotion_ ? (snap_.lfo1LedPwm > 0.25f ? 0.85f : 0.0f) : snap_.lfo1LedPwm);
    drawYellowLed(g, l2.x, l2.y, 4.3f, reducedMotion_ ? (snap_.lfo2LedPwm > 0.25f ? 0.85f : 0.0f) : snap_.lfo2LedPwm);

    // 5. Left-hand Virus kb Fatar PITCH & MOD ribbed wheels
    const float pitchNorm = std::clamp(0.5f + 0.5f * snap_.pitchBend, 0.0f, 1.0f);
    drawRibbedWheel(g, Rects::pitchWheel(), pitchNorm, true, draggingPitch_, "PITCH", fonts_);
    drawRibbedWheel(g, Rects::modWheel(), snap_.modWheel, false, draggingMod_, "MOD", fonts_);

    // 6. Compact 49-key playable Fatar keybed (C2-C6) over crimson felt
    drawKeybed(g, Rects::keybed(), Rects::keybedFelt(), snap_.heldNotesLo, snap_.heldNotesHi);

    // 7. Collapsible Deep Edit / Silicon drawer
    paintDrawer(g);
}

void VirusClassicPanel::resized() {
    const int y = 5;
    const int h = 24;
    int x = 258;
    auto place = [&](juce::Component& c, int w, int gap = 4) {
        c.setBounds(x, y, w, h);
        x += w + gap;
    };
    place(bankBox_, 82);
    place(*prevBtn_, 24, 2);
    place(*nextBtn_, 24, 4);
    place(patchBtn_, 220, 8);

    x = 992;
    place(romBtn_, 78);
    place(importBtn_, 68);
    place(exportBtn_, 72, 10);
    place(abABtn_, 24, 2);
    place(abBBtn_, 24, 2);
    place(abCopyBtn_, 34, 8);
    place(undoBtn_, 48, 2);
    place(redoBtn_, 48, 10);
    place(deepBtn_, 78, 4);
    place(siliconBtn_, 66, 8);
    place(settingsBtn_, 72, 6);
    place(panicBtn_, 56, 0);

    if (drawerMode_ == DrawerMode::DeepEdit) {
        int tx = 48;
        const int ty = static_cast<int>(kBaseH) + 8;
        for (int i = 0; i < 6; ++i) {
            deepTabBtns_[static_cast<size_t>(i)].setBounds(tx, ty, 132, 24);
            tx += 138;
        }
        initBtn_.setBounds(static_cast<int>(kBaseW) - 188, ty, 64, 24);
        randomBtn_.setBounds(static_cast<int>(kBaseW) - 118, ty, 70, 24);
    }
}

int VirusClassicPanel::hitTestKnob(juce::Point<float> pt) const noexcept {
    const auto& knobs = knobDefs();
    const float hitR2 = (0.5f * kKnobDiam + 6.0f) * (0.5f * kKnobDiam + 6.0f);
    for (int i = 0; i < kNumKnobs; ++i) {
        const float dx = pt.x - knobs[static_cast<size_t>(i)].cx;
        const float dy = pt.y - knobs[static_cast<size_t>(i)].cy;
        if (dx * dx + dy * dy <= hitR2)
            return i;
    }
    return -1;
}

int VirusClassicPanel::hitTestSwitch(juce::Point<float> pt) const noexcept {
    const auto& switches = switchDefs();
    for (int i = 0; i < kNumSwitches; ++i) {
        const auto r = juce::Rectangle<float>(kSwitchW + 4.0f, kSwitchH + 4.0f)
                           .withCentre({ switches[static_cast<size_t>(i)].cx, switches[static_cast<size_t>(i)].cy });
        if (r.contains(pt))
            return i;
    }
    return -1;
}

float VirusClassicPanel::knobNormValue(int knobIdx) const noexcept {
    if (knobIdx < 0 || knobIdx >= kNumKnobs)
        return 0.0f;
    const char* id = knobDefs()[static_cast<size_t>(knobIdx)].paramId;
    const auto* raw = processor_.apvts().getRawParameterValue(id);
    const auto* param = processor_.apvts().getParameter(id);
    if (raw == nullptr || param == nullptr)
        return 0.0f;
    return std::clamp(param->convertTo0to1(processor_.midiCc().valueFor(raw)), 0.0f, 1.0f);
}

void VirusClassicPanel::applyKnobNormValue(int knobIdx, float norm01) {
    if (knobIdx < 0 || knobIdx >= kNumKnobs)
        return;
    const auto& kd = knobDefs()[static_cast<size_t>(knobIdx)];
    if (auto* param = processor_.apvts().getParameter(kd.paramId))
        param->setValueNotifyingHost(std::clamp(norm01, 0.0f, 1.0f));
    if (kd.hwPot >= 0 && kd.hwPot < 32 &&
        (kd.hwPot == hw::kPotMasterVolume || kd.hwPot == hw::kPotValue ||
         kd.hwPot == hw::kPotDefinable1 || kd.hwPot == hw::kPotDefinable2)) {
        processor_.setPanelPotDirect(kd.hwPot, static_cast<uint8_t>(std::lround(std::clamp(norm01, 0.0f, 1.0f) * 255.0f)));
    }
    repaint();
}

void VirusClassicPanel::updateHover(juce::Point<float> pt) {
    const int hk = hitTestKnob(pt);
    const int hs = (hk < 0) ? hitTestSwitch(pt) : -1;
    if (hk == hoverKnob_ && hs == hoverSwitch_)
        return;
    hoverKnob_ = hk;
    hoverSwitch_ = hs;
    if (hk >= 0) {
        const auto& kd = knobDefs()[static_cast<size_t>(hk)];
        juce::String tip(kd.label);
        if (const auto* param = processor_.apvts().getParameter(kd.paramId))
            tip += ": " + param->getCurrentValueAsText();
        const int cc = processor_.midiCc().assignment(kd.paramId);
        if (cc >= 0)
            tip += " [CC " + juce::String(cc) + "]";
        setTooltip(tip);
    }
    if (hk < 0 && hs >= 0) {
        const auto& sd = switchDefs()[static_cast<size_t>(hs)];
        setTooltip(sd.label[0] != '\0' ? juce::String(sd.label) : juce::String(sd.capText));
    }
    if (hk < 0 && hs < 0)
        setTooltip({});
    repaint();
}

void VirusClassicPanel::mouseDown(const juce::MouseEvent& e) {
    const auto pt = e.position;
    if (meterRect_.contains(pt)) {
        processor_.clearClip();
        repaint();
        return;
    }

    const int ki = hitTestKnob(pt);
    if (ki >= 0) {
        if (isMenuTrigger(e)) {
            showParamContextMenu(knobDefs()[static_cast<size_t>(ki)].paramId, e.getScreenPosition());
            return;
        }
        if (auto* p = processor_.apvts().getParameter(knobDefs()[static_cast<size_t>(ki)].paramId)) {
            p->beginChangeGesture();
            knobGestureOpen_ = true;
        }
        dragKnob_ = ki;
        dragKnobStartY_ = pt.y;
        dragKnobStartNorm_ = knobNormValue(ki);
        repaint();
        return;
    }

    if (isMenuTrigger(e))
        return;

    const int si = hitTestSwitch(pt);
    if (si >= 0) {
        pressedSwitch_ = si;
        processor_.setPanelSwitch(switchDefs()[static_cast<size_t>(si)].hwSwitch, true);
        repaint();
        return;
    }

    if (Rects::pitchWheel().expanded(6.0f).contains(pt)) {
        draggingPitch_ = true;
        wheelDragStartY_ = pt.y;
        wheelDragStartVal_ = snap_.pitchBend;
        repaint();
        return;
    }

    if (Rects::modWheel().expanded(6.0f).contains(pt)) {
        draggingMod_ = true;
        wheelDragStartY_ = pt.y;
        wheelDragStartVal_ = snap_.modWheel;
        repaint();
        return;
    }

    const int note = hitTestKeybed(pt, Rects::keybed());
    if (note >= 0) {
        const auto kr = isBlackKey(note) ? blackKeyRect(note, Rects::keybed()) : Rects::keybed();
        const float yFrac = std::clamp((pt.y - kr.getY()) / std::max(1.0f, kr.getHeight()), 0.0f, 1.0f);
        const int vel = static_cast<int>(std::lround(44.0f + yFrac * 83.0f));
        mouseKeyNote_ = note;
        processor_.sendUiNoteOn(note, vel, 0);
        repaint();
    }
}

void VirusClassicPanel::mouseDrag(const juce::MouseEvent& e) {
    if (isMenuTrigger(e))
        return;
    const auto pt = e.position;
    if (dragKnob_ >= 0) {
        const float sens = e.mods.isShiftDown() ? 0.001f : 0.005f;
        const float next = std::clamp(dragKnobStartNorm_ + (dragKnobStartY_ - pt.y) * sens, 0.0f, 1.0f);
        applyKnobNormValue(dragKnob_, next);
        return;
    }
    if (draggingPitch_) {
        const float sens = e.mods.isShiftDown() ? 0.004f : 0.015f;
        const float next = std::clamp(wheelDragStartVal_ + (wheelDragStartY_ - pt.y) * sens, -1.0f, 1.0f);
        snap_.pitchBend = next;
        processor_.sendUiPitchWheel(next, 0);
        repaint();
        return;
    }
    if (draggingMod_) {
        const float sens = e.mods.isShiftDown() ? 0.002f : 0.008f;
        const float next = std::clamp(wheelDragStartVal_ + (wheelDragStartY_ - pt.y) * sens, 0.0f, 1.0f);
        snap_.modWheel = next;
        processor_.sendUiModWheel(next, 0);
        repaint();
        return;
    }
    if (mouseKeyNote_ >= 0) {
        const int note = hitTestKeybed(pt, Rects::keybed());
        if (note != mouseKeyNote_) {
            processor_.sendUiNoteOff(mouseKeyNote_, 0);
            mouseKeyNote_ = note;
            if (note >= 0) {
                const float yFrac = std::clamp((pt.y - Rects::keybed().getY()) / Rects::keybed().getHeight(), 0.0f, 1.0f);
                processor_.sendUiNoteOn(note, static_cast<int>(std::lround(44.0f + yFrac * 83.0f)), 0);
            }
            repaint();
            return;
        }
        const float at = std::clamp((pt.y - Rects::keybed().getY()) / Rects::keybed().getHeight(), 0.0f, 1.0f);
        processor_.sendUiAftertouch(at, 0);
    }
}

void VirusClassicPanel::mouseUp(const juce::MouseEvent&) {
    if (dragKnob_ >= 0) {
        if (knobGestureOpen_) {
            if (auto* p = processor_.apvts().getParameter(knobDefs()[static_cast<size_t>(dragKnob_)].paramId))
                p->endChangeGesture();
            processor_.pushUndoSnapshot(knobDefs()[static_cast<size_t>(dragKnob_)].paramId);
        }
        knobGestureOpen_ = false;
        dragKnob_ = -1;
        repaint();
    }
    if (pressedSwitch_ >= 0) {
        processor_.setPanelSwitch(switchDefs()[static_cast<size_t>(pressedSwitch_)].hwSwitch, false);
        pressedSwitch_ = -1;
        repaint();
    }
    if (draggingPitch_) {
        draggingPitch_ = false;
        snap_.pitchBend = 0.0f;
        processor_.sendUiPitchWheel(0.0f, 0);
        repaint();
    }
    if (draggingMod_) {
        draggingMod_ = false;
        repaint();
    }
    if (mouseKeyNote_ >= 0) {
        processor_.sendUiNoteOff(mouseKeyNote_, 0);
        mouseKeyNote_ = -1;
        repaint();
    }
}

void VirusClassicPanel::mouseDoubleClick(const juce::MouseEvent& e) {
    if (isMenuTrigger(e))
        return;
    const auto pt = e.position;
    const int ki = hitTestKnob(pt);
    if (ki >= 0) {
        if (auto* p = processor_.apvts().getParameter(knobDefs()[static_cast<size_t>(ki)].paramId)) {
            p->beginChangeGesture();
            applyKnobNormValue(ki, p->getDefaultValue());
            p->endChangeGesture();
            processor_.pushUndoSnapshot(knobDefs()[static_cast<size_t>(ki)].paramId);
        }
        return;
    }
    if (Rects::pitchWheel().expanded(6.0f).contains(pt)) {
        snap_.pitchBend = 0.0f;
        processor_.sendUiPitchWheel(0.0f, 0);
        repaint();
        return;
    }
    if (Rects::modWheel().expanded(6.0f).contains(pt)) {
        snap_.modWheel = 0.0f;
        processor_.sendUiModWheel(0.0f, 0);
        repaint();
    }
}

void VirusClassicPanel::mouseMove(const juce::MouseEvent& e) {
    updateHover(e.position);
}

void VirusClassicPanel::mouseExit(const juce::MouseEvent&) {
    if (hoverKnob_ >= 0 || hoverSwitch_ >= 0) {
        hoverKnob_ = -1;
        hoverSwitch_ = -1;
        setTooltip({});
        repaint();
    }
}

void VirusClassicPanel::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    if (!scrollWheelEnabled_ || std::abs(wheel.deltaY) < 1e-4f)
        return;
    const auto pt = e.position;
    // PITCH wheel intentionally ignores scroll wheel per spring-return contract
    if (Rects::pitchWheel().expanded(6.0f).contains(pt))
        return;
    if (Rects::modWheel().expanded(6.0f).contains(pt)) {
        const float step = (wheel.deltaY > 0.0f ? 1.0f : -1.0f) * (e.mods.isShiftDown() ? 0.01f : 0.05f);
        snap_.modWheel = std::clamp(snap_.modWheel + step, 0.0f, 1.0f);
        processor_.sendUiModWheel(snap_.modWheel, 0);
        repaint();
        return;
    }
    const int ki = hitTestKnob(pt);
    if (ki >= 0) {
        if (auto* p = processor_.apvts().getParameter(knobDefs()[static_cast<size_t>(ki)].paramId)) {
            const float step = (wheel.deltaY > 0.0f ? 1.0f : -1.0f) * (e.mods.isShiftDown() ? 0.005f : 0.025f);
            p->beginChangeGesture();
            applyKnobNormValue(ki, knobNormValue(ki) + step);
            p->endChangeGesture();
        }
    }
}

void VirusClassicPanel::focusLost(FocusChangeType) {
    releaseAllPerformanceInputs();
}

bool VirusClassicPanel::beginKnobDragForTest(int knobIdx) {
    if (knobIdx < 0 || knobIdx >= kNumKnobs)
        return false;
    auto* p = processor_.apvts().getParameter(knobDefs()[static_cast<size_t>(knobIdx)].paramId);
    if (p == nullptr)
        return false;
    p->beginChangeGesture();
    knobGestureOpen_ = true;
    dragKnob_ = knobIdx;
    dragKnobStartY_ = 0.0f;
    dragKnobStartNorm_ = knobNormValue(knobIdx);
    return true;
}

void VirusClassicPanel::updateKnobDragForTest(float deltaY, bool fineShift) {
    if (dragKnob_ < 0)
        return;
    const float sens = fineShift ? 0.001f : 0.005f;
    applyKnobNormValue(dragKnob_, dragKnobStartNorm_ - deltaY * sens);
}

void VirusClassicPanel::endKnobDragForTest() {
    if (knobGestureOpen_ && dragKnob_ >= 0) {
        if (auto* p = processor_.apvts().getParameter(knobDefs()[static_cast<size_t>(dragKnob_)].paramId))
            p->endChangeGesture();
    }
    knobGestureOpen_ = false;
    dragKnob_ = -1;
}

void VirusClassicPanel::beginPitchDragForTest() { draggingPitch_ = true; }

void VirusClassicPanel::updatePitchDragForTest(float normMinus1To1) {
    if (!draggingPitch_)
        return;
    snap_.pitchBend = std::clamp(normMinus1To1, -1.0f, 1.0f);
    processor_.sendUiPitchWheel(snap_.pitchBend, 0);
}

void VirusClassicPanel::endPitchDragForTest() {
    if (!draggingPitch_)
        return;
    draggingPitch_ = false;
    snap_.pitchBend = 0.0f;
    processor_.sendUiPitchWheel(0.0f, 0);
}

std::vector<juce::String> VirusClassicPanel::verifyLayoutInvariants() const {
    std::vector<juce::String> errs;
    const auto deck = Rects::controlDeck();
    const auto& knobs = knobDefs();
    const auto& switches = switchDefs();
    const auto& leds = matrixLedDefs();
    const auto& zones = zoneDefs();
    const auto lcd = Rects::lcdBezel();

    for (int i = 0; i < kNumKnobs; ++i) {
        const auto& k = knobs[static_cast<size_t>(i)];
        const auto kr = juce::Rectangle<float>(kKnobDiam, kKnobDiam).withCentre({ k.cx, k.cy });
        if (!deck.contains(kr))
            errs.emplace_back("Knob OOB: " + juce::String(k.paramId));
        if (kr.intersects(lcd))
            errs.emplace_back("Knob overlaps LCD: " + juce::String(k.paramId));
        for (int j = i + 1; j < kNumKnobs; ++j) {
            const float d = std::hypot(k.cx - knobs[static_cast<size_t>(j)].cx,
                                       k.cy - knobs[static_cast<size_t>(j)].cy);
            if (d < kKnobDiam)
                errs.emplace_back("Knob overlap: " + juce::String(k.paramId) + " vs " + knobs[static_cast<size_t>(j)].paramId);
        }
    }

    for (int i = 0; i < kNumSwitches; ++i) {
        const auto& s = switches[static_cast<size_t>(i)];
        const auto sr = juce::Rectangle<float>(kSwitchW, kSwitchH).withCentre({ s.cx, s.cy });
        if (!deck.contains(sr))
            errs.emplace_back("Switch OOB: " + juce::String(s.hwSwitch));
        if (sr.intersects(lcd))
            errs.emplace_back("Switch overlaps LCD: " + juce::String(s.hwSwitch));
        for (int j = i + 1; j < kNumSwitches; ++j) {
            const auto sj = juce::Rectangle<float>(kSwitchW, kSwitchH)
                                .withCentre({ switches[static_cast<size_t>(j)].cx, switches[static_cast<size_t>(j)].cy });
            if (sr.intersects(sj))
                errs.emplace_back("Switch overlap: " + juce::String(s.hwSwitch) + " vs " + juce::String(switches[static_cast<size_t>(j)].hwSwitch));
        }
        for (int k = 0; k < kNumKnobs; ++k) {
            const auto kr = juce::Rectangle<float>(kKnobDiam, kKnobDiam)
                                .withCentre({ knobs[static_cast<size_t>(k)].cx, knobs[static_cast<size_t>(k)].cy });
            if (sr.intersects(kr))
                errs.emplace_back("Switch overlaps knob: sw=" + juce::String(s.hwSwitch));
        }
    }

    std::set<int> seenBits;
    for (int i = 0; i < kNumMatrixLeds; ++i) {
        const auto& l = leds[static_cast<size_t>(i)];
        if (l.bitIdx < 0 || l.bitIdx >= 56 || !seenBits.insert(l.bitIdx).second)
            errs.emplace_back("Duplicate/invalid LED bit: " + juce::String(l.bitIdx));
        if (!deck.contains(l.cx, l.cy))
            errs.emplace_back("LED OOB: bit=" + juce::String(l.bitIdx));
        for (int j = i + 1; j < kNumMatrixLeds; ++j) {
            const float d = std::hypot(l.cx - leds[static_cast<size_t>(j)].cx,
                                       l.cy - leds[static_cast<size_t>(j)].cy);
            if (d < 8.0f)
                errs.emplace_back("LED overlap: " + juce::String(l.bitIdx) + " vs " + juce::String(leds[static_cast<size_t>(j)].bitIdx));
        }
    }
    if (seenBits.size() != 51)
        errs.emplace_back("Expected 51 unique matrix LEDs");
    if (!deck.contains(lfo1RateLedPos()) || !deck.contains(lfo2RateLedPos()))
        errs.emplace_back("PWM LFO LED OOB");

    for (size_t i = 0; i < zones.size(); ++i) {
        const juce::Rectangle<float> zi(zones[i].x, zones[i].y, zones[i].w, zones[i].h);
        if (!deck.contains(zi))
            errs.emplace_back("Zone OOB: " + juce::String(zones[i].title));
        if (zi.intersects(lcd))
            errs.emplace_back("Zone overlaps LCD: " + juce::String(zones[i].title));
        for (size_t j = i + 1; j < zones.size(); ++j) {
            const juce::Rectangle<float> zj(zones[j].x, zones[j].y, zones[j].w, zones[j].h);
            if (zi.intersects(zj))
                errs.emplace_back("Zone overlap: " + juce::String(zones[i].title) + " vs " + zones[j].title);
        }
    }

    if (Rects::wheelBay().intersects(Rects::keybed()))
        errs.emplace_back("Wheel bay overlaps keybed");
    if (!Rects::wheelBay().contains(Rects::pitchWheel()) || !Rects::wheelBay().contains(Rects::modWheel()))
        errs.emplace_back("Wheel outside wheel bay");

    const juce::Component* topBtns[] = {
        &bankBox_, prevBtn_.get(), nextBtn_.get(), &patchBtn_,
        &romBtn_, &importBtn_, &exportBtn_, &abABtn_, &abBBtn_, &abCopyBtn_,
        &undoBtn_, &redoBtn_, &deepBtn_, &siliconBtn_, &settingsBtn_, &panicBtn_
    };
    const auto bar = Rects::topBar().toNearestInt();
    for (size_t i = 0; i < std::size(topBtns); ++i) {
        if (topBtns[i] == nullptr)
            continue;
        const auto bi = topBtns[i]->getBounds();
        if (bi.isEmpty())
            continue;
        if (!bar.contains(bi))
            errs.emplace_back("Top bar control OOB idx=" + juce::String(static_cast<int>(i)));
        if (bi.toFloat().intersects(meterRect_))
            errs.emplace_back("Top bar control overlaps meter idx=" + juce::String(static_cast<int>(i)));
        for (size_t j = i + 1; j < std::size(topBtns); ++j) {
            if (topBtns[j] != nullptr && bi.intersects(topBtns[j]->getBounds()))
                errs.emplace_back("Top bar control overlap: " + juce::String(static_cast<int>(i)) + " vs " + juce::String(static_cast<int>(j)));
        }
    }
    return errs;
}

} // namespace virusclassic::ui
