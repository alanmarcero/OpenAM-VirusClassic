/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-VirusClassic) */
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "VirusClassicPresets.h"
#include "hw/VirusClassicRomLoader.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <set>
#include <thread>
#include <vector>

namespace {

int gChecks = 0;
int gFails = 0;

void check(bool cond, const char* msg) {
    ++gChecks;
    if (!cond) {
        std::printf("FAIL: %s\n", msg);
        ++gFails;
    }
}

bool isNoteBitSet(uint64_t lo, uint64_t hi, int note) {
    if (note < 64)
        return ((lo >> static_cast<uint64_t>(note)) & 1ULL) != 0ULL;
    return ((hi >> static_cast<uint64_t>(note - 64)) & 1ULL) != 0ULL;
}

class GestureSpy final : public juce::AudioProcessorParameter::Listener {
public:
    int begins = 0;
    int ends = 0;
    void parameterValueChanged(int, float) override {}
    void parameterGestureChanged(int, bool starting) override {
        if (starting) ++begins;
        if (!starting) ++ends;
    }
};

void setParamInt(OpenAMVirusClassicProcessor& p, const char* id, int val) {
    auto* param = p.apvts().getParameter(id);
    check(param != nullptr, id);
    if (param != nullptr)
        param->setValueNotifyingHost(param->convertTo0to1(static_cast<float>(val)));
}

void pumpBlock(OpenAMVirusClassicProcessor& p, juce::MidiBuffer* midi = nullptr) {
    auto settings = p.getExtendedSettings();
    if (settings.rt.midiOutEnabled) {
        settings.rt.midiOutEnabled = false;
        p.applyExtendedSettings(settings);
    }
    juce::AudioBuffer<float> buf(2, 128);
    buf.clear();
    juce::MidiBuffer m;
    if (midi != nullptr)
        m = *midi;
    p.processBlock(buf, m);
    check(m.isEmpty(), "processBlock clears midiMessages");
}

void testQwertyMapAndModifiers() {
    OpenAMVirusClassicProcessor proc;
    proc.prepareToPlay(48000.0, 128);
    std::unique_ptr<OpenAMVirusClassicEditor> ed(static_cast<OpenAMVirusClassicEditor*>(proc.createEditor()));

    // All 25 keys map 1:1 to C3..C5 (MIDI 48..72); ',' is intentionally excluded
    const int keys[25] = {
        'Z','S','X','D','C','V','G','B','H','N','J','M',
        'Q','2','W','3','E','R','5','T','6','Y','7','U','I'
    };
    ed->panel().syncQwertyKeys([](int kc) { return kc == ','; }, juce::ModifierKeys());
    pumpBlock(proc);
    check(proc.heldNotesLo.load() == 0 && proc.heldNotesHi.load() == 0, "QWERTY ',' is excluded");

    for (int i = 0; i < 25; ++i) {
        const int target = keys[i];
        ed->panel().syncQwertyKeys([target](int kc) { return kc == target; }, juce::ModifierKeys());
    }
    // Press all 25 simultaneously and verify exact bits 48..72
    ed->panel().syncQwertyKeys([&](int kc) {
        for (int k : keys) {
            if (k == kc) return true;
        }
        return false;
    }, juce::ModifierKeys());
    pumpBlock(proc);
    int count = 0;
    for (int n = 48; n <= 72; ++n) {
        if (isNoteBitSet(proc.heldNotesLo.load(), proc.heldNotesHi.load(), n))
            ++count;
    }
    check(count == 25, "All 25 QWERTY keys trigger MIDI 48..72");

    // Release all, then hold 'Z' (48), hold Cmd modifier: release 'Z' must still emit noteOff, new 'Q' suppressed
    ed->panel().releaseAllPerformanceInputs();
    pumpBlock(proc);
    check(proc.heldNotesLo.load() == 0 && proc.heldNotesHi.load() == 0, "releaseAllPerformanceInputs clears notes");

    ed->panel().syncQwertyKeys([](int kc) { return kc == 'Z'; }, juce::ModifierKeys());
    pumpBlock(proc);
    check(isNoteBitSet(proc.heldNotesLo.load(), proc.heldNotesHi.load(), 48), "Z triggers C3 (48)");

    const juce::ModifierKeys cmdMod(juce::ModifierKeys::commandModifier);
    ed->panel().syncQwertyKeys([](int kc) { return kc == 'Q'; }, cmdMod);
    pumpBlock(proc);
    check(!isNoteBitSet(proc.heldNotesLo.load(), proc.heldNotesHi.load(), 48), "Modifier preserves noteOff on Z");
    check(!isNoteBitSet(proc.heldNotesLo.load(), proc.heldNotesHi.load(), 60), "Modifier suppresses new noteOn on Q");
}

void testWheelsAndPanic() {
    OpenAMVirusClassicProcessor proc;
    proc.prepareToPlay(48000.0, 128);
    {
        std::unique_ptr<OpenAMVirusClassicEditor> ed(static_cast<OpenAMVirusClassicEditor*>(proc.createEditor()));
        ed->panel().beginPitchDragForTest();
        ed->panel().updatePitchDragForTest(0.75f);
        check(std::abs(proc.pitchBendNow.load() - 0.75f) < 0.01f, "Pitch drag updates bend");
        ed->panel().endPitchDragForTest();
        check(std::abs(proc.pitchBendNow.load()) < 0.001f, "Pitch spring-returns on mouseUp");

        // focusLost spring-return
        ed->panel().beginPitchDragForTest();
        ed->panel().updatePitchDragForTest(-0.5f);
        ed->focusLost(juce::Component::focusChangedDirectly);
        check(std::abs(proc.pitchBendNow.load()) < 0.001f, "Pitch spring-returns on focusLost");

        // Esc spring-return + panic
        ed->panel().beginPitchDragForTest();
        ed->panel().updatePitchDragForTest(0.9f);
        ed->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey));
        check(std::abs(proc.pitchBendNow.load()) < 0.001f, "Pitch spring-returns on Esc");

        // Teardown spring-return
        ed->panel().beginPitchDragForTest();
        ed->panel().updatePitchDragForTest(0.6f);
    }
    check(std::abs(proc.pitchBendNow.load()) < 0.001f, "Pitch spring-returns on editor teardown");

    // Mod wheel latching & CC 121 reset
    proc.sendUiModWheel(0.8f, 0);
    pumpBlock(proc);
    check(std::abs(proc.modWheelNow.load() - 0.8f) < 0.02f, "Mod wheel latches");
    juce::MidiBuffer rst;
    rst.addEvent(juce::MidiMessage::controllerEvent(1, 121, 0), 0);
    pumpBlock(proc, &rst);
    check(std::abs(proc.modWheelNow.load()) < 0.01f && std::abs(proc.pitchBendNow.load()) < 0.01f,
          "CC 121 resets pitch and mod wheels");

    // uiPanic resets keyboardState so no stale noteOff appears on next block
    proc.keyboardState.noteOn(1, 60, 0.8f);
    proc.uiPanic();
    juce::MidiBuffer post;
    post.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)), 0);
    proc.keyboardState.processNextMidiBuffer(post, 0, 128, true);
    bool staleOff = false;
    for (const auto m : post) {
        if (m.getMessage().isNoteOff()) staleOff = true;
    }
    check(!staleOff, "uiPanic resets MidiKeyboardState");
}

