/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-VirusClassic) */
#include "PluginEditor.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr float kDefaultScale = 1440.0f / virusclassic::ui::kBaseW;

bool isModalOrTextFocused() {
    if (juce::Component::getCurrentlyModalComponent() != nullptr)
        return true;
    auto* focused = juce::Component::getCurrentlyFocusedComponent();
    return focused != nullptr && dynamic_cast<juce::TextEditor*>(focused) != nullptr;
}

juce::Point<int> clampSizeToDisplay(int w, double aspect,
                                    int minW, int minH, int maxW, int maxH) {
    int limW = maxW;
    int limH = maxH;
    if (const auto* disp = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()) {
        const auto area = disp->userArea;
        if (area.getWidth() > 0 && area.getHeight() > 0) {
            limW = std::min(limW, std::max(minW, juce::roundToInt(double(area.getWidth()) * 0.94)));
            limH = std::min(limH, std::max(minH, juce::roundToInt(double(area.getHeight()) * 0.92)));
        }
    }
    int outW = std::clamp(w, minW, limW);
    int outH = juce::roundToInt(double(outW) / aspect);
    if (outH > limH) {
        outH = limH;
        outW = std::clamp(juce::roundToInt(double(outH) * aspect), minW, limW);
    }
    return { outW, std::clamp(outH, minH, limH) };
}

} // namespace

OpenAMVirusClassicEditor::OpenAMVirusClassicEditor(OpenAMVirusClassicProcessor& processor)
    : AudioProcessorEditor(&processor),
      processor_(processor),
      panel_(processor, makePanelCallbacks()) {
    setTitle("OpenAM-VirusClassic");
    setDescription("Hardware-emulated Virus Classic Keyboard (OS 4.90 Build 061)");
    setWantsKeyboardFocus(true);
    setOpaque(true);

    addAndMakeVisible(panel_);
    applyUiPreferences(processor_.getExtendedSettings());

    setResizable(true, true);
    const float logW = virusclassic::ui::kBaseW;
    const float logH = static_cast<float>(panel_.desiredLogicalHeight() + kFooterH);
    const int minW = juce::roundToInt(logW * 0.50f);
    const int minH = juce::roundToInt(logH * 0.50f);
    const int maxW = juce::roundToInt(logW * 1.50f);
    const int maxH = juce::roundToInt(logH * 1.50f);
    applyAspectAndResizeLimits(logW, logH);

    const int savedW = processor_.savedEditorWidth();
    const int savedH = processor_.savedEditorHeight();
    const int wantW = (savedW >= minW && savedH >= minH) ? savedW : juce::roundToInt(logW * kDefaultScale);
    const auto initSize = clampSizeToDisplay(wantW, double(logW) / double(logH), minW, minH, maxW, maxH);
    suppressingSizeSave_ = true;
    setSize(initSize.x, initSize.y);
    suppressingSizeSave_ = false;
}

OpenAMVirusClassicEditor::~OpenAMVirusClassicEditor() {
    juce::PopupMenu::dismissAllActiveMenus();
    stopAuditionAndPerformance();
    tooltipWindow_.reset();
    fileChooser_.reset();
    patchBrowser_.reset();
    settingsDialog_.reset();
}

void OpenAMVirusClassicEditor::stopAuditionAndPerformance() {
    ++auditionGen_;
    if (auditionActive_) {
        auditionActive_ = false;
        processor_.sendUiNoteOff(48, 0);
        processor_.sendUiNoteOff(55, 0);
        processor_.sendUiNoteOff(60, 0);
    }
    panel_.releaseAllPerformanceInputs();
    if (std::abs(processor_.pitchBendNow.load(std::memory_order_relaxed)) > 1e-5f)
        processor_.sendUiPitchWheel(0.0f, 0);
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
    qwertyEnabled_ = s.qwertyCaptureEnabled;
    if (!qwertyEnabled_)
        panel_.syncQwertyKeys([](int) { return false; }, {});
    panel_.setScrollWheelEnabled(s.scrollWheelEnabled);
    panel_.setReducedMotion(s.reducedMotion);
    if (s.tooltipsEnabled && tooltipWindow_ == nullptr)
        tooltipWindow_ = std::make_unique<juce::TooltipWindow>(this, 520);
    if (!s.tooltipsEnabled)
        tooltipWindow_.reset();
    const auto theme = suite::ToolbarTheme::forTheme(s.theme, virusclassic::ui::Palette::kRedLit);
    if (patchBrowser_ != nullptr)
        patchBrowser_->setTheme(theme);
    if (settingsDialog_ != nullptr)
        settingsDialog_->setTheme(theme);
}

