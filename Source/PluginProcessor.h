// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "Common.h"
#include "Params.h"
#include "OscUnit.h"
#include "Dsp/Fx.h"
#include "Edit/EditSession.h"
#include "Mod/ModMatrix.h"

class OtoProcessor : public juce::AudioProcessor,
                     private juce::Timer
{
public:
    OtoProcessor();
    ~OtoProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Oto Sampler Pro"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override;
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // ---- oscillators ----
    oto::OscUnit& osc (int i) { return *units[(size_t) juce::jlimit (0, oto::kMaxOsc - 1, i)]; }
    const oto::OscUnit& osc (int i) const { return *units[(size_t) juce::jlimit (0, oto::kMaxOsc - 1, i)]; }
    int getOscCount() const noexcept { return juce::jlimit (1, oto::kMaxOsc, (int) std::lround (pOscCount->load())); }

    // All functions below run on the message thread.
    // Add a new OSC at the end (copyFrom >= 0: start as a copy of that OSC). Returns its index, or -1 when full.
    int  addOsc (int copyFrom = -1);
    // Remove OSC "index"; the OSCs after it move up. The last remaining OSC cannot be removed.
    bool removeOsc (int index);
    // Copy the settings and the sample of an OSC into the clipboard / paste them into another OSC
    void copyOsc (int index);
    bool pasteOsc (int index);
    bool hasClipboard() const noexcept { return clip.valid; }

    // Slicer Playheads of an OSC (normalised start positions). Message thread. The list is saved with the project.
    std::vector<float> getSlices (int index) const { return osc (index).getSlices(); }
    void setSlices (int index, std::vector<float> v);
    void autoSlice (int index) { osc (index).autoSlice(); updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true)); }

    // global effect chain (distortion, auto gain, phaser, vintage chorus, reverb and delay with ducking, transient shaper). The UI reads its meters.
    const oto::FxEngine& getFx() const noexcept { return fx; }

    // notes played on the on-screen keyboard (also mirrors the notes arriving from the host)
    juce::MidiKeyboardState keyboardState;

    // Wave Shaper curve of the Distortion in insert "slot" (list of control points, see oto::WsCurve). Message thread only.
    // The curves are saved with the project (property "fxWsCurve", "fxWsCurve_2" ...).
    oto::WsCurve getWsCurve (int slot) const;
    void setWsCurve (int slot, const oto::WsCurve& c, bool notifyHost = true);

    // ---- effect inserts (message thread). The chain runs slot 0, 1, 2 ... ; the slots in use are always the first ones ----
    int getFxKind (int slot) const noexcept;       // oto::fxkind::none ... stereo
    int getFxCount() const noexcept;               // number of inserts in use
    int addFx (int kind);                          // new insert at the end with default settings and switched on. Returns its slot or -1 when full
    void removeFx (int slot);                      // the inserts after it move up
    void moveFx (int from, int to);                // the inserts in between shift by one
    // insert clipboard (Copy / Paste / Duplicate on the FX page). Paste and Duplicate make a new insert at the end of the chain
    // (the UI then moves it to the place it wants). Return the new slot or -1 when the chain is full / nothing was copied.
    void copyFx (int slot);
    bool hasFxClipboard() const noexcept { return fxClip.valid; }
    int  pasteFx();
    int  duplicateFx (int slot);

    std::atomic<double> editLenSec { 0.0 };   // length of the edited sample (Edit screen) in seconds; must precede apvts (Start / End show seconds)
    juce::AudioProcessorValueTreeState apvts;
    oto::ModMatrix mods { apvts };     // must be declared after apvts and before the OSC units
    oto::EditSession editSession { apvts, editLenSec };   // sample editor (Edit screen): edited sample, background render and preview player

private:
    struct OscClip
    {
        bool valid = false;
        std::vector<float> norm;          // normalised value of every parameter in oto::kOscParamIds
        oto::OscUnit::SampleRef sample;
    };

    OscClip makeClip (int index) const;
    void applyClip (int index, const OscClip&);
    void resetOsc (int index);
    void setOscCount (int n);
    void timerCallback() override;

    oto::FxParams readFxParams (int slot) const;
    struct FxClip
    {
        bool valid = false;
        std::vector<float> norm;          // normalised value of every parameter in oto::kFxSlotParamIds
        oto::WsCurve ws;
    };
    FxClip makeFxClip (int slot) const;
    int appendFxClip (const FxClip&);
    FxClip fxClip;
    void copyFxSlot (int from, int to);
    void resetFxSlot (int slot);
    void swapFxSlots (int a, int b);

    struct FxPtrs
    {
        const oto::ModParam *distOn, *distType, *distDrive, *distBody, *distWarm, *distTone, *distMix, *agOn,
            *phOn, *phRate, *phDepth, *phCenter, *phFeedback, *phStages, *phSpread, *phMix,
            *choI, *choII, *choMix, *choLevel, *choWidth,
            *revOn, *revLevel, *revSize, *revDecay, *revPre, *revDamp, *revLow, *revHigh, *revWidth,
            *delOn, *delTime, *delFb, *delLevel, *delDamp, *delLow, *delPing,
            *tsOn, *tsAttack, *tsSustain, *tsSpeed, *tsMix, *tsOut,
            *eqOn, *eqLowF, *eqLowG, *eqM1F, *eqM1G, *eqM1Q, *eqM2F, *eqM2G, *eqM2Q, *eqHighF, *eqHighG, *eqOut,
            *flOn, *flRate, *flDepth, *flDelay, *flFeedback, *flSpread, *flMix,
            *duckAmt,
            *eqLowT, *eqM1T, *eqM2T, *eqHighT, *eqLowQ, *eqHighQ,
            *rmOn, *rmFreq, *rmWave, *rmBias, *rmSpread, *rmMix,
            *cpOn, *cpDepth, *cpTime, *cpLow, *cpMid, *cpHigh, *cpX1, *cpX2, *cpIn, *cpOut, *cpMix,
            *cpMode, *cpDnAll, *cpUpAll, *cpGainAll,
            *siOn, *siWidth, *siMid, *siSide, *siBass, *siBal, *siOut, *siMix;
    };
    std::array<FxPtrs, oto::kMaxFx> fxp {};
    std::atomic<float>* pFxType[oto::kMaxFx] {};
    oto::FxEngine fx;
    mutable juce::SpinLock wsLock;
    std::array<oto::WsCurve, oto::kMaxFx> wsCurve;           // guarded by wsLock, written by the message thread
    mutable std::array<oto::WsCurve, oto::kMaxFx> wsAudio;   // copy used by the audio thread (updated when the lock is free)

    std::atomic<float>* pOscCount = nullptr;
    OscClip clip;

    juce::ThreadPool pool { 1 };
    std::array<std::unique_ptr<oto::OscUnit>, oto::kMaxOsc> units;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OtoProcessor)
};
