/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>

namespace suite
{

inline juce::File makeTempDragExportFile(const juce::String &baseName, const juce::String &fallbackName,
                                         const juce::String &extension)
{
    auto clean = juce::File::createLegalFileName(baseName.trim());
    if (clean.isEmpty() || clean == "." || clean == "..")
        clean = fallbackName;
    const auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("OpenAM_DragExports");
    if (!dir.isDirectory() && !dir.createDirectory().wasOk())
        return {};
    return dir.getChildFile(clean + extension);
}

// Drag-to-DAW WAV preview button: renders a short note/clip via callback to a temp .wav and starts an OS file drag.
class WavDragButton final : public juce::TextButton
{
public:
    explicit WavDragButton(const juce::String &label = "WAV")
        : juce::TextButton(label)
    {
        setTooltip("Drag onto your DAW timeline to bounce an audio preview clip");
        setTitle("Drag WAV to DAW");
        setDescription("Drag to export a rendered WAV audio clip directly into your DAW");
    }

    std::function<juce::File()> renderWavFile;

    void mouseDown(const juce::MouseEvent &e) override
    {
        dragStarted_ = false;
        menuGesture_ = e.mods.isPopupMenu() || e.mods.isAltDown();
        if (menuGesture_)
            return;
        juce::TextButton::mouseDown(e);
    }

    void mouseDrag(const juce::MouseEvent &e) override
    {
        if (menuGesture_ || e.mods.isPopupMenu() || e.mods.isAltDown())
            return;
        if (dragStarted_ || e.getDistanceFromDragStart() < 6 || !renderWavFile) {
            juce::TextButton::mouseDrag(e);
            return;
        }
        dragStarted_ = true;
        const juce::File wav = renderWavFile();
        if (wav.existsAsFile())
            juce::DragAndDropContainer::performExternalDragDropOfFiles({wav.getFullPathName()}, false, this);
    }

    void mouseUp(const juce::MouseEvent &e) override
    {
        dragStarted_ = false;
        if (menuGesture_ || e.mods.isPopupMenu() || e.mods.isAltDown()) {
            menuGesture_ = false;
            setState(juce::Button::buttonNormal);
            return;
        }
        juce::TextButton::mouseUp(e);
    }

    // Helper: writes stereo float buffer to a temporary 24-bit WAV file.
    static juce::File writeTempWav(const juce::String &baseName, const juce::AudioBuffer<float> &buf, double sampleRate)
    {
        if (!std::isfinite(sampleRate) || sampleRate <= 0.0 || buf.getNumChannels() <= 0)
            return {};
        const auto file = makeTempDragExportFile(baseName, "OpenAM_Clip", ".wav");
        if (file == juce::File())
            return {};
        juce::TemporaryFile tmp(file);
        {
            std::unique_ptr<juce::OutputStream> stream(tmp.getFile().createOutputStream());
            if (stream == nullptr)
                return {};
            juce::WavAudioFormat wav;
            const auto opts = juce::AudioFormatWriterOptions()
                                  .withSampleRate(sampleRate)
                                  .withNumChannels(buf.getNumChannels())
                                  .withBitsPerSample(24);
            auto writer = wav.createWriterFor(stream, opts);
            if (writer == nullptr)
                return {};
            if (!writer->writeFromAudioSampleBuffer(buf, 0, buf.getNumSamples()))
                return {};
            writer->flush();
        }
        if (!tmp.overwriteTargetFileWithTemporary())
            return {};
        return file;
    }

private:
    bool dragStarted_ = false;
    bool menuGesture_ = false;
};

// Drag-to-DAW MIDI clip button: exports arp/sequencer pattern as a Standard MIDI File (.mid) on drag.
class MidiDragButton final : public juce::TextButton
{
public:
    explicit MidiDragButton(const juce::String &label = "MID")
        : juce::TextButton(label)
    {
        setTooltip("Drag onto a DAW MIDI track to export the current arpeggiator / sequencer pattern");
        setTitle("Drag MIDI to DAW");
        setDescription("Drag to export a MIDI pattern clip into your DAW");
    }

    std::function<juce::File()> renderMidiFile;

    void mouseDown(const juce::MouseEvent &e) override
    {
        dragStarted_ = false;
        menuGesture_ = e.mods.isPopupMenu() || e.mods.isAltDown();
        if (menuGesture_)
            return;
        juce::TextButton::mouseDown(e);
    }

    void mouseDrag(const juce::MouseEvent &e) override
    {
        if (menuGesture_ || e.mods.isPopupMenu() || e.mods.isAltDown())
            return;
        if (dragStarted_ || e.getDistanceFromDragStart() < 6 || !renderMidiFile) {
            juce::TextButton::mouseDrag(e);
            return;
        }
        dragStarted_ = true;
        const juce::File mid = renderMidiFile();
        if (mid.existsAsFile())
            juce::DragAndDropContainer::performExternalDragDropOfFiles({mid.getFullPathName()}, false, this);
    }

    void mouseUp(const juce::MouseEvent &e) override
    {
        dragStarted_ = false;
        if (menuGesture_ || e.mods.isPopupMenu() || e.mods.isAltDown()) {
            menuGesture_ = false;
            setState(juce::Button::buttonNormal);
            return;
        }
        juce::TextButton::mouseUp(e);
    }

    static juce::File writeTempMidi(const juce::String &baseName, const juce::MidiMessageSequence &seq,
                                    double bpm = 120.0, short ticksPerQuarter = 480)
    {
        const auto file = makeTempDragExportFile(baseName, "OpenAM_Pattern", ".mid");
        if (file == juce::File())
            return {};
        juce::MidiFile mf;
        mf.setTicksPerQuarterNote(std::max<short>(1, ticksPerQuarter));
        juce::MidiMessageSequence track = seq;
        const double safeBpm = std::isfinite(bpm) ? std::clamp(bpm, 30.0, 300.0) : 120.0;
        const int mpqn = static_cast<int>(std::round(60000000.0 / safeBpm));
        track.addEvent(juce::MidiMessage::tempoMetaEvent(mpqn), 0.0);
        track.sort();
        track.updateMatchedPairs();
        mf.addTrack(track);
        juce::TemporaryFile tmp(file);
        {
            juce::FileOutputStream out(tmp.getFile());
            if (!out.openedOk())
                return {};
            out.setPosition(0);
            out.truncate();
            if (!mf.writeTo(out))
                return {};
            out.flush();
            if (out.getStatus().failed())
                return {};
        }
        if (!tmp.overwriteTargetFileWithTemporary())
            return {};
        return file;
    }

private:
    bool dragStarted_ = false;
    bool menuGesture_ = false;
};

} // namespace suite
