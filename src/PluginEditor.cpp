/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-VirusClassic) */
#include "PluginEditor.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr float kDefaultScale = 1440.0f / virusclassic::ui::kBaseW;

bool isTextEditorFocused() {
    auto* focused = juce::Component::getCurrentlyFocusedComponent();
    return focused != nullptr && dynamic_cast<juce::TextEditor*>(focused) != nullptr;
}

} // namespace

OpenAMVirusClassicEditor::OpenAMVirusClassicEditor(OpenAMVirusClassicProcessor& processor)
    : AudioProcessorEditor(&processor),
      processor_(processor),
      panel_(processor, makePanelCallbacks()) {
    setTitle("OpenAM-VirusClassic");
    setDescription("Hardware-emulated Access Virus Classic Keyboard (OS 4.90 Build 061)");
    setWantsKeyboardFocus(true);
    setOpaque(true);

    addAndMakeVisible(panel_);
    applyUiPreferences(processor_.getExtendedSettings());

    setResizable(true, true);
    const int savedW = processor_.savedEditorWidth();
    const int savedH = processor_.savedEditorHeight();
    updateWindowAspect();
    if (savedW >= 920 && savedH >= 380) {
        const double aspect = double(virusclassic::ui::kBaseW) / double(panel_.desiredLogicalHeight());
        const int alignedH = juce::roundToInt(double(savedW) / aspect);
        setSize(savedW, alignedH);
    }
}

OpenAMVirusClassicEditor::~OpenAMVirusClassicEditor() {
    juce::PopupMenu::dismissAllActiveMenus();
    panel_.releaseAllPerformanceInputs();
    fileChooser_.reset();
    patchBrowser_.reset();
    settingsDialog_.reset();
}

virusclassic::ui::VirusClassicPanel::Callbacks OpenAMVirusClassicEditor::makePanelCallbacks() {
    virusclassic::ui::VirusClassicPanel::Callbacks cb;
    cb.onOpenBrowser   = [this]() { togglePatchBrowser(); };
    cb.onOpenSettings  = [this]() { toggleSettingsDialog(); };
    cb.onLoadRomFile   = [this]() { promptLoadRomFile(); };
    cb.onLoadRomPair   = [this]() { promptLoadRomPair(); };
    cb.onImportSyx     = [this]() { promptImportSyx(); };
    cb.onExportSyx     = [this]() { promptExportSyx(); };
    cb.onLayoutChanged = [this]() { updateWindowAspect(); };
    return cb;
}

void OpenAMVirusClassicEditor::applyUiPreferences(const suite::ExtendedSettings& s) {
    qwertyEnabled_ = true; // Mandatory keyboard focus for QWERTY playback & Esc panic
    panel_.setScrollWheelEnabled(s.scrollWheelEnabled);
    panel_.setReducedMotion(s.reducedMotion);
    tooltipWindow_.setMillisecondsBeforeTipAppears(s.tooltipsEnabled ? 520 : 600000);
    const auto theme = suite::ToolbarTheme::forTheme(s.theme, virusclassic::ui::Palette::kRedLit);
    if (patchBrowser_ != nullptr)
        patchBrowser_->setTheme(theme);
    if (settingsDialog_ != nullptr)
        settingsDialog_->setTheme(theme);
}

void OpenAMVirusClassicEditor::updateWindowAspect() {
    const float logW = virusclassic::ui::kBaseW;
    const float logH = static_cast<float>(panel_.desiredLogicalHeight());
    // Capture current user scale before setResizeLimits clamps an uninitialized 0x0 editor
    const float scale = (getWidth() > 200) ? (float(getWidth()) / logW) : kDefaultScale;
    getConstrainer()->setFixedAspectRatio(double(logW) / double(logH));
    setResizeLimits(juce::roundToInt(logW * 0.50f), juce::roundToInt(logH * 0.50f),
                    juce::roundToInt(logW * 1.50f), juce::roundToInt(logH * 1.50f));
    setSize(juce::roundToInt(logW * scale), juce::roundToInt(logH * scale));
}

void OpenAMVirusClassicEditor::paint(juce::Graphics& g) {
    g.fillAll(juce::Colour(0xFF0E0F13u));
}

