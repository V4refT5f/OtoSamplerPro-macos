// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "../Common.h"
#include "../Params.h"
#include "../Dsp/Adsr.h"
#include "../Dsp/Interp.h"
#include "EditModel.h"

namespace oto
{
// The sample editor (Edit screen) of the plugin: the sample that is being edited, its pitch / formant / dynamics / time edits,
// the background render of the edited result and the preview player.
//
// The session lives in the processor. It shares the plugin's parameters (Start and End are ordinary parameters of the
// plugin state) and its preview is mixed into the output of the plugin by OtoProcessor::processBlock, before the global effects,
// using the same Hermite interpolation (Interp.h) and envelope (Adsr.h) as the sampler voices.
class EditSession
{
public:
    // lenSec: written whenever the edited length changes (the Start / End parameters show their value in seconds)
    EditSession (juce::AudioProcessorValueTreeState& state, std::atomic<double>& lenSec);
    ~EditSession();

    // ======================= audio thread =======================
    void prepare (double hostSampleRate);
    // Adds the preview (if it is playing) to buffer[start .. start + num)
    void render (juce::AudioBuffer<float>& buffer, int start, int num);

    // ======================= message thread =======================
    // The raw file is kept (it goes into the project, so the edit can be restored without the original file).
    bool loadFromMemory (std::shared_ptr<juce::MemoryBlock> raw, const juce::String& name, const juce::String& path);
    bool loadFromFile (const juce::File& file);
    bool hasSource() const { return getSource() != nullptr; }
    std::shared_ptr<const SourceData> getSource() const;
    // true when the source was decoded from exactly this file content (used to see whether an OSC still holds the same file)
    // set when the user loads a sample into an OSC (Open Sample, drop): the edit of the same file is then not carried over
    bool userLoaded = false;
    bool hasSameRaw (const juce::MemoryBlock* other) const { return raw != nullptr && other != nullptr && *raw == *other; }

    // The edit state is only read on the message thread, and only changed through modifyEdit
    const EditState& getEdit() const { return edit; }

    template <typename F>
    void modifyEdit (F&& f)
    {
        const double oldLen = getOutLength();
        recordUndoPoint();
        {
            const juce::ScopedLock sl (editLock);
            f (edit);
        }
        dirty = true;
        followLength (oldLen);
        requestRender();
    }

    // ---- undo / redo (message thread) ----
    // A gesture (mouse down, button click) starts a new undo step; changes that follow quickly belong to the same step.
    void beginGesture() { gesturePending = true; }
    bool undo();
    bool redo();
    // true when the edit differs from what the OSC holds (set by every change, cleared by markApplied)
    bool isDirty() const { return dirty; }
    void markApplied() { dirty = false; }

    // length of the edited sample in samples (message thread)
    double getOutLength() const { return edit.anchors.empty() ? 0.0 : edit.anchors.back().out; }

    void requestRender();
    bool isRenderBusy() const { return renderBusy.load(); }
    void collectGarbage();

    // ---- preview (message thread) ----
    // Positions are in samples of the edited sample, at the source sample rate.
    // Start / End are parameters (0..1 of the edited length). Playback runs from Start and stops at End.
    void playFrom (double outSample);      // sets Start to this position and (re)starts playback there; safe to repeat
    void playFromStart() { trigger (getCue()); }
    void stopPreview() { previewCmd.store (2); }
    double getCue() const { return (double) startParam->load() * getOutLength(); }
    double getEndPos() const { return (double) endParam->load() * getOutLength(); }
    void setStartFromOut (double outSample);
    void setEndFromOut (double outSample);
    void resetRange();
    bool getPlayhead (double& outSample) const
    {
        outSample = playheadPos.load();
        return playing.load();
    }

    // Range View: removes everything outside Start..End from the edit (no way back)
    bool cropToRange();

    // ---- export ----
    // Renders the edit and writes the Start..End part as a 24-bit WAV
    // fullRange: the whole edited sample instead of the part between Start and End
    bool exportRangeToFile (const juce::File& file, bool fullRange = false);
    juce::File exportToTempWav (bool fullRange = false);

    // ---- project state ----
    void save (juce::ValueTree& state) const;                // adds its properties to the plugin state
    static void extract (juce::ValueTree& state, juce::ValueTree& saved);   // moves the editor properties out of the plugin state (saved: a valid, empty tree)
    void restore (const juce::ValueTree& saved);

    std::atomic<int> loadVersion { 0 };    // changes whenever another sample or another cut is loaded

private:
    class RenderWorker;
    friend class RenderWorker;

    using BufferPtr = std::shared_ptr<const juce::AudioBuffer<float>>;

    struct PreviewVoice
    {
        bool active = false, ending = false;
        double pos = 0.0, inc = 1.0;
        Adsr env;
        unsigned serial = 0;
    };
    static constexpr int kVoices = 4;

    void followLength (double oldLen);
    void recordUndoPoint();
    void swapHistory (std::vector<EditState>& from, std::vector<EditState>& to);
    void clearHistory() { undoStack.clear(); redoStack.clear(); gesturePending = false; }
    void setParamNorm (const char* id, float norm);
    void trigger (double outSample);
    void publishRendered (std::shared_ptr<juce::AudioBuffer<float>> buf, double sampleRate);
    void startVoice (double startPos);
    void stopVoices();
    static std::shared_ptr<SourceData> makeCropped (const SourceData& src, int sa, int n);

    juce::AudioProcessorValueTreeState& apvts;
    std::atomic<double>& lenSecOut;
    juce::AudioFormatManager formatManager;

    mutable juce::CriticalSection editLock;
    std::shared_ptr<const SourceData> source;
    EditState edit;
    std::shared_ptr<juce::MemoryBlock> raw;      // the file the source was decoded from
    int cropOffset = 0, cropLength = 0;           // kept part of the file after Range View (0 / 0 = the whole file)
    bool suppressFollow = false;
    bool dirty = false, gesturePending = false;
    juce::uint32 lastModifyMs = 0;
    std::vector<EditState> undoStack, redoStack;
    static constexpr size_t kMaxUndo = 60;

    juce::SpinLock renderLock;
    BufferPtr rendered;
    double renderedRate = 44100.0;
    std::vector<BufferPtr> retired;
    std::atomic<int> renderVersion { 0 };
    std::atomic<bool> renderBusy { false };

    // audio thread state
    BufferPtr audioBuf;
    double audioRate = 44100.0;
    int audioVersion = -1;
    double hostRate = 44100.0;
    PreviewVoice voices[kVoices];
    unsigned serialCounter = 0;
    std::atomic<int> previewCmd { 0 };       // 1 = play from cmdPos, 2 = stop
    std::atomic<double> cmdPos { 0.0 };
    std::atomic<double> playheadPos { 0.0 };
    std::atomic<bool> playing { false };

    std::atomic<float>* startParam = nullptr;
    std::atomic<float>* endParam = nullptr;

    std::unique_ptr<RenderWorker> worker;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EditSession)
};
}