void testContextMenuAndGestures() {
    OpenAMVirusClassicProcessor proc;
    proc.prepareToPlay(48000.0, 128);
    std::unique_ptr<OpenAMVirusClassicEditor> ed(static_cast<OpenAMVirusClassicEditor*>(proc.createEditor()));

    std::vector<float> vals;
    auto menu = ed->panel().buildParamContextMenu("cutoff1", vals);
    juce::PopupMenu::MenuItemIterator it(menu);
    std::vector<juce::String> labels;
    while (it.next())
        labels.push_back(it.getItem().text);
    check(labels.size() == 4, "Context menu has exact 4 top-level items when unassigned");
    if (labels.size() == 4) {
        check(labels[0] == "Lock Param", "Menu item 0 is Lock Param");
        check(labels[1] == "MIDI Learn", "Menu item 1 is MIDI Learn");
        check(labels[2] == "CC Assignment", "Menu item 2 is CC Assignment");
        check(labels[3] == "Value", "Menu item 3 is Value");
    }
    proc.midiCc().assignCc("cutoff1", 74);
    std::vector<float> assignedVals;
    auto assignedMenu = ed->panel().buildParamContextMenu("cutoff1", assignedVals);
    juce::PopupMenu::MenuItemIterator itA(assignedMenu);
    std::vector<juce::String> assignedLabels;
    while (itA.next())
        assignedLabels.push_back(itA.getItem().text);
    check(assignedLabels.size() == 5 && assignedLabels[2] == "MIDI Unlearn (CC 74)",
          "Assigned context menu includes MIDI Unlearn (CC 74) below MIDI Learn");
    proc.midiCc().assignCc("cutoff1", -1);
    check(!vals.empty(), "Value submenu populated");
    for (const auto& l : labels) {
        check(!l.contains("Lock Master") && !l.contains("(Locked)"), "No forbidden Lock Master or (Locked) text");
    }

    // Strict 1:1 automation gesture pairing on knob drag and teardown
    auto* cutoff = proc.apvts().getParameter("cutoff1");
    check(cutoff != nullptr, "cutoff1 param exists");
    GestureSpy spy;
    cutoff->addListener(&spy);
    check(ed->panel().beginKnobDragForTest(16), "beginKnobDragForTest succeeds"); // index 16 = cutoff1
    ed->panel().updateKnobDragForTest(-20.0f, false);
    ed->panel().endKnobDragForTest();
    check(spy.begins == 1 && spy.ends == 1, "1:1 automation gesture pairing on normal drag");

    ed->panel().beginKnobDragForTest(16);
    ed->panel().releaseAllPerformanceInputs();
    check(spy.begins == 2 && spy.ends == 2, "1:1 automation gesture pairing closed on focusLost/release");
    cutoff->removeListener(&spy);

    auto& panel = ed->panel();
    int twoLineTips = 0;
    int bareSymbolTips = 0;
    int sectionQualifiedSingleTips = 0;
    for (const auto& sd : virusclassic::ui::switchDefs()) {
        const juce::Point<float> pt(sd.cx, sd.cy);
        panel.mouseMove(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pt, {}, 0.0f, 0.0f, 0.0f,
                                         0.0f, 0.0f, &panel, &panel, juce::Time(), pt, juce::Time(), 0, false));
        const auto tip = panel.getTooltip();
        twoLineTips += (sd.label2[0] != '\0' && tip == juce::String(sd.label) + " " + sd.label2) ? 1 : 0;
        if (tip == "-" || tip == "+" || tip == "<" || tip == ">")
            ++bareSymbolTips;
        if (sd.label2[0] == '\0' &&
            (std::strcmp(sd.label, "EDIT") == 0 || std::strcmp(sd.label, "SHAPE") == 0 ||
             std::strcmp(sd.label, "AMOUNT") == 0) &&
            tip != sd.label && tip.contains(sd.label)) {
            ++sectionQualifiedSingleTips;
        }
    }
    check(twoLineTips == 5, "ENV MODE, FILT 1 MODE, FILT 2 MODE and FILTER ROUTING tooltips show both caption lines");
    check(bareSymbolTips == 0, "VC-c6: No -/+ or </> switch shows a raw symbol tooltip");
    check(sectionQualifiedSingleTips == 9, "VC-c6: All 9 single-line EDIT/SHAPE/AMOUNT switches include their section name");

    // VC-c5: SAVE .SYX tooltip distinguishes Single vs Multi mode
    auto snap = proc.captureUiSnapshot(false);
    snap.currentBank = 0;
    panel.setInjectedSnapshot(snap);
    juce::TextButton* saveSyxBtn = nullptr;
    for (int i = 0; i < panel.getNumChildComponents(); ++i) {
        if (auto* tb = dynamic_cast<juce::TextButton*>(panel.getChildComponent(i))) {
            if (tb->getButtonText() == "SAVE .SYX")
                saveSyxBtn = tb;
        }
    }
    check(saveSyxBtn != nullptr && saveSyxBtn->getTooltip().contains("Single"),
          "VC-c5: SAVE .SYX tooltip advertises Single export in Single mode");
    snap.currentBank = 8;
    panel.setInjectedSnapshot(snap);
    check(saveSyxBtn != nullptr && saveSyxBtn->getTooltip().contains("Multi"),
          "VC-c5: SAVE .SYX tooltip advertises Multi export in Multi mode");
    panel.clearInjectedSnapshot();

    // VC-c8 & VC-c9: Unison model/knob [CC n], meter, pitch wheel, and mod wheel tooltips
    proc.midiCc().assignCc("openam_unison_detune", 91);
    const auto uniDetPt = virusclassic::ui::Rects::unisonKnobCenter(1);
    panel.mouseMove(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), uniDetPt, {}, 0.0f, 0.0f, 0.0f,
                                     0.0f, 0.0f, &panel, &panel, juce::Time(), uniDetPt, juce::Time(), 0, false));
    check(panel.getTooltip().contains("[CC 91]"), "VC-c8: Unison knob tooltip displays assigned [CC n]");
    proc.midiCc().assignCc("openam_unison_detune", -1);

    const auto uniModPt = virusclassic::ui::Rects::unisonModelBtn().getCentre();
    panel.mouseMove(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), uniModPt, {}, 0.0f, 0.0f, 0.0f,
                                     0.0f, 0.0f, &panel, &panel, juce::Time(), uniModPt, juce::Time(), 0, false));
    check(panel.getTooltip().contains("Classic Digital Stack") &&
              panel.getTooltip().contains("Lock / CC / Value"),
          "VC-c8: Unison model tooltip lists models and Lock/CC/Value menu hint");

    const juce::Point<float> meterPt(1780.0f, 16.0f);
    panel.mouseMove(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), meterPt, {}, 0.0f, 0.0f, 0.0f,
                                     0.0f, 0.0f, &panel, &panel, juce::Time(), meterPt, juce::Time(), 0, false));
    check(panel.getTooltip().containsIgnoreCase("Meter"), "VC-c9: Output meter shows hover tooltip");

    const auto pitchPt = virusclassic::ui::Rects::pitchWheel().getCentre();
    panel.mouseMove(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pitchPt, {}, 0.0f, 0.0f, 0.0f,
                                     0.0f, 0.0f, &panel, &panel, juce::Time(), pitchPt, juce::Time(), 0, false));
    check(panel.getTooltip().containsIgnoreCase("Pitch"), "VC-c9: Pitch wheel shows hover tooltip");

    const auto modPt = virusclassic::ui::Rects::modWheel().getCentre();
    panel.mouseMove(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), modPt, {}, 0.0f, 0.0f, 0.0f,
                                     0.0f, 0.0f, &panel, &panel, juce::Time(), modPt, juce::Time(), 0, false));
    check(panel.getTooltip().containsIgnoreCase("Modulation"), "VC-c9: Mod wheel shows hover tooltip");

    // VC-c10: osc3_detune display name is "Osc 3 Detune" (ID preserved)
    auto* osc3Det = proc.apvts().getParameter("osc3_detune");
    check(osc3Det != nullptr && osc3Det->getName(64) == "Osc 3 Detune",
          "VC-c10: osc3_detune display name matches hardware manual 'Osc 3 Detune'");

    // VA-c11 & ATC1-c11: Bipolar 0..127 Value submenu includes center 64 ("0") and formatted getValueForText
    std::vector<float> semiVals;
    auto semiMenu = panel.buildParamContextMenu("osc2_semi", semiVals);
    (void)semiMenu;
    auto* osc2Semi = proc.apvts().getParameter("osc2_semi");
    bool hasCenter64 = false;
    for (float nv : semiVals) {
        if (osc2Semi != nullptr && juce::roundToInt(osc2Semi->convertFrom0to1(nv)) == 64)
            hasCenter64 = true;
    }
    check(hasCenter64, "VA-c11: Bipolar 0..127 Value submenu includes exact center 64 (0)");
    check(osc2Semi != nullptr &&
              juce::roundToInt(osc2Semi->convertFrom0to1(osc2Semi->getValueForText("0"))) == 64 &&
              juce::roundToInt(osc2Semi->convertFrom0to1(osc2Semi->getValueForText("12"))) == 76,
          "ATC1-c11: Bipolar parameter parses formatted '0' -> 64 and '12' -> 76");

    // F1+F2 linked filter Value menu updates both primary and secondary filter parameters
    std::vector<float> resVals;
    (void)panel.buildParamContextMenu("resonance1", resVals);
    check(resVals.size() >= 5, "Resonance Value submenu populated");
    if (resVals.size() >= 5) {
        check(panel.applyParamContextMenuResult("resonance1", "resonance2", 20003, resVals),
              "applyParamContextMenuResult applies Value item in F1+F2 linked mode");
        const auto* r1 = proc.apvts().getParameter("resonance1");
        const auto* r2 = proc.apvts().getParameter("resonance2");
        check(r1 != nullptr && r2 != nullptr && std::abs(r1->getValue() - r2->getValue()) < 1e-4f,
              "F1+F2 linked Value menu sets both Filter 1 and Filter 2 identically");
    }

    // TX81Z-c13: Right-click / Alt-click on top-bar button never triggers onClick
    if (saveSyxBtn != nullptr) {
        bool rightFired = false;
        auto origClick = saveSyxBtn->onClick;
        saveSyxBtn->onClick = [&]() { rightFired = true; };
        const juce::Point<float> bc(10.0f, 10.0f);
        const auto rMods = juce::ModifierKeys(juce::ModifierKeys::rightButtonModifier);
        auto* btnComp = static_cast<juce::Component*>(saveSyxBtn);
        btnComp->mouseDown(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), bc, rMods,
                                            0.0f, 0.0f, 0.0f, 0.0f, 0.0f, saveSyxBtn, saveSyxBtn,
                                            juce::Time(), bc, juce::Time(), 1, false));
        btnComp->mouseDrag(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), bc.translated(1.0f, 1.0f), rMods,
                                            0.0f, 0.0f, 0.0f, 0.0f, 0.0f, saveSyxBtn, saveSyxBtn,
                                            juce::Time(), bc, juce::Time(), 1, true));
        btnComp->mouseUp(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), bc.translated(1.0f, 1.0f), rMods,
                                          0.0f, 0.0f, 0.0f, 0.0f, 0.0f, saveSyxBtn, saveSyxBtn,
                                          juce::Time(), bc, juce::Time(), 1, true));
        saveSyxBtn->onClick = std::move(origClick);
        check(!rightFired, "TX81Z-c13: Right-click + 1px drag on top-bar button does not fire onClick");
    }

    // Wave 2: Double-click & Value menu reset clear active MIDI CC override even when host param equals default
    if (auto* uDet = proc.apvts().getParameter("openam_unison_detune")) {
        uDet->setValueNotifyingHost(uDet->getDefaultValue());
        const float defRaw = uDet->convertFrom0to1(uDet->getDefaultValue());
        proc.midiCc().assignCc("openam_unison_detune", 92);
        proc.midiCc().applyCc(92, 127);
        check(std::abs(proc.midiCc().valueFor("openam_unison_detune") - defRaw) > 5.0f,
              "CC override moves effective value away from default while host stays at default");
        const auto detPt = virusclassic::ui::Rects::unisonKnobCenter(1);
        const auto lMods = juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier);
        panel.mouseDoubleClick(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), detPt, lMods,
                                                0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &panel, &panel,
                                                juce::Time(), detPt, juce::Time(), 2, false));
        check(std::abs(proc.midiCc().valueFor("openam_unison_detune") - defRaw) < 0.05f,
              "Double-click reset clears MIDI CC override even when host param equals default");
        proc.midiCc().applyCc(92, 127);
        proc.midiCc().resetParamToDefault("openam_unison_detune");
        check(std::abs(proc.midiCc().valueFor("openam_unison_detune") - defRaw) < 0.05f,
              "resetParamToDefault clears MIDI CC override even when host param equals default");
        proc.midiCc().assignCc("openam_unison_detune", -1);
    }

    // Wave 2: Off-keybed glissando drag releases stuck mouse note & JUCE 8 secondary mouseUp guard
    const auto kb = virusclassic::ui::Rects::keybed();
    const juce::Point<float> keyPt(kb.getX() + 25.0f, kb.getBottom() - 20.0f);
    const auto leftMods = juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier);
    const auto rightOnlyMods = juce::ModifierKeys(juce::ModifierKeys::rightButtonModifier);
    panel.mouseDown(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), keyPt, leftMods,
                                     0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &panel, &panel,
                                     juce::Time(), keyPt, juce::Time(), 1, false));
    pumpBlock(proc, nullptr);
    check(proc.heldNotesLo.load() != 0ULL || proc.heldNotesHi.load() != 0ULL,
          "Keybed mouseDown triggers note-on");
    // Secondary right-button mouseUp while left is not reported must not kill active note, Wait:
    // right-only mouseUp (rightButtonModifier && !leftButtonModifier) returns early!
    panel.mouseUp(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), keyPt, rightOnlyMods,
                                   0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &panel, &panel,
                                   juce::Time(), keyPt, juce::Time(), 1, false));
    pumpBlock(proc, nullptr);
    check(proc.heldNotesLo.load() != 0ULL || proc.heldNotesHi.load() != 0ULL,
          "Secondary right-button mouseUp does not prematurely kill active keybed note");
    const juce::Point<float> offKbPt(kb.getX() + 25.0f, kb.getY() - 30.0f);
    panel.mouseDrag(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), offKbPt, leftMods,
                                     0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &panel, &panel,
                                     juce::Time(), keyPt, juce::Time(), 1, true));
    pumpBlock(proc, nullptr);
    check(proc.heldNotesLo.load() == 0ULL && proc.heldNotesHi.load() == 0ULL,
          "Off-keybed glissando drag immediately releases held mouse note");
    panel.mouseUp(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), offKbPt, leftMods,
                                   0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &panel, &panel,
                                   juce::Time(), keyPt, juce::Time(), 1, true));

    // Wave 2: Pitch bend centers on browser close / Esc
    panel.beginPitchDragForTest();
    panel.updatePitchDragForTest(0.65f);
    ed->setBrowserOverlayVisible(true);
    ed->setBrowserOverlayVisible(false);
    check(std::abs(proc.pitchBendNow.load()) < 1e-4f,
          "Closing Patch Browser snaps pitch bend back to center");
}

