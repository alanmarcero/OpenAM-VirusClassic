/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-VirusClassic) */
#pragma once

#include "PluginProcessor.h"
#include "suite/SuiteToolbar.h"
#include "ui/VirusClassicLook.h"

#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace virusclassic::ui {

class VirusClassicPanel final : public juce::Component,
                                public juce::SettableTooltipClient,
                                private juce::Timer {
public:
    enum class DrawerMode : uint8_t {
        None = 0,
        DeepEdit = 1,
        Silicon = 2
    };

    struct Callbacks {
        std::function<void()> onOpenBrowser;
        std::function<void()> onOpenSettings;
        std::function<void()> onLoadRomFile;
        std::function<void()> onLoadRomPair;
        std::function<void()> onImportSyx;
        std::function<void()> onExportSyx;
        std::function<void()> onLayoutChanged;
    };

    VirusClassicPanel(OpenAMVirusClassicProcessor& processor, Callbacks cb);
    ~VirusClassicPanel() override;

    int desiredLogicalHeight() const noexcept;
    void setDrawerMode(DrawerMode mode);
    DrawerMode drawerMode() const noexcept { return drawerMode_; }
    // The ANALOG model menu and its result handler. The verify-ui check calls them.
    juce::PopupMenu buildUnisonModelMenu();
    void applyUnisonModelMenuResult(int sel);
    void setDeepEditTab(int tabIdx);
    void setScrollWheelEnabled(bool enabled) noexcept { scrollWheelEnabled_ = enabled; }
    void setReducedMotion(bool reduced) noexcept { reducedMotion_ = reduced; }

    // Unified right-click / Alt-click parameter menu ("Lock Param", "MIDI Learn", "CC Assignment", "Value")
    static bool isMenuTrigger(const juce::MouseEvent& e) noexcept {
        return e.mods.isPopupMenu() || e.mods.isAltDown();
    }
    juce::PopupMenu buildParamContextMenu(const juce::String& paramId, std::vector<float>& outValues);
    bool applyParamContextMenuResult(const juce::String& paramId, const juce::String& secondaryId,
                                     int sel, const std::vector<float>& values);
    void showParamContextMenu(const juce::String& paramId, juce::Point<int> screenPos,
                              const juce::String& secondaryId = {});

    // Performance input sync & teardown release
    bool syncQwertyKeys(const std::function<bool(int)>& isKeyDown, juce::ModifierKeys mods);
    void releaseAllPerformanceInputs();

    // Testable deterministic snapshot override & layout invariant verification
    void setInjectedSnapshot(const OpenAMVirusClassicProcessor::UiSnapshot& snap);
    void clearInjectedSnapshot();
    void refreshFromProcessor();
    std::vector<juce::String> verifyLayoutInvariants() const;

    // Test seams for knob/wheel gestures
    bool beginKnobDragForTest(int knobIdx);
    void updateKnobDragForTest(float deltaY, bool fineShift);
    void endKnobDragForTest();
    void beginPitchDragForTest();
    void updatePitchDragForTest(float normMinus1To1);
    void endPitchDragForTest();

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    void focusLost(FocusChangeType cause) override;

private:
    class StepButton;
    class DeepParamSlider;
    class DeepParamCombo;

    struct DeepCard {
        juce::String title;
        juce::Rectangle<float> bounds;
        std::vector<std::unique_ptr<juce::Component>> widgets;
        std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>> sliderAtts;
        std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment>> comboAtts;
        std::vector<juce::String> captions;
        std::vector<juce::Rectangle<float>> captionRects;
    };

    void timerCallback() override;
    void ensureStaticCache(float physicalScale);
    void ensureDrawerCache(float physicalScale);
    void invalidateDrawerCache() noexcept;
    void syncCachedControlState();
    void repaintRect(juce::Rectangle<float> r);
    void repaintKnob(int knobIdx);
    void repaintSwitch(int switchIdx);
    void paintTopBar(juce::Graphics& g);
    void paintUnisonZone(juce::Graphics& g);
    void paintDrawer(juce::Graphics& g, float physicalScale, juce::Rectangle<float> clip);
    void paintSiliconInspector(juce::Graphics& g, juce::Rectangle<float> area, juce::Rectangle<float> clip);
    void buildTopBarControls();
    void rebuildDeepEditCards();
    void showRomMenu();
    void showUnisonModelMenu();
    void updateHover(juce::Point<float> pt);
    void updateTopBarReadouts();
    int hitTestKnob(juce::Point<float> pt) const noexcept;
    int hitTestUnisonKnob(juce::Point<float> pt) const noexcept;
    int hitTestSwitch(juce::Point<float> pt) const noexcept;
    static const char* unisonKnobParamId(int idx) noexcept;
    void resolveKnobTargets(int knobIdx, const char*& primaryId, const char*& secondaryId) const noexcept;
    float paramNormEffective(const char* paramId) const noexcept;
    float knobNormValue(int knobIdx) const noexcept;
    void applyKnobNormValue(int knobIdx, float norm01, const char* primaryId, const char* secondaryId);
    void endActiveKnobDrag(bool pushUndo);
    void syncDeepDrawerCcVisuals();

    OpenAMVirusClassicProcessor& processor_;
    Callbacks cb_;
    Fonts fonts_;
    VirusClassicLookAndFeel laf_;

    juce::Image staticCache_;
    float cachedScale_ = 0.0f;
    juce::Image drawerCache_;
    float cachedDrawerScale_ = 0.0f;
    DrawerMode cachedDrawerMode_ = DrawerMode::None;
    int cachedDrawerTab_ = -1;

    OpenAMVirusClassicProcessor::UiSnapshot snap_;
    bool hasInjectedSnap_ = false;
    DrawerMode drawerMode_ = DrawerMode::None;
    int deepTab_ = 0;
    bool scrollWheelEnabled_ = true;
    bool reducedMotion_ = false;
    bool lastReducedMotion_ = false;

    // Top bar controls
    juce::ComboBox bankBox_;
    std::unique_ptr<StepButton> prevBtn_;
    std::unique_ptr<StepButton> nextBtn_;
    suite::NoMenuClick<juce::TextButton> patchBtn_;
    suite::NoMenuClick<juce::TextButton> romBtn_{ "LOAD ROM" };
    suite::NoMenuClick<juce::TextButton> importBtn_{ "IMP .SYX" };
    suite::NoMenuClick<juce::TextButton> exportBtn_{ "SAVE .SYX" };
    suite::NoMenuClick<juce::TextButton> abABtn_{ "A" };
    suite::NoMenuClick<juce::TextButton> abBBtn_{ "B" };
    suite::NoMenuClick<juce::TextButton> abCopyBtn_{ "A>B" };
    suite::NoMenuClick<juce::TextButton> undoBtn_{ "UNDO" };
    suite::NoMenuClick<juce::TextButton> redoBtn_{ "REDO" };
    suite::NoMenuClick<juce::TextButton> deepBtn_{ "DEEP EDIT" };
    suite::NoMenuClick<juce::TextButton> siliconBtn_{ "SILICON" };
    suite::NoMenuClick<juce::TextButton> settingsBtn_{ "SETTINGS" };
    suite::NoMenuClick<juce::TextButton> panicBtn_{ "PANIC" };
    juce::Rectangle<float> meterRect_{ 1756.0f, 7.0f, 74.0f, 20.0f };

    // Deep Edit drawer controls
    std::array<suite::NoMenuClick<juce::TextButton>, 6> deepTabBtns_;
    suite::NoMenuClick<juce::TextButton> randomBtn_{ "RANDOM" };
    suite::NoMenuClick<juce::TextButton> initBtn_{ "INIT" };
    std::vector<DeepCard> deepCards_;

    // Interactive panel drag state
    int hoverKnob_ = -1;
    int hoverUnisonKnob_ = -1;
    bool hoverUnisonOn_ = false;
    bool hoverUnisonModel_ = false;
    int hoverSwitch_ = -1;
    int hoverRegion_ = 0;
    int dragKnob_ = -1;
    int dragUnisonKnob_ = -1;
    const char* activePrimaryId_ = nullptr;
    const char* activeSecondaryId_ = nullptr;
    float dragKnobStartY_ = 0.0f;
    float dragKnobStartNorm_ = 0.0f;
    bool knobGestureOpen_ = false;
    int pressedSwitch_ = -1;
    bool draggingPitch_ = false;
    bool draggingMod_ = false;
    float wheelDragStartY_ = 0.0f;
    float wheelDragStartVal_ = 0.0f;
    int mouseKeyNote_ = -1;
    std::array<float, kNumKnobs> lastKnobNorm_{};
    std::array<float, kNumUnisonKnobs> lastUnisonNorm_{};
    bool lastUnisonOn_ = false;
    int lastUnisonModel_ = -1;
    int lastLearningKnob_ = -1;
    bool lastAnyLearning_ = false;
    uint32_t lastSwitchDownMask_ = 0u;
    std::array<bool, 128> qwertyHeld_{};
    int toastTicks_ = 0;
    uint64_t lastToastSeq_ = 0u;
    uint64_t lastPatchLabelSeq_ = 0u;
    juce::String lastToast_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(VirusClassicPanel)
};

} // namespace virusclassic::ui
