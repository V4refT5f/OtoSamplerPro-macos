// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "../PluginProcessor.h"
#include "Widgets.h"
#include "EditGraph.h"

namespace oto::ui
{
// The full screen sample editor. It covers everything below the header of the plugin (the header with the page switch,
// Open Sample, options and theme buttons is the one of the sampler and stays in use).
// Layout: one card with the curve editor (its header has the target and mode selectors, the Export button and the cross)
//         one card below it: Start / End knobs | hints
class EditPage : public juce::Component
{
public:
    static constexpr int kFadeInMs = 180, kFadeOutMs = 140;
    static constexpr int kRowH = 44, kExportW = 100, kBottomH = 110, kPad = 16, kGap = 12;

    explicit EditPage (OtoProcessor& p)
        : proc (p), session (p.editSession), graph (p.editSession),
          startKnob (*p.apvts.getParameter (ids::editStart), "Start"),
          endKnob (*p.apvts.getParameter (ids::editEnd), "End")
    {
        setOpaque (false);      // it fades in and out (it paints its whole background itself)
        for (juce::Component* c : std::initializer_list<juce::Component*> {
                 &graph, &saveBtn, &startKnob, &endKnob })
            addAndMakeVisible (c);

        saveBtn.onClick = [this] { saveFile(); };
        graph.onClose = [this] { close(); };
        graph.onContext = [this] (juce::Point<int> pos, bool pitch, bool selection)
        {
            if (onCurveMenu) onCurveMenu (graph, pos, pitch, selection);
        };
    }

    ~EditPage() override
    {
        juce::Desktop::getInstance().getAnimator().cancelAnimation (this, false);
        session.stopPreview();
    }

    std::function<void()> onClosed;
    // right click on a curve: the editor shows its menu (see OtoEditor::showEditMenu); the pick comes back as runCurveOp
    std::function<void (juce::Component& from, juce::Point<int> pos, bool pitch, bool selection)> onCurveMenu;
    void runCurveOp (int op) { graph.runOp (op); }

    bool isOpen() const noexcept { return opened; }      // false from the moment of closing, also while it fades out

    // Shows the editor for the sample of OSC "osc". The edit that is in progress is kept as long as that sample
    // has not been replaced in the OSC.
    void open (int osc)
    {
        oscIdx = juce::jlimit (0, kMaxOsc - 1, osc);
        const auto ref = proc.osc (oscIdx).getSampleRef();
        // the OSC may have taken the result of the last close in the meantime: that is not an outside change
        const auto it = std::find (pendingApplies.begin(), pendingApplies.end(), ref.raw);
        const bool mine = ref.raw != nullptr && oscIdx == seenOsc && it != pendingApplies.end();
        if (mine) pendingApplies.erase (pendingApplies.begin(), it + 1);
        const bool oscChanged = ! mine && (oscIdx != seenOsc || ref.raw != seenOscRaw);
        const bool firstOpen = seenOsc < 0;      // nothing was shown yet since the plugin was created (the edit may come from the project)
        seenOsc = oscIdx;
        seenOscRaw = ref.raw;
        seenOscVersion = proc.osc (oscIdx).getSampleVersion();
        // The sample of the OSC was loaded again (even the same file): the edit starts again from that sample.
        // The one exception is the first visit after a project was opened, where the stored edit belongs to the same file.
        if (oscChanged && ref.raw != nullptr && ! (firstOpen && ! session.userLoaded && session.hasSameRaw (ref.raw.get())))
            takeFromOsc (ref);

        session.userLoaded = false;
        seenLoad = session.loadVersion.load();
        graph.refreshSource();
        opened = true;
        toFront (false);
        resized();
        // a short fade in (not at all when the animations are off)
        auto& animator = juce::Desktop::getInstance().getAnimator();
        animator.cancelAnimation (this, false);
        if (animationsEnabled())
            animator.fadeIn (this, kFadeInMs);
        else
        {
            setAlpha (1.0f);
            setVisible (true);
        }
        repaint();
    }