void testParamLockingSysexAndStateRoundTrip() {
    OpenAMVirusClassicProcessor p1;
    p1.prepareToPlay(48000.0, 128);
    const bool hasRom = p1.hasLoadedRom();
    check(p1.patchManager().banks().size() >= 11, "Patch manager exposes bundled Alan M banks + Banks A-H + Multi");

    // Count total presets (191 Alan M without ROM, or 191 + 1,024 Singles + 128 Multis = 1,343 with ROM)
    int totalPresets = 0;
    for (const auto& b : p1.patchManager().banks())
        totalPresets += static_cast<int>(b.patches.size());
    if (hasRom)
        check(totalPresets == 1343, "191 Alan M + 1,024 Singles + 128 Multis = 1,343 presets loaded");
    if (!hasRom) {
        check(totalPresets == 191 && p1.getCurrentPatchLabel() == "[NO ROM] Click LOAD ROM",
              "Zero-ROM startup exposes 191 Alan M presets and prompts to load ROM");
    }

    // Lock cutoff1 at 33 and assign CC 74
    auto* cutoff1 = p1.apvts().getParameter("cutoff1");
    cutoff1->setValueNotifyingHost(cutoff1->convertTo0to1(33.0f));
    p1.midiCc().setLocked("cutoff1", true);
    p1.midiCc().assignCc("cutoff1", 74);

    // Program change & Randomize preserve locked cutoff1
    p1.selectBankAndProgram(1, 5, true);
    check(juce::roundToInt(p1.apvts().getRawParameterValue("cutoff1")->load()) == 33,
          "Locked cutoff1 preserved across bank/program change");
    p1.triggerRandomSound();
    check(juce::roundToInt(p1.apvts().getRawParameterValue("cutoff1")->load()) == 33,
          "Locked cutoff1 preserved across Random Sound");

    // Live MIDI CC still drives locked parameter per unified locking contract
    juce::MidiBuffer ccBuf;
    ccBuf.addEvent(juce::MidiMessage::controllerEvent(1, 74, 100), 0);
    pumpBlock(p1, &ccBuf);
    check(juce::roundToInt(p1.midiCc().valueFor("cutoff1")) == 100,
          "Locked parameter still responds to live MIDI CC");
    p1.midiCc().clearOverride("cutoff1");

    // SysEx round-trip preserves byte[0]=0x07 and reserved bytes + shared PageA #114..#118 guard
    setParamInt(p1, "delay_time", 88);
    setParamInt(p1, "delay_feedback", 41);
    setParamInt(p1, "delay_rate", 27);
    setParamInt(p1, "delay_depth", 63);
    setParamInt(p1, "delay_lfo_shape", 3);
    setParamInt(p1, "reverb_predelay", 19);
    setParamInt(p1, "reverb_feedback", 52);
    setParamInt(p1, "reverb_decay", 94);
    setParamInt(p1, "reverb_type", 2);
    setParamInt(p1, "reverb_damping", 77);

    setParamInt(p1, "delay_rev_mode", 2); // Reverb mode
    std::array<uint8_t, 256> revDump{};
    p1.exportSingleDumpBytes(revDump);
    check(revDump[114] == 19u && revDump[115] == 52u && revDump[116] == 94u &&
              revDump[117] == 2u && revDump[118] == 77u,
          "Reverb mode export writes reverb #114..#118 without delay clobber");

    setParamInt(p1, "delay_rev_mode", 1); // Delay mode
    std::array<uint8_t, 256> dump{};
    p1.exportSingleDumpBytes(dump);
    check(dump[0] == 0x07u, "Exported single preserves OS 4.90 version byte 0x07");
    check(dump[114] == 88u && dump[115] == 41u && dump[116] == 27u &&
              dump[117] == 63u && dump[118] == 3u,
          "Delay mode export writes delay #114..#118 without reverb clobber");
    const auto syx = virusclassic::buildSingleDumpSysex(1, 0, dump.data());
    check(syx.size() == 267, "Single dump SysEx is 267 bytes");
    const auto parsed = virusclassic::parseSingleDumpsFromSysex(syx.data(), syx.size());
    check(parsed.size() == 1 && parsed[0][0] == 0x07u && parsed[0][114] == 88u,
          "SysEx round-trip parses 267-byte dump verbatim");

    auto badChecksum = syx;
    badChecksum[265] ^= 0x01u;
    check(virusclassic::parseSingleDumpsFromSysex(badChecksum.data(), badChecksum.size()).empty(),
          "267-byte single dump with bad checksum is rejected");
    auto badHighBit = syx;
    badHighBit[20] |= 0x80u;
    check(virusclassic::parseSingleDumpsFromSysex(badHighBit.data(), badHighBit.size()).empty(),
          "267-byte single dump with non-7-bit payload byte is rejected");

    auto virusADump = dump;
    virusADump[0] = 0x01u;
    const auto virusASyx = virusclassic::buildSingleDumpSysex(1, 2, virusADump.data());
    const auto parsedA = virusclassic::parseSingleDumpsWithAddressFromSysex(virusASyx.data(), virusASyx.size());
    check(parsedA.size() == 1 && parsedA[0].data[0] == 0x01u && parsedA[0].bank == 1u && parsedA[0].program == 2u,
          "Single dump parser accepts ver < 5 (Virus A) with address");

    // SysEx import respects locked cutoff1
    auto modDump = dump;
    modDump[40] = 111u;
    p1.applySingleDumpBytes(modDump.data(), true);
    check(juce::roundToInt(p1.apvts().getRawParameterValue("cutoff1")->load()) == 33,
          "Locked cutoff1 preserved across SysEx Single import");

    setParamInt(p1, "mod1_dst1", 122);
    std::array<uint8_t, 256> destDump{};
    p1.exportSingleDumpBytes(destDump);
    check(destDump[128 + 65] == 116u, "Mod 1 Dest 1 past the OS 4.90 table exports as 116 (ArpPattern)");

    // State round-trip (APVTS + CC map + locks + 128 KB NVRAM)
    p1.apvts().getParameter("openam_unison_on")->setValueNotifyingHost(1.0f);
    juce::MemoryBlock state;
    p1.getStateInformation(state);
    check(state.getSize() > 10000, "State includes 128 KB NVRAM payload");

    OpenAMVirusClassicProcessor p2;
    // Lock resonance1 in p2 before recall -> prevLock == true must persist
    auto* res2 = p2.apvts().getParameter("resonance1");
    res2->setValueNotifyingHost(res2->convertTo0to1(91.0f));
    p2.midiCc().setLocked("resonance1", true);
    auto* unison2 = p2.apvts().getParameter("openam_unison_on");
    unison2->setValueNotifyingHost(0.6f);

    p2.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    check(unison2->getValue() == 1.0f, "Bool parameter set to a raw 0.6 returns to the saved 1 on recall");
    check(p2.midiCc().assignment("cutoff1") == 74, "CC 74 mapping restored");
    check(p2.midiCc().isLocked("cutoff1"), "Saved lock on cutoff1 restored");
    check(p2.midiCc().isLocked("resonance1"), "Existing prevLock on resonance1 preserved on recall");
    check(juce::roundToInt(p2.apvts().getRawParameterValue("resonance1")->load()) == 91,
          "Existing prevLock value on resonance1 preserved on recall");
    check(p2.getCurrentProgram() == 5, "Program index restored");

    // Runtime custom ROM override (.bin) and OS 4.90 hardware bank ranges (only when a user ROM is available)
    if (hasRom) {
        const std::string romPath = virusclassic::VirusClassicRomLoader::findDefaultRomPath();
        if (!romPath.empty()) {
            virusclassic::VirusClassicRomImage romImg;
            check(virusclassic::VirusClassicRomLoader::loadFromFile(romPath, romImg) && romImg.valid,
                  "External Virus Classic ROM loads cleanly for .bin round-trip");
            const juce::File tmpBin = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                          .getChildFile("openam_vc_test_rom.bin");
            tmpBin.deleteFile();
            {
                auto fos = tmpBin.createOutputStream();
                if (fos != nullptr)
                    fos->write(romImg.flash.data(), romImg.flash.size());
            }
            check(p2.loadRomFromFile(tmpBin) && p2.hasLoadedRom(), "Runtime custom .bin ROM loads and boots");
            tmpBin.deleteFile();
        }

        // OS 4.90 ranges survive export and host state: F025 arp pattern 33, C000 arp clock 17, C033 input select 4.
        OpenAMVirusClassicProcessor p3;
        std::array<uint8_t, 256> wide{};
        p3.selectBankAndProgram(5, 25, false);
        p3.exportSingleDumpBytes(wide);
        check(wide[128 + 2] == 33u, "F025 export keeps arp pattern 33");
        p3.selectBankAndProgram(2, 0, false);
        p3.exportSingleDumpBytes(wide);
        check(wide[128 + 17] == 17u, "C000 export keeps arp clock 17 (1/1)");
        p3.selectBankAndProgram(2, 33, false);
        p3.exportSingleDumpBytes(wide);
        check(wide[102] == 4u, "C033 export keeps input select 4");
        juce::MemoryBlock wideState;
        p3.getStateInformation(wideState);
        OpenAMVirusClassicProcessor p4;
        p4.setStateInformation(wideState.getData(), static_cast<int>(wideState.getSize()));
        p4.exportSingleDumpBytes(wide);
        check(wide[102] == 4u, "C033 input select 4 survives a host state round trip");
    }
}

void testMultiPartMixerAddressesParts() {
    // Factory multi 0 puts Part 11 on MIDI channel 14, so a CC on channel 11 reaches no part.
    OpenAMVirusClassicProcessor mp;
    if (!mp.hasLoadedRom())
        return;
    mp.prepareToPlay(48000.0, 512);
    mp.selectBankAndProgram(8, 0, false);
    mp.forceRenderBoardMs(800);
    mp.forceSyncTelemetryNow();
    mp.syncLiveEditBufferToApvts(mp.captureUiSnapshot(false));
    const int syncedP1Vol = juce::roundToInt(mp.apvts().getRawParameterValue("part01_vol")->load());
    const int syncedP11Pan = juce::roundToInt(mp.apvts().getRawParameterValue("part11_pan")->load());
    check(syncedP1Vol == static_cast<int>(mp.readSysRamByteForTest(0x0207u) & 0x7Fu) &&
              syncedP11Pan == static_cast<int>(mp.readSysRamByteForTest(0x0C0Au) & 0x7Fu),
          "Multi Mix APVTS strips sync live Multi part volumes and pans from board sysRam");
    setParamInt(mp, "part11_vol", 13);
    setParamInt(mp, "part11_pan", 7);
    juce::AudioBuffer<float> buf(2, 512);
    juce::MidiBuffer midi;
    for (int i = 0; i < 16; ++i)
        mp.processBlock(buf, midi);
    mp.forceRenderBoardMs(200);
    check(mp.readSysRamByteForTest(0x0C07u) == 13u && mp.readSysRamByteForTest(0x0C0Au) == 7u,
          "Part 11 Vol and Pan reach multi part 11 (sysRam 0x0C07 / 0x0C0A)");
}

