// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "Common.h"
#include "Params.h"
#include "Dsp/Biquad.h"
#include "Dsp/PitchAnalyzer.h"
#include "Dsp/Additive.h"
#include "Dsp/Voice.h"
#include "Dsp/Slicer.h"
#include "Mod/ModMatrix.h"

namespace oto
{
// One oscillator: its own sample, its own parameter set (ids with the OSC suffix) and its own voices.
class OscUnit : private juce::AudioProcessorValueTreeState::Listener
{
public:
    static constexpr int kNumVoices = 32;   // every unison voice takes one slot

    // Everything needed to put the same sample into another OSC (the decoded source is shared, not copied)
    struct SampleRef
    {
        std::shared_ptr<const SampleSource> source;
        std::shared_ptr<juce::MemoryBlock> raw;
        juce::String path, name;
        std::vector<float> slices;     // Playheads (Slicer), normalised start positions
    };

    // Settings chosen from the analysis of a freshly loaded sample (applied on the message thread by timerTick)
    struct AutoSetup
    {
        // empty on purpose: Root Key is only set by the Auto Root button, never on load
    };

    OscUnit (juce::AudioProcessorValueTreeState& state, const ModMatrix& mods, int oscIndex, juce::ThreadPool& threadPool);
    ~OscUnit() override;

    int index() const noexcept { return idx; }

    // ---- message thread ----
    // restoreSlices: Playheads saved with the project (nullptr = place them automatically)
    // autoOptimize = true: after the analysis, Start / Loop are reset (Root Key, Normalize and Pitch Flatten are left as they are) to fit the new sample
    // (used for samples chosen by the user; project restore keeps the saved settings)
    void loadSampleFromFile (const juce::File&, const std::vector<float>* restoreSlices = nullptr, bool autoOptimize = false);
    void loadSampleFromMemory (std::shared_ptr<juce::MemoryBlock>, juce::String path, juce::String name,
                               const std::vector<float>* restoreSlices = nullptr, bool autoOptimize = false);
    void loadSampleShared (const SampleRef&);
    void clearSample();
    SampleRef getSampleRef() const;
    std::shared_ptr<const SampleData> getSampleData() const;
    juce::String getSampleName() const;
    int getSampleVersion() const noexcept { return sampleVersion.load(); }
    int detectRootNote() const;
    float getStartLimit() const;
    void markFilterDirty() noexcept { filterDirty = true; }
    void timerTick();

    // ---- Slicer: Playheads (message thread). Slice i starts at slices[i] and ends at slices[i + 1] (or at the end); key Root Key + i plays it ----
    bool isSlicer() const noexcept { return pType->load() > 0.5f; }
    std::vector<float> getSlices() const;
    void setSlices (std::vector<float>);          // sorted / cleaned here
    void autoSlice();                             // place the Playheads again (uses the Sensitivity parameter)
    int getSliceVersion() const noexcept { return sliceVersion.load(); }
    float getSliceMinGap() const;                 // smallest allowed distance between two Playheads (normalised)

    void getPlayheads (std::vector<float>& out) const
    {
        out.clear();
        for (auto& p : playheads) { const float v = p.load (std::memory_order_relaxed); if (v >= 0.f) out.push_back (v); }
    }
    void startPreview (int sliceIndex = 0) noexcept { previewSlice = sliceIndex; ++previewOn; }
    void stopPreview() noexcept  { ++previewOff; }

    // ---- audio thread ----
    void prepare (double sampleRate);
    void setEnabled (bool);
    bool isOn() const noexcept { return pOscOn->load() > 0.5f; }   // the OSC power switch
    void beginBlock();
    void handleMidi (const juce::MidiMessage&);
    void render (juce::AudioBuffer<float>&, int start, int num);
    void endBlock();

private:
    void parameterChanged (const juce::String&, float) override { filterDirty = true; }

    static std::shared_ptr<SampleSource> decode (const juce::MemoryBlock&, const juce::String& name);
    static std::shared_ptr<SampleData> buildSampleData (std::shared_ptr<const SampleSource>, const FilterSettings&);
    FilterSettings readFilterSettings() const;
    void publish (std::shared_ptr<const SampleData>, bool newSource);
    void rebuildFiltered();
    void publishSlices (std::vector<float>);
    void applyAutoSetup (const AutoSetup&);
    void enforceStartLimit();

    void readParams();
    bool noteOn (int note, float vel);
    int  findSlot (std::uint64_t currentSerial);
    void noteOff (int note);
    void killAll();

    juce::AudioProcessorValueTreeState& apvts;
    const int idx;
    juce::ThreadPool& pool;

    std::array<Voice, kNumVoices> voices;
    std::array<std::atomic<float>, kNumVoices> playheads;
    VoiceParams vp;
    const SampleData* curData = nullptr;     // sample used by the current audio block
    double hostSr = 44100.0;
    std::uint64_t serialCounter = 0;
    int lastVoice = -1, lastNote = 60;
    bool hasLast = false, pedalDown = false, enabled = true, wasOn = true;
    float bendNorm = 0.f, bendRangeSt = 2.f;
    int uniVoices = 1;
    float uniDetuneCents = 0.f;
    bool monoMode = false, slicer = false;
    int seenSourceVersion = -1;
    std::atomic<unsigned> previewOn { 0 }, previewOff { 0 };
    std::atomic<int> previewSlice { 0 };
    unsigned seenPreviewOn = 0, seenPreviewOff = 0;

    const ModParam *pOscOn, *pVolume, *pPitch, *pFine, *pRoot, *pNormalize, *pStart, *pVelocity,
        *pLoopOn, *pLoopStart, *pLoopEnd, *pLoopXfade, *pFormant, *pFormantShift, *pSpeed, *pFlatten, *pDenoise,
        *pAttack, *pDecay, *pSustain, *pRelease, *pVibRate, *pVibDepth, *pVibDelay,
        *pGlide, *pMono, *pBend, *pPreOn, *pPreHp, *pPreLp, *pPreHpSlope, *pPreLpSlope, *pType, *pSliceSens, *pUniVoices, *pUniDetune;

    // published sample (the audio thread reads the raw pointer only)
    mutable juce::CriticalSection lock;
    std::shared_ptr<const SampleData> owned;
    std::shared_ptr<const SampleSource> currentSource;
    std::shared_ptr<juce::MemoryBlock> rawFile;
    juce::String samplePath, sampleName;
    AutoSetup pendingAuto;
    bool hasPendingAuto = false;
    struct Retired { std::shared_ptr<const SampleData> d; juce::uint32 t; };
    std::vector<Retired> graveyard;
    std::atomic<const SampleData*> audioData { nullptr };
    std::atomic<int> sampleVersion { 0 }, sourceVersion { 0 }, sliceVersion { 0 };

    // Playheads: immutable list published to the audio thread like the sample data
    using SliceList = std::vector<float>;
    std::shared_ptr<const SliceList> slicesOwned;
    std::vector<std::pair<std::shared_ptr<const SliceList>, juce::uint32>> sliceGrave;
    std::atomic<const SliceList*> slicesAudio { nullptr };
    const SliceList* curSlices = nullptr;      // list used by the current audio block
    std::atomic<bool> filterDirty { false }, jobRunning { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OscUnit)
};
}