void OpenAMVirusClassicEditor::resized() {
    const int w = getWidth();
    const int h = getHeight();
    if (w <= 0 || h <= 0)
        return;
    const int logW = static_cast<int>(virusclassic::ui::kBaseW);
    const int logH = panel_.desiredLogicalHeight();
    if (panel_.drawerMode() == virusclassic::ui::VirusClassicPanel::DrawerMode::None && w >= 920 && h >= 380)
        processor_.setSavedEditorSize(w, h);

    panel_.setBounds(0, 0, logW, logH);
    panel_.setTransform(juce::AffineTransform::scale(float(w) / float(logW), float(h) / float(logH)));

    const int topPx = juce::roundToInt(virusclassic::ui::kTopBarH * (float(h) / float(logH)));
    const auto overlay = juce::Rectangle<int>(0, topPx, w, std::max(120, h - topPx)).reduced(18, 14);
    if (patchBrowser_ != nullptr)
        patchBrowser_->setBounds(overlay);
    if (settingsDialog_ != nullptr)
        settingsDialog_->setBounds(overlay);

    if (resizableCorner != nullptr) {
        resizableCorner->setBounds(w - 10, h - 10, 10, 10);
        resizableCorner->setAlpha(0.32f);
    }
}

void OpenAMVirusClassicEditor::promptLoadRomFile() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Select Virus Classic / Virus B OS 4.90 ROM (.zip, .mid, .bin)", juce::File(), "*.zip;*.mid;*.bin");
    fileChooser_->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this, safe = juce::Component::SafePointer<OpenAMVirusClassicEditor>(this)](const juce::FileChooser& fc) {
            if (safe == nullptr)
                return;
            const auto f = fc.getResult();
            if (f.existsAsFile()) {
                processor_.loadRomFromFile(f);
                panel_.refreshFromProcessor();
                if (patchBrowser_ != nullptr) patchBrowser_->reload();
                if (settingsDialog_ != nullptr) settingsDialog_->refreshLiveStatus();
            }
        });
}

void OpenAMVirusClassicEditor::promptLoadRomPair() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Select BOTH Virus Classic .mid ROM files (first + second)", juce::File(), "*.mid");
    fileChooser_->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
            | juce::FileBrowserComponent::canSelectMultipleItems,
        [this, safe = juce::Component::SafePointer<OpenAMVirusClassicEditor>(this)](const juce::FileChooser& fc) {
            if (safe == nullptr)
                return;
            const auto files = fc.getResults();
            if (files.size() < 2)
                return;
            juce::File first = files[0];
            juce::File second = files[1];
            if (second.getFileName().toLowerCase().contains("first") ||
                first.getFileName().toLowerCase().contains("second")) {
                std::swap(first, second);
            }
            processor_.loadRomFromMidPair(first, second);
            panel_.refreshFromProcessor();
            if (patchBrowser_ != nullptr) patchBrowser_->reload();
            if (settingsDialog_ != nullptr) settingsDialog_->refreshLiveStatus();
        });
}

void OpenAMVirusClassicEditor::promptImportSyx() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Import Access Virus Classic SysEx (.syx)", juce::File(), "*.syx");
    fileChooser_->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this, safe = juce::Component::SafePointer<OpenAMVirusClassicEditor>(this)](const juce::FileChooser& fc) {
            if (safe == nullptr)
                return;
            const auto f = fc.getResult();
            if (f.existsAsFile()) {
                processor_.importSysexFile(f);
                panel_.refreshFromProcessor();
                if (patchBrowser_ != nullptr) patchBrowser_->reload();
            }
        });
}

void OpenAMVirusClassicEditor::promptExportSyx() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Export Current Single Patch (.syx)", juce::File(), "*.syx");
    fileChooser_->launchAsync(
        juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
        [this, safe = juce::Component::SafePointer<OpenAMVirusClassicEditor>(this)](const juce::FileChooser& fc) {
            if (safe == nullptr)
                return;
            auto dest = fc.getResult();
            if (dest == juce::File())
                return;
            if (!dest.hasFileExtension(".syx"))
                dest = dest.withFileExtension(".syx");
            if (processor_.exportCurrentSingleSysex(dest))
                processor_.setStatusToast("Exported " + dest.getFileName());
        });
}

void OpenAMVirusClassicEditor::setBrowserOverlayVisible(bool show) {
    const bool visible = (patchBrowser_ != nullptr && patchBrowser_->isVisible());
    if (show != visible)
        togglePatchBrowser();
}

