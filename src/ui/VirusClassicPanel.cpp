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
    "OSC / FM / VOICE", "LFO & ARP", "REV / DLY / MOD", "FLT / DIST / VOC", "MOD & VELOCITY", "MULTI 1-16"
};

float effectiveLfoLed(float pwm, bool reducedMotion) noexcept {
    if (!reducedMotion)
        return pwm;
    return (pwm > 0.25f) ? 0.85f : 0.0f;
}

juce::Rectangle<float> toastDirtyRect() noexcept {
    return { 620.0f, 0.0f, 364.0f, kTopBarH };
}

juce::Rectangle<float> lcdDirtyRect() noexcept {
    return Rects::lcdBezel().expanded(20.0f);
}

juce::Rectangle<float> knobDirtyRect(const KnobDef& k) noexcept {
    return juce::Rectangle<float>(kKnobDiam + 28.0f, kKnobDiam + 28.0f).withCentre({ k.cx, k.cy });
}

juce::Rectangle<float> switchDirtyRect(const SwitchDef& sw) noexcept {
    return juce::Rectangle<float>(kSwitchW + 12.0f, kSwitchH + 12.0f).withCentre({ sw.cx, sw.cy });
}

juce::Rectangle<float> ledDirtyRect(float cx, float cy, float r) noexcept {
    const float spill = r * 4.8f + 2.0f;
    return { cx - spill, cy - spill, spill * 2.0f, spill * 2.0f };
}

juce::Rectangle<float> wheelDirtyRect(juce::Rectangle<float> slot) noexcept {
    return slot.expanded(20.0f, 26.0f);
}

juce::Rectangle<float> keybedDirtyRect() noexcept {
    return Rects::keybed().expanded(4.0f);
}

juce::Rectangle<float> siliconArea() noexcept {
    return { 48.0f, kBaseH + 14.0f, kBaseW - 96.0f, kDrawerH - 28.0f };
}

juce::Rectangle<float> siliconCardRect(juce::Rectangle<float> area, int idx) noexcept {
    constexpr float kGap = 14.0f;
    const float cw = (area.getWidth() - 3.0f * kGap) * 0.25f;
    return { area.getX() + float(idx) * (cw + kGap), area.getY(), cw, area.getHeight() };
}

juce::String shortDeepCaption(const char* rawName, int deepTab) {
    if (rawName == nullptr)
        return {};
    juce::String s(rawName);
    if (deepTab == 5) {
        if (s.endsWith("Vol")) return "VOL";
        if (s.endsWith("Pan")) return "PAN";
    }
    return s.replace("LFO 1 ", "")
            .replace("LFO 2 ", "")
            .replace("LFO 3 ", "")
            .replace("Vel -> ", "")
            .replace("Mod 1 ", "")
            .replace("Mod 2 ", "")
            .replace("Mod 3 ", "")
            .replace("Reverb ", "")
            .replace("Delay/Rev ", "")
            .replace("Delay ", "")
            .replace("Phaser ", "")
            .replace("Chorus ", "")
            .replace("Frequency", "Freq")
            .replace("Arp Octave Range", "Octaves")
            .replace("Arp Note Length", "Note Len")
            .replace("Arp ", "")
            .replace("Clock Tempo", "Tempo")
            .replace("Filter 1 Env Pol", "Flt 1 Pol")
            .replace("Filter 2 Env Pol", "Flt 2 Pol")
            .replace("Filter Env Amt 2", "Env Amt 2")
            .replace("Filter 1 Mode", "Flt 1 Mode")
            .replace("Filter 2 Mode", "Flt 2 Mode")
            .replace("Filter Routing", "Routing")
            .replace("Saturation Curve", "Saturation")
            .replace("Resonance 2", "Reso 2")
            .replace("Cutoff 2 Link", "Cutoff Link")
            .replace("Keyfollow Base", "Keyf Base")
            .replace("Keyfollow 2", "Keyf 2")
            .replace("Distortion Curve", "Dist Curve")
            .replace("Distortion Int", "Dist Int")
            .replace("Analog Boost Tune", "Boost Tune")
            .replace("Vocoder Mode", "Vocoder")
            .replace("Input Ringmod", "In Ringmod")
            .replace("Input Follower", "In Follower")
            .replace("Osc 2 FltEnv->Pt", "Flt->Pitch")
            .replace("Osc 2 FltEnv->FM", "Flt->FM")
            .replace("Osc Init Phase", "Init Phase")
            .replace("Osc 1 Wave Sel", "Osc 1 Wave")
            .replace("Osc 2 Wave Sel", "Osc 2 Wave")
            .replace("Osc 3 Volume", "Osc 3 Vol")
            .replace("Osc 3 Semitone", "Osc 3 Semi")
            .replace("Osc 1 Semitone", "Osc 1 Semi")
            .replace("Osc 1 Keyfollow", "Osc 1 Keyf")
            .replace("Osc 2 Keyfollow", "Osc 2 Keyf")
            .replace("Sub Osc Shape", "Sub Shape")
            .replace("Noise Volume", "Noise Vol")
            .replace("Ring Modulator", "Ring Mod")
            .replace("Unison Mode", "Unison")
            .replace("Unison Detune", "Detune")
            .replace("Unison PanSpread", "Pan Spread")
            .replace("Unison LFO Phase", "LFO Phase")
            .replace("Smooth Mode", "Smooth")
            .replace("Portamento", "Porta")
            .replace("2nd Out Select", "2nd Out Sel")
            .replace("2nd Out Balance", "2nd Out Bal")
            .replace("Patch Volume", "Patch Vol")
            .replace("Panorama", "Pan")
            .replace("Soft Knob 1 Fn", "Soft 1")
            .replace("Soft Knob 2 Fn", "Soft 2");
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

juce::String switchTooltipText(const SwitchDef& sd) {
    if (sd.label2[0] != '\0')
        return juce::String(sd.label) + " " + sd.label2;
    switch (sd.hwSwitch) {
        case hw::kSwTransposeDown: return "Transpose Down (-1 Octave)";
        case hw::kSwTransposeUp:   return "Transpose Up (+1 Octave)";
        case hw::kSwLfo1Shape:     return "LFO 1 SHAPE";
        case hw::kSwLfo1Edit:      return "LFO 1 EDIT";
        case hw::kSwLfo1Amount:    return "LFO 1 AMOUNT";
        case hw::kSwLfo2Shape:     return "LFO 2 SHAPE";
        case hw::kSwLfo2Edit:      return "LFO 2 EDIT";
        case hw::kSwLfo2Amount:    return "LFO 2 AMOUNT";
        case hw::kSwOscEdit:       return "OSCILLATORS EDIT";
        case hw::kSwSync:          return "OSCILLATORS SYNC";
        case hw::kSwStore:         return "STORE";
        case hw::kSwEffects:       return "EFFECTS";
        case hw::kSwCtrl:          return "CTRL";
        case hw::kSwEdit:          return "SYSTEM / MULTI EDIT";
        case hw::kSwMulti:         return "MULTI MODE";
        case hw::kSwSingle:        return "SINGLE MODE";
        case hw::kSwPartMinus:     return "PART Previous (-)";
        case hw::kSwPartPlus:      return "PART Next (+)";
        case hw::kSwParamPrev:     return "PARAMETER Previous (<)";
        case hw::kSwParamNext:     return "PARAMETER Next (>)";
        case hw::kSwValueDown:     return "VALUE Decrease (-)";
        case hw::kSwValueUp:       return "VALUE Increase (+)";
        case hw::kSwFilterEdit:    return "FILTERS EDIT";
        case hw::kSwFilt1Select:   return "FILT 1 SELECT";
        case hw::kSwFilt2Select:   return "FILT 2 SELECT";
        default: break;
    }
    if (sd.label[0] != '\0')
        return juce::String(sd.label);
    return juce::String(sd.capText);
}

} // namespace

// Hold-to-repeat + scroll-wheel patch stepper button
class VirusClassicPanel::StepButton final : public juce::TextButton, private juce::Timer {
public:
    StepButton(const juce::String& text, int delta, const bool& scrollEnabled, std::function<void(int)> onStep)
        : juce::TextButton(text), delta_(delta), scrollEnabled_(scrollEnabled), onStep_(std::move(onStep)) {}
    ~StepButton() override { stopTimer(); }

    void mouseDown(const juce::MouseEvent& e) override {
        menuGesture_ = VirusClassicPanel::isMenuTrigger(e);
        if (menuGesture_) {
            stopTimer();
            setState(juce::Button::buttonNormal);
            return;
        }
        juce::TextButton::mouseDown(e);
        if (onStep_)
            onStep_(delta_);
        startTimer(360);
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (menuGesture_ || VirusClassicPanel::isMenuTrigger(e)) {
            menuGesture_ = true;
            stopTimer();
            setState(juce::Button::buttonNormal);
            return;
        }
        juce::TextButton::mouseDrag(e);
    }
    void mouseUp(const juce::MouseEvent& e) override {
        stopTimer();
        const bool suppress = menuGesture_ || VirusClassicPanel::isMenuTrigger(e);
        menuGesture_ = false;
        if (suppress) {
            setState(juce::Button::buttonNormal);
            return;
        }
        juce::TextButton::mouseUp(e);
    }
    void mouseExit(const juce::MouseEvent& e) override {
        stopTimer();
        juce::TextButton::mouseExit(e);
    }
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& w) override {
        if (scrollEnabled_ && onStep_ && std::abs(w.deltaY) > 0.01f)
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
    const bool& scrollEnabled_;
    std::function<void(int)> onStep_;
    bool menuGesture_ = false;
};

// Deep Edit rotary slider enforcing the unified right-click / Alt-click 3-item menu
class VirusClassicPanel::DeepParamSlider final : public juce::Slider {
public:
    DeepParamSlider(VirusClassicPanel& owner, juce::String paramId)
        : juce::Slider(juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow),
          owner_(owner), paramId_(std::move(paramId)) {
        setTextBoxIsEditable(false);
        setTextBoxStyle(juce::Slider::TextBoxBelow, true, 58, 12);
        setRotaryParameters(-2.3561945f, 2.3561945f, true);
    }

    const juce::String& paramId() const noexcept { return paramId_; }

    void mouseDown(const juce::MouseEvent& e) override {
        if (VirusClassicPanel::isMenuTrigger(e)) {
            owner_.showParamContextMenu(paramId_, e.getScreenPosition());
            return;
        }
        dragStartVal_ = getValue();
        juce::Slider::mouseDown(e);
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (VirusClassicPanel::isMenuTrigger(e))
            return;
        juce::Slider::mouseDrag(e);
    }
    void mouseUp(const juce::MouseEvent& e) override {
        juce::Slider::mouseUp(e);
        if (std::abs(getValue() - dragStartVal_) > 1e-4)
            owner_.processor_.pushUndoSnapshot(paramId_);
    }
    void mouseDoubleClick(const juce::MouseEvent& e) override {
        if (VirusClassicPanel::isMenuTrigger(e))
            return;
        const double before = getValue();
        owner_.processor_.midiCc().clearOverride(paramId_);
        juce::Slider::mouseDoubleClick(e);
        const double eff = static_cast<double>(owner_.processor_.midiCc().valueFor(paramId_));
        if (std::abs(getValue() - eff) > 1e-4)
            setValue(eff, juce::dontSendNotification);
        if (std::abs(getValue() - before) > 1e-4)
            owner_.processor_.pushUndoSnapshot(paramId_);
    }
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override {
        if (!owner_.scrollWheelEnabled_)
            return;
        const double before = getValue();
        juce::Slider::mouseWheelMove(e, wheel);
        if (std::abs(getValue() - before) > 1e-4)
            owner_.processor_.pushUndoSnapshot(paramId_);
    }

private:
    VirusClassicPanel& owner_;
    juce::String paramId_;
    double dragStartVal_ = 0.0;
};

