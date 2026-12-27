/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-VirusClassic) */
#pragma once

#include "PluginProcessor.h"
#include "suite/ExtendedSettingsDialog.h"
#include "suite/PatchBrowserComponent.h"
#include "ui/VirusClassicPanel.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <cstdint>
#include <memory>

class OpenAMVirusClassicEditor final : public juce::AudioProcessorEditor,
                                       public juce::FileDragAndDropTarget {
public:
    static constexpr int kFooterH = 20;

    explicit OpenAMVirusClassicEditor(OpenAMVirusClassicProcessor& processor);
    ~OpenAMVirusClassicEditor() override;

    virusclassic::ui::VirusClassicPanel& panel() noexcept { return panel_; }
    void setBrowserOverlayVisible(bool show);
    void setSettingsOverlayVisible(bool show);

    void paint(juce::Graphics& g) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;
    bool keyStateChanged(bool isKeyDown) override;
    void focusLost(FocusChangeType cause) override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;

private:
    virusclassic::ui::VirusClassicPanel::Callbacks makePanelCallbacks();
    void applyAspectAndResizeLimits(float logW, float logH);
    void updateWindowAspect();
    void applyUiPreferences(const suite::ExtendedSettings& s);
    void promptLoadRomFile();
    void promptLoadRomPair();
    void promptImportSyx();
    void promptExportSyx();
    void promptExportZip();
    void stopAuditionAndPerformance();
    void togglePatchBrowser();
    void toggleSettingsDialog();

    OpenAMVirusClassicProcessor& processor_;
    virusclassic::ui::VirusClassicPanel panel_;
    std::unique_ptr<suite::PatchBrowserComponent> patchBrowser_;
    std::unique_ptr<suite::ExtendedSettingsDialog> settingsDialog_;
    std::unique_ptr<juce::FileChooser> fileChooser_;
    std::unique_ptr<juce::TooltipWindow> tooltipWindow_;
    std::array<uint8_t, 256> clipboardPatch_{};
    uint64_t auditionGen_ = 0;
    bool auditionActive_ = false;
    bool hasClipboardPatch_ = false;
    bool qwertyEnabled_ = false;
    bool suppressingSizeSave_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenAMVirusClassicEditor)
};
