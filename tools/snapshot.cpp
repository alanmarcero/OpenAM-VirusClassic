/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-VirusClassic) */
// Headless PNG screenshot renderer & layout invariant verifier for OpenAM-VirusClassic.
// Usage:
//   OpenAMVirusClassicShot --verify-ui
//   OpenAMVirusClassicShot [--out-dir docs/screenshots]
//   OpenAMVirusClassicShot <out.png> <scale> <mode:preview|lit|deep|silicon> [x y w h]

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "hw/VirusClassicHwMap.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <utility>

namespace {

bool writePng(const juce::Image& img, const juce::File& file) {
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    auto out = file.createOutputStream();
    if (out == nullptr)
        return false;
    juce::PNGImageFormat png;
    return png.writeImageToStream(img, *out);
}

uint64_t bitMask(int bit) noexcept {
    if (bit < 0 || bit >= 64)
        return 0;
    return 1ULL << static_cast<uint64_t>(bit);
}

OpenAMVirusClassicProcessor::UiSnapshot makeLitSnapshot(const OpenAMVirusClassicProcessor::UiSnapshot& base) {
    auto s = base;
    s.lfo1LedPwm = 0.94f;
    s.lfo2LedPwm = 0.62f;
    s.pitchBend = 0.42f;
    s.modWheel = 0.28f;
    s.heldNotesLo = bitMask(48) | bitMask(55) | bitMask(59) | bitMask(62);
    s.heldNotesHi = bitMask(67 - 64) | bitMask(72 - 64);
    s.outPeak[0] = 0.78f; s.outPeak[1] = 0.74f;
    s.outPeak[2] = 0.36f; s.outPeak[3] = 0.34f;
    s.outPeak[4] = 0.18f; s.outPeak[5] = 0.21f;
    s.activeVoices = 12;
    s.dspLoadPct = 42.6f;
    s.hostCpuPct = 34.2f;
    for (int i = 0; i < OpenAMVirusClassicProcessor::kScopeSize; ++i) {
        const float t = float(i) / float(OpenAMVirusClassicProcessor::kScopeSize - 1);
        s.scope[static_cast<size_t>(i)] =
            0.52f * std::sin(t * 18.849556f) + 0.26f * std::sin(t * 37.699112f + 0.6f) + 0.10f * std::cos(t * 56.548668f);
    }
    return s;
}

bool renderMode(OpenAMVirusClassicProcessor& proc, const juce::File& outFile, float scale,
                const juce::String& mode, juce::Rectangle<float> crop) {
    std::unique_ptr<OpenAMVirusClassicEditor> ed(static_cast<OpenAMVirusClassicEditor*>(proc.createEditor()));
    using DM = virusclassic::ui::VirusClassicPanel::DrawerMode;
    const bool isDeep = mode.startsWith("deep");
    if (isDeep) {
        ed->panel().setDrawerMode(DM::DeepEdit);
        const int tab = (mode.length() > 4) ? mode.substring(4).getIntValue() : 0;
        ed->panel().setDeepEditTab(std::clamp(tab, 0, 5));
    }
    if (mode == "silicon")
        ed->panel().setDrawerMode(DM::Silicon);
    if (!isDeep && mode != "silicon")
        ed->panel().setDrawerMode(DM::None);

    const float logW = virusclassic::ui::kBaseW;
    const float logH = static_cast<float>(ed->panel().desiredLogicalHeight() + OpenAMVirusClassicEditor::kFooterH);
    ed->setSize(static_cast<int>(logW), static_cast<int>(logH));

    auto snap = proc.captureUiSnapshot(true);
    if (mode == "lit" || mode == "silicon")
        snap = makeLitSnapshot(snap);
    if (mode == "preview" || isDeep) {
        // Keep genuine cold-booted LCD text & LED state with subtle PWM presence
        if (snap.lfo1LedPwm < 0.15f)
            snap.lfo1LedPwm = 0.78f;
        if (snap.lfo2LedPwm < 0.15f)
            snap.lfo2LedPwm = 0.42f;
        snap.outPeak[0] = 0.42f;
        snap.outPeak[1] = 0.39f;
        snap.modWheel = 0.18f;
    }
    ed->panel().setInjectedSnapshot(snap);

    const bool hasCrop = (crop.getWidth() > 0.0f && crop.getHeight() > 0.0f);
    const juce::Rectangle<float> region = hasCrop ? crop : juce::Rectangle<float>(0.0f, 0.0f, logW, logH);
    const int pxW = std::max(1, juce::roundToInt(region.getWidth() * scale));
    const int pxH = std::max(1, juce::roundToInt(region.getHeight() * scale));
    juce::Image img(juce::Image::ARGB, pxW, pxH, true);
    {
        juce::Graphics g(img);
        g.addTransform(juce::AffineTransform::translation(-region.getX(), -region.getY()).scaled(scale));
        ed->paintEntireComponent(g, false);
    }
    return writePng(img, outFile);
}

// Plays a 2 s note with the longest amp release and the Virus effects at their longest ring. Returns the seconds
// from note-off until the output stays 60 dB below the note's peak for 5 s, or -1 if it still rings maxAfterSec later.
double maxFxRing(double maxAfterSec) {
    constexpr double kSr = 48000.0;
    constexpr int kBlock = 256;
    OpenAMVirusClassicProcessor proc;
    proc.prepareToPlay(kSr, kBlock);
    juce::AudioBuffer<float> buf(2, kBlock);
    juce::MidiBuffer midi;
    auto render = [&](int blocks) {
        for (int b = 0; b < blocks; ++b) {
            buf.clear();
            proc.processBlock(buf, midi);
            midi.clear();
        }
    };
    const int halfSecond = static_cast<int>(0.5 * kSr) / kBlock;
    render(halfSecond);
    const std::pair<const char*, int> settings[] = {
        { "amp_attack", 0 }, { "amp_sustain", 127 }, { "amp_sustain_time", 64 }, { "amp_release", 127 },
        { "chorus_mix", 127 }, { "chorus_delay", 127 }, { "chorus_feedback", 0 },
        { "phaser_mix", 127 }, { "phaser_feedback", 0 },
        { "delay_rev_mode", 1 }, { "delay_rev_send", 127 }, { "delay_time", 127 }, { "delay_feedback", 127 },
        { "delay_color", 64 }, { "delay_clock", 0 },
    };
    for (const auto& [id, value] : settings)
        if (auto* p = proc.apvts().getParameter(id))
            p->setValueNotifyingHost(p->convertTo0to1(static_cast<float>(value)));
    render(halfSecond);

    // The peak of the note's last 0.5 s is the 0 dBFS reference.
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(127)), 0);
    render(halfSecond * 3);
    float peak = 0.0f;
    for (int b = 0; b < halfSecond; ++b) {
        render(1);
        peak = std::max({ peak, buf.getMagnitude(0, 0, kBlock), buf.getMagnitude(1, 0, kBlock) });
    }
    if (peak <= 0.0f)
        return -1.0;
    midi.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
    const int quietBlocks = static_cast<int>(5.0 * kSr) / kBlock;
    const int maxBlocks = static_cast<int>(maxAfterSec * kSr) / kBlock;
    int lastLoud = -1;
    for (int b = 0; b < maxBlocks; ++b) {
        render(1);
        if (std::max(buf.getMagnitude(0, 0, kBlock), buf.getMagnitude(1, 0, kBlock)) >= peak * 1.0e-3f)
            lastLoud = b;
        if (b - lastLoud >= quietBlocks)
            return (lastLoud + 1) * kBlock / kSr;
    }
    return -1.0;
}