void OpenAMVirusClassicEditor::setSettingsOverlayVisible(bool show) {
    const bool visible = (settingsDialog_ != nullptr && settingsDialog_->isVisible());
    if (show != visible)
        toggleSettingsDialog();
}

void OpenAMVirusClassicEditor::togglePatchBrowser() {
    if (settingsDialog_ != nullptr)
        settingsDialog_->setVisible(false);
    if (patchBrowser_ == nullptr) {
        suite::PatchBrowserComponent::Callbacks cb;
        cb.onLoadPatch = [this](const suite::PatchRecord& r) { processor_.loadPatchRecord(r); };
        cb.onAutoAudition = [this]() {
            processor_.sendUiNoteOn(48, 96, 0);
            processor_.sendUiNoteOn(55, 92, 0);
            processor_.sendUiNoteOn(60, 96, 0);
            const juce::Component::SafePointer<OpenAMVirusClassicEditor> safe(this);
            juce::Timer::callAfterDelay(300, [safe]() {
                if (safe == nullptr)
                    return;
                safe->processor_.sendUiNoteOff(48, 0);
                safe->processor_.sendUiNoteOff(55, 0);
                safe->processor_.sendUiNoteOff(60, 0);
            });
        };
        cb.onStopAudition = [this]() { processor_.uiPanic(); };
        cb.onSavePatch = [this](const juce::String& name, const juce::String& cat) {
            processor_.saveCurrentPatchToUser(name, cat);
            if (patchBrowser_ != nullptr) patchBrowser_->reload();
        };
        cb.onSavePatchAs = cb.onSavePatch;
        cb.onRevertPatch = [this]() { processor_.revertCurrentPatch(); };
        cb.onInitPatch = [this]() { processor_.triggerInitSound(); };
        cb.onMutatePatch = [this](float) { processor_.triggerRandomSound(); };
        cb.onCopyPatch = [this]() {
            hasClipboardPatch_ = processor_.exportSingleDumpBytes(clipboardPatch_);
            processor_.setStatusToast("Copied patch to clipboard");
        };
        cb.onPastePatch = [this]() {
            if (!hasClipboardPatch_)
                return;
            processor_.applySingleDumpBytes(clipboardPatch_.data(), true);
            processor_.setStatusToast("Pasted patch (locked params preserved)");
        };
        cb.onImportFiles = [this]() { promptImportSyx(); };
        cb.onExportSyx = [this]() { promptExportSyx(); };
        cb.onClose = [this]() { grabKeyboardFocus(); resized(); };

        patchBrowser_ = std::make_unique<suite::PatchBrowserComponent>(processor_.patchManager(), std::move(cb));
        patchBrowser_->setTheme(suite::ToolbarTheme::forTheme(
            processor_.getExtendedSettings().theme, virusclassic::ui::Palette::kRedLit));
        addChildComponent(*patchBrowser_);
    }
    const bool show = !patchBrowser_->isVisible();
    if (show) {
        processor_.rebuildPatchManagerBanks();
        patchBrowser_->reload();
    }
    patchBrowser_->setVisible(show);
    if (show) {
        patchBrowser_->toFront(true);
        patchBrowser_->focusSearchBox();
    }
    resized();
}