void testOs490ParamsDeepEditAndUserBanks() {
    OpenAMVirusClassicProcessor proc;
    proc.prepareToPlay(48000.0, 128);
    check(virusclassic::paramSpecs().size() == 217u, "OS 4.90 paramSpecs has 217 parameters");
    check(std::strcmp(virusclassic::kClockDivNames[16], "3/4") == 0, "kClockDivNames[16] is 3/4");
    const auto* drModeSpec = virusclassic::findParamSpec("delay_rev_mode");
    check(drModeSpec != nullptr && drModeSpec->numChoices == 26 && drModeSpec->maxVal == 25 &&
              std::strcmp(virusclassic::kDelayReverbModeNames[25], "Pattern 5+5") == 0,
          "delay_rev_mode has 26 verified OS 4.90 entries (0..25)");
    check(std::strcmp(virusclassic::kModSourceNames[19], "AmpEnv") == 0 &&
              std::strcmp(virusclassic::kModSourceNames[20], "FiltEnv") == 0 &&
              std::strcmp(virusclassic::kModSourceNames[21], "Lfo 1") == 0 &&
              std::strcmp(virusclassic::kModSourceNames[26], "Keyflw") == 0 &&
              std::strcmp(virusclassic::kModSourceNames[27], "Random") == 0,
          "kModSourceNames[19..27] matches live OS 4.90 ordering");

    static constexpr const char* kRemovedIds[] = {
        "pure_tuning", "eq_mode", "eq_low_freq", "eq_low_gain", "eq_mid_freq", "eq_mid_gain",
        "eq_mid_q", "eq_high_freq", "eq_high_gain", "vocoder_mod_off", "vocoder_mod_spd",
        "vocoder_mod_q", "vocoder_balance", "vocoder_spec", "vocoder_atk", "vocoder_rel",
        "mod4_src", "mod4_dst1", "mod4_amt1", "mod5_src", "mod5_dst1", "mod5_amt1",
        "mod6_src", "mod6_dst1", "mod6_amt1"
    };
    bool allRemovedAbsent = true;
    for (const char* id : kRemovedIds) {
        if (proc.apvts().getParameter(id) != nullptr || virusclassic::findParamSpec(id) != nullptr)
            allRemovedAbsent = false;
    }
    check(allRemovedAbsent, "All 25 non-existent Virus C/TI parameter IDs are removed");

    static constexpr const char* kAddedIds[] = {
        "reverb_feedback", "flt1_env_pol", "flt2_env_pol", "cutoff_link", "flt_keyfollow_base",
        "vel_osc1_shape", "vel_osc2_shape", "vel_pw", "vel_fm_amt", "vel_flt1_env",
        "vel_flt2_env", "vel_reso1", "vel_reso2", "second_out_bal", "vel_volume",
        "vel_panorama", "mod3_dst2", "mod3_amt2", "mod3_dst3", "mod3_amt3",
        "distortion_curve", "distortion_int", "category1", "category2"
    };
    bool allAddedPresent = true;
    for (const char* id : kAddedIds) {
        if (proc.apvts().getParameter(id) == nullptr || virusclassic::findParamSpec(id) == nullptr)
            allAddedPresent = false;
    }
    check(allAddedPresent, "All 24 verified OS 4.90 parameter IDs are present");

    const auto* lfo3Amt = virusclassic::findParamSpec("lfo3_amt");
    check(lfo3Amt != nullptr && !lfo3Amt->bipolar && lfo3Amt->defaultVal == 0,
          "lfo3_amt is unipolar with default 0");
    const auto* outSel = virusclassic::findParamSpec("output_select");
    check(outSel != nullptr && outSel->page == virusclassic::ParamPage::PageC &&
              outSel->index == virusclassic::kPageCSecondOutSel && outSel->defaultVal == 0,
          "output_select maps to PageC #45 with default 0");
    const auto* phaserMode = virusclassic::findParamSpec("phaser_mode");
    check(phaserMode != nullptr && phaserMode->defaultVal == 3 && phaserMode->numChoices == 6,
          "phaser_mode is 6-stage 0-based with default 3");
    const auto* osc3Mode = virusclassic::findParamSpec("osc3_mode");
    check(osc3Mode != nullptr && osc3Mode->minVal == 0 && osc3Mode->maxVal == 67 &&
              virusclassic::formatParamValue(*osc3Mode, 6) == "Wave 3" &&
              virusclassic::formatParamValue(*osc3Mode, 67) == "Wave 64",
          "osc3_mode spans 0..67 and formats Wave 3 to Wave 64, as the OS 4.90 LCD shows");
    auto hostText = [](const char* id, int v) {
        const auto* spec = virusclassic::findParamSpec(id);
        return spec != nullptr ? virusclassic::formatParamValue(*spec, v) : juce::String();
    };
    check(hostText("clock_tempo", 57) == "120 BPM" && hostText("arp_swing", 127) == "75.0%" &&
              hostText("arp_octave", 3) == "4" && hostText("flt_keyfollow_base", 36) == "C1" &&
              hostText("lfo1_shape", 0) == "Sin" && hostText("lfo3_shape", 67) == "Wave 64" &&
              hostText("mod1_dst1", 24) == "Cutoff" && hostText("lfo2_assign_dst", 122) == "ArpPattern",
          "Host text shows OS 4.90 units, LFO shapes and destination names");
    check(hostText("osc1_wave", 0) == "Sin" && hostText("osc1_wave", 1) == "Tri" &&
              hostText("osc2_wave", 2) == "Wave 3" && hostText("osc2_wave", 63) == "Wave 64",
          "Osc 1/2 Wave Sel host text matches the OS 4.90 LCD: Sin, Tri, Wave 3 to Wave 64");
    // Every shown host value must parse back to the same text.
    int roundTrips = 0, rawMisses = 0, misses = 0;
    for (const auto& spec : virusclassic::paramSpecs()) {
        auto* param = proc.apvts().getParameter(spec.id);
        if (param == nullptr || (spec.choices != nullptr && spec.numChoices > 1))
            continue;
        for (int v = spec.minVal; v <= spec.maxVal; ++v) {
            const auto text = param->getText(param->convertTo0to1(static_cast<float>(v)), 64);
            const int back = juce::roundToInt(param->convertFrom0to1(param->getValueForText(text)));
            const int raw = std::clamp(text.getIntValue(), spec.minVal, spec.maxVal);
            ++roundTrips;
            rawMisses += (virusclassic::formatParamValue(spec, raw) != text) ? 1 : 0;
            misses += (virusclassic::formatParamValue(spec, back) != text) ? 1 : 0;
        }
    }
    std::printf("VC-004 round trip: %d values, %d wrong with a raw number parse, %d wrong now\n",
                roundTrips, rawMisses, misses);
    check(roundTrips > 0 && misses == 0, "Every shown host value parses back to the same text");

    // Toast sequence counter increments even for repeated identical messages
    proc.setStatusToast("Same");
    const uint64_t seq1 = proc.getStatusToastSeq();
    proc.setStatusToast("Same");
    check(proc.getStatusToastSeq() == seq1 + 1u, "Repeated identical status toast increments sequence");

    // mutatePatch honors locks
    setParamInt(proc, "cutoff1", 42);
    proc.midiCc().setLocked("cutoff1", true);
    proc.mutatePatch(0.20f);
    check(juce::roundToInt(proc.apvts().getRawParameterValue("cutoff1")->load()) == 42,
          "mutatePatch preserves locked cutoff1");

    const bool hasRom = proc.hasLoadedRom();
    if (hasRom) {
        // captureCurrentEditBuffer reads live Single edit buffer (sysRam[0..255]) first, not stale ROM preset slot.
        proc.selectBankAndProgram(0, 0, false);
        pumpBlock(proc);
        proc.forceRenderBoardMs(80);
        std::array<uint8_t, 256> ebBefore{};
        proc.captureCurrentEditBufferForTest(ebBefore.data());
        const uint8_t targetNoiseColor = (ebBefore[39] == 101u) ? 55u : 101u;
        juce::MidiBuffer editMidi;
        editMidi.addEvent(juce::MidiMessage::controllerEvent(1, 39, targetNoiseColor), 0); // PageA #39 Noise Color
        pumpBlock(proc, &editMidi);
        proc.forceRenderBoardMs(80);
        std::array<uint8_t, 256> ebAfter{};
        proc.captureCurrentEditBufferForTest(ebAfter.data());
        check(ebAfter[39] == targetNoiseColor, "captureCurrentEditBuffer reads live edit buffer first");

        // >= 24 locked parameters finish pendingReassertLocks_ across consecutive audio blocks (no infinite loop).
        const auto& specs = virusclassic::paramSpecs();
        int lockedCount = 0;
        for (const auto& s : specs) {
            if (s.page != virusclassic::ParamPage::PageA || virusclassic::isSharedReverbParam(s) ||
                virusclassic::isSharedDelayParam(s))
                continue;
            proc.midiCc().setLocked(s.id, true);
            if (++lockedCount >= 30)
                break;
        }
        proc.selectBankAndProgram(0, 1, true);
        pumpBlock(proc);
        const bool stillPendingAfter1 = proc.hasPendingLockReassertForTest();
        for (int i = 0; i < 4; ++i)
            pumpBlock(proc);
        check(lockedCount == 30 && stillPendingAfter1 && !proc.hasPendingLockReassertForTest(),
              "30 locked parameters finish pendingReassertLocks_ across audio blocks");

        // Live OS 4.90 Multi selection with default MultiPrgChg=0 (sysRam[0x2456])
        {
            auto renderAudioMs = [&](OpenAMVirusClassicProcessor& p, int totalMs) {
                const int blocks = std::max(1, (totalMs * 48) / 512 + 1);
                juce::AudioBuffer<float> buf(2, 512);
                juce::MidiBuffer m;
                for (int i = 0; i < blocks; ++i) {
                    buf.clear();
                    m.clear();
                    p.processBlock(buf, m);
                }
            };
            OpenAMVirusClassicProcessor mp;
            mp.prepareToPlay(48000.0, 512);
            auto st = mp.getExtendedSettings();
            st.rt.midiOutEnabled = false;
            mp.applyExtendedSettings(st);
            check(mp.readSysRamByteForTest(0x2456u) == 0u,
                  "OS 4.90 defaults sysRam[0x2456] (PageC #86 MultiPrgChg) to 0");
            mp.selectBankAndProgram(8, 1, false);
            renderAudioMs(mp, 600);
            const auto m1Snap = mp.captureUiSnapshot(true);
            check(mp.readSysRamByteForTest(0x7F02u) == 2u && mp.readSysRamByteForTest(0x7F2Du) == 1u &&
                      mp.readSysRamByteForTest(0x2456u) == 0u &&
                      juce::String(m1Snap.lcdLine0).contains("M1"),
                  "selectBankAndProgram(8, 1) from Single switches to M1 and restores sysRam[0x2456] to 0");
            juce::MidiBuffer extPc;
            extPc.addEvent(juce::MidiMessage::programChange(1, 2), 0);
            juce::AudioBuffer<float> pcBuf(2, 512);
            pcBuf.clear();
            mp.processBlock(pcBuf, extPc);
            renderAudioMs(mp, 200);
            check(mp.readSysRamByteForTest(0x7F2Du) == 1u && mp.readSysRamByteForTest(0x2456u) == 0u &&
                      mp.getCurrentProgram() == 1,
                  "External MIDI PC respects restored MultiPrgChg=0 and leaves Multi at M1");
            mp.selectBankAndProgram(8, 3, false);
            mp.selectBankAndProgram(8, 5, false);
            mp.forceRenderBoardMs(350);
            check(mp.readSysRamByteForTest(0x7F2Du) == 5u && mp.readSysRamByteForTest(0x2456u) == 0u,
                  "Already-in-Multi coalesced selectBankAndProgram(8, 5) switches to M5 and restores sysRam[0x2456] to 0");
            // Verify aborting mid-flight back to Single still restores sysRam[0x2456] to 0
            mp.selectBankAndProgram(8, 2, false);
            mp.forceRenderBoardMs(15);
            mp.selectBankAndProgram(0, 0, false);
            mp.forceRenderBoardMs(300);
            check(mp.readSysRamByteForTest(0x7F02u) == 0u && mp.readSysRamByteForTest(0x2456u) == 0u,
                  "Switching Multi->Single mid-toggle restores sysRam[0x2456] to 0");
        }
    }

    // Multi-mode switching (bank 8 <-> bank 0)
    proc.selectBankAndProgram(8, 0, true);
    pumpBlock(proc);
    check(proc.getCurrentProgram() == 0, "Multi-mode bank switch selects program 0");
    proc.selectBankAndProgram(0, 0, true);
    pumpBlock(proc);

    // User-bank CRUD persistence & path-traversal rejection (isolated temp root)
    check(proc.createUserPatchBank("TestBank"), "createUserPatchBank succeeds");
    check(proc.saveCurrentPatchToUserBank("MyLead", "Lead", "user_TestBank"),
          "saveCurrentPatchToUserBank persists patch");
    check(!proc.saveCurrentPatchToUserBank("Bad", "Lead", "user_../escape"),
          "saveCurrentPatchToUserBank rejects path traversal");
    check(!proc.saveCurrentPatchToUserBank("Bad", "Lead", "user_a/b"),
          "saveCurrentPatchToUserBank rejects path separator");
    check(!proc.saveCurrentPatchToUserBank("Bad", "Lead", "user_a\\b"),
          "saveCurrentPatchToUserBank rejects backslash separator");
    check(!proc.saveCurrentPatchToUserBank("Bad", "Lead", "user_.."),
          "saveCurrentPatchToUserBank rejects dot-dot bank");
    check(!proc.saveCurrentPatchToUserBank("Bad", "Lead", "user_."),
          "saveCurrentPatchToUserBank rejects dot bank");
    check(!proc.saveCurrentPatchToUserBank("Bad", "Lead", "other_bank"),
          "saveCurrentPatchToUserBank rejects non-user_ prefix");
    check(!proc.createUserPatchBank(".."), "createUserPatchBank rejects dot-dot name");
    check(!proc.deleteUserPatchBank("user_."), "deleteUserPatchBank rejects dot bank");
    check(proc.renameUserPatchBank("user_TestBank", "RenamedBank"), "renameUserPatchBank succeeds");
    check(!proc.renameUserPatchBank("user_../escape", "Nope"), "renameUserPatchBank rejects traversal");
    check(proc.getUserBanksRoot().getChildFile("RenamedBank").getChildFile("MyLead.syx").existsAsFile(),
          "Saved user patch persists across bank rename");
    check(proc.duplicateUserPatchBank("user_RenamedBank"), "duplicateUserPatchBank succeeds");
    check(!proc.deleteUserPatchBank("user_../escape"), "deleteUserPatchBank rejects traversal");
    check(proc.deleteUserPatchBank("user_RenamedBank"), "deleteUserPatchBank removes renamed bank");
    check(proc.deleteUserPatchBank("user_RenamedBank Copy"), "deleteUserPatchBank removes duplicated bank");

    // Overwriting a custom-category user patch with a standard category or "Off" clears customCategory
    check(proc.saveCurrentPatchToUserBank("CatPatch", "MyCustomCat", "user_User"),
          "saveCurrentPatchToUserBank writes custom-category patch");
    const auto catUri = proc.getUserBanksRoot().getChildFile("User").getChildFile("CatPatch.syx").getFullPathName();
    check(proc.patchManager().metadataFor(catUri).customCategory == "MyCustomCat",
          "Custom category stored in metadata overlay");
    check(proc.saveCurrentPatchToUserBank("CatPatch", "Lead", "user_User"),
          "Overwrite custom-category patch with standard category");
    check(proc.patchManager().metadataFor(catUri).customCategory.isEmpty(),
          "Overwriting with standard category clears stale customCategory");
    check(proc.saveCurrentPatchToUserBank("CatPatch", "AnotherCustom", "user_User"),
          "Restore custom category before Off overwrite");
    check(proc.saveCurrentPatchToUserBank("CatPatch", "Off", "user_User"),
          "Overwrite custom-category patch with Off");
    check(proc.patchManager().metadataFor(catUri).customCategory.isEmpty(),
          "Overwriting with Off clears stale customCategory");
    check(proc.deleteUserPatchBank("user_User"), "Cleanup user_User bank after category checks");

    // Editor honors qwertyCaptureEnabled=false default, clamps oversized saved size, and keeps Deep Edit tabs valid
    check(!proc.getExtendedSettings().qwertyCaptureEnabled, "qwertyCaptureEnabled defaults to false");
    proc.setSavedEditorSize(9999, 9999);
    std::unique_ptr<OpenAMVirusClassicEditor> ed(static_cast<OpenAMVirusClassicEditor*>(proc.createEditor()));
    const int maxH = juce::roundToInt((virusclassic::ui::kBaseH + OpenAMVirusClassicEditor::kFooterH) * 1.50f);
    check(ed->getWidth() <= 2760 && ed->getHeight() <= maxH, "Oversized saved editor size is clamped");
    if (const auto* disp = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()) {
        if (disp->userArea.getWidth() >= 920 && disp->userArea.getHeight() >= 380) {
            check(ed->getWidth() <= disp->userArea.getWidth() &&
                      ed->getHeight() <= disp->userArea.getHeight(),
                  "Restored editor size is clamped to display userArea");
        }
    }
    check(!ed->keyStateChanged(true), "Disabled QWERTY capture does not swallow keyStateChanged");

    bool allKnobsValid = true;
    for (const auto& kd : virusclassic::ui::knobDefs()) {
        if (proc.apvts().getParameter(kd.paramId) == nullptr)
            allKnobsValid = false;
    }
    check(allKnobsValid && virusclassic::ui::knobDefs().size() == 32u,
          "All 32 front-panel knob param IDs exist in APVTS");

    ed->setSize(static_cast<int>(virusclassic::ui::kBaseW),
                static_cast<int>(virusclassic::ui::kBaseH) + OpenAMVirusClassicEditor::kFooterH);
    check(ed->panel().getBoundsInParent().getBottom() == ed->getHeight() - OpenAMVirusClassicEditor::kFooterH,
          "Normal view panel stops above 20 px version footer");
    ed->panel().setDrawerMode(virusclassic::ui::VirusClassicPanel::DrawerMode::DeepEdit);
    check(ed->panel().getBoundsInParent().getBottom() == ed->getHeight() - OpenAMVirusClassicEditor::kFooterH,
          "Deep Edit view panel stops above 20 px version footer");
    for (int t = 0; t < 6; ++t) {
        ed->panel().setDeepEditTab(t);
        const auto errs = ed->panel().verifyLayoutInvariants();
        for (const auto& e : errs)
            std::printf("DEEP TAB %d INVARIANT FAIL: %s\n", t, e.toRawUTF8());
        check(errs.empty(), "Deep Edit tab layout has zero overlaps or OOB");
    }
    ed->panel().setDrawerMode(virusclassic::ui::VirusClassicPanel::DrawerMode::Silicon);
    check(ed->panel().getBoundsInParent().getBottom() == ed->getHeight() - OpenAMVirusClassicEditor::kFooterH,
          "Silicon view panel stops above 20 px version footer");
    ed->panel().setDrawerMode(virusclassic::ui::VirusClassicPanel::DrawerMode::None);

    // Verify Analog Unison Ensemble parameters exist and process cleanly when enabled
    auto* uOn = proc.apvts().getParameter("openam_unison_on");
    auto* uModel = proc.apvts().getParameter("openam_unison_model");
    auto* uVoices = proc.apvts().getParameter("openam_unison_voices");
    auto* uDetune = proc.apvts().getParameter("openam_unison_detune");
    auto* uSpread = proc.apvts().getParameter("openam_unison_spread");
    check(uOn != nullptr && uModel != nullptr && uVoices != nullptr && uDetune != nullptr && uSpread != nullptr,
          "Analog Unison APVTS parameters exist alongside 217 OS 4.90 paramSpecs");
    if (uOn != nullptr) {
        uOn->setValueNotifyingHost(1.0f);
        pumpBlock(proc);
        uOn->setValueNotifyingHost(0.0f);
    }

    // Smooth release tail across 10 ms windows with 6-voice AnalogUnisonEnsemble active
    if (hasRom) {
        OpenAMVirusClassicProcessor relProc;
        relProc.setPlayConfigDetails(0, 2, 48000.0, 480);
        relProc.prepareToPlay(48000.0, 480);
        auto relExt = relProc.getExtendedSettings();
        relExt.rt.midiOutEnabled = false;
        relProc.applyExtendedSettings(relExt);
        if (auto* relUniOn = relProc.apvts().getParameter("openam_unison_on"))
            relUniOn->setValueNotifyingHost(1.0f);
        if (auto* relUniVoices = relProc.apvts().getParameter("openam_unison_voices"))
            relUniVoices->setValueNotifyingHost(relUniVoices->convertTo0to1(6.0f));

        juce::AudioBuffer<float> win(relProc.getTotalNumOutputChannels(), 480);
        auto stepWin = [&](juce::MidiBuffer& midi, float* outPeak) {
            win.clear();
            relProc.processBlock(win, midi);
            midi.clear();
            if (outPeak != nullptr)
                *outPeak = std::max(*outPeak, std::max(win.getMagnitude(0, 0, 480), win.getMagnitude(1, 0, 480)));
            const float rL = win.getRMSLevel(0, 0, 480);
            const float rR = win.getRMSLevel(1, 0, 480);
            return std::sqrt(0.5f * (rL * rL + rR * rR));
        };

        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::controllerEvent(1, 32, 2), 0);
        midi.addEvent(juce::MidiMessage::programChange(1, 127), 0);
        std::vector<float> pcSettle(25);
        std::generate(pcSettle.begin(), pcSettle.end(), [&] { return stepWin(midi, nullptr); });

        midi.addEvent(juce::MidiMessage::controllerEvent(1, 112, 0), 0);
        midi.addEvent(juce::MidiMessage::controllerEvent(1, 113, 0), 0);
        midi.addEvent(juce::MidiMessage::controllerEvent(1, 40, 127), 0);
        midi.addEvent(juce::MidiMessage::controllerEvent(1, 54, 127), 0);
        midi.addEvent(juce::MidiMessage::controllerEvent(1, 56, 64), 0);
        midi.addEvent(juce::MidiMessage::controllerEvent(1, 61, 127), 0);
        midi.addEvent(juce::MidiMessage::controllerEvent(1, 63, 64), 0);
        std::vector<float> ccSettle(10);
        std::generate(ccSettle.begin(), ccSettle.end(), [&] { return stepWin(midi, nullptr); });

        midi.addEvent(juce::MidiMessage::noteOn(1, 60, juce::uint8(100)), 0);
        std::vector<float> holdRms(50);
        std::generate(holdRms.begin(), holdRms.end(), [&] { return stepWin(midi, nullptr); });
        const float sustainRms = 0.25f * (holdRms[46] + holdRms[47] + holdRms[48] + holdRms[49]);

        midi.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
        std::vector<float> relRms(400);
        int winIdx = 0;
        float tailPeak = 0.0f;
        std::generate(relRms.begin(), relRms.end(), [&] {
            float* pkPtr = (winIdx >= 380) ? &tailPeak : nullptr;
            ++winIdx;
            return stepWin(midi, pkPtr);
        });

        auto toDb = [sustainRms](float rms) {
            return 20.0f * std::log10(std::max(rms, 1.0e-9f) / std::max(sustainRms, 1.0e-9f));
        };
        const int deepTailWins = static_cast<int>(std::count_if(relRms.begin(), relRms.end(), [&](float rms) {
            const float db = toDb(rms);
            return db >= -80.0f && db <= -55.0f;
        }));
        const bool hasCliff = std::adjacent_find(relRms.begin(), relRms.end(), [&](float prev, float next) {
            const float prevDb = toDb(prev);
            const float dropDb = prevDb - toDb(next);
            if (prevDb > -38.0f && next < 1.0e-4f) return true;
            return prevDb > -75.0f && dropDb > 12.0f;
        }) != relRms.end();
        check(sustainRms > 0.015f && !hasCliff && deepTailWins >= 20 && tailPeak < 1.0e-4f,
              "C127 dry saw + 6v AnalogUnisonEnsemble release fades smoothly through -55..-80 dB to silence");
    }
}