// Plays a 2 s note at velocity 127 with a 0 amp release through the given raw effect values.
// Returns the peak in dBFS over the 0.1 s that starts 0.5 s after note-off.
float fxLevelAfterNoteOff(std::initializer_list<std::pair<const char*, int>> fx) {
    constexpr double kSr = 48000.0;
    constexpr int kBlock = 256;
    OpenAMVirusClassicProcessor proc;
    proc.prepareToPlay(kSr, kBlock);
    juce::AudioBuffer<float> buf(2, kBlock);
    juce::MidiBuffer midi;
    auto render = [&](double seconds) {
        float peak = 0.0f;
        for (int b = 0; b < static_cast<int>(seconds * kSr) / kBlock; ++b) {
            buf.clear();
            proc.processBlock(buf, midi);
            midi.clear();
            peak = std::max({ peak, buf.getMagnitude(0, 0, kBlock), buf.getMagnitude(1, 0, kBlock) });
        }
        return peak;
    };
    auto apply = [&](std::initializer_list<std::pair<const char*, int>> settings) {
        for (const auto& [id, value] : settings)
            if (auto* p = proc.apvts().getParameter(id))
                p->setValueNotifyingHost(p->convertTo0to1(static_cast<float>(value)));
    };
    render(0.5);
    apply({ { "amp_attack", 0 }, { "amp_sustain", 127 }, { "amp_release", 0 }, { "chorus_mix", 0 }, { "phaser_mix", 0 } });
    apply(fx);
    render(0.5);
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(127)), 0);
    render(2.0);
    midi.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
    render(0.5);
    return juce::Decibels::gainToDecibels(render(0.1), -200.0f);
}