    // Closing puts the edited sample into the OSC (only when something was changed)
    void close()
    {
        session.stopPreview();
        applyToOsc();
        opened = false;
        // a short fade out; the page is hidden when it is done
        if (animationsEnabled() && isVisible())
            juce::Desktop::getInstance().getAnimator().fadeOut (this, kFadeOutMs);
        else
        {
            juce::Desktop::getInstance().getAnimator().cancelAnimation (this, false);
            setVisible (false);
        }
        if (onClosed) onClosed();
    }

    void undo() { session.undo(); }
    void redo() { session.redo(); }

    // Space: play from Start, or stop
    void togglePlay()
    {
        double pos = 0.0;
        if (session.getPlayhead (pos)) session.stopPreview();
        else                           session.playFromStart();
    }

    // called by the editor timer while the page is shown
    void tick()
    {
        // the sample of the OSC was replaced from outside (Open Sample, drop, paste ...)
        const int v = proc.osc (oscIdx).getSampleVersion();
        if (v != seenOscVersion)
        {
            seenOscVersion = v;
            const auto ref = proc.osc (oscIdx).getSampleRef();
            if (ref.raw != seenOscRaw)
            {
                // the result of Apply: the edit goes on
                const auto it = std::find (pendingApplies.begin(), pendingApplies.end(), ref.raw);
                const bool mine = ref.raw != nullptr && it != pendingApplies.end();
                seenOscRaw = ref.raw;
                if (mine) pendingApplies.erase (pendingApplies.begin(), it + 1);
                else if (ref.raw != nullptr) takeFromOsc (ref);
            }
        }

        const int lv = session.loadVersion.load();
        if (lv != seenLoad)
        {
            seenLoad = lv;
            graph.refreshSource();
        }

        double pos = 0.0;
        const bool playing = session.getPlayhead (pos);
        graph.setPlayhead (pos, playing, session.getCue(), session.getEndPos());
    }

    void resized() override
    {
        const int W = getWidth(), H = getHeight();
        const int top = kGap;        // the Export button is in the header of the curve editor

        bottomRect = { kPad, H - 12 - kBottomH, W - 2 * kPad, kBottomH };
        graph.setBounds (kPad, top, W - 2 * kPad, juce::jmax (100, bottomRect.getY() - kGap - top));

        // Export: in the first row of the header of the curve editor, left of the cross. The pill button draws 4 px
        // inside its bounds, so the bounds are 4 px larger on every side than the pill (34 px high) to keep it round.
        {
            const auto c = graph.getCloseBoundsInParent();
            saveBtn.setBounds (c.getX() - 6 - (kExportW + 8), c.getCentreY() - 21, kExportW + 8, 42);
        }

        const int ky = bottomRect.getY() + (bottomRect.getHeight() - Knob::kHeight) / 2;
        startKnob.setTopLeftPosition (bottomRect.getX() + kPad, ky);
        endKnob.setTopLeftPosition (startKnob.getRight() + 10, ky);

        sepA = endKnob.getRight() + kPad;
    }