void testReviewFixups() {
    OpenAMVirusClassicProcessor proc;
    proc.prepareToPlay(48000.0, 128);
    proc.selectBankAndProgram(0, 0, false);
    pumpBlock(proc);
    proc.forceRenderBoardMs(80);

    // Non-standalone metronome is a strict no-op (no writes to audio or singleton state).
    auto& bridge = suite::StandaloneAudioBridge::instance();
    check(!bridge.isStandaloneRuntime(), "Test host is not standalone runtime");
    float silentL[16]{};
    float silentR[16]{};
    bridge.mixMetronomeIfEnabled(silentL, silentR, 16, 48000.0);
    bool allZero = true;
    for (int i = 0; i < 16; ++i)
        allZero = allZero && silentL[i] == 0.0f && silentR[i] == 0.0f;
    check(allZero, "mixMetronomeIfEnabled leaves audio untouched outside standalone");

    // nrpnEnabled=false gates Virus SysEx parameter changes but passes Page A CC 38/98/99.
    const bool hasRom = proc.hasLoadedRom();
    if (hasRom) {
        auto settings = proc.getExtendedSettings();
        settings.rt.nrpnEnabled = false;
        proc.applyExtendedSettings(settings);
        std::array<uint8_t, 256> eb0{};
        proc.captureCurrentEditBufferForTest(eb0.data());
        const uint8_t targetNoise = (eb0[39] == 77u) ? 33u : 77u;
        const uint8_t targetRing = (eb0[38] == 88u) ? 22u : 88u;
        const uint8_t targetDetune = (eb0[98] == 66u) ? 14u : 66u;
        uint8_t syx[11]{};
        const int syxLen = virusclassic::buildParamChangeSysex(virusclassic::ParamPage::PageA, 0x40u, 39u, targetNoise, syx);
        juce::MidiBuffer midi;
        midi.addEvent(syx, syxLen, 0);
        midi.addEvent(juce::MidiMessage::controllerEvent(1, 38, targetRing), 1);
        midi.addEvent(juce::MidiMessage::controllerEvent(1, 98, targetDetune), 2);
        pumpBlock(proc, &midi);
        proc.forceRenderBoardMs(80);
        std::array<uint8_t, 256> eb1{};
        proc.captureCurrentEditBufferForTest(eb1.data());
        check(eb1[39] == eb0[39], "nrpnEnabled=false blocks Virus SysEx param change");
        check(eb1[38] == targetRing && eb1[98] == targetDetune,
              "nrpnEnabled=false preserves live Page A CC 38 (RingMod) and CC 98 (Unison Detune)");
    }

    // patchLabelSeq_ increments on user save, same-slot MIDI PC, revert, and undo.
    const uint64_t lbl0 = proc.getPatchLabelSeq();
    check(proc.saveCurrentPatchToUserBank("LabelTest", "Lead", "user_Label"), "Save user patch for label seq test");
    const uint64_t lbl1 = proc.getPatchLabelSeq();
    check(lbl1 > lbl0 && proc.getCurrentPatchLabel().startsWith("[USR] "),
          "User patch save advances patchLabelSeq_");
    juce::MidiBuffer pcMidi;
    pcMidi.addEvent(juce::MidiMessage::programChange(1, 0), 0);
    pumpBlock(proc, &pcMidi);
    const uint64_t lbl2 = proc.getPatchLabelSeq();
    check(lbl2 > lbl1 && !proc.getCurrentPatchLabel().startsWith("[USR] "),
          "Same-slot MIDI PC clears user label and advances patchLabelSeq_");
    proc.revertCurrentPatch();
    const uint64_t lbl3 = proc.getPatchLabelSeq();
    check(lbl3 > lbl2, "revertCurrentPatch advances patchLabelSeq_");
    check(proc.performUndo() && proc.getPatchLabelSeq() > lbl3,
          "performUndo advances patchLabelSeq_");
    check(proc.deleteUserPatchBank("user_Label"), "Cleanup user_Label bank");

    // Full SysEx ring: applySingleDumpBytes and importSysexFile fail without mutating APVTS/edit buffer.
    pumpBlock(proc);
    std::array<uint8_t, 256> baseDump{};
    proc.exportSingleDumpBytes(baseDump);
    bool saturated = false;
    for (int i = 0; i < 32; ++i) {
        if (!proc.applySingleDumpBytes(baseDump.data(), false)) {
            saturated = true;
            break;
        }
    }
    check(saturated, "SysEx ring saturates after rapid enqueues");
    const auto* ringSpec = virusclassic::findParamSpec("ringmod_vol");
    const int ringBefore = juce::roundToInt(proc.apvts().getRawParameterValue("ringmod_vol")->load());
    std::array<uint8_t, 256> mutated = baseDump;
    mutated[ringSpec->index] = static_cast<uint8_t>((ringBefore + 19) & 0x7F);
    check(!proc.applySingleDumpBytes(mutated.data(), false),
          "applySingleDumpBytes returns false when SysEx ring is full");
    check(juce::roundToInt(proc.apvts().getRawParameterValue("ringmod_vol")->load()) == ringBefore,
          "Failed applySingleDumpBytes leaves APVTS unchanged");
    std::array<uint8_t, 256> afterFailDump{};
    proc.exportSingleDumpBytes(afterFailDump);
    check(afterFailDump[ringSpec->index] == static_cast<uint8_t>(ringBefore),
          "Failed applySingleDumpBytes leaves savedEditBuffer_ unchanged");
    const auto tmpSyx = juce::File::getSpecialLocation(juce::File::tempDirectory)
                            .getChildFile("openam_vc_full_ring_test.syx");
    const auto frame = virusclassic::buildSingleDumpSysex(0x00u, 0x40u, mutated.data());
    check(suite::LastSessionState::writeFileAtomic(tmpSyx, frame.data(), frame.size()),
          "Shared writeFileAtomic writes temp .syx");
    check(suite::LastSessionState::isPluginHelperProcessName("python") &&
              suite::LastSessionState::isPluginHelperProcessName("python3") &&
              suite::LastSessionState::isPluginHelperProcessName("python3.12") &&
              suite::LastSessionState::isPluginHelperProcessName("pythonw") &&
              !suite::LastSessionState::isPluginHelperProcessName("reaper"),
          "LastSessionState excludes python/python3*/pythonw helper processes");
    juce::String importStatus;
    check(!proc.importSysexFile(tmpSyx, &importStatus) && !proc.getStatusToast().startsWith("Imported "),
          "importSysexFile propagates false and error toast when ring is full");
    tmpSyx.deleteFile();
    pumpBlock(proc);

    // Relative customRomPath in state XML is ignored safely without asserting or altering ROM state.
    juce::MemoryBlock stateMb;
    proc.getStateInformation(stateMb);
    std::unique_ptr<juce::XmlElement> xml(juce::AudioProcessor::getXmlFromBinary(stateMb.getData(),
                                                                                  static_cast<int>(stateMb.getSize())));
    check(xml != nullptr, "State XML decoded for relative-path check");
    if (xml != nullptr) {
        xml->setAttribute("customRomPath", "relative/nonexistent.bin");
        juce::MemoryBlock patched;
        juce::AudioProcessor::copyXmlToBinary(*xml, patched);
        proc.setStateInformation(patched.getData(), static_cast<int>(patched.getSize()));
        check(proc.hasLoadedRom() == hasRom, "Relative customRomPath in state is ignored");
    }

    // Settings dialog enables Open User Banks Folder and Rescan .syx Banks callbacks.
    std::unique_ptr<OpenAMVirusClassicEditor> ed(static_cast<OpenAMVirusClassicEditor*>(proc.createEditor()));
    ed->setSettingsOverlayVisible(true);
    auto findEnabledBtn = [](auto&& self, juce::Component& root, const juce::String& text) -> bool {
        if (auto* tb = dynamic_cast<juce::TextButton*>(&root); tb != nullptr && tb->getButtonText() == text)
            return tb->isEnabled();
        if (auto* tc = dynamic_cast<juce::TabbedComponent*>(&root)) {
            for (int t = 0; t < tc->getNumTabs(); ++t) {
                if (auto* content = tc->getTabContentComponent(t); content != nullptr && self(self, *content, text))
                    return true;
            }
        }
        for (int i = 0; i < root.getNumChildComponents(); ++i) {
            if (self(self, *root.getChildComponent(i), text))
                return true;
        }
        return false;
    };
    check(findEnabledBtn(findEnabledBtn, *ed, "Open User Banks Folder"),
          "Open User Banks Folder button is enabled in Settings");
    check(findEnabledBtn(findEnabledBtn, *ed, "Rescan .syx Banks"),
          "Rescan .syx Banks button is enabled in Settings");
    auto hasButtonWithText = [](auto&& self, juce::Component& root, const juce::String& text) -> bool {
        if (auto* btn = dynamic_cast<juce::Button*>(&root); btn != nullptr && btn->getButtonText() == text)
            return true;
        if (auto* tc = dynamic_cast<juce::TabbedComponent*>(&root)) {
            for (int t = 0; t < tc->getNumTabs(); ++t) {
                if (auto* content = tc->getTabContentComponent(t); content != nullptr && self(self, *content, text))
                    return true;
            }
        }
        for (int i = 0; i < root.getNumChildComponents(); ++i) {
            if (self(self, *root.getChildComponent(i), text))
                return true;
        }
        return false;
    };
    static constexpr const char* kRemovedSettingsButtons[] = {
        "Enable MPE (Per-Note Bend / Slide CC74 / Pressure)",
        "Show CC Badges on Mapped Front-Panel Controls",
        "Show Docked Bottom Hover Parameter Bar",
        "Show 49-Key On-Screen Keyboard (uncheck for Compact Rack)",
        "Show Collapsible 8-Macro Strip",
        "200%"
    };
    bool noUnwiredButtons = true;
    for (const char* label : kRemovedSettingsButtons) {
        if (hasButtonWithText(hasButtonWithText, *ed, label))
            noUnwiredButtons = false;
    }
    check(noUnwiredButtons, "ExtendedSettingsDialog omits unwired/no-op toggles and clamped 200% zoom");
    ed->setSettingsOverlayVisible(false);

    // exportPatchPackZip (Single Bank A, ROM Bank C, Multi bank 8, and invalid/symlink targets)
    const auto tmpDir = juce::File::getSpecialLocation(juce::File::tempDirectory)
                            .getChildFile("openam_vc_zip_test_" +
                                          juce::String(static_cast<juce::int64>(
                                              juce::Random::getSystemRandom().nextInt(10000000))));
    tmpDir.createDirectory();
    auto readSingleZipEntry = [&](const juce::File& zipFile, const juce::String& expectedName,
                                  juce::MemoryBlock& outBytes) {
        juce::ZipFile zf(zipFile);
        if (zf.getNumEntries() != 1)
            return false;
        const auto* entry = zf.getEntry(0);
        if (entry == nullptr || entry->filename != expectedName || entry->uncompressedSize != 128 * 267)
            return false;
        std::unique_ptr<juce::InputStream> stream(zf.createStreamForEntry(0));
        if (stream == nullptr)
            return false;
        outBytes.reset();
        return stream->readIntoMemoryBlock(outBytes) && outBytes.getSize() == 128u * 267u;
    };

    proc.selectBankAndProgram(0, 0, false);
    const auto bankAZip = tmpDir.getChildFile("bankA.zip");
    if (hasRom) {
        juce::MemoryBlock bankABytes;
        const bool okA = proc.exportPatchPackZip(bankAZip) &&
                         readSingleZipEntry(bankAZip, "OpenAM-VirusClassic-BankA.syx", bankABytes);
        const auto parsedA = okA
            ? virusclassic::parseSingleDumpsWithAddressFromSysex(
                  static_cast<const uint8_t*>(bankABytes.getData()), bankABytes.getSize())
            : std::vector<virusclassic::ParsedSingleDump>{};
        check(okA && parsedA.size() == 128u && parsedA[0].bank == 1u && parsedA[0].program == 0u &&
                  parsedA[127].bank == 1u && parsedA[127].program == 127u &&
                  virusclassic::extractSingleName(parsedA[0].data.data()) == "BA Air4Lfe",
              "exportPatchPackZip exports 128 valid Single dumps for Bank A");

        proc.selectBankAndProgram(1, 0, false);
        const auto bankBZip = tmpDir.getChildFile("bankB.zip");
        juce::MemoryBlock bankBBytes;
        const bool okB = proc.exportPatchPackZip(bankBZip) &&
                         readSingleZipEntry(bankBZip, "OpenAM-VirusClassic-BankB.syx", bankBBytes);
        const auto parsedB = okB
            ? virusclassic::parseSingleDumpsWithAddressFromSysex(
                  static_cast<const uint8_t*>(bankBBytes.getData()), bankBBytes.getSize())
            : std::vector<virusclassic::ParsedSingleDump>{};
        check(okB && parsedB.size() == 128u && parsedB[0].bank == 2u && parsedB[127].bank == 2u,
              "exportPatchPackZip exports 128 valid Single dumps for RAM Bank B");

        proc.selectBankAndProgram(2, 0, false);
        const auto bankCZip = tmpDir.getChildFile("bankC.zip");
        juce::MemoryBlock bankCBytes;
        const bool okC = proc.exportPatchPackZip(bankCZip) &&
                         readSingleZipEntry(bankCZip, "OpenAM-VirusClassic-BankC.syx", bankCBytes);
        const auto parsedC = okC
            ? virusclassic::parseSingleDumpsWithAddressFromSysex(
                  static_cast<const uint8_t*>(bankCBytes.getData()), bankCBytes.getSize())
            : std::vector<virusclassic::ParsedSingleDump>{};
        check(okC && parsedC.size() == 128u && parsedC[0].bank == 3u && parsedC[127].bank == 3u &&
                  virusclassic::extractSingleName(parsedC[0].data.data()) == "AutoBendBC",
              "exportPatchPackZip exports 128 valid Single dumps for ROM Bank C");

        proc.selectBankAndProgram(8, 0, false);
        const auto multiZip = tmpDir.getChildFile("multi.zip");
        juce::MemoryBlock multiBytes;
        const bool okM = proc.exportPatchPackZip(multiZip) &&
                         readSingleZipEntry(multiZip, "OpenAM-VirusClassic-MultiBank.syx", multiBytes);
        bool allMultiFramesValid = okM;
        bool allMultiRefsRomC = okM;
        if (okM) {
            const auto* raw = static_cast<const uint8_t*>(multiBytes.getData());
            for (int p = 0; p < 128; ++p) {
                const uint8_t* f = raw + static_cast<size_t>(p) * 267u;
                const bool frameOk = f[0] == 0xF0u && f[1] == 0x00u && f[2] == 0x20u &&
                                     f[3] == 0x33u && f[4] == 0x01u && f[5] == 0x10u &&
                                     f[6] == 0x11u && f[7] == 0x01u && f[8] == static_cast<uint8_t>(p) &&
                                     f[265] == virusclassic::computeSingleDumpChecksum(f) && f[266] == 0xF7u;
                if (!frameOk) {
                    allMultiFramesValid = false;
                    break;
                }
                for (size_t part = 0; part < 16u; ++part) {
                    if (f[9u + 32u + part] != 2u)
                        allMultiRefsRomC = false;
                }
            }
        }
        check(allMultiFramesValid && allMultiRefsRomC &&
                  virusclassic::extractMultiName(static_cast<const uint8_t*>(multiBytes.getData()) + 9u) == "Sequencer",
              "exportPatchPackZip exports 128 valid Multi dumps (cmd 0x11) remapped to ROM Bank C");
    }
    if (!hasRom)
        check(!proc.exportPatchPackZip(bankAZip), "exportPatchPackZip rejects hardware bank export without ROM");

    check(!proc.exportPatchPackZip(juce::File()), "exportPatchPackZip rejects empty file");
    check(!proc.exportPatchPackZip(tmpDir), "exportPatchPackZip rejects directory target");
    check(!proc.saveCurrentPatchToUserBank("../escape", "Lead", "user_User"),
          "saveCurrentPatchToUserBank rejects traversal in patch name");
    check(!proc.createUserPatchBank("../escape"), "createUserPatchBank rejects traversal in bank name");

    const auto outsideDir = tmpDir.getChildFile("outside");
    outsideDir.createDirectory();
    const auto outsideTarget = outsideDir.getChildFile("keep.zip");
    outsideTarget.replaceWithText("keep");
    const auto symZip = tmpDir.getChildFile("link.zip");
    if (outsideTarget.createSymbolicLink(symZip, true)) {
        check(!proc.exportPatchPackZip(symZip) && outsideTarget.loadFileAsString() == "keep",
              "exportPatchPackZip rejects symlink target without overwriting destination");
        symZip.deleteFile();
    }
    const auto userRoot = proc.getUserBanksRoot();
    userRoot.createDirectory();
    const auto symBank = userRoot.getChildFile("SymEscape");
    if (outsideDir.createSymbolicLink(symBank, true)) {
        check(!proc.saveCurrentPatchToUserBank("Bad", "Lead", "user_SymEscape"),
              "saveCurrentPatchToUserBank rejects symlink user bank");
        check(!proc.deleteUserPatchBank("user_SymEscape") && outsideDir.isDirectory(),
              "deleteUserPatchBank rejects symlink user bank");
        symBank.deleteFile();
    }
    proc.selectBankAndProgram(0, 0, false);

    // PatchBrowserComponent::selectedBankId() routes Save/Save As into the selected user_* bank (fallback user_User)
    check(proc.createUserPatchBank("CustomBank"), "createUserPatchBank CustomBank succeeds");
    ed->setSize(1440, 648);
    ed->setBrowserOverlayVisible(true);
    auto findChild = [](auto&& self, juce::Component& root, auto&& pred) -> juce::Component* {
        if (pred(root))
            return &root;
        for (int i = 0; i < root.getNumChildComponents(); ++i) {
            if (auto* hit = self(self, *root.getChildComponent(i), pred))
                return hit;
        }
        return nullptr;
    };
    auto* browser = dynamic_cast<suite::PatchBrowserComponent*>(findChild(
        findChild, *ed, [](juce::Component& c) { return dynamic_cast<suite::PatchBrowserComponent*>(&c) != nullptr; }));
    check(browser != nullptr, "PatchBrowserComponent overlay is created");
    if (browser != nullptr) {
        check(findEnabledBtn(findEnabledBtn, *browser, "Exp .zip"), "Exp .zip button is enabled in PatchBrowser");
        auto* bankList = dynamic_cast<juce::ListBox*>(findChild(
            findChild, *browser, [](juce::Component& c) { return c.getName() == "Banks"; }));
        auto* nameEdit = dynamic_cast<juce::TextEditor*>(findChild(
            findChild, *browser, [](juce::Component& c) {
                auto* te = dynamic_cast<juce::TextEditor*>(&c);
                return te != nullptr && te->getTextToShowWhenEmpty() == "Patch Name";
            }));
        auto* saveBtn = dynamic_cast<juce::TextButton*>(findChild(
            findChild, *browser, [](juce::Component& c) {
                auto* tb = dynamic_cast<juce::TextButton*>(&c);
                return tb != nullptr && tb->getButtonText() == "Save";
            }));
        auto* saveAsBtn = dynamic_cast<juce::TextButton*>(findChild(
            findChild, *browser, [](juce::Component& c) {
                auto* tb = dynamic_cast<juce::TextButton*>(&c);
                return tb != nullptr && tb->getButtonText() == "Save As";
            }));
        check(bankList != nullptr && nameEdit != nullptr && saveBtn != nullptr && saveAsBtn != nullptr,
              "PatchBrowser exposes Banks list, Patch Name editor, Save, and Save As buttons");
        if (bankList != nullptr && nameEdit != nullptr && saveBtn != nullptr && saveAsBtn != nullptr) {
            auto selectBankById = [&](const juce::String& targetId) {
                auto* model = bankList->getListBoxModel();
                if (model == nullptr)
                    return false;
                for (int r = 0; r < model->getNumRows(); ++r) {
                    bankList->selectRow(r);
                    if (browser->selectedBankId() == targetId)
                        return true;
                }
                return false;
            };
            check(selectBankById("user_CustomBank"), "PatchBrowser selects user_CustomBank via selectedBankId()");
            nameEdit->setText("InCustom", false);
            if (saveBtn->onClick) saveBtn->onClick();
            check(userRoot.getChildFile("CustomBank").getChildFile("InCustom.syx").existsAsFile() &&
                      !userRoot.getChildFile("User").getChildFile("InCustom.syx").existsAsFile(),
                  "onSavePatch saves into selected non-default user_* bank");

            const auto outsideSyx = outsideDir.getChildFile("Secret.syx");
            outsideSyx.replaceWithData("secret", 6);
            const auto symSyx = userRoot.getChildFile("CustomBank").getChildFile("Secret.syx");
            (void)outsideSyx.createSymbolicLink(symSyx, true);
            const auto userZip = tmpDir.getChildFile("custom_bank.zip");
            const bool userZipOk = proc.exportPatchPackZip(userZip, "user_CustomBank");
            juce::ZipFile zUser(userZip);
            check(userZipOk && zUser.getNumEntries() == 1 &&
                      zUser.getEntry(0)->filename == "InCustom.syx",
                  "exportPatchPackZip archives selected user_* bank .syx files and skips symlinked .syx");
            symSyx.deleteFile();
            check(proc.createUserPatchBank("EmptyBank"), "createUserPatchBank EmptyBank succeeds");
            check(!proc.exportPatchPackZip(tmpDir.getChildFile("empty_user.zip"), "user_EmptyBank"),
                  "exportPatchPackZip rejects empty user_* bank");
            check(!proc.exportPatchPackZip(tmpDir.getChildFile("trav_user.zip"), "user_../outside"),
                  "exportPatchPackZip rejects traversal user_* bankId");
            check(proc.deleteUserPatchBank("user_EmptyBank"), "Cleanup user_EmptyBank");

            check(selectBankById("Bank A (RAM)"), "PatchBrowser selects Bank A (RAM) via selectedBankId()");
            nameEdit->setText("InDefault", false);
            if (saveAsBtn->onClick) saveAsBtn->onClick();
            check(userRoot.getChildFile("User").getChildFile("InDefault.syx").existsAsFile(),
                  "onSavePatchAs falls back to user_User when a non-user bank is selected");
        }
    }
    ed->setBrowserOverlayVisible(false);
    check(proc.deleteUserPatchBank("user_CustomBank"), "Cleanup user_CustomBank");
    check(proc.deleteUserPatchBank("user_User"), "Cleanup user_User");
    tmpDir.deleteRecursively();
}

