/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#include "ExtendedSettings.h"
#include "MidiCcMapping.h"
#include "StandaloneAudioBridge.h"
#include "SuiteToolbar.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <functional>
#include <vector>

namespace suite
{

// Extended Settings overlay exposing only live, wired controls for OpenAM-VirusClassic:
// Tab 0: Audio / MIDI (MIDI channel/PC/sustain/out/SysEx toggles + Standalone audio/MIDI setup)
// Tab 1: Engine / Quality (Zero Latency, Limiter + Ceiling dB, Master Vol + Lock, Turbo MIDI, Live PDC)
// Tab 2: Expression / Tuning (Velocity curve, MTS-ESP live status, optional tuning file callbacks)
// Tab 3: MIDI Learn (Editable CC Mapping Table, Min/Max/Curve/Invert, Unmap/Unlock, XML Profiles)
// Tab 4: Interface (QWERTY, Scroll Wheel, Tooltips, Reduced Motion, Theme, Zoom, User Banks, ROM)
// Tab 5: Guide (Quick-Start & Shortcuts)
class ExtendedSettingsDialog final : public juce::Component
{
public:
    struct Callbacks
    {
        std::function<void(const ExtendedSettings &)> onSettingsChanged;
        std::function<void()> onSaveDefaults;
        std::function<void(const juce::File &)> onLoadScala;
        std::function<void(const juce::File &)> onLoadKbm;
        std::function<void(const juce::File &)> onLoadTun;
        std::function<void()> onResetTuning;
        std::function<void(const juce::File &)> onSaveCcProfile;
        std::function<void(const juce::File &)> onLoadCcProfile;
        std::function<void(const juce::String &profileKey)> onApplyBuiltinProfile;
        std::function<void(float scale)> onZoomPresetSelected;
        std::function<void()> onOpenUserBanksFolder;
        std::function<void()> onRescanUserBanks;
        std::function<int()> getLivePdcSamples;
        std::function<juce::String()> getRomSummary;
        std::function<void()> onLoadCustomRom;
        std::function<void()> onRestoreBundledRom;
        std::function<void()> onClose;
    };

    ExtendedSettingsDialog(ExtendedSettings initial,
                           MidiCcMapping *midiCc,
                           const MtsEspClient *mts,
                           std::vector<ParamChoiceItem> /*paramChoices*/,
                           Callbacks cb,
                           const juce::String &pluginName = "OpenAM-VirusClassic")
        : settings_(std::move(initial)),
          midiCc_(midiCc),
          mts_(mts),
          cb_(std::move(cb)),
          pluginName_(pluginName)
    {
        setTitle("Extended Settings");
        setDescription("Audio, MIDI, Engine, Expression, MIDI Learn, and Interface Settings");
        setWantsKeyboardFocus(true);

        closeBtn_.setButtonText("Close");
        closeBtn_.setTitle("Close Settings");
        closeBtn_.onClick = [this]() { closeDialog(); };
        addAndMakeVisible(closeBtn_);

        tabs_.setTabBarDepth(28);
        tabs_.addTab("Audio / MIDI", juce::Colour(0xff1e222a), buildAudioMidiTab(), true);
        tabs_.addTab("Engine / Quality", juce::Colour(0xff1e222a), buildEngineQualityTab(), true);
        tabs_.addTab("Expression / Tuning", juce::Colour(0xff1e222a), buildExpressionTuningTab(), true);
        tabs_.addTab("MIDI Learn", juce::Colour(0xff1e222a), buildLearnTab(), true);
        tabs_.addTab("Interface", juce::Colour(0xff1e222a), buildInterfaceTab(), true);
        tabs_.addTab("Guide", juce::Colour(0xff1e222a), buildGuideTab(), true);
        addAndMakeVisible(tabs_);
    }

    ~ExtendedSettingsDialog() override
    {
        juce::PopupMenu::dismissAllActiveMenus();
        fileChooser_.reset();
        tabs_.clearTabs();
    }

    void setTheme(const ToolbarTheme &t)
    {
        theme_ = t;
        repaint();
    }

    void refreshLiveStatus()
    {
        if (pdcReadoutLabel_ != nullptr && cb_.getLivePdcSamples) {
            const int smp = cb_.getLivePdcSamples();
            pdcReadoutLabel_->setText("Active DAW PDC Latency: " + juce::String(smp) + " samples",
                                      juce::dontSendNotification);
        }
        if (romSummaryLabel_ != nullptr && cb_.getRomSummary)
            romSummaryLabel_->setText(cb_.getRomSummary(), juce::dontSendNotification);
        if (mtsStatusLabel_ != nullptr)
            mtsStatusLabel_->setText(formatMtsStatus(), juce::dontSendNotification);
        if (ccTableList_ != nullptr) {
            rebuildCcRows();
        }
    }

    bool keyPressed(const juce::KeyPress &key) override
    {
        if (key == juce::KeyPress::escapeKey) {
            closeDialog();
            return true;
        }
        return false;
    }