    void paint (juce::Graphics& g) override
    {
        const auto& P = pal();
        g.fillAll (P.bg);

        g.setColour (P.container);
        g.fillRoundedRectangle (bottomRect.toFloat(), 22.f);

        // thin divider: knobs | hints
        g.setColour (P.outlineVariant.withAlpha (0.7f));
        g.fillRect (sepA, bottomRect.getCentreY() - 30, 1, 60);

        const int hx = sepA + kPad, hw = bottomRect.getRight() - kPad - hx;
        if (hw > 240)
        {
            static const char* left[4] = {
                "Click waveform: play from there (sets Start)",
                "Shift+click waveform: set End",
#if JUCE_MAC
                "Space: play / stop    Cmd+Z / Cmd+Shift+Z: undo / redo",
                "Wheel: scroll pitch    Cmd+wheel: zoom    Shift+wheel: scroll time"
#else
                "Space: play / stop    Ctrl+Z / Ctrl+Y: undo / redo",
                "Wheel: scroll pitch    Ctrl+wheel: zoom    Shift+wheel: scroll time"
#endif
            };
            static const char* right[4] = {
                "Draw: drag to draw    Select: click a part, drag to move",
                "Time strip: click adds a point, drag stretches",
                "Right-click a curve: Flatten, Smooth, Snap, Reset",
                "Closing applies the edit to the OSC"
            };
            const int colW = (hw - 16) / 2;
            const int rowH = (bottomRect.getHeight() - 2 * 14) / 4;
            g.setFont (font (12.f));
            g.setColour (P.onSurfaceVariant);
            for (int i = 0; i < 4; ++i)
            {
                const int y = bottomRect.getY() + 14 + i * rowH;
                g.drawText (left[i], juce::Rectangle<int> (hx, y, colW, rowH), juce::Justification::centredLeft, true);
                g.drawText (right[i], juce::Rectangle<int> (hx + colW + 16, y, colW, rowH), juce::Justification::centredLeft, true);
            }
        }
    }

private:
    // The sample of the OSC becomes the sample that is edited (a running edit is dropped)
    void takeFromOsc (const OscUnit::SampleRef& ref)
    {
        if (ref.raw == nullptr) return;
        session.userLoaded = false;
        if (session.loadFromMemory (ref.raw, ref.name, ref.path))
        {
            session.resetRange();
            seenLoad = session.loadVersion.load();
            graph.refreshSource();
        }
    }

    void saveFile()
    {
        auto src = session.getSource();
        if (src == nullptr) { saveBtn.flash ("No sample"); return; }

        const auto stem = juce::File::createLegalFileName (juce::File (src->name).getFileNameWithoutExtension());
        const auto folder = juce::File (src->path).getParentDirectory();
        chooser = std::make_unique<juce::FileChooser> ("Export WAV", folder.getChildFile (stem + "_edit.wav"), "*.wav");
        juce::Component::SafePointer<EditPage> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::warnAboutOverwriting,
                              [safe] (const juce::FileChooser& fc)
                              {
                                  if (safe == nullptr) return;
                                  auto f = fc.getResult();
                                  if (f == juce::File()) return;
                                  f = f.withFileExtension ("wav");
                                  safe->saveBtn.flash (safe->session.exportRangeToFile (f) ? "Exported" : "Export failed");
                              });
    }

    // Puts the edited sample (all of it) into the OSC the editor was opened from. Does nothing when nothing was changed.
    void applyToOsc()
    {
        auto src = session.getSource();
        if (src == nullptr || ! session.isDirty()) return;

        const auto tmp = session.exportToTempWav (true);
        auto mb = std::make_shared<juce::MemoryBlock>();
        const bool ok = tmp.existsAsFile() && tmp.loadFileAsData (*mb) && mb->getSize() > 0;
        tmp.deleteFile();
        if (! ok) return;

        const auto stem = juce::File::createLegalFileName (juce::File (src->name).getFileNameWithoutExtension());
        pendingApplies.push_back (mb);     // when this memory shows up in the OSC, it is our own change (see tick)
        if (pendingApplies.size() > 8) pendingApplies.erase (pendingApplies.begin());
        proc.osc (oscIdx).loadSampleFromMemory (mb, juce::String(), stem + "_edit.wav", nullptr, true);
        session.markApplied();
    }

    OtoProcessor& proc;
    oto::EditSession& session;
    GraphPanel graph;
    PillButton saveBtn { "Export" };
    Knob startKnob, endKnob;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::Rectangle<int> bottomRect;
    int sepA = 0;

    bool opened = false;
    int oscIdx = 0, seenOsc = -1, seenOscVersion = -1, seenLoad = -1;
    std::shared_ptr<juce::MemoryBlock> seenOscRaw;      // the file of the OSC the last time the editor looked at it
    std::vector<std::shared_ptr<juce::MemoryBlock>> pendingApplies;   // files handed to the OSC by Apply, until the OSC has taken them

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EditPage)
};
}
