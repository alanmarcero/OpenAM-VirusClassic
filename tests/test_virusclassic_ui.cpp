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
              virusclassic::formatParamValue(*osc3Mode, 67) == "Wave 63",
          "osc3_mode spans 0..67 and formats Wave 63");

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
    check(ed->getWidth() <= 2760 && ed->getHeight() <= 1140, "Oversized saved editor size is clamped");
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

    ed->setSize(1840, 760);
    ed->panel().setDrawerMode(virusclassic::ui::VirusClassicPanel::DrawerMode::DeepEdit);
    for (int t = 0; t < 6; ++t) {
        ed->panel().setDeepEditTab(t);
        const auto errs = ed->panel().verifyLayoutInvariants();
        for (const auto& e : errs)
            std::printf("DEEP TAB %d INVARIANT FAIL: %s\n", t, e.toRawUTF8());
        check(errs.empty(), "Deep Edit tab layout has zero overlaps or OOB");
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
    juce::String importStatus;
    check(!proc.importSysexFile(tmpSyx, &importStatus) && !proc.getStatusToast().startsWith("Imported "),
          "importSysexFile propagates false and error toast when ring is full");
    tmpSyx.deleteFile();
    pumpBlock(proc);

    // Relative customRomPath in state XML is ignored safely without asserting or dropping bundled ROM.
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
        check(proc.isUsingBundledRom(), "Relative customRomPath in state is ignored");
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
    ed->setSettingsOverlayVisible(false);
}

} // namespace

int main() {
    juce::ScopedJuceInitialiser_GUI gui;
    testQwertyMapAndModifiers();
    testWheelsAndPanic();
    testContextMenuAndGestures();
    testParamLockingSysexAndStateRoundTrip();
    testOs490ParamsDeepEditAndUserBanks();
    testReviewFixups();
    std::printf("test_virusclassic_ui: %d checks, %d failures (%s)\n",
                gChecks, gFails, gFails == 0 ? "PASS" : "FAIL");
    return gFails == 0 ? 0 : 1;
}