void OpenAMVirusClassicEditor::applyAspectAndResizeLimits(float logW, float logH) {
    if (auto* constrainer = getConstrainer())
        constrainer->setFixedAspectRatio(double(logW) / double(logH));
    setResizeLimits(juce::roundToInt(logW * 0.50f), juce::roundToInt(logH * 0.50f),
                    juce::roundToInt(logW * 1.50f), juce::roundToInt(logH * 1.50f));
}

void OpenAMVirusClassicEditor::updateWindowAspect() {
    const float logW = virusclassic::ui::kBaseW;
    const float logH = static_cast<float>(panel_.desiredLogicalHeight() + kFooterH);
    // Capture current user scale before setResizeLimits clamps an uninitialized 0x0 editor
    const float scale = (getWidth() > 200) ? (float(getWidth()) / logW) : kDefaultScale;
    applyAspectAndResizeLimits(logW, logH);
    const int minW = juce::roundToInt(logW * 0.50f);
    const int minH = juce::roundToInt(logH * 0.50f);
    const int maxW = juce::roundToInt(logW * 1.50f);
    const int maxH = juce::roundToInt(logH * 1.50f);
    const auto sz = clampSizeToDisplay(juce::roundToInt(logW * scale), double(logW) / double(logH),
                                       minW, minH, maxW, maxH);
    setSize(sz.x, sz.y);
}

void OpenAMVirusClassicEditor::paint(juce::Graphics& g) {
    g.fillAll(juce::Colour(0xFF0E0F13u));
    const auto footer = getLocalBounds().removeFromBottom(kFooterH);
    g.setColour(virusclassic::ui::Palette::kTopBarBg);
    g.fillRect(footer);
    g.setColour(virusclassic::ui::Palette::kTopBarBorder);
    g.fillRect(footer.getX(), footer.getY(), footer.getWidth(), 1);
    if (processor_.midiCc().isLearning()) {
        g.setColour(juce::Colour(0xFFFFB347u));
        g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
        g.drawText("MIDI LEARN: " + processor_.midiCc().learningDisplayName()
                       + " - move any MIDI CC (Esc or click banner to cancel)",
                   footer.reduced(10, 1).withTrimmedRight(80),
                   juce::Justification::centredLeft, true);
    }
    g.setColour(virusclassic::ui::Palette::kInkSoft.withAlpha(0.68f));
    g.setFont(juce::FontOptions(11.5f));
    g.drawText("v" JucePlugin_VersionString,
               footer.reduced(8, 1).withTrimmedRight(18),
               juce::Justification::centredRight, false);
}

void OpenAMVirusClassicEditor::resized() {
    const int w = getWidth();
    const int h = getHeight();
    if (w <= 0 || h <= 0)
        return;
    const int logW = static_cast<int>(virusclassic::ui::kBaseW);
    const int logH = panel_.desiredLogicalHeight();
    const auto content = getLocalBounds().withTrimmedBottom(kFooterH);
    const int contentH = std::max(1, content.getHeight());
    if (!suppressingSizeSave_ &&
        panel_.drawerMode() == virusclassic::ui::VirusClassicPanel::DrawerMode::None &&
        w >= 920 && h >= 380)
        processor_.setSavedEditorSize(w, h);

    panel_.setBounds(0, 0, logW, logH);
    panel_.setTransform(juce::AffineTransform::scale(float(w) / float(logW), float(contentH) / float(logH)));

    const int topPx = juce::roundToInt(virusclassic::ui::kTopBarH * (float(contentH) / float(logH)));
    const auto overlay = juce::Rectangle<int>(0, topPx, w, std::max(120, contentH - topPx)).reduced(18, 14);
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
    const juce::Component::SafePointer<OpenAMVirusClassicEditor> safe(this);
    fileChooser_->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safe](const juce::FileChooser& fc) {
            if (safe == nullptr)
                return;
            const auto f = fc.getResult();
            if (!f.existsAsFile())
                return;
            safe->processor_.loadRomFromFile(f);
            safe->panel_.refreshFromProcessor();
            if (safe->patchBrowser_ != nullptr) safe->patchBrowser_->reload();
            if (safe->settingsDialog_ != nullptr) safe->settingsDialog_->refreshLiveStatus();
        });
}