// Deep Edit combo box enforcing the unified right-click / Alt-click 3-item menu
class VirusClassicPanel::DeepParamCombo final : public juce::ComboBox {
public:
    DeepParamCombo(VirusClassicPanel& owner, juce::String paramId)
        : owner_(owner), paramId_(std::move(paramId)) {}

    const juce::String& paramId() const noexcept { return paramId_; }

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
    lastKnobNorm_.fill(-1.0f);
    lastUnisonNorm_.fill(-1.0f);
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
    initBtn_.setTooltip("Load C127 - START - initial patch");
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

    prevBtn_ = std::make_unique<StepButton>("<", -1, scrollWheelEnabled_, [this](int d) { processor_.stepProgram(d); });
    nextBtn_ = std::make_unique<StepButton>(">", +1, scrollWheelEnabled_, [this](int d) { processor_.stepProgram(d); });
    prevBtn_->setTooltip("Previous patch (hold to repeat or scroll wheel)");
    nextBtn_->setTooltip("Next patch (hold to repeat or scroll wheel)");
    addAndMakeVisible(*prevBtn_);
    addAndMakeVisible(*nextBtn_);

    patchBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xFF191B21u));
    patchBtn_.setColour(juce::TextButton::textColourOffId, Palette::kLcdCenter);
    patchBtn_.setTooltip("Open Patch & Bank Browser (Alan M banks, Singles A-H, Multis, User)");
    patchBtn_.onClick = [this]() { if (cb_.onOpenBrowser) cb_.onOpenBrowser(); };
    addAndMakeVisible(patchBtn_);

    romBtn_.setTooltip("Load Virus Classic OS 4.90 ROM (.zip / .mid / .bin)");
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

    deepBtn_.setTooltip("Toggle collapsible Deep OS 4.90 Editor (Osc 3, FM, Filters, Reverb, Phaser, Distortion, Vocoder, Velocity, Mod Matrix)");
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
    menu.addItem(1, "Load ROM (.zip / .mid / .bin)...");
    menu.addItem(2, "Load ROM .mid Pair (first + second)...");

    const auto area = romBtn_.getScreenBounds();
    menu.showMenuAsync(
        juce::PopupMenu::Options().withTargetScreenArea(area).withDeletionCheck(*this),
        [safe = juce::Component::SafePointer<VirusClassicPanel>(this)](int res) {
            if (safe == nullptr || res == 0)
                return;
            if (res == 1 && safe->cb_.onLoadRomFile) safe->cb_.onLoadRomFile();
            if (res == 2 && safe->cb_.onLoadRomPair) safe->cb_.onLoadRomPair();
        });
}