    void paint(juce::Graphics &g) override
    {
        g.fillAll(theme_.bg.withAlpha(0.98f));
        g.setColour(theme_.border);
        g.drawRect(getLocalBounds().toFloat(), 1.5f);
        g.setColour(theme_.ink);
        g.setFont(juce::FontOptions(14.0f, juce::Font::bold));
        g.drawText(pluginName_.toUpperCase() + " — EXTENDED SETTINGS", 12, 8, 420, 24, juce::Justification::centredLeft);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced(10);
        auto top = r.removeFromTop(28);
        closeBtn_.setBounds(top.removeFromRight(68));
        r.removeFromTop(6);
        tabs_.setBounds(r);
    }

private:
    void closeDialog()
    {
        setVisible(false);
        if (cb_.onClose)
            cb_.onClose();
    }

    juce::String formatMtsStatus() const
    {
        if (mts_ != nullptr && mts_->hasMaster())
            return "ODDSound MTS-ESP: CONNECTED (" + juce::String(mts_->scaleName()) + ")";
        return "ODDSound MTS-ESP: Not active (using local tuning / 12-TET)";
    }

    void emitChange()
    {
        if (cb_.onSettingsChanged)
            cb_.onSettingsChanged(settings_);
        refreshLiveStatus();
    }

    struct CcTableModel final : public juce::ListBoxModel
    {
        ExtendedSettingsDialog *owner = nullptr;

        int getNumRows() override
        {
            return owner != nullptr ? static_cast<int>(owner->ccRows_.size()) : 0;
        }

        void paintListBoxItem(int row, juce::Graphics &g, int w, int h, bool selected) override
        {
            if (owner == nullptr || row < 0 || row >= static_cast<int>(owner->ccRows_.size()))
                return;
            const auto &m = owner->ccRows_[static_cast<size_t>(row)];
            g.fillAll(selected ? owner->theme_.accent.withAlpha(0.32f)
                               : (row % 2 == 0 ? owner->theme_.surface : owner->theme_.bg));
            g.setColour(owner->theme_.ink);
            g.setFont(juce::FontOptions(11.0f));
            const juce::String inv = m.invert ? " INV" : "";
            const juce::String line = "CC " + juce::String(m.cc) + "  ->  " + m.paramName
                + "  [" + juce::String(static_cast<int>(std::lround(m.minNorm * 100.0f)))
                + "%.." + juce::String(static_cast<int>(std::lround(m.maxNorm * 100.0f))) + "%" + inv + "]";
            g.drawText(line, 6, 0, w - 12, h, juce::Justification::centredLeft, true);
        }

        void selectedRowsChanged(int lastRow) override
        {
            if (owner != nullptr)
                owner->onCcRowSelected(lastRow);
        }
    };

    void rebuildCcRows()
    {
        if (midiCc_ == nullptr || ccTableList_ == nullptr)
            return;
        ccRows_ = midiCc_->allMappings(true);
        ccTableList_->updateContent();
        ccTableList_->repaint();
    }

    void onCcRowSelected(int row)
    {
        if (row < 0 || row >= static_cast<int>(ccRows_.size()))
            return;
        const auto &m = ccRows_[static_cast<size_t>(row)];
        if (ccMinSlider_ != nullptr) ccMinSlider_->setValue(m.minNorm, juce::dontSendNotification);
        if (ccMaxSlider_ != nullptr) ccMaxSlider_->setValue(m.maxNorm, juce::dontSendNotification);
        if (ccCurveSlider_ != nullptr) ccCurveSlider_->setValue(m.curve, juce::dontSendNotification);
        if (ccInvertBtn_ != nullptr) ccInvertBtn_->setToggleState(m.invert, juce::dontSendNotification);
    }