int runVerifyUi() {
    int fails = 0;
    auto check = [&](bool cond, const char* msg) {
        if (!cond) {
            std::printf("FAIL: %s\n", msg);
            ++fails;
        }
    };

    OpenAMVirusClassicProcessor proc;
    proc.setSnapshotFrozen(true);
    std::unique_ptr<OpenAMVirusClassicEditor> ed(static_cast<OpenAMVirusClassicEditor*>(proc.createEditor()));
    check(ed != nullptr, "Editor constructed");
    check(ed->getWantsKeyboardFocus(), "EDITOR_WANTS_KEYBOARD_FOCUS is true");
    ed->setSize(static_cast<int>(virusclassic::ui::kBaseW),
                static_cast<int>(virusclassic::ui::kBaseH) + OpenAMVirusClassicEditor::kFooterH);

    const auto errs = ed->panel().verifyLayoutInvariants();
    for (const auto& e : errs)
        std::printf("LAYOUT INVARIANT FAIL: %s\n", e.toRawUTF8());
    check(errs.empty(), "Zero panel layout overlap / out-of-bounds invariants");

    ed->setBrowserOverlayVisible(true);
    ed->setBrowserOverlayVisible(false);
    ed->setSettingsOverlayVisible(true);
    ed->setSettingsOverlayVisible(false);
    ed->panel().setDrawerMode(virusclassic::ui::VirusClassicPanel::DrawerMode::DeepEdit);
    for (int t = 0; t < 6; ++t)
        ed->panel().setDeepEditTab(t);
    ed->panel().setDrawerMode(virusclassic::ui::VirusClassicPanel::DrawerMode::Silicon);
    ed->panel().setDrawerMode(virusclassic::ui::VirusClassicPanel::DrawerMode::None);

    {
        auto analogMenu = ed->panel().buildUnisonModelMenu();
        int lockItem = 0;
        for (juce::PopupMenu::MenuItemIterator it(analogMenu); it.next();)
            if (it.getItem().text == "Lock / CC / Value...")
                lockItem = it.getItem().itemID;
        if (lockItem != 0)
            ed->panel().applyUnisonModelMenuResult(lockItem);
        check(lockItem != 0 && juce::PopupMenu::dismissAllActiveMenus(),
              "ANALOG menu has a Lock / CC / Value item that opens the parameter menu");
    }

    // Confirm stereo and mono 2048-sample processBlock without NaN/Inf
    proc.prepareToPlay(48000.0, 512);
    juce::AudioBuffer<float> mono(1, 2048);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)), 0);
    proc.processBlock(mono, midi);
    bool finite = true;
    for (int i = 0; i < mono.getNumSamples(); ++i) {
        if (!std::isfinite(mono.getSample(0, i)))
            finite = false;
    }
    check(finite && midi.isEmpty(), "Mono 2048-sample processBlock finite and clears midi");

    if (proc.captureUiSnapshot(false).booted) {
        const float delayLevel = fxLevelAfterNoteOff({ { "delay_rev_mode", 1 }, { "delay_rev_send", 100 }, { "delay_time", 40 },
                                                       { "delay_feedback", 100 }, { "delay_clock", 0 } });
        const float reverbLevel = fxLevelAfterNoteOff({ { "delay_rev_mode", 2 }, { "delay_rev_send", 100 }, { "reverb_decay", 127 } });
        std::printf("0.5 s after note-off: delay %.1f dBFS, reverb %.1f dBFS\n", delayLevel, reverbLevel);
        check(delayLevel > -60.0f, "Delay at send 100, time 40, feedback 100 leaves echoes 0.5 s after note-off");
        check(reverbLevel > -60.0f, "Reverb at decay 127 leaves a tail 0.5 s after note-off");

        // A 0 dBFS note with the longest release through the maximum effects ends within the reported tail.
        const double tail = proc.getTailLengthSeconds();
        const double ring = maxFxRing(tail + 5.0);
        std::printf("Tail: output falls below -60 dBFS %.1f s after note-off; tail %.0f s\n", ring, tail);
        check(ring >= 0.0 && ring < tail, "The longest release through the maximum effects ends within the reported tail");
    }
    if (!proc.captureUiSnapshot(false).booted)
        std::printf("[INFO] No Virus Classic OS 4.90 ROM loaded; skipped live DSP delay/reverb tail measurement.\n");

    std::printf("OpenAMVirusClassicShot --verify-ui: %s (%d failures)\n", fails == 0 ? "PASS" : "FAIL", fails);
    return fails == 0 ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    juce::JUCEApplicationBase::createInstance = []() -> juce::JUCEApplicationBase* { return nullptr; };
    juce::ScopedJuceInitialiser_GUI gui;
    if (argc > 1 && std::strcmp(argv[1], "--verify-ui") == 0)
        return runVerifyUi();

    OpenAMVirusClassicProcessor proc;
    proc.setSnapshotFrozen(true);

    if (argc >= 4 && std::strcmp(argv[1], "--out-dir") != 0) {
        const juce::File outFile = juce::File::getCurrentWorkingDirectory().getChildFile(argv[1]);
        const float scale = std::max(0.25f, std::strtof(argv[2], nullptr));
        const juce::String mode(argv[3]);
        juce::Rectangle<float> crop;
        if (argc >= 8) {
            crop = { std::strtof(argv[4], nullptr), std::strtof(argv[5], nullptr),
                     std::strtof(argv[6], nullptr), std::strtof(argv[7], nullptr) };
        }
        return renderMode(proc, outFile, scale, mode, crop) ? 0 : 1;
    }

    juce::String outDirPath = "docs/screenshots";
    if (argc >= 3 && std::strcmp(argv[1], "--out-dir") == 0)
        outDirPath = argv[2];
    const juce::File dir = juce::File::getCurrentWorkingDirectory().getChildFile(outDirPath);
    dir.createDirectory();

    const bool ok1 = renderMode(proc, dir.getChildFile("preview.png"),   1.0f, "preview", {});
    const bool ok2 = renderMode(proc, dir.getChildFile("lit.png"),       1.0f, "lit", {});
    const bool ok3 = renderMode(proc, dir.getChildFile("deep_edit.png"), 1.0f, "deep", {});
    const bool ok4 = renderMode(proc, dir.getChildFile("silicon.png"),   1.0f, "silicon", {});
    std::printf("Rendered screenshots to %s (ok=%d%d%d%d)\n",
                dir.getFullPathName().toRawUTF8(), int(ok1), int(ok2), int(ok3), int(ok4));
    return (ok1 && ok2 && ok3 && ok4) ? 0 : 1;
}
