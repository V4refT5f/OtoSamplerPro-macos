#pragma once

#include "../Common.h"
#include "../Edit/EditSession.h"
#include "Widgets.h"

namespace oto::ui
{
// One unified editor card: a shared time axis with
//   ruler -> time strip (stretch points) -> waveform (click = play from here) -> curve editor.
// The curve editor edits one target at a time (Pitch / Formant / Dynamics); the other curves stay visible, dimmed.
class GraphPanel : public juce::Component,
                   private juce::Timer
{
public:
    explicit GraphPanel(oto::EditSession& p);
    ~GraphPanel() override;

    std::function<void()> onClickEmpty; // clicked while no sample is loaded

    void refreshSource();
    // outPos / cue are in samples of the edited sample
    void setPlayhead(double outPos, bool isPlaying, double cue, double end);

    void resized() override;
    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override;

    // Right click in the curve editor: the owner shows the menu (Flatten / Smooth / Snap / Reset) at posInGraph.
    // pitch: the target is Pitch (Snap is offered); selection: a part is picked (the operation touches only that part).
    std::function<void(juce::Point<int> posInGraph, bool pitch, bool selection)> onContext;
    std::function<void()> onClose;     // the cross at the right end of the header
    // the operations of that menu: 0 Flatten, 1 Smooth, 2 Snap (Pitch only), 3 Reset
    // (4 Range View and 5 Reset Time are in the same menu, below a divider)
    void runOp(int op)
    {
        if (op == 4) applyRangeView();
        else if (op == 5) resetTime();
        else applyOp(op);
    }
    juce::Rectangle<int> getCloseBoundsInParent() const { return btnClose.getBounds().translated(getX(), getY()); }

private:
    enum Target { TargetPitch = 0, TargetFormant, TargetDynamics, NumTargets };
    enum Op { OpFlatten = 0, OpSmooth, OpSnap, OpReset };
    enum class DragMode { None, Draw, Select, Move, Anchor, Seek, Pan };
    enum class Region { None, Ruler, Strip, Wave, Curve };

    int target() const { return targetSel.getIndex(); }
    bool selectMode() const { return toolMode == 1; }
    void setTool(int m);             // 0 Draw, 1 Select
    bool insideSelection(float x) const;
    bool selectionFrames(int numFrames, int& f0, int& f1) const; // frames covered by the selection
    bool segmentAt(float x, double& a, double& b) const; // source range between the two points around x
    void updateHeader();

    // geometry
    double viewLen() const;     // full (unzoomed) length of the time axis in samples
    double visSpan() const;     // visible span in samples (viewLen / zoom)
    double offset() const;      // output sample at the left edge of the plot
    double maxOutPos() const;
    double xToOut(float x) const;
    float outToX(double out) const;
    double srcAt(float x) const;
    Region regionAt(juce::Point<float> p) const;
    void getRange(int t, float& lo, float& hi) const;   // part of the axis that is visible
    void getLimits(int t, float& lo, float& hi) const;  // whole range a value can have
    void resetPitchView();
    void scrollPitch(float semitones);
    float valueToY(int t, float v) const;
    float yToValue(int t, float y) const;
    juce::Colour targetColour(int t) const;
    bool hasSelection() const { return selB - selA > 1.0; }
    std::vector<float>& curveOf(oto::EditState& e, int t) const;
    const std::vector<float>& curveOf(const oto::EditState& e, int t) const;

    // painting
    void drawRuler(juce::Graphics& g, const oto::SourceData& sd);
    void drawWave(juce::Graphics& g, juce::Rectangle<int> r, bool faint, const oto::SourceData& sd,
                  const oto::EditState& es);
    void drawCurveArea(juce::Graphics& g, const oto::SourceData& sd, const oto::EditState& es);
    void drawSelection(juce::Graphics& g);
    void drawAnchors(juce::Graphics& g, const oto::EditState& es);
    void drawRange(juce::Graphics& g);
    void drawPlayhead(juce::Graphics& g);
    juce::Path buildPath(int t, const std::vector<float>& vals, const oto::SourceData& sd,
                         const oto::EditState& es, bool voicedOnly) const;

    // editing
    void seekTo(float x);
    void drawAt(juce::Point<float> p);
    void applyMove(float y, bool stepped);
    void startAnchorDrag(int idx, float mouseX);
    void dragAnchor(float x, bool pinNext);
    int hitAnchor(float x) const;
    int addAnchor(float x);
    void removeAnchor(int idx);
    void applyOp(int op);
    void resetTime();
    void clearSelection();
    void applyRangeView();           // remove everything outside Start..End

    void timerCallback() override;

    oto::EditSession& proc;

    SegmentedChoice targetSel { juce::StringArray { "Pitch", "Formant", "Dynamics" } };
    int toolMode = 1;                // 0 Draw, 1 Select (default)
    ThemeButton btnDraw { ThemeButton::Icon::Pencil };
    ThemeButton btnSelect { ThemeButton::Icon::Cursor };
    bool gridOn = true;              // drawing and moving follow the grid lines
    ToggleSwitch gridSw { true, [this] (bool b) { gridOn = b; }, "Grid snapping" };
    bool gridSnap() const { return gridOn; }
    static float gridStep(int target) { return target == 0 ? 1.0f : (target == 2 ? 15.0f : 6.0f); }
    float snapToGrid(int target, float v) const;    CloseCross btnClose;

    juce::Rectangle<int> rulerRect, stripRect, waveRect, curveRect;
    float plotX0 = 0.0f;
    float plotW = 1.0f;

    DragMode dragMode = DragMode::None;
    int dragIndex = -1;
    int hoverAnchor = -1;
    float grabDx = 0.0f;
    float dragStartX = 0.0f;
    bool dragMoved = true;       // a clicked point only starts moving after a few pixels of drag
    float hoverStripX = -1.0f;   // where a click on the time strip would add a point (-1 = none)
    float lastMouseX = 0.0f;
    bool pinNext = false; // Shift while dragging a point: squeeze the following part instead of shifting it
    double frozenView = 0.0;
    double zoom = 1.0;       // time axis zoom (1 = whole sample); the ruler, time strip, waveform and curves share it
    double viewOffset = 0.0; // left edge of the visible part (output samples)
    double lastFrame = -1.0;
    float lastValue = 0.0f;
    float panStartX = 0.0f;       // middle button drag: scrolls the time axis
    double panStartOffset = 0.0;
    double selA = 0.0, selB = 0.0, selAnchor = 0.0;
    bool selSeg = false; // the selection is the part between two time points (picked by a click in Select mode)
    std::vector<float> moveBase; // curve snapshot taken when a selection move starts
    bool moveWhole = false;      // Select mode without selection (or Ctrl held): the whole curve moves
    bool moveCtrl = false;       // Ctrl was held when the press started (a click then never picks a part)
    bool moveStarted = false;    // the press became a real drag (a few pixels of movement)
    float moveStartX = 0.0f;     // where the press started
    double hoverSegA = -1.0, hoverSegB = -1.0; // part that a click would pick (highlighted)
    float moveStartY = 0.0f;
    float waveScale = 1.0f;
    float pitchViewLo = 48.0f;                 // lowest visible pitch (midi note); the wheel scrolls it
    float pitchViewSpan = kDefaultPitchSpan;   // visible pitch span in semitones

    float lastSeekX = -1000.0f;
    juce::uint32 lastSeekMs = 0;

    double playOut = 0.0;
    double cueOut = 0.0; // Start
    double endOut = 0.0; // End
    bool isPlaying = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(GraphPanel)
};
} // namespace oto::ui