    juce::Component *buildAudioMidiTab()
    {
        auto *page = new OwnedPage();
        int y = 10;

        auto *chLbl = new juce::Label({}, "MIDI Input Channel:");
        chLbl->setBounds(12, y, 145, 22);
        page->addAndMakeVisible(chLbl);
        auto *chBox = new juce::ComboBox();
        chBox->addItem("Omni (All 1-16)", 1);
        for (int ch = 1; ch <= 16; ++ch)
            chBox->addItem("Channel " + juce::String(ch), ch + 1);
        chBox->setSelectedId(std::clamp(settings_.rt.midiChannelFilter, 0, 16) + 1, juce::dontSendNotification);
        chBox->setBounds(162, y, 165, 22);
        chBox->onChange = [this, chBox]() {
            const int id = chBox->getSelectedId();
            if (id <= 0)
                return;
            settings_.rt.midiChannelFilter = std::clamp(id - 1, 0, 16);
            emitChange();
        };
        page->addAndMakeVisible(chBox);
        y += 28;

        auto addToggle = [&](const juce::String &label, bool val, std::function<void(bool)> fn) {
            auto *tb = new NoMenuClick<juce::ToggleButton>(label);
            tb->setToggleState(val, juce::dontSendNotification);
            tb->setBounds(12, y, 315, 22);
            tb->onClick = [tb, fn = std::move(fn)]() { fn(tb->getToggleState()); };
            page->addAndMakeVisible(tb);
            y += 26;
        };

        addToggle("Ignore Incoming MIDI Program Changes", settings_.rt.ignoreProgramChange,
                  [this](bool v) { settings_.rt.ignoreProgramChange = v; emitChange(); });
        addToggle("Invert Sustain Pedal Polarity (CC 64)", settings_.rt.sustainInverted,
                  [this](bool v) { settings_.rt.sustainInverted = v; emitChange(); });
        addToggle("Enable MIDI Out (Keybed / Arp / Chord / CC)", settings_.rt.midiOutEnabled,
                  [this](bool v) { settings_.rt.midiOutEnabled = v; emitChange(); });
        addToggle("Enable Virus SysEx Parameter Input", settings_.rt.nrpnEnabled,
                  [this](bool v) { settings_.rt.nrpnEnabled = v; emitChange(); });

        // Right column: Standalone Audio & Multi-port MIDI Device Setup
        auto &bridge = StandaloneAudioBridge::instance();
        const int rightX = 352;
        if (auto *dm = bridge.getDeviceManager()) {
            auto *hdr = new juce::Label({}, "Standalone Audio / MIDI (RT Latency: "
                                                + juce::String(bridge.currentRoundTripLatencyMs(), 1) + " ms)");
            hdr->setBounds(rightX, 8, 390, 22);
            page->addAndMakeVisible(hdr);

            static constexpr int kBufs[6] = {32, 64, 128, 256, 512, 1024};
            for (int i = 0; i < 6; ++i) {
                auto *b = new NoMenuClick<juce::TextButton>(juce::String(kBufs[i]));
                b->setBounds(rightX + i * 48, 34, 44, 22);
                b->onClick = [sz = kBufs[i], hdr]() {
                    const auto err = StandaloneAudioBridge::instance().setBufferSizeSafe(sz);
                    hdr->setText(err.isEmpty()
                                     ? ("Standalone Audio (RT Latency: "
                                        + juce::String(StandaloneAudioBridge::instance().currentRoundTripLatencyMs(), 1) + " ms)")
                                     : ("Rolled back: " + err),
                                 juce::dontSendNotification);
                };
                page->addAndMakeVisible(b);
            }

            auto *testBtn = new NoMenuClick<juce::TextButton>("Test Sound");
            testBtn->setBounds(rightX + 294, 34, 90, 22);
            testBtn->onClick = []() { StandaloneAudioBridge::instance().triggerTestOutput(); };
            page->addAndMakeVisible(testBtn);

            auto *asioBtn = new NoMenuClick<juce::TextButton>("ASIO Control Panel");
            asioBtn->setBounds(rightX, 62, 136, 22);
            asioBtn->setEnabled(bridge.hasAsioControlPanel());
            asioBtn->onClick = []() { StandaloneAudioBridge::instance().openAsioControlPanel(); };
            page->addAndMakeVisible(asioBtn);

            auto *metroBtn = new NoMenuClick<juce::ToggleButton>("Metronome");
            metroBtn->setToggleState(bridge.isMetronomeEnabled(), juce::dontSendNotification);
            metroBtn->setBounds(rightX + 144, 62, 100, 22);
            metroBtn->onClick = [metroBtn]() {
                StandaloneAudioBridge::instance().setMetronomeEnabled(metroBtn->getToggleState());
            };
            page->addAndMakeVisible(metroBtn);

            auto *recBtn = new NoMenuClick<juce::TextButton>(bridge.isRecordingWav() ? "Stop WAV Rec" : "Rec WAV");
            recBtn->setBounds(rightX + 250, 62, 134, 22);
            recBtn->onClick = [recBtn, pname = pluginName_]() {
                auto &br = StandaloneAudioBridge::instance();
                if (br.isRecordingWav()) {
                    br.stopRecordingWav();
                    recBtn->setButtonText("Rec WAV");
                    return;
                }
                auto safeName = juce::File::createLegalFileName(pname.trim());
                if (safeName.isEmpty() || safeName == "." || safeName == "..")
                    safeName = "OpenAM-VirusClassic";
                const auto out = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                                     .getChildFile(safeName)
                                     .getChildFile("Recordings")
                                     .getChildFile(safeName + "_" + juce::Time::getCurrentTime().formatted("%Y%m%d_%H%M%S") + ".wav");
                double sr = 48000.0;
                if (auto *curDm = br.getDeviceManager()) {
                    if (auto *dev = curDm->getCurrentAudioDevice()) {
                        const double devSr = dev->getCurrentSampleRate();
                        if (devSr > 0.0)
                            sr = devSr;
                    }
                }
                if (br.startRecordingWav(out, sr, 2))
                    recBtn->setButtonText("Stop WAV Rec");
            };
            page->addAndMakeVisible(recBtn);

            auto *selector = new juce::AudioDeviceSelectorComponent(*dm, 0, 2, 1, 2, true, true, true, false);
            selector->setBounds(rightX, 90, 390, 250);
            page->addAndMakeVisible(selector);
        } else {
            auto *info = new juce::Label({}, "Audio device & buffer size are managed by your host DAW.\n"
                                             "Run OpenAM-VirusClassic Standalone for direct ASIO / WASAPI Exclusive / CoreAudio / JACK setup,\n"
                                             "multi-port MIDI I/O, built-in WAV recorder, and metronome.");
            info->setBounds(rightX, 14, 370, 90);
            page->addAndMakeVisible(info);
        }
        return page;
    }

