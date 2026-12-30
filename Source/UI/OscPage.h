// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "../PluginProcessor.h"
#include "Widgets.h"
#include "WaveformView.h"
#include "../Settings.h"
#include "../Media/VideoAudio.h"
#include "Panels.h"

namespace oto::ui
{
// Height of the OSC tab bar that sits between the header and the waveform
inline constexpr int kBarH = 44;

// All controls of one OSC: waveform, knobs, switches and the cards behind them.
// The page covers the whole canvas (same coordinates as the editor) and only its children take mouse input.
class OscPage : public juce::Component
{
public:
    OscPage (OtoProcessor& p, int oscIndex)
        : proc (p), idx (oscIndex),
          wave (P (ids::start), P (ids::loopStart), P (ids::loopEnd), P (ids::loopOn)),
          kRoot (P (ids::root), "Root Key"), kPitch (P (ids::pitch), "Pitch", true), kFine (P (ids::fine), "Fine", true),
          kVolume (P (ids::volume), "Volume"), kStart (P (ids::start), "Start"), kVel (P (ids::velocity), "Velocity"),
          kA (P (ids::attack), "Attack"), kD (P (ids::decay), "Decay"), kS (P (ids::sustain), "Sustain"), kR (P (ids::release), "Release"),
          kXfade (P (ids::loopXfade), "Xfade"),
          kVibRate (P (ids::vibRate), "Rate"), kVibDepth (P (ids::vibDepth), "Depth"), kVibDelay (P (ids::vibDelay), "Delay"),
          kGlide (P (ids::glide), "Glide"), kBend (P (ids::bendRange), "Bend"),
          kDenoise (P (ids::denoise), "Denoise"), kFormant (P (ids::formantShift), "Formant", true),
          kHp (P (ids::preHp), "HP Cutoff"), kLp (P (ids::preLp), "LP Cutoff"),
          kUniVoices (P (ids::uniVoices), "Voice"), kUniDetune (P (ids::uniDetune), "Detune"),
          swNormalize (P (ids::normalize), "Normalize"), swFormant (P (ids::formantHold), "Formant Hold"),
          swSpeed (P (ids::speedHold), "Speed Hold"), swFlatten (P (ids::flatten), "Pitch Flatten"), swLoop (P (ids::loopOn)),
          swMono (P (ids::mono), "Mono"), swOn (P (ids::oscOn), "OSC On"),
          filterView (P (ids::preHp), P (ids::preLp), P (ids::preHpSlope), P (ids::preLpSlope)),
          segType (P (ids::oscType), juce::StringArray { "Sampler", "Slicer" }), kSens (P (ids::sliceSens), "Sens")
    {
        setInterceptsMouseClicks (false, true);

        for (juce::Component* c : std::initializer_list<juce::Component*> {
                 &wave, &btnEdit, &segView, &autoRootBtn, &segType, &kSens, &btnAutoSlice, &btnAddPlayhead, &btnDelPlayhead,
                 &kRoot, &kPitch, &kFine, &kVolume, &kStart, &kVel, &kA, &kD, &kS, &kR,
                 &kXfade, &kVibRate, &kVibDepth, &kVibDelay, &kGlide, &kBend, &kDenoise, &kFormant, &kHp, &kLp, &kUniVoices, &kUniDetune,
                 &swNormalize, &swFormant, &swSpeed, &swFlatten, &swLoop, &swMono, &swOn, &filterView })
            addAndMakeVisible (c);

        kStart.limitValue = [this] (float v) { return juce::jmin (v, proc.osc (idx).getStartLimit()); };
        kPitch.shiftStep = 12.f;     // Shift + turn = one octave per step
        kPitch.dragPixels = 480.f;   // range is -48..+48: keep 5 pixels per semitone
        kUniVoices.dragPixels = 160.f;   // 1..8 voices: about 23 pixels per voice

        autoRootBtn.onClick = [this] { autoDetectRoot(); };
        btnEdit.onClick = [this] { if (onEdit) onEdit(); };
        btnEdit.setVisible (false);
        // Wave / Spec: switches the sample view between the waveform and the spectrogram (shared by all OSCs)
        segView.setVisible (false);
        segView.setIndexImmediate (spectrogramView() ? 1 : 0);
        segView.onChange = [this] (int i)
        {
            spectrogramView() = (i == 1);
            oto::saveSpectrogramSetting (i == 1);
            wave.setSpectrogram (i == 1);
        };
        wave.setSpectrogram (spectrogramView());
        wave.reserveRight = 84 + kViewW + 8;
        wave.onClickEmpty = [this] { openFileChooser(); };
        wave.onPreview = [this] (bool on, int slice) { if (on) proc.osc (idx).startPreview (slice); else proc.osc (idx).stopPreview(); };

        // Slicer: Playheads
        wave.onSlicesEdited = [this] (std::vector<float> v) { proc.setSlices (idx, std::move (v)); };
        wave.onContext = [this] (juce::Point<int> p, float norm, int hit, bool canAdd, bool canDelete)
        {
            if (onWaveContext) onWaveContext (getLocalPoint (&wave, p), norm, hit, canAdd, canDelete);
        };
        btnAutoSlice.onClick = [this] { autoSlice(); };
        btnAddPlayhead.onClick = [this]
        {
            if (proc.osc (idx).getSampleData() == nullptr) { btnAddPlayhead.flash ("No sample"); return; }
            if (! wave.addPlayhead()) btnAddPlayhead.flash ("Too close");
        };
        btnDelPlayhead.onClick = [this]
        {
            if (proc.osc (idx).getSampleData() == nullptr) { btnDelPlayhead.flash ("No sample"); return; }
            proc.setSlices (idx, {});      // Reset: remove every Playhead
        };
        applyMode (proc.osc (idx).isSlicer());
    }