std::vector<virusclassic::ParsedSingleDump> verifyBundledSyx(const char* raw, int size,
                                                             size_t expectedCount, const char* label) {
    const bool sizeOk = (raw != nullptr && size == static_cast<int>(expectedCount * 267u));
    check(sizeOk, (juce::String(label) + ": exact embedded byte size").toRawUTF8());
    if (!sizeOk)
        return {};
    const auto* bytes = reinterpret_cast<const uint8_t*>(raw);
    const auto dumps = virusclassic::parseSingleDumpsWithAddressFromSysex(bytes, static_cast<size_t>(size));
    bool framesOk = (dumps.size() == expectedCount);
    for (size_t i = 0; framesOk && i < expectedCount; ++i) {
        const uint8_t* frame = bytes + i * 267u;
        const bool headerOk = frame[0] == 0xF0u && frame[1] == 0x00u && frame[2] == 0x20u &&
                              frame[3] == 0x33u && frame[4] == 0x01u && frame[6] == 0x10u &&
                              frame[266] == 0xF7u;
        const bool checksumOk = (frame[265] == virusclassic::computeSingleDumpChecksum(frame));
        const bool addrOk = (dumps[i].bank == 1u && dumps[i].program == static_cast<uint8_t>(i));
        const bool payloadOk = (dumps[i].data[0] == 7u &&
                                virusclassic::extractSingleName(dumps[i].data.data()).isNotEmpty() &&
                                (dumps[i].data[251] & 0x7Fu) < 17u);
        framesOk = headerOk && checksumOk && addrOk && payloadOk;
    }
    check(framesOk, (juce::String(label) + ": all 267-byte Single dumps valid with checksum and ver=7").toRawUTF8());
    return dumps;
}