    juce::Component *buildEngineQualityTab()
    {
        auto *page = new OwnedPage();
        int y = 10;

        auto *zl = new NoMenuClick<juce::ToggleButton>("Zero-Latency Mode (forces 0-sample limiter)");
        zl->setToggleState(settings_.rt.zeroLatencyMode, juce::dontSendNotification);
        zl->setBounds(12, y, 440, 22);
        zl->onClick = [this, zl]() {
            settings_.rt.zeroLatencyMode = zl->getToggleState();
            if (settings_.rt.zeroLatencyMode
                && settings_.rt.limiterMode == static_cast<int>(SafetyLimiter::Mode::Lookahead)) {
                settings_.rt.limiterMode = static_cast<int>(SafetyLimiter::Mode::Brickwall);
                if (limiterModeBox_ != nullptr)
                    limiterModeBox_->setSelectedId(settings_.rt.limiterMode + 1, juce::dontSendNotification);
            }
            emitChange();
        };
        page->addAndMakeVisible(zl);
        y += 28;

        auto addCombo = [&](int x, int rowY, const juce::String &label, const juce::StringArray &items,
                            int curIdx, std::function<void(int)> fn) -> juce::ComboBox * {
            auto *lbl = new juce::Label({}, label);
            lbl->setBounds(x, rowY, 160, 22);
            page->addAndMakeVisible(lbl);
            auto *cb = new juce::ComboBox();
            for (int i = 0; i < items.size(); ++i)
                cb->addItem(items[i], i + 1);
            if (!items.isEmpty())
                cb->setSelectedId(std::clamp(curIdx, 0, items.size() - 1) + 1, juce::dontSendNotification);
            cb->onChange = [cb, fn = std::move(fn)]() {
                const int id = cb->getSelectedId();
                if (id > 0)
                    fn(id - 1);
            };
            cb->setBounds(x + 164, rowY, 180, 22);
            page->addAndMakeVisible(cb);
            return cb;
        };

        auto addSlider = [&](int x, int rowY, const juce::String &label, double lo, double hi, double step,
                             double val, std::function<void(double)> fn) -> juce::Slider * {
            auto *lbl = new juce::Label({}, label);
            lbl->setBounds(x, rowY, 160, 22);
            page->addAndMakeVisible(lbl);
            auto *s = new juce::Slider(juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight);
            s->setRange(lo, hi, step);
            s->setValue(val, juce::dontSendNotification);
            s->setBounds(x + 164, rowY, 180, 22);
            s->onValueChange = [s, fn = std::move(fn)]() { fn(s->getValue()); };
            page->addAndMakeVisible(s);
            return s;
        };

        const int initLimMode = static_cast<int>(
            SafetyLimiter::effectiveMode(settings_.rt.limiterMode, settings_.rt.zeroLatencyMode));
        limiterModeBox_ = addCombo(12, y, "Safety Limiter Mode:",
                                   {"Off (Transparent)", "Soft Clip (0 smp)", "Brickwall (0 smp)", "Lookahead (64 smp)"},
                                   initLimMode, [this](int idx) {
                                       const int eff = static_cast<int>(
                                           SafetyLimiter::effectiveMode(idx, settings_.rt.zeroLatencyMode));
                                       settings_.rt.limiterMode = eff;
                                       if (eff != idx && limiterModeBox_ != nullptr)
                                           limiterModeBox_->setSelectedId(eff + 1, juce::dontSendNotification);
                                       emitChange();
                                   });
        addSlider(376, y, "Limiter Ceiling (dB):", -12.0, 0.0, 0.1, settings_.rt.limiterCeilingDb,
                  [this](double v) { settings_.rt.limiterCeilingDb = static_cast<float>(v); emitChange(); });
        y += 30;

        auto *masterVol = addSlider(12, y, "Master Volume (dB):", -60.0, 12.0, 0.1, settings_.rt.masterVolumeDb,
                                    [this](double v) { settings_.rt.masterVolumeDb = static_cast<float>(v); emitChange(); });
        masterVol->setDoubleClickReturnValue(true, 0.0);
        auto *lockMaster = new NoMenuClick<juce::ToggleButton>("Lock Master Vol & Limiter on Patch Change");
        lockMaster->setToggleState(settings_.rt.lockMasterSection, juce::dontSendNotification);
        lockMaster->setBounds(376, y, 344, 22);
        lockMaster->onClick = [this, lockMaster]() {
            settings_.rt.lockMasterSection = lockMaster->getToggleState();
            emitChange();
        };
        page->addAndMakeVisible(lockMaster);
        y += 30;

        auto *turboMidi = new NoMenuClick<juce::ToggleButton>("Turbo MIDI (vs 31.25 kbps UART)");
        turboMidi->setToggleState(settings_.rt.turboMidi, juce::dontSendNotification);
        turboMidi->setBounds(12, y, 344, 22);
        turboMidi->onClick = [this, turboMidi]() {
            settings_.rt.turboMidi = turboMidi->getToggleState();
            emitChange();
        };
        page->addAndMakeVisible(turboMidi);
        y += 30;

        pdcReadoutLabel_ = new juce::Label({}, "Active DAW PDC Latency: "
                                               + juce::String(cb_.getLivePdcSamples ? cb_.getLivePdcSamples() : 0) + " samples");
        pdcReadoutLabel_->setBounds(12, y, 420, 22);
        page->addAndMakeVisible(pdcReadoutLabel_);
        y += 32;

        auto *hwNote = new juce::Label({},
            "DSP56362 runs at native 46,875 Hz (resampled to host rate). "
            "Polyphony (24 voices), voice stealing, and analog drift are controlled by OS 4.90 firmware.");
        hwNote->setJustificationType(juce::Justification::topLeft);
        hwNote->setBounds(12, y, 700, 40);
        page->addAndMakeVisible(hwNote);

        return page;
    }