    // Edit button at the bottom right of the waveform (with the Wave / Spec switch on its left): the editor opens the full screen sample editor
    std::function<void()> onEdit;

    // Right-click on the waveform in Slicer mode (position in page coordinates, which are canvas coordinates)
    std::function<void (juce::Point<int>, float, int, bool, bool)> onWaveContext;
    bool addPlayheadAt (float norm) { return wave.addAtNorm (norm); }
    bool deletePlayheadAt (int index) { return wave.deleteIndex (index); }

    // Called by the editor timer while this page is shown
    void tick()
    {
        proc.osc (idx).getPlayheads (playheadBuf);
        wave.setPlayheads (playheadBuf);
        const bool sl = proc.osc (idx).isSlicer();
        if ((int) sl != lastSlicer) applyMode (sl);
        wave.setSlicer (sl, getRootNote());

        // another OSC page may have changed the view
        if (wave.isSpectrogram() != spectrogramView())
        {
            wave.setSpectrogram (spectrogramView());
            segView.setIndexImmediate (spectrogramView() ? 1 : 0);
        }

        const int v = proc.osc (idx).getSampleVersion();
        const int sv = proc.osc (idx).getSliceVersion();
        if (v != lastVersion)
        {
            lastVersion = v;
            const auto data = proc.osc (idx).getSampleData();
            wave.setData (data, proc.osc (idx).getSampleName());
            btnEdit.setVisible (data != nullptr);       // the Edit button and the Wave / Spec switch only exist while a sample is loaded
            segView.setVisible (data != nullptr);
        }
        if (v != lastSliceSampleVersion || sv != lastSliceVersion)
        {
            lastSliceSampleVersion = v; lastSliceVersion = sv;
            wave.setSlices (proc.osc (idx).getSlices(), proc.osc (idx).getSliceMinGap());
        }
    }

    // Sampler / Slicer: the Loop card becomes the Playheads card, Start and Auto Root do not apply to a Slicer
    void applyMode (bool slicer)
    {
        lastSlicer = (int) slicer;
        swLoop.setVisible (! slicer); kXfade.setVisible (! slicer); autoRootBtn.setVisible (! slicer);
        kSens.setVisible (slicer); btnAutoSlice.setVisible (slicer); btnAddPlayhead.setVisible (slicer); btnDelPlayhead.setVisible (slicer);
        kStart.setEnabled (! slicer);
        kStart.setInterceptsMouseClicks (! slicer, ! slicer);
        kStart.setAlpha (slicer ? 0.35f : 1.f);
        kGlide.setEnabled (! slicer);                   // a Slicer plays at the original pitch: no glide
        kGlide.setInterceptsMouseClicks (! slicer, ! slicer);
        kGlide.setAlpha (slicer ? 0.35f : 1.f);
        repaint();
    }

    void autoSlice()
    {
        if (proc.osc (idx).getSampleData() == nullptr) { btnAutoSlice.flash ("No sample"); return; }
        proc.autoSlice (idx);
    }

    int getRootNote()
    {
        auto& rp = P (ids::root);
        return (int) std::lround (rp.convertFrom0to1 (rp.getValue()));
    }