void testBundledPresetBanks() {
    const auto dumpsA = verifyBundledSyx(
        virusclassicpresets::Alan_M_VirusClassic_Bank_A_syx,
        virusclassicpresets::Alan_M_VirusClassic_Bank_A_syxSize, 128u, "Alan M Bank A");
    const auto dumpsTi = verifyBundledSyx(
        virusclassicpresets::Alan_M_VirusTI_ClassicSubset_63_syx,
        virusclassicpresets::Alan_M_VirusTI_ClassicSubset_63_syxSize, 63u, "Alan M: Virus TI Classic");

    OpenAMVirusClassicProcessor proc;
    proc.prepareToPlay(48000.0, 128);
    const bool hasRom = proc.hasLoadedRom();
    const auto banks = proc.patchManager().banks();
    const bool featuredOk = banks.size() >= 11u &&
                            banks[0].name == "Alan M Bank A" && banks[0].readOnly &&
                            banks[0].kind == suite::BankKind::Factory && banks[0].patches.size() == 128u &&
                            banks[1].name == "Alan M: Virus TI Classic" && banks[1].readOnly &&
                            banks[1].kind == suite::BankKind::Factory && banks[1].patches.size() == 63u;
    check(featuredOk, "Both bundled Alan M banks are read-only and featured at top of Patch Browser");
    if (!featuredOk || dumpsA.empty() || dumpsTi.empty())
        return;
    check(std::memcmp(dumpsA[18].data.data() + 240, "LD Accent ", 10) == 0 &&
              std::memcmp(dumpsTi[24].data.data() + 240, "LD Accent ", 10) == 0,
          "Bundled lead A018 / TI 024 is named LD Accent");

    for (size_t i = 0; i < 2u; ++i) {
        const auto& id = banks[i].id;
        check(!proc.renameUserPatchBank(id, "Renamed") &&
                  !proc.duplicateUserPatchBank(id) &&
                  !proc.deleteUserPatchBank(id) &&
                  !proc.saveCurrentPatchToUserBank("Injected", "Bass", id),
              "Bundled bank rejects rename, duplicate, delete, and user save");
    }

    if (!hasRom) {
        check(!proc.loadPatchRecord(banks[0].patches[0]) &&
                  proc.getStatusToast() == "Load a valid Virus Classic ROM first",
              "loadPatchRecord on bundled Alan M bank prompts for ROM when unloaded");
        return;
    }

    check(proc.getCurrentPatchLabel() == "[A000] BA Air4Lfe" && proc.getCurrentProgram() == 0,
          "Cold-boot opens on A000 BA Air4Lfe with RAM Bank A seeded");
    std::array<uint8_t, 256> bootEb{};
    proc.captureCurrentEditBufferForTest(bootEb.data());
    const auto bootSnap = proc.captureUiSnapshot(true);
    // OS 4.90 clears reserved/controller bytes 1..4 when loading a Single from RAM into the edit buffer.
    check(bootEb[0] == dumpsA[0].data[0] &&
              std::memcmp(bootEb.data() + 5u, dumpsA[0].data.data() + 5u, 251u) == 0 &&
              (juce::String(bootSnap.lcdLine0).contains("BA Air4Lfe") ||
               juce::String(bootSnap.lcdLine1).contains("BA Air4Lfe")),
          "Cold-boot live edit buffer and LCD match A000 BA Air4Lfe");

    check(banks[0].patches[0].name == "000 BA Air4Lfe" && banks[0].patches[0].nativeCategory == "Bass" &&
              banks[1].patches[62].name == "062 PLK Trumpt" && banks[1].patches[62].nativeCategory == "Pluck" &&
              banks[2].patches.size() == 128u && banks[3].patches.size() == 128u &&
              banks[2].patches[0].contentHash == banks[0].patches[0].contentHash &&
              banks[3].patches[0].name == "B000 AndromdaHS" &&
              banks[4].id == "Bank C (ROM)" && banks[4].patches.size() == 128u &&
              banks[4].patches[0].name == "C000 AutoBendBC" &&
              banks[4].patches[127].name == "C127 - START -",
          "Bundled banks seed RAM A while keeping RAM B and ROM Bank C (C000 AutoBendBC) intact");

    const uint64_t ramA0Hash = banks[2].patches[0].contentHash;
    const uint64_t ramB0Hash = banks[3].patches[0].contentHash;
    const int targetCutoff = static_cast<int>(dumpsA[0].data[40]);
    const int lockedCutoff = (targetCutoff == 17) ? 93 : 17;
    setParamInt(proc, "cutoff1", lockedCutoff);
    proc.midiCc().setLocked("cutoff1", true);

    check(proc.loadPatchRecord(banks[0].patches[0]), "loadPatchRecord loads bundled Bank A slot 0");
    check(proc.getCurrentPatchLabel() == "[USR] BA Air4Lfe", "Loaded bundled patch updates active label");
    check(juce::roundToInt(proc.apvts().getRawParameterValue("cutoff1")->load()) == targetCutoff,
          "Bundled patch load applies raw OS 4.90 bytes with preserveLocked=false");
    std::array<uint8_t, 256> exported{};
    proc.exportSingleDumpBytes(exported);
    check(exported == dumpsA[0].data, "Loaded bundled patch matches raw 256-byte Single payload");

    proc.forceRenderBoardMs(150);
    std::array<uint8_t, 256> liveEb{};
    proc.captureCurrentEditBufferForTest(liveEb.data());
    check(virusclassic::extractSingleName(liveEb.data()) == "BA Air4Lfe" &&
              liveEb[40] == dumpsA[0].data[40] && liveEb[251] == dumpsA[0].data[251],
          "OS 4.90 live edit buffer receives bundled Single Dump");

    proc.rebuildPatchManagerBanks();
    const auto afterRescan = proc.patchManager().banks();
    check(afterRescan.size() >= 11u &&
              afterRescan[0].id == banks[0].id && afterRescan[0].patches.size() == 128u &&
              afterRescan[1].id == banks[1].id && afterRescan[1].patches.size() == 63u &&
              afterRescan[2].patches.size() == 128u && afterRescan[2].patches[0].contentHash == ramA0Hash &&
              afterRescan[3].patches.size() == 128u && afterRescan[3].patches[0].contentHash == ramB0Hash,
          "Bundled banks survive rescan and RAM Bank A/B remain untouched");

    check(proc.loadPatchRecord(banks[1].patches[62]) &&
              proc.getCurrentPatchLabel() == "[USR] PLK Trumpt",
          "loadPatchRecord loads bundled Virus TI Classic slot 62");
    suite::PatchRecord outOfRange;
    outOfRange.bankId = banks[0].id;
    outOfRange.bankIndex = -1;
    outOfRange.slotIndex = 999;
    check(!proc.loadPatchRecord(outOfRange), "loadPatchRecord rejects out-of-range bundled slot");

    OpenAMVirusClassicProcessor nav;
    nav.prepareToPlay(48000.0, 128);
    nav.stepProgram(+1);
    check(nav.getCurrentProgram() == 1 && nav.getCurrentPatchLabel() == "[A001] BA BigStuf",
          "stepProgram(+1) from cold boot advances to [A001] BA BigStuf");
    nav.triggerInitSound();
    nav.forceRenderBoardMs(150);
    std::array<uint8_t, 256> initEb{};
    nav.captureCurrentEditBufferForTest(initEb.data());
    check(nav.captureUiSnapshot(true).currentBank == 2 && nav.getCurrentProgram() == 127 &&
              nav.getCurrentPatchLabel() == "[C127] - START -" &&
              virusclassic::extractSingleName(initEb.data()) == "- START -" &&
              nav.getStatusToast() == "Loaded C127 - START -",
          "triggerInitSound() loads C127 - START - from ROM Bank C");
    check(nav.loadPatchRecord(banks[0].patches[0]) && nav.captureUiSnapshot(true).currentBank == 0,
          "loadPatchRecord on bundled_alan_m_bank_a resets currentBank to Bank A");

    nav.selectBankAndProgram(2, 5, false);
    const juce::String savedLabel = nav.getCurrentPatchLabel();
    juce::MemoryBlock savedState;
    nav.getStateInformation(savedState);
    OpenAMVirusClassicProcessor restored;
    restored.prepareToPlay(48000.0, 128);
    check(restored.getCurrentPatchLabel() == "[A000] BA Air4Lfe",
          "Fresh instance starts on [A000] BA Air4Lfe before setStateInformation");
    restored.setStateInformation(savedState.getData(), static_cast<int>(savedState.getSize()));
    restored.forceRenderBoardMs(150);
    std::array<uint8_t, 256> restoredEb{};
    restored.captureCurrentEditBufferForTest(restoredEb.data());
    check(restored.captureUiSnapshot(true).currentBank == 2 && restored.getCurrentProgram() == 5 &&
              restored.getCurrentPatchLabel() == savedLabel &&
              ("[C005] " + virusclassic::extractSingleName(restoredEb.data())) == savedLabel,
          "setStateInformation() cleanly overrides cold-boot default with saved state");
}