    juce::Component *buildExpressionTuningTab()
    {
        auto *page = new OwnedPage();
        int y = 10;

        auto addSlider = [&](const juce::String &lblTxt, double lo, double hi, double step, double val,
                             std::function<void(double)> fn) {
            auto *l = new juce::Label({}, lblTxt);
            l->setBounds(12, y, 160, 22);
            page->addAndMakeVisible(l);
            auto *s = new juce::Slider(juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight);
            s->setRange(lo, hi, step);
            s->setValue(val, juce::dontSendNotification);
            s->setBounds(176, y, 190, 22);
            s->onValueChange = [s, fn = std::move(fn)]() { fn(s->getValue()); };
            page->addAndMakeVisible(s);
            y += 28;
        };

        addSlider("Velocity Curve:", -1.0, 1.0, 0.05, settings_.rt.velocityCurve,
                  [this](double v) { settings_.rt.velocityCurve = static_cast<float>(v); emitChange(); });
        y += 8;

        mtsStatusLabel_ = new juce::Label({}, formatMtsStatus());
        mtsStatusLabel_->setBounds(12, y, 360, 34);
        page->addAndMakeVisible(mtsStatusLabel_);
        y += 40;

        auto *tuneNote = new juce::Label({},
            "Master tune and temperament follow OS 4.90 firmware (CTRL -> Master Tune / Pure Tuning).");
        tuneNote->setJustificationType(juce::Justification::topLeft);
        tuneNote->setBounds(12, y, 360, 44);
        page->addAndMakeVisible(tuneNote);

        const int rx = 394;
        int ry = 10;
        auto addTuneBtn = [&](const juce::String &txt, const juce::String &ext, std::function<void(const juce::File &)> fn) {
            if (!fn)
                return;
            auto *b = new NoMenuClick<juce::TextButton>(txt);
            b->setBounds(rx, ry, 210, 24);
            b->onClick = [this, ext, fn = std::move(fn)]() {
                fileChooser_ = std::make_unique<juce::FileChooser>("Select Tuning File",
                    juce::File::getSpecialLocation(juce::File::userDocumentsDirectory), ext);
                const juce::Component::SafePointer<ExtendedSettingsDialog> safe(this);
                fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                    [safe, fn](const juce::FileChooser &fc) {
                        if (safe == nullptr) return;
                        const auto f = fc.getResult();
                        if (f.existsAsFile())
                            fn(f);
                    });
            };
            page->addAndMakeVisible(b);
            ry += 30;
        };
        addTuneBtn("Load Scala Scale (.scl)...", "*.scl", cb_.onLoadScala);
        addTuneBtn("Load Keyboard Map (.kbm)...", "*.kbm", cb_.onLoadKbm);
        addTuneBtn("Load AnaMark (.tun)...", "*.tun", cb_.onLoadTun);

        if (cb_.onResetTuning) {
            auto *rstBtn = new NoMenuClick<juce::TextButton>("Reset to 12-TET (A4=440)");
            rstBtn->setBounds(rx, ry, 210, 24);
            rstBtn->onClick = [this]() { if (cb_.onResetTuning) cb_.onResetTuning(); };
            page->addAndMakeVisible(rstBtn);
        }

        return page;
    }