    void openFileChooser()
    {
        chooser = std::make_unique<juce::FileChooser> ("Select a sample or a video", juce::File(), sampleFileFilter());
        juce::Component::SafePointer<OscPage> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safe] (const juce::FileChooser& fc)
                              {
                                  if (safe == nullptr) return;
                                  const auto f = fc.getResult();
                                  if (f.existsAsFile()) { safe->proc.editSession.userLoaded = true; safe->proc.osc (safe->idx).loadSampleFromFile (f, nullptr, true); }
                              });
    }

    void loadFile (const juce::File& f) { proc.editSession.userLoaded = true; proc.osc (idx).loadSampleFromFile (f, nullptr, true); }

    void autoDetectRoot()
    {
        if (proc.osc (idx).getSampleData() == nullptr) { autoRootBtn.flash ("No sample"); return; }
        const int note = proc.osc (idx).detectRootNote();
        if (note < 0) { autoRootBtn.flash ("No pitch"); return; }

        auto& rp = P (ids::root);
        rp.beginChangeGesture();
        rp.setValueNotifyingHost (rp.convertTo0to1 ((float) note));
        rp.endChangeGesture();
        autoRootBtn.flash (rp.getText (rp.getValue(), 16));
    }

    // W: canvas width in canvas units. extra: height added on top of the base layout (goes to the waveform).
    void layoutContent (int W, int extra)
    {
        const int M = 16, G = 8;
        wave.setBounds (M, 64 + kBarH, W - 2 * M, 176 + extra);
        btnEdit.setBounds (wave.getRight() - 12 - 70, wave.getBottom() - 4 - 30, 70, 30);
        segView.setBounds (btnEdit.getX() - 8 - kViewW, btnEdit.getY() + 1, kViewW, 28);

        // OSC On: the same toggle as the others, at the right end of the OSC bar row (outside the tabs)
        swOn.setBounds (W - M - swOn.getIdealWidth(), 62 + 20 - 14, swOn.getIdealWidth(), 28);

        const int rowA = 248 + kBarH + extra, rowB = 408 + kBarH + extra, rowH = 152;
        const int kw = Knob::kWidth;
        const int avail = W - 2 * M;

        auto split = [&] (int y, const std::vector<int>& base, const std::vector<juce::Rectangle<int>*>& out)
        {
            int sum = 0;
            for (int b : base) sum += b;
            const int usable = avail - G * ((int) base.size() - 1);
            int x = M;
            for (size_t i = 0; i < base.size(); ++i)
            {
                const int w = (i + 1 == base.size()) ? (M + avail - x) : (int) std::lround ((double) base[i] * usable / sum);
                *out[i] = { x, y, w, rowH };
                x += w + G;
            }
        };
        split (rowA, { 504, 344, 364 }, { &cSample, &cEnv, &cPlay });
        split (rowB, { 170, 264, 184, 184, 318 }, { &cLoop, &cVib, &cGlide, &cUni, &cPre });

        auto placeKnobs = [&] (juce::Rectangle<int> card, std::initializer_list<Knob*> ks)
        {
            const int n = (int) ks.size();
            const int cell = (card.getWidth() - 24) / n;
            int i = 0;
            for (auto* k : ks) { k->setTopLeftPosition (card.getX() + 12 + i * cell + (cell - kw) / 2, card.getY() + 38); ++i; }
        };

        placeKnobs (cSample, { &kRoot, &kPitch, &kFine, &kVolume, &kStart, &kVel });
        placeKnobs (cEnv, { &kA, &kD, &kS, &kR });
        placeKnobs (cLoop, { &kXfade });
        kSens.setTopLeftPosition (cLoop.getX() + 8, cLoop.getY() + 38);
        {
            const int bx = kSens.getRight() + 2, bw = cLoop.getRight() - 8 - bx;
            btnAutoSlice.setBounds (bx, cLoop.getY() + 40, bw, 30);
            btnAddPlayhead.setBounds (bx, cLoop.getY() + 40 + 36, bw, 30);
            btnDelPlayhead.setBounds (bx, cLoop.getY() + 40 + 72, bw, 30);
        }
        placeKnobs (cVib, { &kVibRate, &kVibDepth, &kVibDelay });
        placeKnobs (cGlide, { &kGlide, &kBend });
        placeKnobs (cUni, { &kUniVoices, &kUniDetune });

        int y = cPlay.getY() + 40;
        for (auto* s : { &swFormant, &swSpeed, &swFlatten })
        {
            s->setBounds (cPlay.getX() + 16, y, 150, 32);
            y += 36;
        }
        // Switches on the left, a thin divider, then Formant and Denoise in two equal cells on the right
        playDivX = cPlay.getX() + 16 + 150 + 6;
        {
            const int kx0 = playDivX + 8, kx1 = cPlay.getRight() - 12;
            const int cellW = (kx1 - kx0) / 2;
            kFormant.setTopLeftPosition (kx0 + (cellW - kw) / 2, cPlay.getY() + 38);
            kDenoise.setTopLeftPosition (kx0 + cellW + (cellW - kw) / 2, cPlay.getY() + 38);
        }

        swNormalize.setBounds (cSample.getRight() - 12 - swNormalize.getIdealWidth(), cSample.getY() + 8, swNormalize.getIdealWidth(), 28);
        autoRootBtn.setBounds (swNormalize.getX() - 10 - 92, cSample.getY() + 8, 92, 28);
        segType.setBounds (cSample.getX() + 100, cSample.getY() + 8, 150, 28);
        swLoop.setBounds (cLoop.getRight() - 12 - 44, cLoop.getY() + 8, 44, 28);
        swMono.setBounds (cGlide.getRight() - 12 - swMono.getIdealWidth(), cGlide.getY() + 8, swMono.getIdealWidth(), 28);

        kHp.setTopLeftPosition (cPre.getX() + 12, cPre.getY() + 38);
        kLp.setTopLeftPosition (kHp.getRight(), cPre.getY() + 38);
        filterView.setBounds (kLp.getRight() + 8, cPre.getY() + 42, cPre.getRight() - 14 - (kLp.getRight() + 8), 96);
    }

    int cardsBottom() const { return cLoop.getBottom(); }
    int powerLeft() const { return swOn.getX(); }     // left edge of the OSC On toggle (the hint text next to the tabs ends before it)

    void paint (juce::Graphics& g) override
    {
        const auto& Pl = pal();
        auto card = [&] (juce::Rectangle<int> r, const juce::String& title)
        {
            g.setColour (Pl.container);
            g.fillRoundedRectangle (r.toFloat(), 22.f);
            g.setColour (Pl.onSurfaceVariant);
            g.setFont (font (12.5f, true));
            g.drawText (title.toUpperCase(), r.getX() + 18, r.getY() + 12, r.getWidth() - 100, 20, juce::Justification::centredLeft);
        };
        card (cSample, "Sample");
        card (cEnv, "Amp Envelope");
        card (cPlay, "Playback");
        card (cLoop, lastSlicer == 1 ? "Playheads" : "Loop");
        card (cVib, "Vibrato");
        card (cGlide, "Glide");
        card (cUni, "Unison");
        card (cPre, "Pre-filter");

        g.setColour (Pl.outlineVariant);
        g.fillRect (playDivX, cPlay.getY() + 44, 1, cPlay.getHeight() - 64);
    }

