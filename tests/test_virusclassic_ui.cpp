/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-VirusClassic) */
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "hw/VirusClassicRomLoader.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <set>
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

void pumpBlock(OpenAMVirusClassicProcessor& p, juce::MidiBuffer* midi = nullptr) {
    juce::AudioBuffer<float> buf(2, 128);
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
    check(labels.size() == 3, "Context menu has exact 3 top-level items");
    if (labels.size() == 3) {
        check(labels[0] == "Lock Param", "Menu item 0 is Lock Param");
        check(labels[1] == "CC Assignment", "Menu item 1 is CC Assignment");
        check(labels[2] == "Value", "Menu item 2 is Value");
    }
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
}

void testParamLockingSysexAndStateRoundTrip() {
    OpenAMVirusClassicProcessor p1;
    p1.prepareToPlay(48000.0, 128);
    check(p1.isUsingBundledRom(), "Boots out of the box with bundled OS 4.90 ROM");
    check(p1.patchManager().banks().size() >= 9, "Patch manager exposes Banks A-H + Multi");

    // Count total bundled presets (8*128 Singles + 128 Multis = 1,152)
    int totalPresets = 0;
    for (const auto& b : p1.patchManager().banks())
        totalPresets += static_cast<int>(b.patches.size());
    check(totalPresets == 1152, "1,024 Singles + 128 Multis = 1,152 presets loaded");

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

    // SysEx round-trip preserves byte[0]=0x07 and reserved bytes + Reverb/Delay shared-byte guard
    auto* drMode = p1.apvts().getParameter("delay_rev_mode");
    auto* dTime = p1.apvts().getParameter("delay_time");
    auto* rDecay = p1.apvts().getParameter("reverb_decay");
    drMode->setValueNotifyingHost(drMode->convertTo0to1(1.0f)); // Delay mode
    dTime->setValueNotifyingHost(dTime->convertTo0to1(88.0f));
    rDecay->setValueNotifyingHost(rDecay->convertTo0to1(21.0f));
    std::array<uint8_t, 256> dump{};
    p1.exportSingleDumpBytes(dump);
    check(dump[0] == 0x07u, "Exported single preserves OS 4.90 version byte 0x07");
    check(dump[114] == 88u, "Delay mode export writes delay_time without reverb_decay clobber");
    const auto syx = virusclassic::buildSingleDumpSysex(1, 0, dump.data());
    check(syx.size() == 267, "Single dump SysEx is 267 bytes");
    const auto parsed = virusclassic::parseSingleDumpsFromSysex(syx.data(), syx.size());
    check(parsed.size() == 1 && parsed[0][0] == 0x07u && parsed[0][114] == 88u,
          "SysEx round-trip parses 267-byte dump verbatim");

    // SysEx import respects locked cutoff1
    auto modDump = dump;
    modDump[40] = 111u;
    p1.applySingleDumpBytes(modDump.data(), true);
    check(juce::roundToInt(p1.apvts().getRawParameterValue("cutoff1")->load()) == 33,
          "Locked cutoff1 preserved across SysEx Single import");

    // State round-trip (APVTS + CC map + locks + 128 KB NVRAM)
    juce::MemoryBlock state;
    p1.getStateInformation(state);
    check(state.getSize() > 10000, "State includes 128 KB NVRAM payload");

    OpenAMVirusClassicProcessor p2;
    // Lock resonance1 in p2 before recall -> prevLock == true must persist
    auto* res2 = p2.apvts().getParameter("resonance1");
    res2->setValueNotifyingHost(res2->convertTo0to1(91.0f));
    p2.midiCc().setLocked("resonance1", true);

    p2.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    check(p2.midiCc().assignment("cutoff1") == 74, "CC 74 mapping restored");
    check(p2.midiCc().isLocked("cutoff1"), "Saved lock on cutoff1 restored");
    check(p2.midiCc().isLocked("resonance1"), "Existing prevLock on resonance1 preserved on recall");
    check(juce::roundToInt(p2.apvts().getRawParameterValue("resonance1")->load()) == 91,
          "Existing prevLock value on resonance1 preserved on recall");
    check(p2.getCurrentProgram() == 5, "Program index restored");

    // Runtime custom ROM override (.bin) and restore bundled ROM
    virusclassic::VirusClassicRomImage bundled;
    check(virusclassic::VirusClassicRomLoader::loadBundledRom(bundled), "loadBundledRom succeeds");
    const juce::File tmpBin = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                  .getChildFile("openam_vc_test_rom.bin");
    tmpBin.deleteFile();
    {
        auto fos = tmpBin.createOutputStream();
        if (fos != nullptr)
            fos->write(bundled.flash.data(), bundled.flash.size());
    }
    check(p2.loadRomFromFile(tmpBin), "Runtime custom .bin ROM loads and boots");
    check(!p2.isUsingBundledRom(), "isUsingBundledRom is false after override");
    check(p2.restoreBundledRom(), "restoreBundledRom restores bundled firmware");
    check(p2.isUsingBundledRom(), "isUsingBundledRom is true after restore");
    tmpBin.deleteFile();
}

} // namespace

int main() {
    juce::ScopedJuceInitialiser_GUI gui;
    testQwertyMapAndModifiers();
    testWheelsAndPanic();
    testContextMenuAndGestures();
    testParamLockingSysexAndStateRoundTrip();
    std::printf("test_virusclassic_ui: %d checks, %d failures (%s)\n",
                gChecks, gFails, gFails == 0 ? "PASS" : "FAIL");
    return gFails == 0 ? 0 : 1;
}