    juce::Component *buildLearnTab()
    {
        auto *page = new OwnedPage();

        // Left: Editable CC Mapping Table + Range/Invert/Curve + Profiles + Badges
        auto *ccHdr = new juce::Label({}, "Active MIDI CC Mappings (Right-click any control for Wiggle Learn):");
        ccHdr->setBounds(12, 8, 350, 20);
        page->addAndMakeVisible(ccHdr);

        ccModel_.owner = this;
        ccTableList_ = new juce::ListBox("CcMappings", &ccModel_);
        ccTableList_->setRowHeight(22);
        ccTableList_->setBounds(12, 30, 345, 130);
        page->addAndMakeVisible(ccTableList_);
        rebuildCcRows();

        auto applyRangeEdits = [this]() {
            if (midiCc_ == nullptr || ccTableList_ == nullptr) return;
            const int row = ccTableList_->getSelectedRow();
            if (row < 0 || row >= static_cast<int>(ccRows_.size())) return;
            midiCc_->setMappingRange(ccRows_[static_cast<size_t>(row)].paramId,
                                     static_cast<float>(ccMinSlider_->getValue()),
                                     static_cast<float>(ccMaxSlider_->getValue()),
                                     ccInvertBtn_->getToggleState(),
                                     static_cast<float>(ccCurveSlider_->getValue()));
            rebuildCcRows();
        };

        auto *minLbl = new juce::Label({}, "Min:");
        minLbl->setBounds(12, 166, 36, 20);
        page->addAndMakeVisible(minLbl);
        ccMinSlider_ = new juce::Slider(juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight);
        ccMinSlider_->setRange(0.0, 1.0, 0.01);
        ccMinSlider_->setValue(0.0, juce::dontSendNotification);
        ccMinSlider_->setBounds(48, 166, 125, 20);
        ccMinSlider_->onValueChange = applyRangeEdits;
        page->addAndMakeVisible(ccMinSlider_);

        auto *maxLbl = new juce::Label({}, "Max:");
        maxLbl->setBounds(180, 166, 36, 20);
        page->addAndMakeVisible(maxLbl);
        ccMaxSlider_ = new juce::Slider(juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight);
        ccMaxSlider_->setRange(0.0, 1.0, 0.01);
        ccMaxSlider_->setValue(1.0, juce::dontSendNotification);
        ccMaxSlider_->setBounds(216, 166, 140, 20);
        ccMaxSlider_->onValueChange = applyRangeEdits;
        page->addAndMakeVisible(ccMaxSlider_);

        auto *crvLbl = new juce::Label({}, "Crv:");
        crvLbl->setBounds(12, 192, 36, 20);
        page->addAndMakeVisible(crvLbl);
        ccCurveSlider_ = new juce::Slider(juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight);
        ccCurveSlider_->setRange(-1.0, 1.0, 0.05);
        ccCurveSlider_->setValue(0.0, juce::dontSendNotification);
        ccCurveSlider_->setBounds(48, 192, 125, 20);
        ccCurveSlider_->onValueChange = applyRangeEdits;
        page->addAndMakeVisible(ccCurveSlider_);

        ccInvertBtn_ = new NoMenuClick<juce::ToggleButton>("Invert");
        ccInvertBtn_->setBounds(182, 192, 68, 20);
        ccInvertBtn_->onClick = applyRangeEdits;
        page->addAndMakeVisible(ccInvertBtn_);

        auto *remCcBtn = new NoMenuClick<juce::TextButton>("Unmap");
        remCcBtn->setBounds(254, 192, 54, 20);
        remCcBtn->onClick = [this]() {
            if (midiCc_ == nullptr || ccTableList_ == nullptr) return;
            const int row = ccTableList_->getSelectedRow();
            if (row >= 0 && row < static_cast<int>(ccRows_.size())) {
                midiCc_->assignCc(ccRows_[static_cast<size_t>(row)].paramId, -1);
                rebuildCcRows();
            }
        };
        page->addAndMakeVisible(remCcBtn);

        auto *unlockBtn = new NoMenuClick<juce::TextButton>("Unlock");
        unlockBtn->setTooltip("Unlock all locked parameters");
        unlockBtn->setBounds(310, 192, 48, 20);
        unlockBtn->onClick = [this]() {
            if (midiCc_ != nullptr) {
                midiCc_->unlockAll();
                rebuildCcRows();
            }
        };
        page->addAndMakeVisible(unlockBtn);

        auto *saveProf = new NoMenuClick<juce::TextButton>("Save Profile...");
        saveProf->setBounds(12, 224, 108, 24);
        saveProf->setEnabled(static_cast<bool>(cb_.onSaveCcProfile));
        saveProf->onClick = [this]() {
            if (!cb_.onSaveCcProfile) return;
            fileChooser_ = std::make_unique<juce::FileChooser>("Save CC Controller Profile",
                juce::File::getSpecialLocation(juce::File::userDocumentsDirectory), "*.oamcc");
            const juce::Component::SafePointer<ExtendedSettingsDialog> safe(this);
            fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                [safe](const juce::FileChooser &fc) {
                    if (safe == nullptr) return;
                    const auto f = fc.getResult();
                    if (f != juce::File() && safe->cb_.onSaveCcProfile)
                        safe->cb_.onSaveCcProfile(f);
                });
        };
        page->addAndMakeVisible(saveProf);