void testLookaheadAuxPdcAndResetRace() {
    OpenAMVirusClassicProcessor proc;
    juce::AudioProcessor::BusesLayout layout;
    layout.inputBuses.add(juce::AudioChannelSet::stereo());
    layout.outputBuses.add(juce::AudioChannelSet::stereo());
    layout.outputBuses.add(juce::AudioChannelSet::stereo());
    layout.outputBuses.add(juce::AudioChannelSet::stereo());
    check(proc.setBusesLayout(layout), "Multi-out 3xStereo + EXT IN stereo layout supported");

    auto setMode = [&](suite::SafetyLimiter::Mode mode, bool zeroLatency = false) {
        auto s = proc.getExtendedSettings();
        s.rt.limiterMode = static_cast<int>(mode);
        s.rt.zeroLatencyMode = zeroLatency;
        s.rt.midiOutEnabled = false;
        proc.applyExtendedSettings(s);
    };

    setMode(suite::SafetyLimiter::Mode::Lookahead, false);
    proc.prepareToPlay(46875.0, 256);
    check(proc.getLatencySamples() == suite::SafetyLimiter::kLookaheadSamples,
          "Lookahead mode reports 64 samples latency");

    auto sendMidi = [&](const juce::MidiBuffer& midiIn, int settleBlocks = 6) {
        juce::AudioBuffer<float> buf(6, 256);
        buf.clear();
        juce::MidiBuffer m(midiIn);
        proc.processBlock(buf, m);
        for (int b = 0; b < settleBlocks; ++b) {
            buf.clear();
            m.clear();
            proc.processBlock(buf, m);
        }
    };
    auto sendSyx = [&](uint8_t page, uint8_t part, uint8_t idx, uint8_t val, int settleBlocks = 6) {
        const uint8_t syx[11] = { 0xF0u, 0x00u, 0x20u, 0x33u, 0x01u, 0x10u, page, part, idx, val, 0xF7u };
        juce::MidiBuffer m;
        m.addEvent(syx, 11, 0);
        sendMidi(m, settleBlocks);
    };

    setMode(suite::SafetyLimiter::Mode::Off, false);
    check(proc.getLatencySamples() == 0, "Off mode reports 0 samples latency");

    if (proc.hasLoadedRom()) {
        {
            juce::MidiBuffer initMidi;
            initMidi.addEvent(juce::MidiMessage::controllerEvent(1, 0x20, 0x02), 0);
            initMidi.addEvent(juce::MidiMessage::programChange(1, 127), 0); // ROM C127 - START -
            sendMidi(initMidi, 36);

            juce::MidiBuffer dryMidi;
            const int dryPairs[][2] = {
                { 112, 0 }, { 113, 0 }, { 33, 0 }, { 34, 0 }, { 105, 0 },
                { 40, 127 }, { 10, 64 }, { 101, 3 }, { 102, 1 }
            };
            for (const auto& kv : dryPairs)
                dryMidi.addEvent(juce::MidiMessage::controllerEvent(1, kv[0], kv[1]), 0);
            sendMidi(dryMidi, 24);
        }
        sendSyx(0x71u, 0x40u, 58u, 127u, 8); // SecondOut Balance = 127

        auto measureImpulseOffset = [&](uint8_t outSel, int chOffset, suite::SafetyLimiter::Mode mode) {
            setMode(mode, false);
            sendSyx(0x72u, 0x00u, 45u, outSel, 8);
            proc.reset();
            juce::AudioBuffer<float> buf(6, 512);
            buf.clear();
            buf.setSample(0, 0, 0.5f);
            buf.setSample(1, 0, 0.5f);
            juce::MidiBuffer m;
            proc.processBlock(buf, m);
            int bestIdx = -1;
            float bestAbs = 0.0f;
            for (int i = 0; i < buf.getNumSamples(); ++i) {
                const float v = std::abs(buf.getSample(chOffset, i));
                if (v > bestAbs) {
                    bestAbs = v;
                    bestIdx = i;
                }
            }
            return std::pair<int, float>{ bestIdx, bestAbs };
        };

        const auto [o1Off, o1OffPk] = measureImpulseOffset(0u, 0, suite::SafetyLimiter::Mode::Off);
        const auto [o1Look, o1LookPk] = measureImpulseOffset(0u, 0, suite::SafetyLimiter::Mode::Lookahead);
        const auto [o2Off, o2OffPk] = measureImpulseOffset(5u, 2, suite::SafetyLimiter::Mode::Off);
        const auto [o2Look, o2LookPk] = measureImpulseOffset(5u, 2, suite::SafetyLimiter::Mode::Lookahead);
        const auto [o3Off, o3OffPk] = measureImpulseOffset(8u, 4, suite::SafetyLimiter::Mode::Off);
        const auto [o3Look, o3LookPk] = measureImpulseOffset(8u, 4, suite::SafetyLimiter::Mode::Lookahead);
        std::printf("[INFO] PDC impulses: O1=%d(%.4f)->%d(%.4f) O2=%d(%.4f)->%d(%.4f) O3=%d(%.4f)->%d(%.4f)\n",
                    o1Off, o1OffPk, o1Look, o1LookPk,
                    o2Off, o2OffPk, o2Look, o2LookPk,
                    o3Off, o3OffPk, o3Look, o3LookPk);
        check(o1OffPk > 0.05f && o1LookPk > 0.05f && (o1Look - o1Off) == 64,
              "OUT 1 Lookahead delays impulse by exactly 64 samples");
        check(o2OffPk > 0.05f && o2LookPk > 0.05f && (o2Look - o2Off) == 64,
              "OUT 2 Lookahead delays impulse by exactly 64 samples");
        check(o3OffPk > 0.05f && o3LookPk > 0.05f && (o3Look - o3Off) == 64,
              "OUT 3 Lookahead delays impulse by exactly 64 samples");

        auto first64Silent = [&](const juce::AudioBuffer<float>& buf) {
            for (int ch = 0; ch < 6; ++ch) {
                for (int i = 0; i < 64; ++i) {
                    if (std::abs(buf.getSample(ch, i)) > 1e-6f)
                        return false;
                }
            }
            return true;
        };

        // Populate OUT 2 ring, toggle Off -> Lookahead, verify zero stale audio in first 64 samples.
        setMode(suite::SafetyLimiter::Mode::Lookahead, false);
        sendSyx(0x72u, 0x00u, 45u, 5u, 6);
        juce::AudioBuffer<float> io(6, 256);
        juce::MidiBuffer m;
        for (int i = 0; i < 256; ++i) {
            io.setSample(0, i, 0.5f);
            io.setSample(1, i, 0.5f);
        }
        proc.processBlock(io, m);
        setMode(suite::SafetyLimiter::Mode::Off, false);
        io.clear();
        m.clear();
        proc.processBlock(io, m);
        setMode(suite::SafetyLimiter::Mode::Lookahead, false);
        io.clear();
        m.clear();
        proc.processBlock(io, m);
        check(first64Silent(io), "Off -> Lookahead transition clears aux delay rings (0 stale samples)");

        // Populate OUT 3 ring, call reset(), verify first 64 samples are silent across OUT 1/2/3.
        sendSyx(0x72u, 0x00u, 45u, 8u, 6);
        for (int i = 0; i < 256; ++i) {
            io.setSample(0, i, 0.5f);
            io.setSample(1, i, 0.5f);
        }
        m.clear();
        proc.processBlock(io, m);
        proc.reset();
        io.clear();
        m.clear();
        proc.processBlock(io, m);
        check(first64Silent(io), "reset() clears Lookahead limiter and aux delay rings cleanly");
    }

    // VC-P1-02: Exercise concurrent reset() and processBlock() under Lookahead mode.
    setMode(suite::SafetyLimiter::Mode::Lookahead, false);
    std::atomic<bool> stopReset{ false };
    std::thread resetThread([&] {
        for (int i = 0; i < 80 && !stopReset.load(std::memory_order_relaxed); ++i)
            proc.reset();
    });
    bool allFinite = true;
    juce::AudioBuffer<float> raceBuf(6, 64);
    juce::MidiBuffer m;
    for (int i = 0; i < 160; ++i) {
        raceBuf.clear();
        m.clear();
        proc.processBlock(raceBuf, m);
        for (int ch = 0; ch < 6 && allFinite; ++ch) {
            for (int s = 0; s < 64; ++s) {
                if (!std::isfinite(raceBuf.getSample(ch, s))) {
                    allFinite = false;
                    break;
                }
            }
        }
    }
    stopReset.store(true, std::memory_order_relaxed);
    resetThread.join();
    check(allFinite && proc.getLatencySamples() == 64,
          "Concurrent reset() + processBlock() in Lookahead mode completes cleanly");

    // SoftClip passes a -6 dBFS 1 kHz sine bit-identical and holds a +6 dBFS sine at the ceiling.
    suite::SafetyLimiter lim;
    lim.prepare(48000.0);
    lim.setMode(suite::SafetyLimiter::Mode::SoftClip);
    std::vector<float> sineIn(4800), clipL(4800), clipR(4800);
    for (size_t i = 0; i < sineIn.size(); ++i)
        sineIn[i] = 0.5012f * std::sin(2.0f * juce::MathConstants<float>::pi * 1000.0f * static_cast<float>(i) / 48000.0f);
    clipL = sineIn;
    clipR = sineIn;
    lim.process(clipL.data(), clipR.data(), static_cast<int>(clipL.size()));
    check(clipL == sineIn && clipR == sineIn, "SoftClip passes a -6 dBFS sine unchanged");
    for (size_t i = 0; i < sineIn.size(); ++i)
        clipL[i] = clipR[i] = 3.981f * sineIn[i];
    lim.process(clipL.data(), clipR.data(), static_cast<int>(clipL.size()));
    const float loudPeak = std::abs(*std::max_element(clipL.begin(), clipL.end(),
                                                      [](float a, float b) { return std::abs(a) < std::abs(b); }));
    check(loudPeak <= 0.96606f && loudPeak > 0.9f, "SoftClip holds a +6 dBFS sine at or below the -0.3 dB ceiling");
}

void testMidiLearnFlow() {
    OpenAMVirusClassicProcessor proc;
    proc.prepareToPlay(48000.0, 128);
    std::unique_ptr<OpenAMVirusClassicEditor> ed(static_cast<OpenAMVirusClassicEditor*>(proc.createEditor()));
    auto& panel = ed->panel();

    auto ext = proc.getExtendedSettings();
    ext.rt.ignoreProgramChange = true;
    proc.applyExtendedSettings(ext);

    const int childrenBefore = ed->getNumChildComponents();
    std::vector<float> vals;
    (void)panel.buildParamContextMenu("cutoff1", vals);
    check(panel.applyParamContextMenuResult("cutoff1", {}, 6, vals),
          "Menu item 6 arms MIDI Learn");
    check(proc.midiCc().isLearning("cutoff1"), "cutoff1 is armed for MIDI Learn");
    check(proc.midiCc().learningDisplayName().isNotEmpty()
              && proc.midiCc().learningDisplayName() != "cutoff1",
          "learningDisplayName() returns friendly display name");
    check(ed->getNumChildComponents() == childrenBefore + 1,
          "MIDI Learn attaches LearnBanner to AudioProcessorEditor");

    // Menu shows Cancel MIDI Learn while armed
    auto learningMenu = panel.buildParamContextMenu("cutoff1", vals);
    juce::PopupMenu::MenuItemIterator itL(learningMenu);
    std::vector<juce::String> learnLabels;
    while (itL.next())
        learnLabels.push_back(itL.getItem().text);
    check(learnLabels.size() >= 2 && learnLabels[1] == "Cancel MIDI Learn",
          "Armed parameter menu labels item 6 as Cancel MIDI Learn");

    // CC 120/121/123/124 must never hijack armed MIDI Learn
    juce::MidiBuffer modeMsgs;
    modeMsgs.addEvent(juce::MidiMessage::controllerEvent(1, 120, 0), 0);
    modeMsgs.addEvent(juce::MidiMessage::controllerEvent(1, 121, 0), 16);
    modeMsgs.addEvent(juce::MidiMessage::controllerEvent(1, 123, 0), 32);
    modeMsgs.addEvent(juce::MidiMessage::controllerEvent(1, 124, 0), 48);
    pumpBlock(proc, &modeMsgs);
    check(proc.midiCc().isLearning("cutoff1") && proc.midiCc().assignment("cutoff1") == -1,
          "CC 120/121/123/124 ignored during armed MIDI Learn");

    // CC 74 captured through processBlock and immediately applied
    juce::MidiBuffer cc74;
    cc74.addEvent(juce::MidiMessage::controllerEvent(1, 74, 96), 8);
    pumpBlock(proc, &cc74);
    check(!proc.midiCc().isLearning() && proc.midiCc().assignment("cutoff1") == 74,
          "CC 74 captured onto cutoff1 through processBlock");
    check(juce::roundToInt(proc.midiCc().valueFor("cutoff1")) == 96,
          "Captured CC 74 immediately applies value 96 to cutoff1");
    check(proc.midiCc().flushHostNotification(), "flushHostNotification() fires once after learn");
    check(!proc.midiCc().flushHostNotification(), "flushHostNotification() resets after flush");

    // CC 0 and CC 32 are learnable even when ignoreProgramChange is true
    proc.midiCc().startLearn("resonance1", &panel);
    juce::MidiBuffer cc0;
    cc0.addEvent(juce::MidiMessage::controllerEvent(1, 0, 80), 4);
    pumpBlock(proc, &cc0);
    check(!proc.midiCc().isLearning() && proc.midiCc().assignment("resonance1") == 0
              && juce::roundToInt(proc.midiCc().valueFor("resonance1")) == 80,
          "CC 0 captured and applied while ignoreProgramChange is enabled");
    (void)proc.midiCc().flushHostNotification();

    // Unlearn via menu item 7 clears assignment and restores host value
    check(panel.applyParamContextMenuResult("cutoff1", {}, 7, vals),
          "Menu item 7 unlearns cutoff1");
    check(proc.midiCc().assignment("cutoff1") == -1, "cutoff1 unassigned after menu item 7");
    proc.midiCc().assignCc("resonance1", -1);

    // Esc cancels armed MIDI Learn and dismisses LearnBanner
    proc.midiCc().startLearn("cutoff1", &panel);
    check(proc.midiCc().isLearning("cutoff1"), "cutoff1 re-armed for Esc cancel test");
    check(ed->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)),
          "Esc handled while MIDI Learn is active");
    check(!proc.midiCc().isLearning(), "Esc cancels active MIDI Learn");
    check(ed->getNumChildComponents() == childrenBefore,
          "Cancelling MIDI Learn dismisses LearnBanner");
}

} // namespace

int main() {
    juce::JUCEApplicationBase::createInstance = []() -> juce::JUCEApplicationBase* { return nullptr; };
    juce::ScopedJuceInitialiser_GUI gui;
    testQwertyMapAndModifiers();
    testWheelsAndPanic();
    testContextMenuAndGestures();
    testMidiLearnFlow();
    testParamLockingSysexAndStateRoundTrip();
    testOs490ParamsDeepEditAndUserBanks();
    testReviewFixups();
    testBundledPresetBanks();
    testLookaheadAuxPdcAndResetRace();
    testMultiPartMixerAddressesParts();
    std::printf("test_virusclassic_ui: %d checks, %d failures (%s)\n",
                gChecks, gFails, gFails == 0 ? "PASS" : "FAIL");
    return gFails == 0 ? 0 : 1;
}