void OpenAMVirusClassicEditor::promptLoadRomPair() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Select BOTH Virus Classic .mid ROM files (first + second)", juce::File(), "*.mid");
    const juce::Component::SafePointer<OpenAMVirusClassicEditor> safe(this);
    fileChooser_->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
            | juce::FileBrowserComponent::canSelectMultipleItems,
        [safe](const juce::FileChooser& fc) {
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
            safe->processor_.loadRomFromMidPair(first, second);
            safe->panel_.refreshFromProcessor();
            if (safe->patchBrowser_ != nullptr) safe->patchBrowser_->reload();
            if (safe->settingsDialog_ != nullptr) safe->settingsDialog_->refreshLiveStatus();
        });
}

void OpenAMVirusClassicEditor::promptImportSyx() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Import Virus Classic SysEx (.syx)", juce::File(), "*.syx");
    const juce::Component::SafePointer<OpenAMVirusClassicEditor> safe(this);
    fileChooser_->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safe](const juce::FileChooser& fc) {
            if (safe == nullptr)
                return;
            const auto f = fc.getResult();
            if (!f.existsAsFile() || !safe->processor_.importSysexFile(f))
                return;
            safe->panel_.refreshFromProcessor();
            if (safe->patchBrowser_ != nullptr) safe->patchBrowser_->reload();
        });
}

void OpenAMVirusClassicEditor::promptExportSyx() {
    const bool isMulti = (processor_.captureUiSnapshot(false).currentBank == 8);
    fileChooser_ = std::make_unique<juce::FileChooser>(
        isMulti ? "Export Current Multi Patch (.syx)" : "Export Current Single Patch (.syx)",
        juce::File(), "*.syx");
    const juce::Component::SafePointer<OpenAMVirusClassicEditor> safe(this);
    fileChooser_->launchAsync(
        juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
        [safe, isMulti](const juce::FileChooser& fc) {
            if (safe == nullptr)
                return;
            auto dest = fc.getResult();
            if (dest == juce::File())
                return;
            if (!dest.hasFileExtension(".syx"))
                dest = dest.withFileExtension(".syx");
            const bool ok = isMulti ? safe->processor_.exportCurrentMultiSysex(dest)
                                    : safe->processor_.exportCurrentSingleSysex(dest);
            if (ok)
                safe->processor_.setStatusToast("Exported " + dest.getFileName());
        });
}