        auto *loadProf = new NoMenuClick<juce::TextButton>("Load Profile...");
        loadProf->setBounds(126, 224, 108, 24);
        loadProf->setEnabled(static_cast<bool>(cb_.onLoadCcProfile));
        loadProf->onClick = [this]() {
            if (!cb_.onLoadCcProfile) return;
            fileChooser_ = std::make_unique<juce::FileChooser>("Load CC Controller Profile",
                juce::File::getSpecialLocation(juce::File::userDocumentsDirectory), "*.oamcc");
            const juce::Component::SafePointer<ExtendedSettingsDialog> safe(this);
            fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                [safe](const juce::FileChooser &fc) {
                    if (safe == nullptr) return;
                    const auto f = fc.getResult();
                    if (f.existsAsFile() && safe->cb_.onLoadCcProfile) {
                        safe->cb_.onLoadCcProfile(f);
                        safe->rebuildCcRows();
                    }
                });
        };
        page->addAndMakeVisible(loadProf);

        if (cb_.onApplyBuiltinProfile) {
            auto *virusProfBtn = new NoMenuClick<juce::TextButton>("Virus Classic CC Preset");
            virusProfBtn->setBounds(12, 254, 165, 24);
            virusProfBtn->onClick = [this]() {
                if (cb_.onApplyBuiltinProfile) cb_.onApplyBuiltinProfile("virus_classic");
                rebuildCcRows();
            };
            page->addAndMakeVisible(virusProfBtn);

            auto *gmProfBtn = new NoMenuClick<juce::TextButton>("GM CC Preset");
            gmProfBtn->setBounds(185, 254, 165, 24);
            gmProfBtn->onClick = [this]() {
                if (cb_.onApplyBuiltinProfile) cb_.onApplyBuiltinProfile("gm_cc");
                rebuildCcRows();
            };
            page->addAndMakeVisible(gmProfBtn);
        }

        auto *learnNote = new juce::Label({},
            "Right-click or Alt-click any front-panel knob or Deep Edit control to assign/learn a MIDI CC "
            "or toggle Lock Param. Locked parameters remain fixed across preset changes, SysEx imports, "
            "and randomization while still responding to live MIDI CC.");
        learnNote->setJustificationType(juce::Justification::topLeft);
        learnNote->setBounds(374, 30, 340, 100);
        page->addAndMakeVisible(learnNote);

        return page;
    }

    juce::Component *buildInterfaceTab()
    {
        auto *page = new OwnedPage();
        int y = 10;

        auto addToggle = [&](const juce::String &txt, bool val, std::function<void(bool)> fn) {
            auto *tb = new NoMenuClick<juce::ToggleButton>(txt);
            tb->setToggleState(val, juce::dontSendNotification);
            tb->setBounds(12, y, 360, 22);
            tb->onClick = [tb, fn = std::move(fn)]() { fn(tb->getToggleState()); };
            page->addAndMakeVisible(tb);
            y += 26;
        };

        addToggle("Capture QWERTY Computer Keyboard (default OFF in plugins)", settings_.qwertyCaptureEnabled,
                  [this](bool v) { settings_.qwertyCaptureEnabled = v; emitChange(); });
        addToggle("Enable Mouse Scroll-Wheel on Controls", settings_.scrollWheelEnabled,
                  [this](bool v) { settings_.scrollWheelEnabled = v; emitChange(); });
        addToggle("Show Control Tooltips", settings_.tooltipsEnabled,
                  [this](bool v) { settings_.tooltipsEnabled = v; emitChange(); });
        addToggle("Reduced Motion (disable LFO LED pulse animation)", settings_.reducedMotion,
                  [this](bool v) { settings_.reducedMotion = v; emitChange(); });

        auto *thLbl = new juce::Label({}, "UI Theme:");
        thLbl->setBounds(12, y, 120, 22);
        page->addAndMakeVisible(thLbl);
        auto *thBox = new juce::ComboBox();
        thBox->addItem("Original (Virus Classic Red & Mahogany)", 1);
        thBox->addItem("Dark Graphite", 2);
        thBox->addItem("High Contrast", 3);
        thBox->setSelectedId(std::clamp(static_cast<int>(settings_.theme), 0, 2) + 1, juce::dontSendNotification);
        thBox->setBounds(136, y, 220, 22);
        thBox->onChange = [this, thBox]() {
            const int id = thBox->getSelectedId();
            if (id <= 0)
                return;
            settings_.theme = static_cast<UiTheme>(std::clamp(id - 1, 0, 2));
            emitChange();
        };
        page->addAndMakeVisible(thBox);
        y += 32;

        auto *zoomLbl = new juce::Label({}, "UI Zoom Preset:");
        zoomLbl->setBounds(12, y, 120, 22);
        page->addAndMakeVisible(zoomLbl);
        const std::pair<const char *, float> zooms[] = {
            {"50%", 0.50f}, {"75%", 0.75f}, {"100%", 1.00f}, {"125%", 1.25f}, {"150%", 1.50f}, {"Fit", -1.0f}
        };
        int zx = 136;
        for (const auto &z : zooms) {
            const float sc = z.second;
            auto *zb = new NoMenuClick<juce::TextButton>(z.first);
            zb->setBounds(zx, y, 48, 22);
            zb->onClick = [this, sc]() {
                if (cb_.onZoomPresetSelected)
                    cb_.onZoomPresetSelected(sc);
            };
            page->addAndMakeVisible(zb);
            zx += 52;
        }
        y += 34;

        auto *saveDefBtn = new NoMenuClick<juce::TextButton>("Save as Default Preferences");
        saveDefBtn->setBounds(12, y, 200, 26);
        saveDefBtn->setEnabled(static_cast<bool>(cb_.onSaveDefaults));
        saveDefBtn->onClick = [this]() { if (cb_.onSaveDefaults) cb_.onSaveDefaults(); };
        page->addAndMakeVisible(saveDefBtn);

        auto *openBanksBtn = new NoMenuClick<juce::TextButton>("Open User Banks Folder");
        openBanksBtn->setBounds(222, y, 170, 26);
        openBanksBtn->setEnabled(static_cast<bool>(cb_.onOpenUserBanksFolder));
        openBanksBtn->onClick = [this]() { if (cb_.onOpenUserBanksFolder) cb_.onOpenUserBanksFolder(); };
        page->addAndMakeVisible(openBanksBtn);

        auto *rescanBtn = new NoMenuClick<juce::TextButton>("Rescan .syx Banks");
        rescanBtn->setBounds(400, y, 140, 26);
        rescanBtn->setEnabled(static_cast<bool>(cb_.onRescanUserBanks));
        rescanBtn->onClick = [this]() { if (cb_.onRescanUserBanks) cb_.onRescanUserBanks(); };
        page->addAndMakeVisible(rescanBtn);
        y += 38;

        auto *romHdr = new juce::Label({}, "Hardware Firmware ROM (Bundled + Runtime Override):");
        romHdr->setFont(juce::FontOptions(12.5f, juce::Font::bold));
        romHdr->setBounds(12, y, 420, 20);
        page->addAndMakeVisible(romHdr);
        y += 22;

        romSummaryLabel_ = new juce::Label({}, cb_.getRomSummary ? cb_.getRomSummary()
                                                                 : "Bundled Virus Classic OS 4.90 Build 061 (CRC32 a202e443)");
        romSummaryLabel_->setFont(juce::FontOptions(11.5f));
        romSummaryLabel_->setBounds(12, y, 700, 22);
        page->addAndMakeVisible(romSummaryLabel_);
        y += 26;

        auto *loadRomBtn = new NoMenuClick<juce::TextButton>("Load Custom ROM (.zip/.mid/.bin)...");
        loadRomBtn->setBounds(12, y, 250, 26);
        loadRomBtn->setEnabled(static_cast<bool>(cb_.onLoadCustomRom));
        loadRomBtn->onClick = [this]() { if (cb_.onLoadCustomRom) cb_.onLoadCustomRom(); };
        page->addAndMakeVisible(loadRomBtn);

        auto *restoreRomBtn = new NoMenuClick<juce::TextButton>("Restore Bundled OS 4.90 ROM");
        restoreRomBtn->setBounds(272, y, 210, 26);
        restoreRomBtn->setEnabled(static_cast<bool>(cb_.onRestoreBundledRom));
        restoreRomBtn->onClick = [this]() { if (cb_.onRestoreBundledRom) cb_.onRestoreBundledRom(); };
        page->addAndMakeVisible(restoreRomBtn);

        return page;
    }

    juce::Component *buildGuideTab()
    {
        auto *page = new OwnedPage();
        auto *te = new juce::TextEditor();
        te->setMultiLine(true);
        te->setReadOnly(true);
        te->setText(
            "OPENAM-VIRUSCLASSIC QUICK-START & SHORTCUTS GUIDE\n\n"
            "- Boots directly on the bundled Virus Classic OS 4.90 Build 061 ROM with all 1,024 Single presets (Banks A-H) and 128 Multi presets.\n"
            "- Double-click any knob, pitch wheel, or mod wheel to reset to its default / center value.\n"
            "- Hold Shift while dragging or scrolling for fine 0.2x high-precision adjustment.\n"
            "- Right-click or Alt-click any knob or Deep Editor control for Lock Param, CC Assignment (including Learn CC), and Value presets.\n"
            "- Click DEEP EDIT in the top bar for all OS 4.90 menu-only controls (OSC 3, 13 FM modes, LFO 3, Reverb + 18 Pattern Delays, 6-Stage Phaser, Ring Mod, Analog Boost, 15 Distortion curves, 3-Band EQ, 32-Band Vocoder, Unison, Pure Tuning, Arpeggiator, 6x9 Mod Matrix, 16-Part Multi Mixer).\n"
            "- Click SILICON in the top bar for live DSP56362 / SAB 80C535 telemetry, OUT 1/2/3 meters, and oscilloscope.\n"
            "- Cmd/Ctrl+Z and Cmd/Ctrl+Shift+Z (or Ctrl+Y): Coalesced Undo / Redo across edits.\n"
            "- A / B / A>B in the top toolbar: Dual-slot A/B comparison.\n"
            "- Drag & Drop Virus Classic OS 4.90 .zip / .mid / .bin firmware images or .syx Single banks onto the window.\n"
            "- Play notes with the 49-key keybed (vertical Y controls velocity, drag Y sends Channel Aftertouch) or 25-key QWERTY layout (Z-M = C3-B3, Q-P = C4-E5).\n"
            "- Esc or PANIC button: Close open overlay, release all held notes, center Pitch Wheel, and send All Notes Off.\n",
            false);
        te->setBounds(10, 10, 720, 320);
        page->addAndMakeVisible(te);
        return page;
    }

    struct OwnedPage final : public juce::Component
    {
        ~OwnedPage() override { deleteAllChildren(); }
    };

    ExtendedSettings settings_;
    MidiCcMapping *midiCc_ = nullptr;
    const MtsEspClient *mts_ = nullptr;
    Callbacks cb_;
    juce::String pluginName_;
    ToolbarTheme theme_;

    NoMenuClick<juce::TextButton> closeBtn_;
    juce::TabbedComponent tabs_{juce::TabbedButtonBar::TabsAtTop};
    std::unique_ptr<juce::FileChooser> fileChooser_;

    // Live-updated widgets (owned by tab pages)
    juce::Label *pdcReadoutLabel_ = nullptr;
    juce::Label *romSummaryLabel_ = nullptr;
    juce::Label *mtsStatusLabel_ = nullptr;
    juce::ComboBox *limiterModeBox_ = nullptr;
    CcTableModel ccModel_;
    std::vector<MidiCcMapping::MappingInfo> ccRows_;
    juce::ListBox *ccTableList_ = nullptr;
    juce::Slider *ccMinSlider_ = nullptr;
    juce::Slider *ccMaxSlider_ = nullptr;
    juce::Slider *ccCurveSlider_ = nullptr;
    juce::ToggleButton *ccInvertBtn_ = nullptr;
};

} // namespace suite