void VirusClassicPanel::setDrawerMode(DrawerMode mode) {
    if (drawerMode_ == mode)
        return;
    drawerMode_ = mode;
    invalidateDrawerCache();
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
    if (drawerMode_ == DrawerMode::Silicon && !hasInjectedSnap_)
        snap_ = processor_.captureUiSnapshot(false);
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
        invalidateDrawerCache();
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
            { "OSC 3 & PHASE", 1.15f, { "osc3_mode", "osc3_vol", "osc3_semi", "osc3_detune", "osc_init_phase",
                                        "osc1_wave", "osc2_wave", "osc1_semi", "osc1_keyfollow", "osc2_keyfollow" } },
            { "FM & MIXER", 0.95f, { "osc_fm_mode", "sub_osc_shape", "osc2_sync", "osc2_flt_env",
                                     "osc2_fm_env", "noise_vol", "ringmod_vol" } },
            { "UNISON & VOICE", 1.15f, { "unison_mode", "key_mode", "smooth_mode", "bender_scale",
                                         "unison_detune", "unison_pan", "unison_lfo", "portamento",
                                         "punch_intensity", "bender_up", "bender_down" } },
            { "MASTER & 2ND OUT", 1.05f, { "output_select", "category1", "category2",
                                           "patch_volume", "panorama", "transpose", "second_out_bal",
                                           "soft_knob1_fn", "soft_knob2_fn" } }
        };
    }
    if (deepTab_ == 1) {
        specs = {
            { "LFO 1", 1.28f, { "lfo1_mode", "lfo1_clock", "lfo1_shape", "lfo1_env_mode", "lfo1_symmetry",
                                "lfo1_keyfollow", "lfo1_keytrigger", "lfo1_osc1", "lfo1_osc2", "lfo1_pw",
                                "lfo1_reso", "lfo1_flt_gain", "lfo1_assign_dst", "lfo1_assign_amt" } },
            { "LFO 2", 1.28f, { "lfo2_mode", "lfo2_clock", "lfo2_shape", "lfo2_env_mode", "lfo2_symmetry",
                                "lfo2_keyfollow", "lfo2_keytrigger", "lfo2_shape12", "lfo2_fm", "lfo2_cutoff1",
                                "lfo2_cutoff2", "lfo2_pan", "lfo2_assign_dst", "lfo2_assign_amt" } },
            { "LFO 3", 1.00f, { "lfo3_mode", "lfo3_clock", "lfo3_dest",
                                "lfo3_rate", "lfo3_shape", "lfo3_keyfollow", "lfo3_amt", "lfo3_fade" } },
            { "ARPEGGIATOR", 0.84f, { "arp_mode", "arp_clock", "arp_pattern", "arp_octave",
                                      "arp_hold", "arp_note_len", "arp_swing", "clock_tempo" } }
        };
    }
    if (deepTab_ == 2) {
        specs = {
            { "DELAY & SEND", 1.25f, { "delay_rev_mode", "delay_lfo_shape", "delay_clock",
                                       "delay_rev_send", "delay_time", "delay_feedback", "delay_rate",
                                       "delay_depth", "delay_color" } },
            { "REVERB", 0.85f, { "reverb_type", "reverb_predelay", "reverb_feedback",
                                 "reverb_decay", "reverb_damping" } },
            { "6-STAGE PHASER", 1.00f, { "phaser_mode", "phaser_mix", "phaser_rate", "phaser_depth",
                                         "phaser_freq", "phaser_feedback", "phaser_spread" } },
            { "CHORUS", 0.95f, { "chorus_lfo", "chorus_mix", "chorus_rate", "chorus_depth",
                                 "chorus_delay", "chorus_feedback" } }
        };
    }
    if (deepTab_ == 3) {
        specs = {
            { "FILTERS & SATURATION", 1.45f, { "flt1_mode", "flt2_mode", "flt_routing", "flt1_env_pol",
                                               "flt2_env_pol", "saturation_curve", "resonance2", "flt_env_amt2",
                                               "flt_keyfollow2", "cutoff_link", "flt_keyfollow_base" } },
            { "DISTORTION & BOOST", 0.90f, { "distortion_curve", "distortion_int",
                                             "analog_boost", "analog_boost_tn" } },
            { "VOCODER & INPUT", 1.05f, { "vocoder_mode", "input_mode", "input_select",
                                          "input_ringmod", "input_follower" } }
        };
    }
    if (deepTab_ == 4) {
        specs = {
            { "ASSIGN 1", 0.60f, { "mod1_src", "mod1_dst1", "mod1_amt1" } },
            { "ASSIGN 2", 0.95f, { "mod2_src", "mod2_dst1", "mod2_amt1", "mod2_dst2", "mod2_amt2" } },
            { "ASSIGN 3", 1.35f, { "mod3_src", "mod3_dst1", "mod3_amt1",
                                   "mod3_dst2", "mod3_amt2", "mod3_dst3", "mod3_amt3" } },
            { "VELOCITY", 1.30f, { "vel_osc1_shape", "vel_osc2_shape", "vel_pw", "vel_fm_amt", "vel_flt1_env",
                                   "vel_flt2_env", "vel_reso1", "vel_reso2", "vel_volume", "vel_panorama" } }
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
            if (ps == nullptr || processor_.apvts().getParameter(ps->id) == nullptr)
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

        if (!combos.empty()) {
            const int nC = static_cast<int>(combos.size());
            const int cCols = (nC <= 4 && innerW >= float(nC) * 96.0f) ? nC : (innerW > 420.0f ? 3 : 2);
            const int cRows = (nC + cCols - 1) / cCols;
            const float cellW = (nC == 1) ? std::min(innerW, 200.0f) : (innerW / float(cCols));
            constexpr float kRowH = 33.0f;
            for (int i = 0; i < nC; ++i) {
                const auto* ps = combos[static_cast<size_t>(i)];
                const int col = i % cCols;
                const int row = i / cCols;
                const float x = innerX + float(col) * cellW + 2.0f;
                const float y = nextY + float(row) * kRowH;
                auto cbWidget = std::make_unique<DeepParamCombo>(*this, ps->id);
                cbWidget->setTooltip(ps->name);
                for (int c = 0; c < ps->numChoices; ++c)
                    cbWidget->addItem(ps->choices[c], c + 1);
                cbWidget->setBounds(juce::roundToInt(x), juce::roundToInt(y + 10.0f),
                                    std::max(40, juce::roundToInt(cellW - 4.0f)), 20);
                addAndMakeVisible(*cbWidget);
                auto att = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
                    processor_.apvts(), ps->id, *cbWidget);
                cbWidget->onChange = [this, id = juce::String(ps->id)]() {
                    if (isShowing() && !processor_.isSyncingParams())
                        processor_.pushUndoSnapshot(id);
                };
                card.captions.emplace_back(shortDeepCaption(ps->name, deepTab_));
                card.captionRects.push_back({ x, y, cellW - 4.0f, 10.0f });
                card.widgets.push_back(std::move(cbWidget));
                card.comboAtts.push_back(std::move(att));
            }
            nextY += float(cRows) * kRowH + 6.0f;
        }

        if (!knobs.empty()) {
            const float remH = card.bounds.getBottom() - nextY - 10.0f;
            // Keep Assign 3 dst/amt pairs side-by-side on a single row when width permits.
            const int maxOneRow = (deepTab_ == 4 && innerW >= 420.0f) ? 6 : 5;
            int kRows = (deepTab_ == 5) ? static_cast<int>(knobs.size())
                      : ((static_cast<int>(knobs.size()) > maxOneRow && remH >= 108.0f) ? 2 : 1);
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
                sl->setTooltip(ps->name);
                const float capW = (cellH >= 72.0f) ? 66.0f : ((cellH >= 64.0f) ? 62.0f : 56.0f);
                const float capH = (cellH >= 72.0f) ? 56.0f : ((cellH >= 64.0f) ? 52.0f : 47.0f);
                const int sw = std::max(34, juce::roundToInt(std::min(cellW - 4.0f, capW)));
                const int sh = std::max(32, juce::roundToInt(std::min(cellH - 13.0f, capH)));
                const int knobY = juce::roundToInt(y + 12.0f + 0.5f * std::max(0.0f, cellH - 13.0f - float(sh)));
                sl->setBounds(juce::roundToInt(x + 0.5f * (cellW - float(sw))), knobY, sw, sh);
                addAndMakeVisible(*sl);
                auto att = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
                    processor_.apvts(), ps->id, *sl);
                card.captions.emplace_back(shortDeepCaption(ps->name, deepTab_));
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

    const bool learning = cc.isLearning(paramId);
    const int assigned = cc.assignment(paramId);
    menu.addItem(6, learning ? "Cancel MIDI Learn" : "MIDI Learn", true, learning);
    if (assigned >= 0)
        menu.addItem(7, "MIDI Unlearn (CC " + juce::String(assigned) + ")");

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

bool VirusClassicPanel::applyParamContextMenuResult(const juce::String& paramId,
                                                    const juce::String& secondaryId,
                                                    int sel, const std::vector<float>& values) {
    if (sel == 0)
        return false;
    auto& cc = processor_.midiCc();
    if (cc.applyLockMenuItem(paramId, sel, 1))
        return true;
    if (sel == 6) {
        if (cc.isLearning(paramId)) {
            cc.cancelLearn();
            return true;
        }
        cc.startLearn(paramId, this);
        return true;
    }
    if (sel == 7) {
        if (cc.assignment(paramId) != -1) {
            cc.assignCc(paramId, -1);
            processor_.updateHostDisplay(juce::AudioProcessor::ChangeDetails{}.withNonParameterStateChanged(true));
        }
        return true;
    }
    if (cc.applyMenuItem(paramId, sel, 10000, this))
        return true;
    if (!cc.applyValueMenuItem(paramId, sel, values, 20000))
        return false;
    if (secondaryId.isNotEmpty())
        (void)cc.applyValueMenuItem(secondaryId, sel, values, 20000);
    processor_.pushUndoSnapshot("menu");
    return true;
}

void VirusClassicPanel::showParamContextMenu(const juce::String& paramId, juce::Point<int> screenPos,
                                             const juce::String& secondaryId) {
    std::vector<float> values;
    auto menu = buildParamContextMenu(paramId, values);
    const juce::Rectangle<int> anchor(screenPos.x, screenPos.y, 1, 1);
    menu.showMenuAsync(
        juce::PopupMenu::Options().withTargetScreenArea(anchor).withDeletionCheck(*this),
        [id = paramId, secId = secondaryId, vals = std::move(values),
         safe = juce::Component::SafePointer<VirusClassicPanel>(this)](int sel) {
            if (safe == nullptr || sel == 0)
                return;
            (void)safe->applyParamContextMenuResult(id, secId, sel, vals);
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
    endActiveKnobDrag(false);

    if (pressedSwitch_ >= 0 && pressedSwitch_ < kNumSwitches)
        processor_.setPanelSwitch(switchDefs()[static_cast<size_t>(pressedSwitch_)].hwSwitch, false);
    pressedSwitch_ = -1;

    if (draggingPitch_ || std::abs(snap_.pitchBend) > 1e-5f) {
        draggingPitch_ = false;
        snap_.pitchBend = 0.0f;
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

void VirusClassicPanel::invalidateDrawerCache() noexcept {
    drawerCache_ = {};
    cachedDrawerScale_ = 0.0f;
    cachedDrawerMode_ = DrawerMode::None;
    cachedDrawerTab_ = -1;
}

void VirusClassicPanel::repaintRect(juce::Rectangle<float> r) {
    repaint(r.getSmallestIntegerContainer());
}

void VirusClassicPanel::repaintKnob(int knobIdx) {
    if (knobIdx >= 0 && knobIdx < kNumKnobs)
        repaintRect(knobDirtyRect(knobDefs()[static_cast<size_t>(knobIdx)]));
}

void VirusClassicPanel::repaintSwitch(int switchIdx) {
    if (switchIdx >= 0 && switchIdx < kNumSwitches)
        repaintRect(switchDirtyRect(switchDefs()[static_cast<size_t>(switchIdx)]));
}

void VirusClassicPanel::syncCachedControlState() {
    const auto& knobs = knobDefs();
    const bool anyLearning = processor_.midiCc().isLearning();
    lastLearningKnob_ = -1;
    for (int i = 0; i < kNumKnobs; ++i) {
        const size_t idx = static_cast<size_t>(i);
        lastKnobNorm_[idx] = knobNormValue(i);
        if (anyLearning && lastLearningKnob_ < 0 && processor_.midiCc().isLearning(knobs[idx].paramId))
            lastLearningKnob_ = i;
    }
    uint32_t mask = 0u;
    const auto& switches = switchDefs();
    for (int i = 0; i < kNumSwitches; ++i) {
        const auto& sw = switches[static_cast<size_t>(i)];
        if (sw.hwSwitch >= 0 && sw.hwSwitch < 32 &&
            processor_.isPanelSwitchDown[sw.hwSwitch].load(std::memory_order_relaxed))
            mask |= (1u << static_cast<uint32_t>(i));
    }
    lastSwitchDownMask_ = mask;
    lastReducedMotion_ = reducedMotion_;
}

void VirusClassicPanel::setInjectedSnapshot(const OpenAMVirusClassicProcessor::UiSnapshot& snap) {
    hasInjectedSnap_ = true;
    snap_ = snap;
    syncCachedControlState();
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
    lastPatchLabelSeq_ = processor_.getPatchLabelSeq();
    syncCachedControlState();
    updateTopBarReadouts();
    repaint();
}

void VirusClassicPanel::updateTopBarReadouts() {
    const int bank = std::clamp(snap_.currentBank, 0, 8);
    if (bankBox_.getSelectedId() != bank + 1)
        bankBox_.setSelectedId(bank + 1, juce::dontSendNotification);
    exportBtn_.setTooltip(bank == 8
                              ? "Export current Multi patch as 267-byte .syx"
                              : "Export current Single patch as 267-byte .syx");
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

    const bool canU = processor_.canUndo();
    const bool canR = processor_.canRedo();
    if (undoBtn_.isEnabled() != canU)
        undoBtn_.setEnabled(canU);
    if (redoBtn_.isEnabled() != canR)
        redoBtn_.setEnabled(canR);

    const uint64_t toastSeq = processor_.getStatusToastSeq();
    bool toastUpdated = false;
    if (toastSeq != lastToastSeq_) {
        lastToastSeq_ = toastSeq;
        lastToast_ = processor_.getStatusToast();
        toastTicks_ = lastToast_.isNotEmpty() ? 90 : 0;
        toastUpdated = true;
    }
    if (!toastUpdated && toastTicks_ > 0 && --toastTicks_ == 0)
        toastUpdated = true;
    if (toastUpdated)
        repaintRect(toastDirtyRect());

    const auto& knobs = knobDefs();
    const bool anyLearning = processor_.midiCc().isLearning();
    int learningKnob = -1;
    for (int i = 0; i < kNumKnobs; ++i) {
        const size_t idx = static_cast<size_t>(i);
        const float norm = knobNormValue(i);
        if (anyLearning && learningKnob < 0 && processor_.midiCc().isLearning(knobs[idx].paramId))
            learningKnob = i;
        if (std::abs(norm - lastKnobNorm_[idx]) > 0.0005f) {
            lastKnobNorm_[idx] = norm;
            repaintRect(knobDirtyRect(knobs[idx]));
        }
    }
    if (learningKnob != lastLearningKnob_) {
        repaintKnob(lastLearningKnob_);
        repaintKnob(learningKnob);
        lastLearningKnob_ = learningKnob;
    }
    if (anyLearning != lastAnyLearning_) {
        lastAnyLearning_ = anyLearning;
        repaintRect(Rects::unisonZone().expanded(8.0f));
        if (auto* parent = getParentComponent())
            parent->repaint();
    }

    uint32_t swMask = 0u;
    const auto& switches = switchDefs();
    for (int i = 0; i < kNumSwitches; ++i) {
        const auto& sw = switches[static_cast<size_t>(i)];
        if (sw.hwSwitch >= 0 && sw.hwSwitch < 32 &&
            processor_.isPanelSwitchDown[sw.hwSwitch].load(std::memory_order_relaxed))
            swMask |= (1u << static_cast<uint32_t>(i));
    }
    const uint32_t swDiff = swMask ^ lastSwitchDownMask_;
    if (swDiff != 0u) {
        lastSwitchDownMask_ = swMask;
        for (int i = 0; i < kNumSwitches; ++i) {
            if ((swDiff & (1u << static_cast<uint32_t>(i))) != 0u)
                repaintRect(switchDirtyRect(switches[static_cast<size_t>(i)]));
        }
    }

    const bool uniOn = processor_.midiCc().valueFor("openam_unison_on") > 0.5f;
    const int uniModel = std::clamp(juce::roundToInt(processor_.midiCc().valueFor("openam_unison_model")), 0, 2);
    bool uniDirty = (uniOn != lastUnisonOn_) || (uniModel != lastUnisonModel_);
    lastUnisonOn_ = uniOn;
    lastUnisonModel_ = uniModel;
    for (int i = 0; i < kNumUnisonKnobs; ++i) {
        const float uNorm = paramNormEffective(unisonKnobParamId(i));
        if (std::abs(uNorm - lastUnisonNorm_[static_cast<size_t>(i)]) > 0.0005f) {
            lastUnisonNorm_[static_cast<size_t>(i)] = uNorm;
            uniDirty = true;
        }
    }
    if (uniDirty)
        repaintRect(Rects::unisonZone().expanded(8.0f));

    const auto next = processor_.captureUiSnapshot(false);
    processor_.syncLiveEditBufferToApvts(next);
    if (drawerMode_ == DrawerMode::DeepEdit)
        syncDeepDrawerCcVisuals();
    const bool siliconOpen = (drawerMode_ == DrawerMode::Silicon);

    const bool lcdChanged =
        std::memcmp(snap_.lcdLine0, next.lcdLine0, 16) != 0 ||
        std::memcmp(snap_.lcdLine1, next.lcdLine1, 16) != 0 ||
        snap_.hasLcdRaw != next.hasLcdRaw ||
        (next.hasLcdRaw && (std::memcmp(snap_.lcdRaw0, next.lcdRaw0, 16) != 0 ||
                            std::memcmp(snap_.lcdRaw1, next.lcdRaw1, 16) != 0 ||
                            std::memcmp(snap_.lcdCgram, next.lcdCgram, 64) != 0));
    if (lcdChanged) {
        std::memcpy(snap_.lcdLine0, next.lcdLine0, sizeof(snap_.lcdLine0));
        std::memcpy(snap_.lcdLine1, next.lcdLine1, sizeof(snap_.lcdLine1));
        std::memcpy(snap_.lcdRaw0, next.lcdRaw0, sizeof(snap_.lcdRaw0));
        std::memcpy(snap_.lcdRaw1, next.lcdRaw1, sizeof(snap_.lcdRaw1));
        std::memcpy(snap_.lcdCgram, next.lcdCgram, sizeof(snap_.lcdCgram));
        snap_.hasLcdRaw = next.hasLcdRaw;
        repaintRect(lcdDirtyRect());
    }

    const uint64_t ledDiff = snap_.ledBits ^ next.ledBits;
    if (ledDiff != 0ULL) {
        snap_.ledBits = next.ledBits;
        for (const auto& led : matrixLedDefs()) {
            if (led.bitIdx >= 0 && led.bitIdx < 56 &&
                ((ledDiff >> static_cast<uint64_t>(led.bitIdx)) & 1ULL) != 0ULL)
                repaintRect(ledDirtyRect(led.cx, led.cy, led.radius));
        }
    }

    const bool prevReduced = lastReducedMotion_;
    lastReducedMotion_ = reducedMotion_;
    const bool lfo1LedChanged =
        std::abs(effectiveLfoLed(snap_.lfo1LedPwm, prevReduced) -
                 effectiveLfoLed(next.lfo1LedPwm, reducedMotion_)) > 0.005f;
    const bool lfo2LedChanged =
        std::abs(effectiveLfoLed(snap_.lfo2LedPwm, prevReduced) -
                 effectiveLfoLed(next.lfo2LedPwm, reducedMotion_)) > 0.005f;
    if (lfo1LedChanged) {
        const auto p1 = lfo1RateLedPos();
        repaintRect(ledDirtyRect(p1.x, p1.y, 4.3f));
    }
    if (lfo2LedChanged) {
        const auto p2 = lfo2RateLedPos();
        repaintRect(ledDirtyRect(p2.x, p2.y, 4.3f));
    }

    if (std::abs(snap_.pitchBend - next.pitchBend) > 0.001f) {
        snap_.pitchBend = next.pitchBend;
        repaintRect(wheelDirtyRect(Rects::pitchWheel()));
    }
    if (std::abs(snap_.modWheel - next.modWheel) > 0.001f) {
        snap_.modWheel = next.modWheel;
        repaintRect(wheelDirtyRect(Rects::modWheel()));
    }
    if (snap_.heldNotesLo != next.heldNotesLo || snap_.heldNotesHi != next.heldNotesHi) {
        snap_.heldNotesLo = next.heldNotesLo;
        snap_.heldNotesHi = next.heldNotesHi;
        repaintRect(keybedDirtyRect());
    }

    const bool mainMeterChanged =
        snap_.clipped != next.clipped ||
        std::abs(snap_.outPeak[0] - next.outPeak[0]) > 0.004f ||
        std::abs(snap_.outPeak[1] - next.outPeak[1]) > 0.004f;
    if (mainMeterChanged) {
        snap_.clipped = next.clipped;
        snap_.outPeak[0] = next.outPeak[0];
        snap_.outPeak[1] = next.outPeak[1];
        repaintRect(meterRect_.expanded(2.0f));
    }

    const uint64_t patchLabelSeq = processor_.getPatchLabelSeq();
    const bool headerChanged =
        snap_.currentBank != next.currentBank ||
        snap_.currentProgram != next.currentProgram ||
        snap_.activeSlot != next.activeSlot ||
        snap_.romValid != next.romValid ||
        lastPatchLabelSeq_ != patchLabelSeq;
    if (headerChanged) {
        snap_.currentBank = next.currentBank;
        snap_.currentProgram = next.currentProgram;
        snap_.activeSlot = next.activeSlot;
        snap_.romValid = next.romValid;
        lastPatchLabelSeq_ = patchLabelSeq;
        updateTopBarReadouts();
    }

    if (!siliconOpen) {
        if (lfo1LedChanged) snap_.lfo1LedPwm = next.lfo1LedPwm;
        if (lfo2LedChanged) snap_.lfo2LedPwm = next.lfo2LedPwm;
        return;
    }

    const auto sArea = siliconArea();
    if (lcdChanged || headerChanged || snap_.mcuPc != next.mcuPc ||
        snap_.booted != next.booted || snap_.numBanks != next.numBanks) {
        snap_.mcuPc = next.mcuPc;
        snap_.booted = next.booted;
        snap_.numBanks = next.numBanks;
        repaintRect(siliconCardRect(sArea, 0));
    }
    const bool silDspChanged =
        lfo1LedChanged || lfo2LedChanged ||
        snap_.dspPc != next.dspPc || snap_.activeVoices != next.activeVoices ||
        snap_.unknownOps != next.unknownOps ||
        std::abs(snap_.dspLoadPct - next.dspLoadPct) > 0.2f ||
        std::abs(snap_.hostCpuPct - next.hostCpuPct) > 0.2f ||
        std::abs(snap_.lfo1LedPwm - next.lfo1LedPwm) > 0.005f ||
        std::abs(snap_.lfo2LedPwm - next.lfo2LedPwm) > 0.005f;
    if (silDspChanged) {
        snap_.dspPc = next.dspPc;
        snap_.activeVoices = next.activeVoices;
        snap_.unknownOps = next.unknownOps;
        snap_.dspLoadPct = next.dspLoadPct;
        snap_.hostCpuPct = next.hostCpuPct;
        snap_.lfo1LedPwm = next.lfo1LedPwm;
        snap_.lfo2LedPwm = next.lfo2LedPwm;
        repaintRect(siliconCardRect(sArea, 1));
    }
    bool auxPeakChanged = mainMeterChanged || std::abs(snap_.limiterGrDb - next.limiterGrDb) > 0.05f;
    for (int i = 2; i < 6; ++i) {
        if (std::abs(snap_.outPeak[i] - next.outPeak[i]) > 0.004f)
            auxPeakChanged = true;
    }
    if (auxPeakChanged) {
        for (int i = 2; i < 6; ++i)
            snap_.outPeak[i] = next.outPeak[i];
        snap_.limiterGrDb = next.limiterGrDb;
        repaintRect(siliconCardRect(sArea, 2));
    }
    if (std::memcmp(snap_.scope.data(), next.scope.data(), sizeof(snap_.scope)) != 0) {
        snap_.scope = next.scope;
        repaintRect(siliconCardRect(sArea, 3));
    }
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

void VirusClassicPanel::ensureDrawerCache(float physicalScale) {
    if (drawerMode_ == DrawerMode::None) {
        invalidateDrawerCache();
        return;
    }
    const float clamped = std::clamp(physicalScale, 0.5f, 3.0f);
    const int tabKey = (drawerMode_ == DrawerMode::DeepEdit) ? deepTab_ : -1;
    if (drawerCache_.isValid() &&
        std::abs(clamped - cachedDrawerScale_) < 0.02f &&
        cachedDrawerMode_ == drawerMode_ &&
        cachedDrawerTab_ == tabKey)
        return;

    const int pw = std::max(1, static_cast<int>(std::ceil(kBaseW * clamped)));
    const int ph = std::max(1, static_cast<int>(std::ceil(kDrawerH * clamped)));
    drawerCache_ = juce::Image(juce::Image::ARGB, pw, ph, true);
    cachedDrawerScale_ = clamped;
    cachedDrawerMode_ = drawerMode_;
    cachedDrawerTab_ = tabKey;

    juce::Graphics cg(drawerCache_);
    cg.addTransform(juce::AffineTransform::scale(clamped));
    drawMahoganyWood(cg, { 0.0f, 0.0f, 38.0f, kDrawerH }, false, 104729);
    drawMahoganyWood(cg, { 1802.0f, 0.0f, 38.0f, kDrawerH }, false, 1299709);

    const auto inner = juce::Rectangle<float>(38.0f, 0.0f, 1764.0f, kDrawerH);
    juce::ColourGradient bg(Palette::kRedShade.darker(0.28f), inner.getX(), inner.getY(),
                            Palette::kDrawerBg, inner.getX(), inner.getBottom(), false);
    cg.setGradientFill(bg);
    cg.fillRect(inner);
    cg.setColour(Palette::kRedLit.withAlpha(0.45f));
    cg.fillRect(inner.getX(), inner.getY(), inner.getWidth(), 1.5f);

    if (drawerMode_ == DrawerMode::Silicon) {
        static constexpr const char* kSilTitles[4] = {
            "SAB 80C535-N  (12 MHz)",
            "DSP56362  (108 / 100 MHz)",
            "ESAI 24-BIT OUT  (46,875 Hz)",
            "OSCILLOSCOPE  (OUT 1 L+R)"
        };
        const auto area = siliconArea().translated(0.0f, -kBaseH);
        for (int i = 0; i < 4; ++i) {
            const auto cr = siliconCardRect(area, i);
            const float tw = juce::GlyphArrangement::getStringWidth(fonts_.label(11.6f), kSilTitles[i]) + 26.0f;
            const float maxTw = std::max(80.0f, cr.getWidth() - 32.0f);
            drawNotchedZone(cg, cr.getX(), cr.getY(), cr.getWidth(), cr.getHeight(),
                            std::clamp(tw, 80.0f, maxTw), 17.0f, kSilTitles[i], fonts_);
        }
        return;
    }

    for (const auto& card : deepCards_) {
        const auto cb = card.bounds.translated(0.0f, -kBaseH);
        const float textW = juce::GlyphArrangement::getStringWidth(fonts_.label(11.6f), card.title) + 24.0f;
        const float maxTw = std::max(42.0f, cb.getWidth() - 26.0f);
        drawNotchedZone(cg, cb.getX(), cb.getY(), cb.getWidth(), cb.getHeight(),
                        std::clamp(textW, 42.0f, maxTw), 17.0f, card.title.toRawUTF8(), fonts_);
        cg.setColour(Palette::kInkSoft.withAlpha(0.92f));
        cg.setFont(fonts_.cond(8.4f));
        for (size_t i = 0; i < card.captions.size(); ++i) {
            cg.drawText(card.captions[i].toUpperCase(), card.captionRects[i].translated(0.0f, -kBaseH),
                        juce::Justification::centred, true);
        }
    }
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
        const char* subtitle = snap_.romValid
            ? "OS 4.90.061  |  24V / 16-PART  |  1,024 SINGLES"
            : "NO ROM LOADED  |  CLICK LOAD ROM OR DROP .ZIP / .MID / .BIN";
        g.drawText(subtitle,
                   juce::Rectangle<float>(622.0f, 0.0f, 360.0f, r.getHeight()),
                   juce::Justification::centredLeft, false);
    }

    drawStereoMeter(g, meterRect_, snap_.outPeak[0], snap_.outPeak[1], snap_.clipped);
}

void VirusClassicPanel::paintSiliconInspector(juce::Graphics& g, juce::Rectangle<float> area,
                                              juce::Rectangle<float> clip) {
    // Card 0: SAB 80C535-N MCU
    if (const auto cr = siliconCardRect(area, 0); clip.intersects(cr)) {
        const auto r = cr.withTrimmedTop(24.0f).reduced(14.0f, 8.0f);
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
        const char* bootState = "NO ROM";
        if (snap_.romValid)
            bootState = "BOOT";
        if (snap_.booted)
            bootState = "READY";
        row("MCU PC", "0x" + juce::String::toHexString(static_cast<int>(snap_.mcuPc)).paddedLeft('0', 4).toUpperCase());
        row("ROM Source", snap_.romValid ? processor_.getRomSourceLabel() : juce::String("No ROM loaded"), Palette::kLcdCenter);
        row("Memory", "512 KB Flash | 128 KB SRAM");
        row("Boot / Banks", juce::String(bootState) + "  |  " + juce::String(snap_.numBanks) + " Banks");
        row("Active Slot", processor_.getCurrentPatchLabel());
        row("LCD Row 0", "[" + juce::String::fromUTF8(snap_.lcdLine0, 16) + "]", Palette::kLcdCenter);
        row("LCD Row 1", "[" + juce::String::fromUTF8(snap_.lcdLine1, 16) + "]", Palette::kLcdCenter);
    }

    // Card 1: DSP56362
    if (const auto cr = siliconCardRect(area, 1); clip.intersects(cr)) {
        const auto r = cr.withTrimmedTop(24.0f).reduced(14.0f, 8.0f);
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
    if (const auto cr = siliconCardRect(area, 2); clip.intersects(cr)) {
        const auto r = cr.withTrimmedTop(24.0f).reduced(14.0f, 8.0f);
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
    if (const auto cr = siliconCardRect(area, 3); clip.intersects(cr)) {
        const auto r = cr.withTrimmedTop(24.0f).reduced(14.0f, 8.0f);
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

void VirusClassicPanel::paintDrawer(juce::Graphics& g, float physicalScale, juce::Rectangle<float> clip) {
    if (drawerMode_ == DrawerMode::None)
        return;
    ensureDrawerCache(physicalScale);
    g.setColour(juce::Colours::white);
    g.drawImage(drawerCache_, 0, static_cast<int>(kBaseH), static_cast<int>(kBaseW), static_cast<int>(kDrawerH),
                0, 0, drawerCache_.getWidth(), drawerCache_.getHeight());
    if (drawerMode_ == DrawerMode::Silicon)
        paintSiliconInspector(g, siliconArea(), clip);
}

void VirusClassicPanel::paint(juce::Graphics& g) {
    const auto clip = g.getClipBounds().toFloat();
    const float physScale = g.getInternalContext().getPhysicalPixelScaleFactor();

    if (clip.intersects(juce::Rectangle<float>{ 0.0f, kTopBarH, kBaseW, kBaseH - kTopBarH })) {
        ensureStaticCache(physScale);
        g.setColour(juce::Colours::white);
        g.drawImage(staticCache_, 0, 0, static_cast<int>(kBaseW), static_cast<int>(kBaseH),
                    0, 0, staticCache_.getWidth(), staticCache_.getHeight());
    }

    if (clip.intersects(Rects::topBar()))
        paintTopBar(g);

    // 1. Live 2x16 green-yellow LM16255 LCD (with genuine HD44780 CGRAM glyphs when live)
    if (clip.intersects(lcdDirtyRect())) {
        drawLm16255Lcd(g, Rects::lcdBezel(), Rects::lcdSurround(), Rects::lcdGlass(), snap_.lcdLine0, snap_.lcdLine1,
                       snap_.hasLcdRaw ? snap_.lcdRaw0 : nullptr,
                       snap_.hasLcdRaw ? snap_.lcdRaw1 : nullptr,
                       snap_.hasLcdRaw ? snap_.lcdCgram : nullptr);
    }

    // 2. All 30 beveled tactile switches
    const auto& switches = switchDefs();
    for (int i = 0; i < kNumSwitches; ++i) {
        const auto& sw = switches[static_cast<size_t>(i)];
        if (!clip.intersects(switchDirtyRect(sw)))
            continue;
        const bool down = (i == pressedSwitch_) ||
                          (sw.hwSwitch >= 0 && sw.hwSwitch < 32 &&
                           processor_.isPanelSwitchDown[sw.hwSwitch].load(std::memory_order_relaxed));
        drawTactileSwitch(g, sw.cx, sw.cy, kSwitchW, kSwitchH, down, i == hoverSwitch_, sw.capText, fonts_);
    }

    // 3. All 32 satin-black fluted knobs
    const auto& knobs = knobDefs();
    const bool anyLearning = processor_.midiCc().isLearning();
    for (int i = 0; i < kNumKnobs; ++i) {
        const auto& k = knobs[static_cast<size_t>(i)];
        if (!clip.intersects(knobDirtyRect(k)))
            continue;
        const bool learning = anyLearning && processor_.midiCc().isLearning(k.paramId);
        drawFlutedKnob(g, k.cx, k.cy, kKnobDiam, knobNormValue(i), i == hoverKnob_, learning || i == dragKnob_);
    }

    // 4. All 51 steady yellow matrix LEDs + 2 continuous DSP Timer 1/2 PWM LFO Rate LEDs (= 53 yellow LEDs)
    for (const auto& led : matrixLedDefs()) {
        if (clip.intersects(ledDirtyRect(led.cx, led.cy, led.radius)))
            drawYellowLed(g, led.cx, led.cy, led.radius, hw::isLedLit(snap_.ledBits, led.bitIdx) ? 1.0f : 0.0f);
    }
    const auto l1 = lfo1RateLedPos();
    if (clip.intersects(ledDirtyRect(l1.x, l1.y, 4.3f)))
        drawYellowLed(g, l1.x, l1.y, 4.3f, effectiveLfoLed(snap_.lfo1LedPwm, reducedMotion_));
    const auto l2 = lfo2RateLedPos();
    if (clip.intersects(ledDirtyRect(l2.x, l2.y, 4.3f)))
        drawYellowLed(g, l2.x, l2.y, 4.3f, effectiveLfoLed(snap_.lfo2LedPwm, reducedMotion_));

    // 4b. Front-panel ANALOG UNISON module (yellow dome LED, UNISON + Model switches, 3 fluted knobs)
    if (clip.intersects(Rects::unisonZone().expanded(8.0f)))
        paintUnisonZone(g);

    // 5. Left-hand Virus kb Fatar PITCH & MOD ribbed wheels
    if (clip.intersects(wheelDirtyRect(Rects::pitchWheel()))) {
        const float pitchNorm = std::clamp(0.5f + 0.5f * snap_.pitchBend, 0.0f, 1.0f);
        drawRibbedWheel(g, Rects::pitchWheel(), pitchNorm, true, draggingPitch_, "PITCH", fonts_);
    }
    if (clip.intersects(wheelDirtyRect(Rects::modWheel())))
        drawRibbedWheel(g, Rects::modWheel(), snap_.modWheel, false, draggingMod_, "MOD", fonts_);

    // 6. Compact 49-key playable Fatar keybed (C2-C6) over crimson felt
    if (clip.intersects(keybedDirtyRect()))
        drawKeybed(g, Rects::keybed(), Rects::keybedFelt(), snap_.heldNotesLo, snap_.heldNotesHi);

    // 7. Collapsible Deep Edit / Silicon drawer
    if (drawerMode_ != DrawerMode::None && clip.intersects(juce::Rectangle<float>{ 0.0f, kBaseH, kBaseW, kDrawerH }))
        paintDrawer(g, physScale, clip);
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

    x = 984;
    place(romBtn_, 78);
    place(importBtn_, 68);
    place(exportBtn_, 72, 10);
    place(abABtn_, 24, 2);
    place(abBBtn_, 24, 2);
    place(abCopyBtn_, 42, 8);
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

const char* VirusClassicPanel::unisonKnobParamId(int idx) noexcept {
    static constexpr const char* kIds[3] = {
        "openam_unison_voices", "openam_unison_detune", "openam_unison_spread"
    };
    return (idx >= 0 && idx < 3) ? kIds[idx] : "openam_unison_voices";
}

int VirusClassicPanel::hitTestUnisonKnob(juce::Point<float> pt) const noexcept {
    const float hitR2 = (0.5f * kUnisonKnobDiam + 5.0f) * (0.5f * kUnisonKnobDiam + 5.0f);
    for (int i = 0; i < kNumUnisonKnobs; ++i) {
        const auto c = Rects::unisonKnobCenter(i);
        const float dx = pt.x - c.x;
        const float dy = pt.y - c.y;
        if (dx * dx + dy * dy <= hitR2)
            return i;
    }
    return -1;
}

void VirusClassicPanel::paintUnisonZone(juce::Graphics& g) {
    const bool uniOn = processor_.midiCc().valueFor("openam_unison_on") > 0.5f;
    const int modelIdx = std::clamp(juce::roundToInt(processor_.midiCc().valueFor("openam_unison_model")), 0, 2);
    static constexpr const char* kModelNames[3] = { "CLASSIC", "ANALOG 60%", "ANALOG FULL" };

    const auto ledPos = Rects::unisonLedPos();
    drawYellowLed(g, ledPos.x, ledPos.y, 3.9f, uniOn ? 1.0f : 0.0f);

    auto drawPillBtn = [&](juce::Rectangle<float> r, const char* text, bool active, bool hovered) {
        g.setColour(Palette::kBtnWell);
        g.fillRoundedRectangle(r.expanded(1.2f), 3.4f);
        juce::Colour top = active ? Palette::kRedLit : (hovered ? Palette::kBtnTop.brighter(0.16f) : Palette::kBtnTop);
        juce::Colour bot = active ? Palette::kRedShade : Palette::kBtnMid;
        juce::ColourGradient bg(top, r.getX(), r.getY(), bot, r.getX(), r.getBottom(), false);
        g.setGradientFill(bg);
        g.fillRoundedRectangle(r, 2.8f);
        g.setColour(active ? Palette::kLedAura.withAlpha(0.75f) : juce::Colours::white.withAlpha(hovered ? 0.30f : 0.14f));
        g.drawRoundedRectangle(r.reduced(0.5f), 2.6f, 0.9f);
        g.setColour(active ? Palette::kInkWhite : Palette::kInkSoft.withAlpha(0.92f));
        g.setFont(fonts_.cond(9.8f));
        g.drawText(text, r, juce::Justification::centred, false);
    };

    drawPillBtn(Rects::unisonOnBtn(), "UNISON", uniOn, hoverUnisonOn_);
    drawPillBtn(Rects::unisonModelBtn(), kModelNames[modelIdx], uniOn && modelIdx > 0, hoverUnisonModel_);

    static constexpr const char* kLabels[3] = { "VOICES", "DETUNE", "SPREAD" };
    const bool anyLearning = processor_.midiCc().isLearning();
    const int voices = std::clamp(juce::roundToInt(processor_.midiCc().valueFor("openam_unison_voices")), 2, 12);
    const float detune = std::clamp(processor_.midiCc().valueFor("openam_unison_detune"), 0.0f, 50.0f);
    const int spread = std::clamp(juce::roundToInt(processor_.midiCc().valueFor("openam_unison_spread")), 0, 100);
    const juce::String vals[3] = {
        juce::String(voices) + " V",
        juce::String(detune, 1) + " ct",
        juce::String(spread) + "%"
    };

    for (int i = 0; i < kNumUnisonKnobs; ++i) {
        const char* pid = unisonKnobParamId(i);
        const auto c = Rects::unisonKnobCenter(i);
        const bool learning = anyLearning && processor_.midiCc().isLearning(pid);
        drawFlutedKnob(g, c.x, c.y, kUnisonKnobDiam, paramNormEffective(pid),
                       i == hoverUnisonKnob_, learning || i == dragUnisonKnob_);
        const juce::Rectangle<float> tx(c.x + 18.0f, c.y - 13.0f, 66.0f, 26.0f);
        g.setColour(Palette::kInkSoft.withAlpha(0.86f));
        g.setFont(fonts_.cond(8.8f));
        g.drawText(kLabels[i], tx.withHeight(12.0f), juce::Justification::centredLeft, false);
        g.setColour(uniOn ? Palette::kLedCore : Palette::kInkWhite.withAlpha(0.88f));
        g.setFont(fonts_.code(9.6f));
        g.drawText(vals[i], tx.withTrimmedTop(12.0f), juce::Justification::centredLeft, false);
    }
}

juce::PopupMenu VirusClassicPanel::buildUnisonModelMenu() {
    juce::PopupMenu menu;
    menu.setLookAndFeel(&laf_);
    const int curModel = std::clamp(juce::roundToInt(processor_.midiCc().valueFor("openam_unison_model")), 0, 2);
    const bool bodyOn = processor_.midiCc().valueFor("openam_unison_body") > 0.5f;
    const bool vintageOn = processor_.midiCc().valueFor("openam_unison_vintage") > 0.5f;

    menu.addSectionHeader("ANALOG UNISON CIRCUIT");
    menu.addItem(1, "Classic Digital Stack", true, curModel == 0);
    menu.addItem(2, "Analog Ensemble (60% Calibrated)", true, curModel == 1);
    menu.addItem(3, "Analog Ensemble (100% Full Drift)", true, curModel == 2);
    menu.addSeparator();
    menu.addItem(10, "Fundamental Body Anchor (< 210 Hz)", true, bodyOn);
    menu.addItem(11, "Vintage Card Drift & Trim", true, vintageOn);
    menu.addSeparator();
    menu.addItem(20, "Lock / CC / Value...");
    return menu;
}

void VirusClassicPanel::applyUnisonModelMenuResult(int sel) {
    if (sel == 20) {
        processor_.midiCc().showMenu(
            std::vector<juce::String>{ "openam_unison_model", "openam_unison_body", "openam_unison_vintage" },
            *this, localAreaToGlobal(Rects::unisonModelBtn().toNearestInt()));
        return;
    }
    if (sel >= 1 && sel <= 3) {
        if (auto* p = processor_.apvts().getParameter("openam_unison_model")) {
            p->beginChangeGesture();
            p->setValueNotifyingHost(p->convertTo0to1(static_cast<float>(sel - 1)));
            p->endChangeGesture();
            processor_.pushUndoSnapshot("openam_unison_model");
        }
    } else if (sel == 10 || sel == 11) {
        const char* id = (sel == 10) ? "openam_unison_body" : "openam_unison_vintage";
        if (auto* p = processor_.apvts().getParameter(id)) {
            p->beginChangeGesture();
            p->setValueNotifyingHost(p->getValue() > 0.5f ? 0.0f : 1.0f);
            p->endChangeGesture();
            processor_.pushUndoSnapshot(id);
        }
    }
    repaintRect(Rects::unisonZone().expanded(8.0f));
}

void VirusClassicPanel::showUnisonModelMenu() {
    const auto screenArea = localAreaToGlobal(Rects::unisonModelBtn().toNearestInt());
    buildUnisonModelMenu().showMenuAsync(
        juce::PopupMenu::Options().withTargetScreenArea(screenArea).withDeletionCheck(*this),
        [safe = juce::Component::SafePointer<VirusClassicPanel>(this)](int sel) {
            if (safe != nullptr && sel != 0)
                safe->applyUnisonModelMenuResult(sel);
        });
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

void VirusClassicPanel::resolveKnobTargets(int knobIdx, const char*& primaryId, const char*& secondaryId) const noexcept {
    secondaryId = nullptr;
    if (knobIdx < 0 || knobIdx >= kNumKnobs) {
        primaryId = "";
        return;
    }
    primaryId = knobDefs()[static_cast<size_t>(knobIdx)].paramId;
    if (knobIdx == 6) {
        if (juce::roundToInt(processor_.midiCc().valueFor("osc1_shape")) < 64)
            primaryId = "osc1_wave";
        return;
    }
    if (knobIdx == 10) {
        if (juce::roundToInt(processor_.midiCc().valueFor("osc2_shape")) < 64)
            primaryId = "osc2_wave";
        return;
    }
    if (knobIdx == 17 || knobIdx == 18 || knobIdx == 19) {
        const char* f2Id = (knobIdx == 17) ? "resonance2" : ((knobIdx == 18) ? "flt_env_amt2" : "flt_keyfollow2");
        const bool f1 = hw::isLedLit(snap_.ledBits, hw::LedBit::kFilt1Select);
        const bool f2 = hw::isLedLit(snap_.ledBits, hw::LedBit::kFilt2Select);
        if (f2 && !f1) {
            primaryId = f2Id;
            return;
        }
        if (f1 && f2)
            secondaryId = f2Id;
    }
}

float VirusClassicPanel::paramNormEffective(const char* paramId) const noexcept {
    if (paramId == nullptr || paramId[0] == '\0')
        return 0.0f;
    if (auto* p = processor_.apvts().getParameter(paramId))
        return std::clamp(p->convertTo0to1(processor_.midiCc().valueFor(paramId)), 0.0f, 1.0f);
    return 0.0f;
}

float VirusClassicPanel::knobNormValue(int knobIdx) const noexcept {
    if (knobIdx < 0 || knobIdx >= kNumKnobs)
        return 0.0f;
    const char* primaryId = nullptr;
    const char* secondaryId = nullptr;
    resolveKnobTargets(knobIdx, primaryId, secondaryId);
    return paramNormEffective(primaryId);
}

void VirusClassicPanel::applyKnobNormValue(int knobIdx, float norm01,
                                           const char* primaryId, const char* secondaryId) {
    if (knobIdx < 0 || knobIdx >= kNumKnobs)
        return;
    const size_t idx = static_cast<size_t>(knobIdx);
    const auto& kd = knobDefs()[idx];
    const float clamped = std::clamp(norm01, 0.0f, 1.0f);
    if (primaryId != nullptr && primaryId[0] != '\0') {
        if (auto* p = processor_.apvts().getParameter(primaryId))
            p->setValueNotifyingHost(clamped);
    }
    if (secondaryId != nullptr && secondaryId[0] != '\0') {
        if (auto* p = processor_.apvts().getParameter(secondaryId))
            p->setValueNotifyingHost(clamped);
    }
    if (kd.hwPot >= 0 && kd.hwPot < 32 &&
        (kd.hwPot == hw::kPotMasterVolume || kd.hwPot == hw::kPotValue ||
         kd.hwPot == hw::kPotDefinable1 || kd.hwPot == hw::kPotDefinable2)) {
        processor_.setPanelPotDirect(kd.hwPot, static_cast<uint8_t>(std::lround(clamped * 255.0f)));
    }
    lastKnobNorm_[idx] = knobNormValue(knobIdx);
    repaintRect(knobDirtyRect(kd));
}

void VirusClassicPanel::endActiveKnobDrag(bool pushUndo) {
    if (dragKnob_ < 0 && dragUnisonKnob_ < 0)
        return;
    const int prevKnob = dragKnob_;
    const int prevUni = dragUnisonKnob_;
    if (knobGestureOpen_) {
        if (activePrimaryId_ != nullptr) {
            if (auto* p = processor_.apvts().getParameter(activePrimaryId_))
                p->endChangeGesture();
        }
        if (activeSecondaryId_ != nullptr) {
            if (auto* p = processor_.apvts().getParameter(activeSecondaryId_))
                p->endChangeGesture();
        }
        if (pushUndo && activePrimaryId_ != nullptr)
            processor_.pushUndoSnapshot(activePrimaryId_);
    }
    knobGestureOpen_ = false;
    dragKnob_ = -1;
    dragUnisonKnob_ = -1;
    activePrimaryId_ = nullptr;
    activeSecondaryId_ = nullptr;
    if (prevKnob >= 0)
        repaintKnob(prevKnob);
    if (prevUni >= 0)
        repaintRect(Rects::unisonZone().expanded(8.0f));
}

void VirusClassicPanel::syncDeepDrawerCcVisuals() {
    auto& cc = processor_.midiCc();
    auto syncTip = [&](juce::SettableTooltipClient& client, const juce::String& pid) {
        const auto* param = processor_.apvts().getParameter(pid);
        if (param == nullptr)
            return;
        juce::String tip = param->getName(64) + ": " + param->getText(paramNormEffective(pid.toRawUTF8()), 32);
        const int ccNum = cc.assignment(pid);
        if (ccNum >= 0)
            tip += " [CC " + juce::String(ccNum) + "]";
        if (client.getTooltip() != tip)
            client.setTooltip(tip);
    };
    for (auto& card : deepCards_) {
        for (auto& w : card.widgets) {
            if (auto* sl = dynamic_cast<DeepParamSlider*>(w.get())) {
                syncTip(*sl, sl->paramId());
                if (sl->isMouseButtonDown())
                    continue;
                const double eff = static_cast<double>(cc.valueFor(sl->paramId()));
                if (std::abs(sl->getValue() - eff) > 1e-3)
                    sl->setValue(eff, juce::dontSendNotification);
                continue;
            }
            if (auto* cb = dynamic_cast<DeepParamCombo*>(w.get())) {
                syncTip(*cb, cb->paramId());
                const int effIdx = juce::roundToInt(cc.valueFor(cb->paramId()));
                if (effIdx >= 0 && effIdx < cb->getNumItems() && cb->getSelectedItemIndex() != effIdx)
                    cb->setSelectedItemIndex(effIdx, juce::dontSendNotification);
            }
        }
    }
}

void VirusClassicPanel::updateHover(juce::Point<float> pt) {
    const int hk = hitTestKnob(pt);
    const int hu = (hk < 0) ? hitTestUnisonKnob(pt) : -1;
    const bool huOn = (hk < 0 && hu < 0) && Rects::unisonOnBtn().contains(pt);
    const bool huMod = (hk < 0 && hu < 0 && !huOn) && Rects::unisonModelBtn().contains(pt);
    const int hs = (hk < 0 && hu < 0 && !huOn && !huMod) ? hitTestSwitch(pt) : -1;
    int hr = 0;
    if (hk < 0 && hu < 0 && !huOn && !huMod && hs < 0) {
        if (meterRect_.contains(pt))
            hr = 1;
        if (hr == 0 && Rects::pitchWheel().expanded(6.0f).contains(pt))
            hr = 2;
        if (hr == 0 && Rects::modWheel().expanded(6.0f).contains(pt))
            hr = 3;
        if (hr == 0 && Rects::lcdBezel().contains(pt))
            hr = 4;
    }
    if (hk == hoverKnob_ && hu == hoverUnisonKnob_ && huOn == hoverUnisonOn_ &&
        huMod == hoverUnisonModel_ && hs == hoverSwitch_ && hr == hoverRegion_)
        return;
    const int prevKnob = hoverKnob_;
    const int prevSwitch = hoverSwitch_;
    const bool uniHoverChanged = (hu != hoverUnisonKnob_) || (huOn != hoverUnisonOn_) || (huMod != hoverUnisonModel_);
    hoverKnob_ = hk;
    hoverUnisonKnob_ = hu;
    hoverUnisonOn_ = huOn;
    hoverUnisonModel_ = huMod;
    hoverSwitch_ = hs;
    hoverRegion_ = hr;

    auto applyHoverTooltip = [&]() {
        if (hk >= 0) {
            const char* primaryId = nullptr;
            const char* secondaryId = nullptr;
            resolveKnobTargets(hk, primaryId, secondaryId);
            const auto& kd = knobDefs()[static_cast<size_t>(hk)];
            juce::String tip(kd.label);
            if (const auto* param = processor_.apvts().getParameter(primaryId)) {
                tip = param->getName(64);
                if (secondaryId != nullptr)
                    tip += " (F1+F2)";
                tip += ": " + param->getText(paramNormEffective(primaryId), 32);
            }
            const int cc = processor_.midiCc().assignment(primaryId);
            if (cc >= 0)
                tip += " [CC " + juce::String(cc) + "]";
            setTooltip(tip);
            return;
        }
        if (hu >= 0) {
            const char* pid = unisonKnobParamId(hu);
            juce::String tip;
            if (const auto* param = processor_.apvts().getParameter(pid))
                tip = param->getName(64) + ": " + param->getText(paramNormEffective(pid), 32);
            const int cc = processor_.midiCc().assignment(pid);
            if (cc >= 0)
                tip += " [CC " + juce::String(cc) + "]";
            setTooltip(tip);
            return;
        }
        if (huOn) {
            const bool uniOn = processor_.midiCc().valueFor("openam_unison_on") > 0.5f;
            juce::String tip = juce::String("Analog Unison Ensemble: ") + (uniOn ? "On" : "Off");
            const int cc = processor_.midiCc().assignment("openam_unison_on");
            if (cc >= 0)
                tip += " [CC " + juce::String(cc) + "]";
            tip += " (right-click for Lock / CC / Value menu)";
            setTooltip(tip);
            return;
        }
        if (huMod) {
            static constexpr const char* kFullModels[3] = {
                "Classic Digital Stack",
                "Analog Ensemble (60% Calibrated)",
                "Analog Ensemble (100% Full Drift)"
            };
            const int mIdx = std::clamp(juce::roundToInt(processor_.midiCc().valueFor("openam_unison_model")), 0, 2);
            juce::String tip = juce::String("Unison Model: ") + kFullModels[mIdx]
                + " (models: Classic Digital Stack / Analog Ensemble 60% / Analog Ensemble 100%; "
                  "right-click for Body Anchor, Vintage Trim & Lock / CC / Value menu)";
            const int cc = processor_.midiCc().assignment("openam_unison_model");
            if (cc >= 0)
                tip += " [CC " + juce::String(cc) + "]";
            setTooltip(tip);
            return;
        }
        if (hs >= 0) {
            setTooltip(switchTooltipText(switchDefs()[static_cast<size_t>(hs)]));
            return;
        }
        if (hr == 1) {
            setTooltip(snap_.clipped
                           ? "Main Stereo Output Meter (CLIPPED — click to reset clip indicator)"
                           : "Main Stereo Output Meter (click to reset clip indicator)");
            return;
        }
        if (hr == 2) {
            const int pct = juce::roundToInt(snap_.pitchBend * 100.0f);
            setTooltip("Pitch Bend Wheel: " + juce::String(pct >= 0 ? "+" : "") + juce::String(pct)
                       + "% (spring-return; double-click to center)");
            return;
        }
        if (hr == 3) {
            const int ccVal = std::clamp(juce::roundToInt(snap_.modWheel * 127.0f), 0, 127);
            setTooltip("Modulation Wheel [CC 1]: " + juce::String(ccVal)
                       + " (drag or scroll; double-click to reset)");
            return;
        }
        if (hr == 4) {
            setTooltip("2x16 Backlit LCD Display: "
                       + juce::String::fromUTF8(snap_.lcdLine0, 16).trim()
                       + " | " + juce::String::fromUTF8(snap_.lcdLine1, 16).trim());
            return;
        }
        setTooltip({});
    };
    applyHoverTooltip();

    repaintKnob(prevKnob);
    repaintKnob(hoverKnob_);
    repaintSwitch(prevSwitch);
    repaintSwitch(hoverSwitch_);
    if (uniHoverChanged)
        repaintRect(Rects::unisonZone().expanded(8.0f));
}

void VirusClassicPanel::mouseDown(const juce::MouseEvent& e) {
    const auto pt = e.position;
    if (meterRect_.contains(pt)) {
        if (isMenuTrigger(e))
            return;
        processor_.clearClip();
        repaintRect(meterRect_.expanded(2.0f));
        if (drawerMode_ == DrawerMode::Silicon)
            repaintRect(siliconCardRect(siliconArea(), 2));
        return;
    }

    const int ki = hitTestKnob(pt);
    if (ki >= 0) {
        const char* primaryId = nullptr;
        const char* secondaryId = nullptr;
        resolveKnobTargets(ki, primaryId, secondaryId);
        if (isMenuTrigger(e)) {
            showParamContextMenu(primaryId, e.getScreenPosition(),
                                 secondaryId != nullptr ? juce::String(secondaryId) : juce::String{});
            return;
        }
        endActiveKnobDrag(false);
        activePrimaryId_ = primaryId;
        activeSecondaryId_ = secondaryId;
        if (auto* p = processor_.apvts().getParameter(activePrimaryId_)) {
            p->beginChangeGesture();
            knobGestureOpen_ = true;
        }
        if (activeSecondaryId_ != nullptr) {
            if (auto* p2 = processor_.apvts().getParameter(activeSecondaryId_))
                p2->beginChangeGesture();
        }
        dragKnob_ = ki;
        dragKnobStartY_ = pt.y;
        dragKnobStartNorm_ = knobNormValue(ki);
        repaintKnob(ki);
        return;
    }

    const int ui = hitTestUnisonKnob(pt);
    if (ui >= 0) {
        const char* pid = unisonKnobParamId(ui);
        if (isMenuTrigger(e)) {
            showParamContextMenu(pid, e.getScreenPosition());
            return;
        }
        endActiveKnobDrag(false);
        activePrimaryId_ = pid;
        activeSecondaryId_ = nullptr;
        if (auto* p = processor_.apvts().getParameter(activePrimaryId_)) {
            p->beginChangeGesture();
            knobGestureOpen_ = true;
        }
        dragUnisonKnob_ = ui;
        dragKnobStartY_ = pt.y;
        dragKnobStartNorm_ = paramNormEffective(pid);
        repaintRect(Rects::unisonZone().expanded(8.0f));
        return;
    }

    if (Rects::unisonOnBtn().contains(pt)) {
        if (isMenuTrigger(e)) {
            showParamContextMenu("openam_unison_on", e.getScreenPosition());
            return;
        }
        if (auto* p = processor_.apvts().getParameter("openam_unison_on")) {
            p->beginChangeGesture();
            p->setValueNotifyingHost(p->getValue() > 0.5f ? 0.0f : 1.0f);
            p->endChangeGesture();
            processor_.pushUndoSnapshot("openam_unison_on");
            repaintRect(Rects::unisonZone().expanded(8.0f));
        }
        return;
    }

    if (Rects::unisonModelBtn().contains(pt)) {
        if (isMenuTrigger(e)) {
            showUnisonModelMenu();
            return;
        }
        if (auto* p = dynamic_cast<juce::AudioParameterChoice*>(processor_.apvts().getParameter("openam_unison_model"))) {
            const int next = (p->getIndex() + 1) % 3;
            p->beginChangeGesture();
            p->setValueNotifyingHost(p->convertTo0to1(static_cast<float>(next)));
            p->endChangeGesture();
            processor_.pushUndoSnapshot("openam_unison_model");
            repaintRect(Rects::unisonZone().expanded(8.0f));
        }
        return;
    }

    if (isMenuTrigger(e))
        return;

    const int si = hitTestSwitch(pt);
    if (si >= 0) {
        pressedSwitch_ = si;
        processor_.setPanelSwitch(switchDefs()[static_cast<size_t>(si)].hwSwitch, true);
        repaintSwitch(si);
        return;
    }

    if (Rects::pitchWheel().expanded(6.0f).contains(pt)) {
        draggingPitch_ = true;
        wheelDragStartY_ = pt.y;
        wheelDragStartVal_ = snap_.pitchBend;
        repaintRect(wheelDirtyRect(Rects::pitchWheel()));
        return;
    }

    if (Rects::modWheel().expanded(6.0f).contains(pt)) {
        draggingMod_ = true;
        wheelDragStartY_ = pt.y;
        wheelDragStartVal_ = snap_.modWheel;
        repaintRect(wheelDirtyRect(Rects::modWheel()));
        return;
    }

    const int note = hitTestKeybed(pt, Rects::keybed());
    if (note >= 0) {
        const auto kr = isBlackKey(note) ? blackKeyRect(note, Rects::keybed()) : Rects::keybed();
        const float yFrac = std::clamp((pt.y - kr.getY()) / std::max(1.0f, kr.getHeight()), 0.0f, 1.0f);
        const int vel = static_cast<int>(std::lround(44.0f + yFrac * 83.0f));
        mouseKeyNote_ = note;
        processor_.sendUiNoteOn(note, vel, 0);
        repaintRect(keybedDirtyRect());
    }
}

void VirusClassicPanel::mouseDrag(const juce::MouseEvent& e) {
    if (isMenuTrigger(e))
        return;
    const auto pt = e.position;
    if (dragKnob_ >= 0) {
        const float sens = e.mods.isShiftDown() ? 0.001f : 0.005f;
        const float next = std::clamp(dragKnobStartNorm_ + (dragKnobStartY_ - pt.y) * sens, 0.0f, 1.0f);
        applyKnobNormValue(dragKnob_, next, activePrimaryId_, activeSecondaryId_);
        return;
    }
    if (dragUnisonKnob_ >= 0 && activePrimaryId_ != nullptr) {
        const float sens = e.mods.isShiftDown() ? 0.001f : 0.005f;
        const float next = std::clamp(dragKnobStartNorm_ + (dragKnobStartY_ - pt.y) * sens, 0.0f, 1.0f);
        if (auto* p = processor_.apvts().getParameter(activePrimaryId_))
            p->setValueNotifyingHost(next);
        lastUnisonNorm_[static_cast<size_t>(dragUnisonKnob_)] = paramNormEffective(activePrimaryId_);
        repaintRect(Rects::unisonZone().expanded(8.0f));
        return;
    }
    if (draggingPitch_) {
        const float sens = e.mods.isShiftDown() ? 0.004f : 0.015f;
        const float next = std::clamp(wheelDragStartVal_ + (wheelDragStartY_ - pt.y) * sens, -1.0f, 1.0f);
        snap_.pitchBend = next;
        processor_.sendUiPitchWheel(next, 0);
        repaintRect(wheelDirtyRect(Rects::pitchWheel()));
        return;
    }
    if (draggingMod_) {
        const float sens = e.mods.isShiftDown() ? 0.002f : 0.008f;
        const float next = std::clamp(wheelDragStartVal_ + (wheelDragStartY_ - pt.y) * sens, 0.0f, 1.0f);
        snap_.modWheel = next;
        processor_.sendUiModWheel(next, 0);
        repaintRect(wheelDirtyRect(Rects::modWheel()));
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
            repaintRect(keybedDirtyRect());
            return;
        }
        const float at = std::clamp((pt.y - Rects::keybed().getY()) / Rects::keybed().getHeight(), 0.0f, 1.0f);
        processor_.sendUiAftertouch(at, 0);
    }
}

void VirusClassicPanel::mouseUp(const juce::MouseEvent& e) {
    if (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown())
        return;
    if (dragKnob_ >= 0 || dragUnisonKnob_ >= 0)
        endActiveKnobDrag(true);
    if (pressedSwitch_ >= 0) {
        const int prevSwitch = pressedSwitch_;
        processor_.setPanelSwitch(switchDefs()[static_cast<size_t>(prevSwitch)].hwSwitch, false);
        pressedSwitch_ = -1;
        repaintSwitch(prevSwitch);
    }
    if (draggingPitch_) {
        draggingPitch_ = false;
        snap_.pitchBend = 0.0f;
        processor_.sendUiPitchWheel(0.0f, 0);
        repaintRect(wheelDirtyRect(Rects::pitchWheel()));
    }
    if (draggingMod_) {
        draggingMod_ = false;
        repaintRect(wheelDirtyRect(Rects::modWheel()));
    }
    if (mouseKeyNote_ >= 0) {
        processor_.sendUiNoteOff(mouseKeyNote_, 0);
        mouseKeyNote_ = -1;
        repaintRect(keybedDirtyRect());
    }
}

void VirusClassicPanel::mouseDoubleClick(const juce::MouseEvent& e) {
    if (isMenuTrigger(e))
        return;
    const auto pt = e.position;
    const int ki = hitTestKnob(pt);
    if (ki >= 0) {
        endActiveKnobDrag(false);
        const char* primaryId = nullptr;
        const char* secondaryId = nullptr;
        resolveKnobTargets(ki, primaryId, secondaryId);
        if (auto* p = processor_.apvts().getParameter(primaryId)) {
            processor_.midiCc().clearOverride(primaryId);
            if (secondaryId != nullptr)
                processor_.midiCc().clearOverride(secondaryId);
            p->beginChangeGesture();
            if (secondaryId != nullptr) {
                if (auto* p2 = processor_.apvts().getParameter(secondaryId))
                    p2->beginChangeGesture();
            }
            applyKnobNormValue(ki, p->getDefaultValue(), primaryId, secondaryId);
            p->endChangeGesture();
            if (secondaryId != nullptr) {
                if (auto* p2 = processor_.apvts().getParameter(secondaryId))
                    p2->endChangeGesture();
            }
            processor_.pushUndoSnapshot(primaryId);
        }
        return;
    }
    const int ui = hitTestUnisonKnob(pt);
    if (ui >= 0) {
        endActiveKnobDrag(false);
        const char* pid = unisonKnobParamId(ui);
        if (auto* p = processor_.apvts().getParameter(pid)) {
            processor_.midiCc().clearOverride(pid);
            p->beginChangeGesture();
            p->setValueNotifyingHost(p->getDefaultValue());
            p->endChangeGesture();
            processor_.pushUndoSnapshot(pid);
            repaintRect(Rects::unisonZone().expanded(8.0f));
        }
        return;
    }
    if (Rects::pitchWheel().expanded(6.0f).contains(pt)) {
        snap_.pitchBend = 0.0f;
        processor_.sendUiPitchWheel(0.0f, 0);
        repaintRect(wheelDirtyRect(Rects::pitchWheel()));
        return;
    }
    if (Rects::modWheel().expanded(6.0f).contains(pt)) {
        snap_.modWheel = 0.0f;
        processor_.sendUiModWheel(0.0f, 0);
        repaintRect(wheelDirtyRect(Rects::modWheel()));
    }
}

void VirusClassicPanel::mouseMove(const juce::MouseEvent& e) {
    updateHover(e.position);
}

void VirusClassicPanel::mouseExit(const juce::MouseEvent&) {
    if (hoverKnob_ >= 0 || hoverSwitch_ >= 0 || hoverUnisonKnob_ >= 0 ||
        hoverUnisonOn_ || hoverUnisonModel_ || hoverRegion_ != 0) {
        const int prevKnob = hoverKnob_;
        const int prevSwitch = hoverSwitch_;
        const bool hadUni = (hoverUnisonKnob_ >= 0 || hoverUnisonOn_ || hoverUnisonModel_);
        hoverKnob_ = -1;
        hoverUnisonKnob_ = -1;
        hoverUnisonOn_ = false;
        hoverUnisonModel_ = false;
        hoverSwitch_ = -1;
        hoverRegion_ = 0;
        setTooltip({});
        repaintKnob(prevKnob);
        repaintSwitch(prevSwitch);
        if (hadUni)
            repaintRect(Rects::unisonZone().expanded(8.0f));
    }
}

void VirusClassicPanel::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    if (!scrollWheelEnabled_ || std::abs(wheel.deltaY) < 1e-4f || dragKnob_ >= 0 || dragUnisonKnob_ >= 0)
        return;
    const auto pt = e.position;
    // PITCH wheel intentionally ignores scroll wheel per spring-return contract
    if (Rects::pitchWheel().expanded(6.0f).contains(pt))
        return;
    if (Rects::modWheel().expanded(6.0f).contains(pt)) {
        const float step = (wheel.deltaY > 0.0f ? 1.0f : -1.0f) * (e.mods.isShiftDown() ? 0.01f : 0.05f);
        snap_.modWheel = std::clamp(snap_.modWheel + step, 0.0f, 1.0f);
        processor_.sendUiModWheel(snap_.modWheel, 0);
        repaintRect(wheelDirtyRect(Rects::modWheel()));
        return;
    }
    const int ui = hitTestUnisonKnob(pt);
    if (ui >= 0) {
        const char* pid = unisonKnobParamId(ui);
        if (auto* p = processor_.apvts().getParameter(pid)) {
            const float step = (wheel.deltaY > 0.0f ? 1.0f : -1.0f) * (e.mods.isShiftDown() ? 0.01f : 0.05f);
            p->beginChangeGesture();
            p->setValueNotifyingHost(std::clamp(paramNormEffective(pid) + step, 0.0f, 1.0f));
            p->endChangeGesture();
            processor_.pushUndoSnapshot(pid);
            repaintRect(Rects::unisonZone().expanded(8.0f));
        }
        return;
    }
    const int ki = hitTestKnob(pt);
    if (ki >= 0) {
        const char* primaryId = nullptr;
        const char* secondaryId = nullptr;
        resolveKnobTargets(ki, primaryId, secondaryId);
        if (auto* p = processor_.apvts().getParameter(primaryId)) {
            const float step = (wheel.deltaY > 0.0f ? 1.0f : -1.0f) * (e.mods.isShiftDown() ? 0.005f : 0.025f);
            p->beginChangeGesture();
            if (secondaryId != nullptr) {
                if (auto* p2 = processor_.apvts().getParameter(secondaryId))
                    p2->beginChangeGesture();
            }
            applyKnobNormValue(ki, knobNormValue(ki) + step, primaryId, secondaryId);
            p->endChangeGesture();
            if (secondaryId != nullptr) {
                if (auto* p2 = processor_.apvts().getParameter(secondaryId))
                    p2->endChangeGesture();
            }
            processor_.pushUndoSnapshot(primaryId);
        }
    }
}

void VirusClassicPanel::focusLost(FocusChangeType) {
    releaseAllPerformanceInputs();
}

bool VirusClassicPanel::beginKnobDragForTest(int knobIdx) {
    if (knobIdx < 0 || knobIdx >= kNumKnobs)
        return false;
    const char* primaryId = nullptr;
    const char* secondaryId = nullptr;
    resolveKnobTargets(knobIdx, primaryId, secondaryId);
    auto* p = processor_.apvts().getParameter(primaryId);
    if (p == nullptr)
        return false;
    p->beginChangeGesture();
    if (secondaryId != nullptr) {
        if (auto* p2 = processor_.apvts().getParameter(secondaryId))
            p2->beginChangeGesture();
    }
    activePrimaryId_ = primaryId;
    activeSecondaryId_ = secondaryId;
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
    applyKnobNormValue(dragKnob_, dragKnobStartNorm_ - deltaY * sens, activePrimaryId_, activeSecondaryId_);
}

void VirusClassicPanel::endKnobDragForTest() {
    endActiveKnobDrag(false);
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

    const auto plaque = Rects::archPlaque();
    const auto uz = Rects::unisonZone();
    if (!deck.contains(plaque) || !deck.contains(uz))
        errs.emplace_back("Unison deck OOB");
    if (plaque.intersects(uz) || plaque.intersects(lcd) || uz.intersects(lcd))
        errs.emplace_back("Unison deck intersects plaque or LCD");
    for (size_t i = 0; i < zones.size(); ++i) {
        const juce::Rectangle<float> zi(zones[i].x, zones[i].y, zones[i].w, zones[i].h);
        if (zi.intersects(plaque) || zi.intersects(uz))
            errs.emplace_back("Zone overlaps Unison deck: " + juce::String(zones[i].title));
    }
    const juce::Rectangle<float> uniItems[5] = {
        Rects::unisonOnBtn(),
        Rects::unisonModelBtn(),
        juce::Rectangle<float>(kUnisonKnobDiam, kUnisonKnobDiam).withCentre(Rects::unisonKnobCenter(0)),
        juce::Rectangle<float>(kUnisonKnobDiam, kUnisonKnobDiam).withCentre(Rects::unisonKnobCenter(1)),
        juce::Rectangle<float>(kUnisonKnobDiam, kUnisonKnobDiam).withCentre(Rects::unisonKnobCenter(2))
    };
    for (size_t i = 0; i < 5; ++i) {
        if (!uz.contains(uniItems[i]))
            errs.emplace_back("Unison control OOB idx=" + juce::String(static_cast<int>(i)));
        for (size_t j = i + 1; j < 5; ++j) {
            if (uniItems[i].intersects(uniItems[j]))
                errs.emplace_back("Unison control overlap idx=" + juce::String(static_cast<int>(i)));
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

    if (drawerMode_ == DrawerMode::DeepEdit) {
        const juce::Rectangle<float> drawerInner(38.0f, kBaseH, 1764.0f, kDrawerH);
        const auto drawerInt = drawerInner.toNearestInt();
        const juce::Component* drawerBtns[] = {
            &deepTabBtns_[0], &deepTabBtns_[1], &deepTabBtns_[2],
            &deepTabBtns_[3], &deepTabBtns_[4], &deepTabBtns_[5],
            &initBtn_, &randomBtn_
        };
        for (size_t i = 0; i < std::size(drawerBtns); ++i) {
            const auto bi = drawerBtns[i]->getBounds();
            if (bi.isEmpty())
                continue;
            if (!drawerInt.contains(bi))
                errs.emplace_back("Deep drawer button OOB idx=" + juce::String(static_cast<int>(i)));
            for (size_t j = i + 1; j < std::size(drawerBtns); ++j) {
                if (bi.intersects(drawerBtns[j]->getBounds()))
                    errs.emplace_back("Deep drawer button overlap: " + juce::String(static_cast<int>(i)));
            }
        }
        for (size_t c = 0; c < deepCards_.size(); ++c) {
            const auto& card = deepCards_[c];
            if (!drawerInner.expanded(1.0f).contains(card.bounds))
                errs.emplace_back("Deep card OOB: " + card.title);
            for (size_t c2 = c + 1; c2 < deepCards_.size(); ++c2) {
                if (card.bounds.intersects(deepCards_[c2].bounds))
                    errs.emplace_back("Deep card overlap: " + card.title + " vs " + deepCards_[c2].title);
            }
            const auto cardInt = card.bounds.expanded(1.0f).getSmallestIntegerContainer();
            for (size_t i = 0; i < card.widgets.size(); ++i) {
                if (card.widgets[i] == nullptr)
                    continue;
                const auto wi = card.widgets[i]->getBounds();
                if (!cardInt.contains(wi))
                    errs.emplace_back("Deep widget OOB in " + card.title + " idx=" + juce::String(static_cast<int>(i)));
                for (size_t j = i + 1; j < card.widgets.size(); ++j) {
                    if (card.widgets[j] != nullptr && wi.intersects(card.widgets[j]->getBounds()))
                        errs.emplace_back("Deep widget overlap in " + card.title);
                }
            }
            for (size_t i = 0; i < card.captionRects.size(); ++i) {
                if (!card.bounds.expanded(1.0f).contains(card.captionRects[i]))
                    errs.emplace_back("Deep caption OOB in " + card.title + " idx=" + juce::String(static_cast<int>(i)));
                for (size_t j = 0; j < card.widgets.size(); ++j) {
                    if (card.widgets[j] != nullptr && card.captionRects[i].intersects(card.widgets[j]->getBounds().toFloat()))
                        errs.emplace_back("Deep caption overlaps widget in " + card.title);
                }
            }
        }
    }
    return errs;
}

} // namespace virusclassic::ui