void OpenAMVirusClassicEditor::toggleSettingsDialog() {
    if (patchBrowser_ != nullptr)
        patchBrowser_->setVisible(false);
    if (settingsDialog_ == nullptr) {
        suite::ExtendedSettingsDialog::Callbacks cb;
        cb.onSettingsChanged = [this](const suite::ExtendedSettings& s) {
            processor_.applyExtendedSettings(s);
            applyUiPreferences(s);
        };
        cb.onSaveDefaults = [this]() {
            processor_.getExtendedSettings().saveDefaults("OpenAM-VirusClassic");
            processor_.setStatusToast("Saved default settings");
        };
        cb.onSaveCcProfile = [this](const juce::File& f) { processor_.midiCc().saveProfile(f); };
        cb.onLoadCcProfile = [this](const juce::File& f) { processor_.midiCc().loadProfile(f); };
        cb.onZoomPresetSelected = [this](float scale) {
            const float eff = (scale <= 0.0f) ? kDefaultScale : std::clamp(scale, 0.50f, 1.50f);
            setSize(juce::roundToInt(virusclassic::ui::kBaseW * eff),
                    juce::roundToInt(float(panel_.desiredLogicalHeight()) * eff));
        };
        cb.getLivePdcSamples = [this]() { return processor_.getLatencySamples(); };
        cb.getRomSummary = [this]() { return processor_.getRomSummary(); };
        cb.onLoadCustomRom = [this]() { promptLoadRomFile(); };
        cb.onRestoreBundledRom = [this]() {
            processor_.restoreBundledRom();
            panel_.refreshFromProcessor();
            if (settingsDialog_ != nullptr) settingsDialog_->refreshLiveStatus();
            if (patchBrowser_ != nullptr) patchBrowser_->reload();
        };
        cb.onClose = [this]() { grabKeyboardFocus(); resized(); };

        settingsDialog_ = std::make_unique<suite::ExtendedSettingsDialog>(
            processor_.getExtendedSettings(), &processor_.midiCc(), &processor_.mtsClient(),
            processor_.buildParamChoices(), std::move(cb), "OpenAM-VirusClassic");
        settingsDialog_->setTheme(suite::ToolbarTheme::forTheme(
            processor_.getExtendedSettings().theme, virusclassic::ui::Palette::kRedLit));
        addChildComponent(*settingsDialog_);
    }
    const bool show = !settingsDialog_->isVisible();
    if (show)
        settingsDialog_->refreshLiveStatus();
    settingsDialog_->setVisible(show);
    if (show)
        settingsDialog_->toFront(true);
    resized();
}

bool OpenAMVirusClassicEditor::keyPressed(const juce::KeyPress& key) {
    if (key == juce::KeyPress::escapeKey) {
        if (patchBrowser_ != nullptr && patchBrowser_->isVisible()) {
            patchBrowser_->setVisible(false);
            return true;
        }
        if (settingsDialog_ != nullptr && settingsDialog_->isVisible()) {
            settingsDialog_->setVisible(false);
            return true;
        }
        panel_.releaseAllPerformanceInputs();
        processor_.uiPanic();
        return true;
    }
    if (key.getModifiers().isCommandDown() && (key.getKeyCode() == 'Z' || key.getKeyCode() == 'z')) {
        if (key.getModifiers().isShiftDown())
            return processor_.performRedo();
        return processor_.performUndo();
    }
    return false;
}

bool OpenAMVirusClassicEditor::keyStateChanged(bool) {
    if (!qwertyEnabled_ || isTextEditorFocused())
        return false;
    if ((patchBrowser_ != nullptr && patchBrowser_->isVisible()) ||
        (settingsDialog_ != nullptr && settingsDialog_->isVisible()))
        return false;
    return panel_.syncQwertyKeys(
        [](int kc) { return juce::KeyPress::isKeyCurrentlyDown(kc); },
        juce::ModifierKeys::getCurrentModifiersRealtime());
}

void OpenAMVirusClassicEditor::focusLost(FocusChangeType) {
    panel_.releaseAllPerformanceInputs();
}

bool OpenAMVirusClassicEditor::isInterestedInFileDrag(const juce::StringArray& files) {
    for (const auto& f : files) {
        const auto lo = f.toLowerCase();
        if (lo.endsWith(".zip") || lo.endsWith(".mid") || lo.endsWith(".bin") || lo.endsWith(".syx"))
            return true;
    }
    return false;
}

void OpenAMVirusClassicEditor::filesDropped(const juce::StringArray& files, int, int) {
    juce::Array<juce::File> mids;
    for (const auto& path : files) {
        const juce::File f(path);
        const auto lo = path.toLowerCase();
        if (lo.endsWith(".mid")) {
            mids.add(f);
            continue;
        }
        if (lo.endsWith(".zip") || lo.endsWith(".bin")) {
            processor_.loadRomFromFile(f);
            continue;
        }
        if (lo.endsWith(".syx"))
            processor_.importSysexFile(f);
    }
    if (mids.size() >= 2) {
        juce::File first = mids[0];
        juce::File second = mids[1];
        if (second.getFileName().toLowerCase().contains("first") ||
            first.getFileName().toLowerCase().contains("second"))
            std::swap(first, second);
        processor_.loadRomFromMidPair(first, second);
    }
    if (mids.size() == 1)
        processor_.loadRomFromFile(mids[0]);
    panel_.refreshFromProcessor();
    if (patchBrowser_ != nullptr) patchBrowser_->reload();
    if (settingsDialog_ != nullptr) settingsDialog_->refreshLiveStatus();
}