private:
    juce::RangedAudioParameter& P (const char* id) { return *proc.apvts.getParameter (oscParamId (id, idx)); }

    OtoProcessor& proc;
    const int idx;

    WaveformView wave;
    static constexpr int kViewW = 124;
    TonalButton btnEdit { "Edit" };
    SegmentedChoice segView { juce::StringArray { "Wave", "Spec" } };      // Waveform / Spectrogram
    TonalButton autoRootBtn { "Auto Root" }, btnAutoSlice { "Auto" }, btnAddPlayhead { "+ Add" }, btnDelPlayhead { "Reset" };
    Knob kRoot, kPitch, kFine, kVolume, kStart, kVel;
    Knob kA, kD, kS, kR;
    Knob kXfade, kVibRate, kVibDepth, kVibDelay, kGlide, kBend, kHp, kLp, kDenoise, kFormant;
    Knob kUniVoices, kUniDetune;
    ToggleSwitch swNormalize, swFormant, swSpeed, swFlatten, swLoop, swMono, swOn;
    FilterView filterView;
    Segmented segType;      // Sampler / Slicer
    Knob kSens;             // Slicer: sensitivity of Auto

    juce::Rectangle<int> cSample, cEnv, cPlay, cLoop, cVib, cGlide, cUni, cPre;
    int playDivX = 0;
    int lastVersion = -1, lastSliceVersion = -1, lastSliceSampleVersion = -1, lastSlicer = -1;
    std::vector<float> playheadBuf;
    std::unique_ptr<juce::FileChooser> chooser;
};
}