void OpenAMVirusClassicEditor::promptExportZip() {
    const auto selBank = (patchBrowser_ != nullptr) ? patchBrowser_->selectedBankId() : juce::String();
    const juce::String safeLeaf = selBank.startsWith("user_")
        ? juce::File::createLegalFileName(selBank.substring(5)).trim()
        : juce::String();
    const juce::String defaultName = safeLeaf.isNotEmpty() ? (safeLeaf + ".zip") : "virusclassic-bank.zip";
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Export Current Patch Bank (.zip)",
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
            .getChildFile(defaultName),
        "*.zip");
    const auto safe = juce::Component::SafePointer<OpenAMVirusClassicEditor>(this);
    fileChooser_->launchAsync(
        juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
        [safe, selBank](const juce::FileChooser& fc) {
            if (safe == nullptr)
                return;
            auto dest = fc.getResult();
            if (dest == juce::File())
                return;
            if (!dest.hasFileExtension(".zip"))
                dest = dest.withFileExtension(".zip");
            (void)safe->processor_.exportPatchPackZip(dest, selBank);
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
        cb.onLoadPatch = [this](const suite::PatchRecord& r) {
            processor_.loadPatchRecord(r);
            panel_.refreshFromProcessor();
        };
        cb.onAutoAudition = [this]() {
            const uint64_t gen = ++auditionGen_;
            if (auditionActive_) {
                processor_.sendUiNoteOff(48, 0);
                processor_.sendUiNoteOff(55, 0);
                processor_.sendUiNoteOff(60, 0);
            }
            processor_.sendUiNoteOn(48, 96, 0);
            processor_.sendUiNoteOn(55, 92, 0);
            processor_.sendUiNoteOn(60, 96, 0);
            auditionActive_ = true;
            const juce::Component::SafePointer<OpenAMVirusClassicEditor> safe(this);
            juce::Timer::callAfterDelay(300, [safe, gen]() {
                if (safe == nullptr || safe->auditionGen_ != gen)
                    return;
                safe->auditionActive_ = false;
                safe->processor_.sendUiNoteOff(48, 0);
                safe->processor_.sendUiNoteOff(55, 0);
                safe->processor_.sendUiNoteOff(60, 0);
            });
        };
        cb.onStopAudition = [this]() {
            stopAuditionAndPerformance();
            processor_.uiPanic();
        };
        cb.onSavePatch = [this](const juce::String& name, const juce::String& cat) {
            const auto selBank = (patchBrowser_ != nullptr) ? patchBrowser_->selectedBankId() : juce::String();
            const auto bankId = selBank.startsWith("user_") ? selBank : juce::String("user_User");
            if (!processor_.saveCurrentPatchToUserBank(name, cat, bankId))
                return;
            panel_.refreshFromProcessor();
            if (patchBrowser_ != nullptr) patchBrowser_->reload();
        };
        cb.onSavePatchAs = cb.onSavePatch;
        cb.onRevertPatch = [this]() { processor_.revertCurrentPatch(); };
        cb.onInitPatch = [this]() { processor_.triggerInitSound(); };
        cb.onMutatePatch = [this](float amt) { processor_.mutatePatch(amt); };
        cb.onCopyPatch = [this]() {
            hasClipboardPatch_ = processor_.exportSingleDumpBytes(clipboardPatch_);
            if (hasClipboardPatch_)
                processor_.setStatusToast("Copied patch to clipboard");
        };
        cb.onPastePatch = [this]() {
            if (!hasClipboardPatch_)
                return;
            if (!processor_.applySingleDumpBytes(clipboardPatch_.data(), true)) {
                processor_.setStatusToast("Paste failed: SysEx queue busy");
                return;
            }
            processor_.setStatusToast("Pasted patch (locked params preserved)");
        };
        cb.onImportFiles = [this]() { promptImportSyx(); };
        cb.onExportSyx = [this]() { promptExportSyx(); };
        cb.onExportZip = [this]() { promptExportZip(); };
        cb.onCreateUserBank = [this](const juce::String& name) { processor_.createUserPatchBank(name); };
        cb.onRenameUserBank = [this](const juce::String& bankId, const juce::String& newName) {
            processor_.renameUserPatchBank(bankId, newName);
        };
        cb.onDuplicateUserBank = [this](const juce::String& bankId) { processor_.duplicateUserPatchBank(bankId); };
        cb.onDeleteUserBank = [this](const juce::String& bankId) { processor_.deleteUserPatchBank(bankId); };
        cb.onRescan = [this]() { processor_.rebuildPatchManagerBanks(); };
        cb.onClose = [this]() {
            stopAuditionAndPerformance();
            grabKeyboardFocus();
            resized();
        };

        patchBrowser_ = std::make_unique<suite::PatchBrowserComponent>(processor_.patchManager(), std::move(cb));
        patchBrowser_->setNativeCategories(
            {"Off", "Lead", "Bass", "Pad", "Decay", "Pluck", "Acid", "Classic",
             "Arpeggiator", "Effects", "Drums", "Percussion", "Input", "Vocoder",
             "Favourites 1", "Favourites 2", "Favourites 3"},
            0);
        patchBrowser_->setTheme(suite::ToolbarTheme::forTheme(
            processor_.getExtendedSettings().theme, virusclassic::ui::Palette::kRedLit));
        addChildComponent(*patchBrowser_);
    }
    const bool show = !patchBrowser_->isVisible();
    if (show) {
        panel_.releaseAllPerformanceInputs();
        processor_.rebuildPatchManagerBanks();
        patchBrowser_->reload();
    }
    if (!show)
        stopAuditionAndPerformance();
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
        cb.onOpenUserBanksFolder = [this]() {
            const auto dir = processor_.getUserBanksRoot();
            if (dir == juce::File())
                return;
            if (dir.isDirectory() || dir.createDirectory().wasOk()) {
                dir.revealToUser();
                return;
            }
            const auto parent = dir.getParentDirectory();
            if (parent.isDirectory())
                parent.revealToUser();
        };
        cb.onRescanUserBanks = [this]() {
            processor_.rebuildPatchManagerBanks();
            if (patchBrowser_ != nullptr) patchBrowser_->reload();
            processor_.setStatusToast("Rescanned user .syx banks");
        };
        cb.onSaveCcProfile = [this](const juce::File& f) { processor_.midiCc().saveProfile(f); };
        cb.onLoadCcProfile = [this](const juce::File& f) { processor_.midiCc().loadProfile(f); };
        cb.onZoomPresetSelected = [this](float scale) {
            const float logW = virusclassic::ui::kBaseW;
            const float logH = static_cast<float>(panel_.desiredLogicalHeight() + kFooterH);
            const float eff = (scale <= 0.0f) ? kDefaultScale : std::clamp(scale, 0.50f, 1.50f);
            const auto sz = clampSizeToDisplay(juce::roundToInt(logW * eff), double(logW) / double(logH),
                                               juce::roundToInt(logW * 0.50f), juce::roundToInt(logH * 0.50f),
                                               juce::roundToInt(logW * 1.50f), juce::roundToInt(logH * 1.50f));
            setSize(sz.x, sz.y);
        };
        cb.getLivePdcSamples = [this]() { return processor_.getLatencySamples(); };
        cb.getRomSummary = [this]() { return processor_.getRomSummary(); };
        cb.onLoadCustomRom = [this]() { promptLoadRomFile(); };
        cb.onClose = [this]() { grabKeyboardFocus(); resized(); };

        const auto settings = processor_.getExtendedSettings();
        settingsDialog_ = std::make_unique<suite::ExtendedSettingsDialog>(
            settings, &processor_.midiCc(), &processor_.mtsClient(),
            processor_.buildParamChoices(), std::move(cb), "OpenAM-VirusClassic");
        settingsDialog_->setTheme(suite::ToolbarTheme::forTheme(
            settings.theme, virusclassic::ui::Palette::kRedLit));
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
    if (juce::Component::getCurrentlyModalComponent() != nullptr)
        return false;
    const bool overlayOpen = (patchBrowser_ != nullptr && patchBrowser_->isVisible()) ||
                             (settingsDialog_ != nullptr && settingsDialog_->isVisible());
    if (key == juce::KeyPress::escapeKey) {
        if (processor_.midiCc().isLearning()) {
            processor_.midiCc().cancelLearn();
            return true;
        }
        stopAuditionAndPerformance();
        if (patchBrowser_ != nullptr && patchBrowser_->isVisible()) {
            patchBrowser_->setVisible(false);
            return true;
        }
        if (settingsDialog_ != nullptr && settingsDialog_->isVisible()) {
            settingsDialog_->setVisible(false);
            return true;
        }
        processor_.uiPanic();
        return true;
    }
    if (isModalOrTextFocused() || overlayOpen)
        return false;
    const auto mods = key.getModifiers();
    const int code = key.getKeyCode();
    if (mods.isCommandDown() && !mods.isAltDown() && (code == 'Z' || code == 'z')) {
        if (mods.isShiftDown())
            return processor_.performRedo();
        return processor_.performUndo();
    }
    if (qwertyEnabled_ && !mods.isCommandDown() && !mods.isCtrlDown() && !mods.isAltDown()) {
        const int ch = (code >= 'a' && code <= 'z') ? (code - ('a' - 'A')) : code;
        static constexpr const char kQwertyChars[] = "ZSXDCVGBHNJMQ2W3ER5T6Y7UI";
        if (ch > 0 && ch < 128 && std::strchr(kQwertyChars, static_cast<char>(ch)) != nullptr) {
            panel_.syncQwertyKeys([](int kc) { return juce::KeyPress::isKeyCurrentlyDown(kc); }, mods);
            return true;
        }
    }
    return false;
}

bool OpenAMVirusClassicEditor::keyStateChanged(bool) {
    if (!qwertyEnabled_)
        return false;
    const bool blocked = isModalOrTextFocused() ||
                         (patchBrowser_ != nullptr && patchBrowser_->isVisible()) ||
                         (settingsDialog_ != nullptr && settingsDialog_->isVisible());
    const auto mods = blocked
        ? juce::ModifierKeys(juce::ModifierKeys::commandModifier)
        : juce::ModifierKeys::getCurrentModifiersRealtime();
    return panel_.syncQwertyKeys(
        [](int kc) { return juce::KeyPress::isKeyCurrentlyDown(kc); }, mods);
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
