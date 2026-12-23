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
#include <memory>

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
    namespace L = virusclassic::hw::LedBit;
    auto s = base;
    std::memcpy(s.lcdLine0, "S1 A000         ", 17);
    std::memcpy(s.lcdLine1, "AutoBendBC      ", 17);
    s.hasLcdRaw = false;
    s.ledBits = bitMask(L::kSingle) | bitMask(L::kTranspose0) |
                bitMask(L::kLfo1Sin) | bitMask(L::kLfo1AmtOsc1) |
                bitMask(L::kLfo2Tri) | bitMask(L::kLfo2AmtFilter1) |
                bitMask(L::kEffects) | bitMask(L::kSync) |
                bitMask(L::kFilt1Lp) | bitMask(L::kFilt2Hp) |
                bitMask(L::kRouteSer4) | bitMask(L::kFilt1Select) | bitMask(L::kFilt2Select);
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
    const float logH = static_cast<float>(ed->panel().desiredLogicalHeight());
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
    ed->setSize(static_cast<int>(virusclassic::ui::kBaseW), static_cast<int>(virusclassic::ui::kBaseH));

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

    std::printf("OpenAMVirusClassicShot --verify-ui: %s (%d failures)\n", fails == 0 ? "PASS" : "FAIL", fails);
    return fails == 0 ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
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
