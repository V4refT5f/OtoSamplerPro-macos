// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "../PluginProcessor.h"
#include "Widgets.h"

namespace oto::ui
{
// ------------------------- drag handle of a source -------------------------
class ModGrip : public juce::Component
{
public:
    explicit ModGrip (int src) : source (src) { setMouseCursor (juce::MouseCursor::DraggingHandCursor); }
    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced (1.f);
        const auto col = sourceColour (source);
        g.setColour (col.withAlpha (isMouseOver() ? 0.36f : 0.18f));
        g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
        g.setColour (col);
        g.setFont (font (10.5f, true));
        g.drawText (oto::mod::sourceName (source), r.withTrimmedRight (11.f), juce::Justification::centred);
        const juce::Point<float> k (r.getRight() - 11.f, r.getCentreY());     // small knob: "drop me on a knob"
        g.drawEllipse (k.x - 4.5f, k.y - 4.5f, 9.f, 9.f, 1.4f);
        g.drawLine (k.x, k.y, k.x + 3.f, k.y - 3.f, 1.4f);
    }
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseDrag (const juce::MouseEvent& e) override { if (e.getDistanceFromDragStart() > 3) startSourceDrag (*this, source); }
private:
    const int source;
};

// ------------------------- LFO shape editor -------------------------
// Drag a point to move it, drag between two points to bend the line, double-click to add / remove a point,
// Shift + drag to draw freehand, right-click for preset shapes.
class CurveView : public juce::Component
{
public:
    CurveView (oto::ModMatrix& m, int moduleCode) : matrix (m), code (moduleCode) {}
    void setCode (int c) { code = c; repaint(); }

    void paint (juce::Graphics& g) override
    {
        const auto& P = pal();
        const bool isEnv = oto::mod::typeOf (code) == oto::mod::env;
        const auto col = isEnv ? P.tertiary : P.primary;
        g.setColour (P.containerHigh);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 12.f);
        const auto a = area();
        g.setColour (P.outlineVariant.withAlpha (0.7f));
        for (int i = 0; i <= 8; ++i) g.fillRect (a.getX() + a.getWidth() * (float) i / 8.f, a.getY(), 1.f, a.getHeight());
        for (int i = 0; i <= 4; ++i) g.fillRect (a.getX(), a.getY() + a.getHeight() * (float) i / 4.f, a.getWidth(), 1.f);

        const auto c = matrix.getModuleCurve (code);
        juce::Path line;
        line.startNewSubPath (toScreen (c.x[0], c.y[0]));
        for (int i = 0; i + 1 < c.n; ++i)
        {
            const float x0 = c.x[(size_t) i], x1 = c.x[(size_t) i + 1];
            const int steps = std::abs (c.c[(size_t) i]) > 0.001f ? 24 : 1;
            line.lineTo (toScreen (x0, c.y[(size_t) i]));
            for (int k = 1; k <= steps; ++k)
            {
                const float x = x0 + (x1 - x0) * (float) k / (float) steps;
                line.lineTo (toScreen (x, k == steps ? c.y[(size_t) i + 1] : c.eval (x)));
            }
        }
        juce::Path fill (line);
        fill.lineTo (a.getRight(), a.getBottom()); fill.lineTo (a.getX(), a.getBottom()); fill.closeSubPath();
        g.setColour (col.withAlpha (0.18f));
        g.fillPath (fill);
        g.setColour (col);
        g.strokePath (line, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        if (c.n <= 24)
            for (int i = 0; i < c.n; ++i)
            {
                const auto p = toScreen (c.x[(size_t) i], c.y[(size_t) i]);
                g.setColour (i == drag ? P.onSurface : col);
                g.fillEllipse (p.x - 4.f, p.y - 4.f, 8.f, 8.f);
            }
        const float ph = isEnv ? matrix.envPosition (oto::mod::indexOf (code)) : matrix.lfoPosition (oto::mod::indexOf (code));
        if (ph >= 0.f)      // an envelope curve shows its playhead only while it runs
        {
            const auto dot = toScreen (ph, c.eval (ph));
            g.setColour (P.onSurface);
            g.fillEllipse (dot.x - 3.5f, dot.y - 3.5f, 7.f, 7.f);
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        drag = bend = -1;
        freehand = false;
        if (e.mods.isPopupMenu())
        {
            if (auto* h = findParentComponentOfClass<ModHost>()) h->showCurveMenu (code, *this, e.getPosition());
            return;
        }
        curve = matrix.getModuleCurve (code);
        if (e.mods.isShiftDown()) { freehand = true; lastDraw = fromScreen (e.position); draw (lastDraw); return; }
        drag = pointAt (e.position);
        if (drag < 0)
        {
            bend = segmentAt (fromScreen (e.position).x);
            bendStart = curve.c[(size_t) bend];
        }
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        const auto p = fromScreen (e.position);
        if (freehand) { draw (p); return; }
        if (drag >= 0)
        {
            if (drag > 0 && drag < curve.n - 1)
                curve.x[(size_t) drag] = juce::jlimit (curve.x[(size_t) drag - 1], curve.x[(size_t) drag + 1], p.x);
            curve.y[(size_t) drag] = p.y;
        }
        else if (bend >= 0)
        {
            const float dir = curve.y[(size_t) bend + 1] >= curve.y[(size_t) bend] ? 1.f : -1.f;
            curve.c[(size_t) bend] = juce::jlimit (-1.f, 1.f, bendStart + dir * (float) e.getDistanceFromDragStartY() / 80.f);
        }
        else return;
        commit();
    }
    void mouseUp (const juce::MouseEvent&) override { drag = bend = -1; freehand = false; repaint(); }
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu() || e.mods.isShiftDown()) return;
        curve = matrix.getModuleCurve (code);
        const int hit = pointAt (e.position);
        if (hit >= 0)
        {
            if (hit == 0 || hit == curve.n - 1) return;
            for (int i = hit; i + 1 < curve.n; ++i)
            {
                curve.x[(size_t) i] = curve.x[(size_t) i + 1]; curve.y[(size_t) i] = curve.y[(size_t) i + 1]; curve.c[(size_t) i] = curve.c[(size_t) i + 1];
            }
            --curve.n;
        }
        else insert (fromScreen (e.position));
        drag = bend = -1;
        commit();
    }

private:
    juce::Rectangle<float> area() const { return getLocalBounds().toFloat().reduced (7.f); }
    juce::Point<float> toScreen (float x, float y) const
    {
        const auto a = area();
        return { a.getX() + x * a.getWidth(), a.getBottom() - y * a.getHeight() };
    }
    juce::Point<float> fromScreen (juce::Point<float> p) const
    {
        const auto a = area();
        return { juce::jlimit (0.f, 1.f, (p.x - a.getX()) / a.getWidth()), juce::jlimit (0.f, 1.f, (a.getBottom() - p.y) / a.getHeight()) };
    }
    int pointAt (juce::Point<float> p) const
    {
        int best = -1;
        float dist = 9.f;
        for (int i = 0; i < curve.n; ++i)
        {
            const float d = toScreen (curve.x[(size_t) i], curve.y[(size_t) i]).getDistanceFrom (p);
            if (d < dist) { dist = d; best = i; }
        }
        return best;
    }
    int segmentAt (float x) const
    {
        int i = 0;
        while (i < curve.n - 2 && x >= curve.x[(size_t) i + 1]) ++i;
        return i;
    }
    void insert (juce::Point<float> p)
    {
        if (curve.n >= oto::mod::kMaxPoints) return;
        const int at = segmentAt (p.x) + 1;
        for (int i = curve.n; i > at; --i)
        {
            curve.x[(size_t) i] = curve.x[(size_t) i - 1]; curve.y[(size_t) i] = curve.y[(size_t) i - 1]; curve.c[(size_t) i] = curve.c[(size_t) i - 1];
        }
        curve.x[(size_t) at] = p.x; curve.y[(size_t) at] = p.y; curve.c[(size_t) at] = 0.f;
        curve.c[(size_t) at - 1] = 0.f;
        ++curve.n;
    }
    // freehand: the drawn range is replaced by points on a grid of 1/48
    void draw (juce::Point<float> p)
    {
        const int a = juce::roundToInt (lastDraw.x * 48.f), b = juce::roundToInt (p.x * 48.f);
        for (int k = juce::jmin (a, b); k <= juce::jmax (a, b); ++k)
        {
            const float x = (float) k / 48.f;
            const float t = a == b ? 1.f : (float) (k - a) / (float) (b - a);
            const float y = lastDraw.y + (p.y - lastDraw.y) * t;
            int found = -1;
            for (int i = 0; i < curve.n; ++i) if (std::abs (curve.x[(size_t) i] - x) < 0.0105f) { found = i; break; }
            if (found >= 0) { curve.y[(size_t) found] = y; curve.c[(size_t) found] = 0.f; }
            else insert ({ x, y });
        }
        lastDraw = p;
        commit();
    }
    void commit() { matrix.setModuleCurve (code, curve); repaint(); }

    oto::ModMatrix& matrix;
    int code;
    oto::LfoCurve curve;
    juce::Point<float> lastDraw;
    int drag = -1, bend = -1;
    float bendStart = 0.f;
    bool freehand = false;
};

// ------------------------- envelope graph (drag the three dots) -------------------------
class EnvView : public juce::Component
{
public:
    EnvView (juce::RangedAudioParameter& a, juce::RangedAudioParameter& d, juce::RangedAudioParameter& s, juce::RangedAudioParameter& r)
        : par { &a, &d, &s, &r },
          atA (a, [this] (float v) { val[0] = v; repaint(); }, nullptr), atD (d, [this] (float v) { val[1] = v; repaint(); }, nullptr),
          atS (s, [this] (float v) { val[2] = v; repaint(); }, nullptr), atR (r, [this] (float v) { val[3] = v; repaint(); }, nullptr)
    {
        for (auto* at : { &atA, &atD, &atS, &atR }) at->sendInitialUpdate();
    }

    void paint (juce::Graphics& g) override
    {
        const auto& P = pal();
        g.setColour (P.containerHigh);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 12.f);
        const auto a = area();
        juce::Path line;
        line.startNewSubPath (a.getBottomLeft());
        line.lineTo (point (0));
        const auto p1 = point (1);
        line.quadraticTo (point (0).x + (p1.x - point (0).x) * 0.25f, p1.y, p1.x, p1.y);
        line.lineTo (a.getX() + a.getWidth() * 0.66f, p1.y);
        line.quadraticTo (a.getX() + a.getWidth() * 0.66f, a.getBottom(), point (2).x, point (2).y);
        juce::Path fill (line);
        fill.lineTo (a.getX(), a.getBottom());
        fill.closeSubPath();
        g.setColour (P.tertiary.withAlpha (0.18f));
        g.fillPath (fill);
        g.setColour (P.tertiary);
        g.strokePath (line, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        for (int i = 0; i < 3; ++i) g.fillEllipse (point (i).x - 4.f, point (i).y - 4.f, 8.f, 8.f);
        g.setColour (P.onSurface);
        g.fillRoundedRectangle (a.getRight() - 3.f, a.getBottom() - level * a.getHeight(), 3.f, level * a.getHeight(), 1.5f);
    }

    void setLevel (float v) { if (std::abs (v - level) > 0.004f) { level = v; repaint(); } }

    void mouseDown (const juce::MouseEvent& e) override
    {
        drag = -1;
        float dist = 14.f;
        for (int i = 0; i < 3; ++i)
            if (const float d = point (i).getDistanceFrom (e.position); d < dist) { dist = d; drag = i; }
        if (drag == 0) atA.beginGesture();
        if (drag == 1) { atD.beginGesture(); atS.beginGesture(); }
        if (drag == 2) atR.beginGesture();
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (drag < 0) return;
        const auto a = area();
        const float seg = a.getWidth() * 0.3f;
        auto timeAt = [&] (int i, float from) { return par[(size_t) i]->convertFrom0to1 (juce::jlimit (0.f, 1.f, (e.position.x - from) / seg)); };
        if (drag == 0) atA.setValueAsPartOfGesture (timeAt (0, a.getX()));
        if (drag == 1)
        {
            atD.setValueAsPartOfGesture (timeAt (1, point (0).x));
            atS.setValueAsPartOfGesture (juce::jlimit (0.f, 1.f, (a.getBottom() - e.position.y) / a.getHeight()));
        }
        if (drag == 2) atR.setValueAsPartOfGesture (timeAt (3, a.getX() + a.getWidth() * 0.66f));
    }
    void mouseUp (const juce::MouseEvent&) override
    {
        if (drag == 0) atA.endGesture();
        if (drag == 1) { atD.endGesture(); atS.endGesture(); }
        if (drag == 2) atR.endGesture();
        drag = -1;
    }

private:
    juce::Rectangle<float> area() const { return getLocalBounds().toFloat().reduced (8.f); }
    // 0 = attack peak, 1 = end of decay, 2 = end of release
    juce::Point<float> point (int i) const
    {
        const auto a = area();
        const float seg = a.getWidth() * 0.3f;
        const float xa = a.getX() + seg * par[0]->convertTo0to1 (val[0]);
        if (i == 0) return { xa, a.getY() };
        if (i == 1) return { xa + seg * par[1]->convertTo0to1 (val[1]), a.getBottom() - val[2] * a.getHeight() };
        return { a.getX() + a.getWidth() * 0.66f + seg * par[3]->convertTo0to1 (val[3]), a.getBottom() };
    }

    std::array<juce::RangedAudioParameter*, 4> par;
    float val[4] {}, level = 0.f;
    int drag = -1;
    juce::ParameterAttachment atA, atD, atS, atR;
};

// ------------------------- reorder handle (moves the card up / down, never assigns anything) -------------------------
class MoveHandle : public juce::Component
{
public:
    std::function<void (const juce::MouseEvent&)> onDrag;
    std::function<void()> onDrop;
    MoveHandle() { setMouseCursor (juce::MouseCursor::UpDownResizeCursor); }
    void paint (juce::Graphics& g) override
    {
        drawGripDots (g, (float) getWidth() * 0.5f - 2.5f, (float) getHeight() * 0.5f,
                      pal().onSurfaceVariant.withAlpha (isMouseOverOrDragging() ? 1.f : 0.55f));
    }
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseDrag (const juce::MouseEvent& e) override { if (! e.mods.isPopupMenu() && onDrag) onDrag (e); }
    void mouseUp (const juce::MouseEvent&) override { repaint(); if (onDrop) onDrop(); }
};

// ------------------------- tabs of a group: the same pill as the Sampler / Slicer switch -------------------------
class GroupTabs : public SegmentedBase
{
public:
    std::function<void (int)> onPick;
    std::function<void (int)> onDragOut;        // a tab was dragged away (drop it on the panel to separate it)
    GroupTabs() : SegmentedBase (juce::StringArray(), false, 13.f) {}

    // "from" >= 0: the pill starts at that tab and slides to "active" (the card of the previous tab was replaced by this one)
    void setTabs (const juce::StringArray& names, int active, int from)
    {
        const bool sameNames = names == items;
        items = names;
        const int target = juce::jlimit (0, juce::jmax (0, items.size() - 1), active);
        if (from >= 0)         { index = juce::jlimit (0, juce::jmax (0, items.size() - 1), from); snapPill(); }
        else if (! sameNames)  { index = target; snapPill(); }
        index = target;
        wake();
        repaint();
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! dragStarted && e.getDistanceFromDragStart() > 6 && onDragOut) { dragStarted = true; onDragOut (itemAt (e.getMouseDownX())); }
    }
    void mouseUp (const juce::MouseEvent& e) override { SegmentedBase::mouseUp (e); dragStarted = false; }
private:
    void select (int i) override { if (! dragStarted && onPick) onPick (i); }
    bool dragStarted = false;
};

// ------------------------- one modulator card -------------------------
class ModCard : public juce::Component,
                public juce::DragAndDropTarget
{
public:
    static constexpr int kHeaderH = 36, kTabH = 40, kGraphH = 84;
    MoveHandle handle;
    const int code;
    void setSelected (bool b) { if (selected != b) { selected = b; repaint(); } }
    Spring yS, grow { 1.f, 0.f };      // position in the list / appear and disappear, moved by the panel

    ModCard (OtoProcessor& p, int moduleCode)
        : code (moduleCode), proc (p), type (oto::mod::typeOf (moduleCode)), idx (oto::mod::indexOf (moduleCode))
    {
        const auto n = juce::String (idx);
        addAndMakeVisible (handle);
        power = std::make_unique<ToggleSwitch> (proc.mods.isModuleOn (code), [this] (bool b)
        {
            proc.mods.setModuleOn (code, b);
            if (auto* h = findParentComponentOfClass<ModHost>()) h->modsChanged();
            repaint();
        });
        addAndMakeVisible (*power);
        if (type != oto::mod::macro)      // the chip is dragged onto a knob
        {
            chip = std::make_unique<ModGrip> (type == oto::mod::lfo ? oto::mod::kLfoSrc + idx : oto::mod::kEnvSrc + idx);
            addAndMakeVisible (*chip);
        }
        if (type == oto::mod::lfo)
        {
            curve = std::make_unique<CurveView> (proc.mods, code);
            addAndMakeVisible (*curve);
            knob ("lfoRate" + n, "Rate"); knob ("lfoPhase" + n, "Phase"); knob ("lfoRise" + n, "Rise");
            mode = std::make_unique<Segmented> (P ("lfoMode" + n), juce::StringArray { "Sync", "Trigger" });
            addAndMakeVisible (*mode);
            modeRaw = proc.apvts.getRawParameterValue ("lfoMode" + n);
        }
        else if (type == oto::mod::env)
        {
            env = std::make_unique<EnvView> (P ("envA" + n), P ("envD" + n), P ("envS" + n), P ("envR" + n));
            addAndMakeVisible (*env);
            curve = std::make_unique<CurveView> (proc.mods, code);          // Curve mode: free shape drawn with points
            addChildComponent (*curve);
            knob ("envA" + n, "Attack"); knob ("envD" + n, "Decay"); knob ("envS" + n, "Sustain"); knob ("envR" + n, "Release");
            extra = std::make_unique<Knob> (P ("envLen" + n), "Length");
            extra->wheelAdjusts = false;
            addChildComponent (*extra);
            mode = std::make_unique<Segmented> (P ("envMode" + n), juce::StringArray { "ADSR", "Curve" });
            addAndMakeVisible (*mode);
            modeRaw = proc.apvts.getRawParameterValue ("envMode" + n);
        }
        else
            for (int k = 0; k < oto::mod::kMacrosPerBank; ++k)
            {
                const int m = idx * oto::mod::kMacrosPerBank + k;
                knob ("macro" + juce::String (m), "Macro " + juce::String (m + 1));
                grips.push_back (std::make_unique<ModGrip> (oto::mod::kMacroSrc + m));
                addAndMakeVisible (*grips.back());
            }
        if (modeRaw != nullptr) { modeOn = modeRaw->load() > 0.5f; applyMode(); }
        tabs = std::make_unique<GroupTabs>();
        tabs->onPick = [this] (int i)
        {
            if (i < 0 || i >= (int) members.size() || members[(size_t) i] == code) return;
            proc.mods.setActiveTab (members[(size_t) i]);
            if (auto* h = findParentComponentOfClass<ModHost>()) h->moduleActivated (members[(size_t) i]);
        };
        tabs->onDragOut = [this] (int i) { if (i >= 0 && i < (int) members.size()) startGroupDrag (*this, members[(size_t) i]); };
        addChildComponent (*tabs);
        refreshGroup();
    }

    // group state: modules of the same type dropped onto each other share one card with tabs
    bool grouped() const noexcept { return members.size() > 1; }
    bool isLive() const noexcept { return live; }          // false: another tab of the group is shown instead of this card
    int top() const noexcept { return kHeaderH + (grouped() ? kTabH : 0); }
    // liveBefore: the modules whose cards were shown before this change (the pill slides from the tab that was shown)
    void refreshGroup (const std::vector<int>& liveBefore = {})
    {
        const auto before = members;
        const bool wasLive = live;
        members = proc.mods.groupMembers (code);
        live = proc.mods.shownOf (code) == code;
        int from = -1;
        if (live && (! wasLive || before != members))
            for (int k = 0; k < (int) members.size(); ++k)
                if (members[(size_t) k] != code && std::find (liveBefore.begin(), liveBefore.end(), members[(size_t) k]) != liveBefore.end()) { from = k; break; }
        juce::StringArray names;
        for (int m : members) names.add (juce::String (oto::mod::typeOf (m) == oto::mod::env ? "ENV " : "LFO ") + juce::String (oto::mod::indexOf (m) + 1));
        const int mine = (int) (std::find (members.begin(), members.end(), code) - members.begin());
        tabs->setTabs (names, mine, from);
        tabs->setVisible (grouped());
        if (getWidth() > 0) resized();
        repaint();
    }

    int height() const
    {
        if (type == oto::mod::macro) return top() + 2 * (Knob::kHeight + 22) + 6;
        return top() + kGraphH + kModeRowH + Knob::kHeight + 10;      // a row for the mode switch between the graph and the knobs
    }

    void resized() override
    {
        const int w = getWidth();
        handle.setBounds (4, 4, 22, 28);
        tabs->setBounds (tabsRect().toNearestInt());
        power->setBounds (w - 76, 4, 44, 28);
        if (chip != nullptr) chip->setBounds (84, 9, 46, 18);
        if (type == oto::mod::macro)
        {
            const int cell = (w - 8) / 4;
            for (int k = 0; k < (int) knobs.size(); ++k)
            {
                const int x = 4 + (k % 4) * cell, y = top() + (k / 4) * (Knob::kHeight + 22);
                knobs[(size_t) k]->setBounds (x, y, cell, Knob::kHeight);
                grips[(size_t) k]->setBounds (x + (cell - 46) / 2, y + Knob::kHeight + 1, 46, 18);
            }
            return;
        }
        const juce::Rectangle<int> graph (10, top(), w - 20, kGraphH);
        if (curve != nullptr) curve->setBounds (graph);
        if (env != nullptr) env->setBounds (graph);
        // mode switch on its own row, the knobs spread over the full width below it
        mode->setBounds (10, graph.getBottom() + 6, type == oto::mod::lfo ? 150 : 128, 26);
        const int cell = (w - 8) / (type == oto::mod::lfo ? 3 : 4), y = graph.getBottom() + kModeRowH + 8;
        for (int k = 0; k < (int) knobs.size(); ++k) knobs[(size_t) k]->setBounds (4 + k * cell, y, cell, Knob::kHeight);
        if (extra != nullptr) extra->setBounds (4, y, cell, Knob::kHeight);      // envelope Curve: the length
    }

    void paint (juce::Graphics& g) override
    {
        const auto& Pl = pal();
        const bool on = proc.mods.isModuleOn (code);
        g.setColour (Pl.container);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 22.f);
        const auto col = sourceColour (type == oto::mod::lfo ? oto::mod::kLfoSrc : (type == oto::mod::env ? oto::mod::kEnvSrc : oto::mod::kMacroSrc));
        if (selected)
        {
            g.setColour (Pl.primary);
            g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.f), 21.f, 2.f);
        }
        g.setColour (on ? col : Pl.outline);
        g.setFont (font (13.f, true));
        static const char* names[] = { "LFO", "ENV", "MACRO" };
        g.drawText (juce::String (names[type]) + " " + juce::String (idx + 1), 29, 4, 62, 28, juce::Justification::centredLeft);
        drawRemoveCross (g, closeRect().getCentre(), Pl.onSurfaceVariant, hoverClose ? 1.f : 0.f, 1.f);
        if (dropHover)             // another card is dragged over this one: drop to group
        {
            g.setColour (col.withAlpha (0.16f));
            g.fillRoundedRectangle (getLocalBounds().toFloat(), 22.f);
            g.setColour (col);
            g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.5f), 21.f, 2.5f);
        }
        if (hasCurveEditor())             // open the large editor
        {
            const auto r = expandRect().reduced (4.f);
            juce::Path p;
            p.startNewSubPath (r.getX(), r.getY() + 5.f); p.lineTo (r.getTopLeft()); p.lineTo (r.getX() + 5.f, r.getY());
            p.startNewSubPath (r.getRight() - 5.f, r.getBottom()); p.lineTo (r.getBottomRight()); p.lineTo (r.getRight(), r.getBottom() - 5.f);
            p.startNewSubPath (r.getTopLeft().translated (1.f, 1.f)); p.lineTo (r.getBottomRight().translated (-1.f, -1.f));
            g.setColour (Pl.onSurfaceVariant);
            g.strokePath (p, juce::PathStrokeType (1.8f));
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        auto* h = findParentComponentOfClass<ModHost>();
        if (h == nullptr) return;
        if (e.mods.isPopupMenu()) { h->showModuleMenu (code, *this, e.getPosition()); return; }
        if (closeRect().contains (e.position)) { h->removeModule (code); return; }
        nameDrag = type != oto::mod::macro && nameRect().contains (e.position);
        if (hasCurveEditor() && expandRect().contains (e.position)) { h->openCurveEditor (code); return; }
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (nameDrag && e.getDistanceFromDragStart() > 4) { nameDrag = false; startGroupDrag (*this, code); }
    }
    void mouseUp (const juce::MouseEvent&) override { nameDrag = false; }
    void mouseMove (const juce::MouseEvent& e) override
    {
        setHoverClose (closeRect().contains (e.position));
        setMouseCursor (type != oto::mod::macro && nameRect().contains (e.position) ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
    }

    // drop another LFO on an LFO (or an envelope on an envelope): they become one group
    bool isInterestedInDragSource (const SourceDetails& d) override
    {
        const auto s = d.description.toString();
        if (type == oto::mod::macro || ! s.startsWith (kGroupPrefix)) return false;
        const int src = s.fromFirstOccurrenceOf (":", false, false).getIntValue();
        return src != code && oto::mod::typeOf (src) == type;      // a module of this very group is accepted too: dropping it here does nothing
    }
    void itemDragEnter (const SourceDetails& d) override
    {
        const int src = d.description.toString().fromFirstOccurrenceOf (":", false, false).getIntValue();
        dropHover = std::find (members.begin(), members.end(), src) == members.end();
        repaint();
    }
    void itemDragExit (const SourceDetails&) override { dropHover = false; repaint(); }
    void itemDropped (const SourceDetails& d) override
    {
        dropHover = false;
        const int src = d.description.toString().fromFirstOccurrenceOf (":", false, false).getIntValue();
        if (std::find (members.begin(), members.end(), src) == members.end() && proc.mods.groupModules (src, code))
            if (auto* h = findParentComponentOfClass<ModHost>()) { h->moduleActivated (src); h->modsChanged(); }
        repaint();
    }
    void mouseExit (const juce::MouseEvent&) override { setHoverClose (false); }

    void tick()
    {
        power->setState (proc.mods.isModuleOn (code));
        if (modeRaw != nullptr)
        {
            const bool m = modeRaw->load() > 0.5f;
            if (m != modeOn) { modeOn = m; applyMode(); }
        }
        if (curve != nullptr && curve->isVisible()) curve->repaint();
        if (env != nullptr && env->isVisible()) env->setLevel (proc.mods.sourceValue (oto::mod::kEnvSrc + idx));
    }

private:
    static constexpr int kModeRowH = 32;

    // modeOn: LFO = Trigger, envelope = Curve
    bool hasCurveEditor() const noexcept { return type == oto::mod::lfo || (type == oto::mod::env && modeOn); }
    void applyMode()
    {
        if (type == oto::mod::env)
        {
            for (auto& k : knobs) k->setVisible (! modeOn);
            extra->setVisible (modeOn);
            env->setVisible (! modeOn);
            curve->setVisible (modeOn);
        }
        repaint();
    }

    juce::RangedAudioParameter& P (const juce::String& id) { return *proc.apvts.getParameter (id); }
    void setHoverClose (bool b) { if (b != hoverClose) { hoverClose = b; repaint(); } }
    juce::Rectangle<float> tabsRect() const { return { 6.f, (float) kHeaderH - 2.f, (float) getWidth() - 12.f, (float) kTabH - 8.f }; }
    juce::Rectangle<float> nameRect() const { return { 29.f, 4.f, 52.f, 28.f }; }
    juce::Rectangle<float> closeRect() const { return { (float) getWidth() - 28.f, 7.f, 22.f, 22.f }; }
    juce::Rectangle<float> expandRect() const { return { 138.f, 8.f, 20.f, 20.f }; }
    void knob (const juce::String& id, const juce::String& name)
    {
        knobs.push_back (std::make_unique<Knob> (P (id), name));
        knobs.back()->wheelAdjusts = false;      // the wheel scrolls the panel
        addAndMakeVisible (*knobs.back());
    }

    OtoProcessor& proc;
    const int type, idx;
    bool selected = false, hoverClose = false, modeOn = false, live = true, dropHover = false, nameDrag = false;
    std::vector<int> members;
    std::unique_ptr<GroupTabs> tabs;
    std::unique_ptr<ToggleSwitch> power;
    std::unique_ptr<CurveView> curve;
    std::unique_ptr<EnvView> env;
    std::unique_ptr<Segmented> mode;            // LFO: Sync / Trigger, envelope: ADSR / Curve
    std::unique_ptr<Knob> extra;                // envelope: curve length (Curve mode)
    std::atomic<float>* modeRaw = nullptr;
    std::unique_ptr<ModGrip> chip;
    std::vector<std::unique_ptr<Knob>> knobs;
    std::vector<std::unique_ptr<ModGrip>> grips;
};

// ------------------------- Add bar: the same one as in the effect insert list -------------------------
class AddBar : public AnimatedBase
{
public:
    static constexpr int kHeight = 40;
    std::function<void (juce::Point<int>)> onClick;
    AddBar() { setMouseCursor (juce::MouseCursor::PointingHandCursor); }

    void paint (juce::Graphics& g) override { drawAddBar (g, getLocalBounds().toFloat(), hm, rot.x, press.x, 1.f); }
    void mouseEnter (const juce::MouseEvent&) override { hover = true; ++turns; wake(); }
    void mouseExit (const juce::MouseEvent&) override { hover = false; down = false; wake(); }
    void mouseDown (const juce::MouseEvent&) override { down = true; wake(); }
    void mouseUp (const juce::MouseEvent& e) override
    {
        down = false;
        wake();
        if (getLocalBounds().contains (e.getPosition()) && ! e.mods.isPopupMenu() && onClick) onClick (e.getPosition());
    }
private:
    bool stepAnimation (float dt) override
    {
        const float p = anim (down ? 0.97f : 1.f), t = (float) turns * juce::MathConstants<float>::halfPi, h = hover ? 1.f : 0.f;
        press.step (p, 300.f, 16.f, dt);
        rot.step (t, 220.f, 13.f, dt);
        if (animationsEnabled()) hm += (h - hm) * 0.18f; else hm = h;
        return ! press.settled (p) || ! rot.settled (t) || std::abs (hm - h) > 0.004f;
    }
    Spring press { 1.f, 0.f }, rot;
    float hm = 0.f;
    int turns = 0;
    bool hover = false, down = false;
};

// ------------------------- the panel on the right -------------------------
// Cards glide to their places, grow in when added and shrink away when removed. The motion (springs), the lifted card while
// dragging and the slim scroll bar follow the effect insert list.
class ModPanel : public AnimatedBase,
                 public juce::DragAndDropTarget
{
public:
    static constexpr int kWidth = 316;

    explicit ModPanel (OtoProcessor& p) : proc (p)
    {
        add.onClick = [this] (juce::Point<int> pt)
        {
            if (auto* h = findParentComponentOfClass<ModHost>()) h->showModuleAddMenu (add, pt);
        };
        addAndMakeVisible (add);
        addAndMakeVisible (area);
        area.setInterceptsMouseClicks (false, true);      // the strip with the scroll bar belongs to the panel
    }

    void resized() override
    {
        add.setBounds (0, 0, getWidth(), AddBar::kHeight);
        area.setBounds (0, AddBar::kHeight + kGap, getWidth(), getHeight() - AddBar::kHeight - kGap);
        clampScroll();
        scrollS.snap (scrollTarget);
        apply();
    }

    // highlights a card; "scroll" brings it into view
    void select (int code, bool scroll = false)
    {
        selectedCode = code;
        tick();
        for (auto& c : cards)
        {
            c->setSelected (c->code == code);
            if (scroll && c->code == code)
            {
                const float y = targetY (code), h = (float) c->height();
                if (y < scrollTarget)                                        scrollTarget = y;
                else if (y + h > scrollTarget + (float) area.getHeight())    scrollTarget = y + h - (float) area.getHeight();
                clampScroll();
                wake();
            }
        }
    }

    void tick()
    {
        const auto rev = proc.mods.getRevision();
        if (rev != seen)
        {
            seen = rev;
            const auto list = proc.mods.getModules();
            if (list != shown) sync (list);
            refreshGroups();
            for (auto& c : cards) c->repaint();
        }
        for (auto& c : cards) c->tick();
    }

    // drop a module of a group on the free space of the panel (not on a card): it leaves the group
    bool isInterestedInDragSource (const SourceDetails& d) override
    {
        const auto s = d.description.toString();
        return s.startsWith (kGroupPrefix) && proc.mods.isGrouped (s.fromFirstOccurrenceOf (":", false, false).getIntValue());
    }
    void itemDragEnter (const SourceDetails& d) override { setDetach (! overCard (d.localPosition)); }
    void itemDragMove (const SourceDetails& d) override { setDetach (! overCard (d.localPosition)); }
    void itemDragExit (const SourceDetails&) override { setDetach (false); }
    void itemDropped (const SourceDetails& d) override
    {
        const bool free = ! overCard (d.localPosition);
        setDetach (false);
        if (! free) return;
        const int src = d.description.toString().fromFirstOccurrenceOf (":", false, false).getIntValue();
        proc.mods.ungroupModule (src);
        if (auto* h = findParentComponentOfClass<ModHost>()) { h->moduleActivated (src); h->modsChanged(); }
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        if (detachHover)
        {
            const auto& P = pal();
            const auto b = getLocalBounds().toFloat().reduced (1.5f);
            g.setColour (P.primary.withAlpha (0.10f));
            g.fillRoundedRectangle (b, 22.f);
            g.setColour (P.primary);
            g.drawRoundedRectangle (b, 22.f, 2.f);
            g.setFont (font (12.5f, true));
            g.drawText ("Drop here to separate", b.withHeight ((float) AddBar::kHeight).toNearestInt(), juce::Justification::centred);
        }
        if (maxScroll() <= 0.5f) return;
        g.setColour (pal().onSurfaceVariant.withAlpha (scrollDrag ? 0.55f : (hoverBar ? 0.42f : 0.26f)));
        g.fillRoundedRectangle (thumbRect(), 2.f);
    }

    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w) override
    {
        scrollTarget -= w.deltaY * 260.f;
        clampScroll();
        wake();
    }
    void mouseMove (const juce::MouseEvent& e) override { setHoverBar (barContains (e.getEventRelativeTo (this).position)); }
    void mouseExit (const juce::MouseEvent&) override { setHoverBar (false); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (barContains (e.getEventRelativeTo (this).position)) { scrollDrag = true; dragScrollTo (e.getEventRelativeTo (&area).position.y); }
    }
    void mouseDrag (const juce::MouseEvent& e) override { if (scrollDrag) dragScrollTo (e.getEventRelativeTo (&area).position.y); }
    void mouseUp (const juce::MouseEvent&) override { if (scrollDrag) { scrollDrag = false; repaint(); } }

private:
    static constexpr int kGap = 6;

    bool overCard (juce::Point<int> p) const
    {
        const auto q = area.getLocalPoint (this, p);
        for (const auto& c : cards) if (c->isLive() && c->getBounds().contains (q)) return true;
        return false;
    }
    void setDetach (bool b) { if (b != detachHover) { detachHover = b; repaint(); } }

    // the clipped area below the Add bar; draws the shadow of the card that is being dragged
    struct Area : public juce::Component
    {
        juce::Component* lifted = nullptr;
        void paint (juce::Graphics& g) override
        {
            if (lifted == nullptr) return;
            g.setColour (juce::Colours::black.withAlpha (0.30f));
            g.fillRoundedRectangle (lifted->getBounds().toFloat().translated (0.f, 3.f).expanded (1.f), 23.f);
        }
    };

    float targetY (int code) const
    {
        float y = 0.f;
        for (const auto& c : cards)
        {
            if (c->code == code) break;
            if (c->isLive()) y += (float) (c->height() + kGap);
        }
        return y;
    }
    float contentH() const
    {
        float y = 0.f;
        for (const auto& c : cards) if (c->isLive()) y += (float) (c->height() + kGap);
        return juce::jmax (0.f, y - (float) kGap);
    }
    float maxScroll() const { return juce::jmax (0.f, contentH() - (float) area.getHeight()); }
    void clampScroll() { scrollTarget = juce::jlimit (0.f, maxScroll(), scrollTarget); }

    void sync (const std::vector<int>& list)
    {
        std::vector<std::unique_ptr<ModCard>> next;
        std::vector<ModCard*> added;
        for (int code : list)
        {
            auto it = std::find_if (cards.begin(), cards.end(), [code] (const auto& c) { return c != nullptr && c->code == code; });
            if (it != cards.end()) { next.push_back (std::move (*it)); continue; }
            next.push_back (std::make_unique<ModCard> (proc, code));
            auto* card = next.back().get();
            added.push_back (card);
            card->setSelected (code == selectedCode);
            card->handle.onDrag = [this, card] (const juce::MouseEvent& e) { dragCard (*card, e); };
            card->handle.onDrop = [this] { dragged = nullptr; area.lifted = nullptr; area.repaint(); wake(); };
            area.addAndMakeVisible (*card);
        }
        for (auto& c : cards)
            if (c != nullptr)                                        // removed: it shrinks away, then it is deleted
            {
                if (dragged == c.get()) { dragged = nullptr; area.lifted = nullptr; }
                c->setInterceptsMouseClicks (false, false);
                c->toBack();
                leaving.push_back (std::move (c));
            }
        cards = std::move (next);
        shown = list;
        for (auto& c : cards) c->refreshGroup();
        for (auto* c : added)
        {
            c->setSize (getWidth() - 10, c->height());
            c->yS.snap (targetY (c->code));
            c->grow.snap (first || ! animationsEnabled() ? 1.f : 0.f);
        }
        if (first) for (auto& c : cards) c->yS.snap (targetY (c->code));
        first = false;
        clampScroll();
        apply();
        wake();
    }

    // group tabs changed: cards appear / disappear in place, heights change
    void refreshGroups()
    {
        std::vector<ModCard*> becameLive;
        std::vector<int> liveBefore;
        for (auto& c : cards) if (c->isLive()) liveBefore.push_back (c->code);
        for (auto& c : cards)
        {
            const bool wasLive = c->isLive();
            c->refreshGroup (liveBefore);
            if (c->isLive() && ! wasLive) becameLive.push_back (c.get());
        }
        for (auto* c : becameLive) c->yS.snap (targetY (c->code));
        clampScroll();
        apply();
        wake();
    }

    static void place (ModCard& c, int w, float scroll)
    {
        if (! c.isLive()) { c.setVisible (false); return; }
        c.setVisible (true);
        c.setBounds (0, (int) std::lround (c.yS.x - scroll), w, c.height());
        const float g = c.grow.x, s = 0.86f + 0.14f * g;
        c.setAlpha (juce::jlimit (0.f, 1.f, g));
        c.setTransform (std::abs (g - 1.f) < 0.002f ? juce::AffineTransform()
                        : juce::AffineTransform::scale (s, s, (float) c.getBounds().getCentreX(), (float) c.getBounds().getCentreY()));
    }
    void apply()
    {
        const int w = getWidth() - 10;
        for (auto& c : leaving) place (*c, w, scrollS.x);
        for (auto& c : cards) place (*c, w, scrollS.x);
        if (dragged != nullptr) area.repaint();
    }

    bool stepAnimation (float dt) override
    {
        bool busy = false;
        auto run = [&] (Spring& s, float target, float k, float c) { s.step (target, k, c, dt); busy |= ! s.settled (target); };

        if (dragged != nullptr)      // a dragged card near the top / bottom edge scrolls the list
        {
            if (pointerY < 30.f) scrollTarget -= 4.f;
            else if (pointerY > (float) area.getHeight() - 30.f) scrollTarget += 4.f;
        }
        clampScroll();
        if (dragged != nullptr) scrollS.snap (scrollTarget);
        else run (scrollS, scrollTarget, 300.f, 34.f);

        for (auto& c : cards)
        {
            run (c->grow, 1.f, 300.f, 20.f);
            if (c.get() != dragged) run (c->yS, targetY (c->code), 420.f, 26.f);
        }
        for (auto& c : leaving) run (c->grow, 0.f, 420.f, 40.f);
        leaving.erase (std::remove_if (leaving.begin(), leaving.end(), [] (const auto& c) { return c->grow.x < 0.02f; }), leaving.end());

        if (dragged != nullptr) followPointer();
        apply();
        return busy || dragged != nullptr || ! leaving.empty();
    }

    // the card follows the pointer and changes places when its leading edge passes the middle of a neighbour
    void dragCard (ModCard& card, const juce::MouseEvent& e)
    {
        pointerY = e.getEventRelativeTo (&area).position.y;
        if (dragged == nullptr)
        {
            dragged = &card;
            area.lifted = &card;
            grabOffset = (float) e.getEventRelativeTo (&card).getMouseDownY();
            card.toFront (false);
        }
        followPointer();
        apply();
        wake();
    }
    void followPointer()
    {
        auto& card = *dragged;
        const float h = (float) card.height();
        card.yS.snap (juce::jlimit (0.f, juce::jmax (0.f, contentH() - h), pointerY - grabOffset + scrollS.x));
        std::vector<ModCard*> vis;                  // only the cards that are shown take part (a group counts once)
        for (auto& c : cards) if (c->isLive()) vis.push_back (c.get());
        const auto it = std::find (vis.begin(), vis.end(), &card);
        if (it == vis.end()) return;
        const int i = (int) (it - vis.begin());
        auto centre = [this] (ModCard& c) { return targetY (c.code) + (float) c.height() * 0.5f; };
        int delta = 0;
        if (i > 0 && card.yS.x < centre (*vis[(size_t) i - 1])) delta = -1;
        else if (i + 1 < (int) vis.size() && card.yS.x + h > centre (*vis[(size_t) i + 1])) delta = 1;
        if (delta == 0) return;
        proc.mods.moveModule (card.code, delta);
        tick();
    }

    juce::Rectangle<float> thumbRect() const
    {
        const float h = (float) area.getHeight(), total = contentH();
        const float th = juce::jmax (36.f, h * h / juce::jmax (h, total));
        const float ms = maxScroll();
        const float y = ms > 0.f ? juce::jlimit (0.f, 1.f, scrollS.x / ms) * (h - th) : 0.f;
        return { (float) getWidth() - 7.f, (float) area.getY() + y + 2.f, 4.f, th - 4.f };
    }
    bool barContains (juce::Point<float> p) const { return maxScroll() > 0.5f && p.x >= (float) getWidth() - 10.f && p.y >= (float) area.getY(); }
    void dragScrollTo (float y)
    {
        const float h = (float) area.getHeight(), th = thumbRect().getHeight() + 4.f;
        scrollTarget = juce::jlimit (0.f, 1.f, (y - th * 0.5f) / juce::jmax (1.f, h - th)) * maxScroll();
        wake();
    }
    void setHoverBar (bool b) { if (b != hoverBar) { hoverBar = b; repaint(); } }

    OtoProcessor& proc;
    AddBar add;
    Area area;
    std::vector<std::unique_ptr<ModCard>> cards, leaving;
    std::vector<int> shown;
    std::uint32_t seen = 0;
    ModCard* dragged = nullptr;
    int selectedCode = -1;
    float scrollTarget = 0.f, pointerY = 0.f, grabOffset = 0.f;
    Spring scrollS;
    bool first = true, hoverBar = false, scrollDrag = false, detachHover = false;
};

// ------------------------- large LFO editor: same look and behaviour as the Wave Shaper editor -------------------------
// Covers the whole canvas. Everything behind the editor panel is shown blurred and dimmed (a small snapshot of the canvas,
// blurred and scaled up). The panel holds a second, large CurveView of the same LFO: it edits the same curve as the small
// graph in the modulator card. Close: Esc, the cross, or a click outside the panel.
class CurveOverlay : public AnimatedBase
{
public:
    std::function<void()> onClosed;                     // the editor has been closed (fade-out finished)

    explicit CurveOverlay (oto::ModMatrix& m) : curve (m, oto::mod::moduleCode (oto::mod::lfo, 0))
    {
        setWantsKeyboardFocus (true);
        addChildComponent (curve);
    }

    bool isOpen() const noexcept { return isVisible() && ! closing; }
    int getCode() const noexcept { return code; }

    // snapshot: small picture of the canvas taken before this component was shown
    void open (int moduleCode, const juce::Image& snapshot)
    {
        code = moduleCode;
        curve.setCode (moduleCode);
        closing = false;
        makeBlur (snapshot);
        t.snap (0.f);
        curve.setAlpha (0.f);
        curve.setVisible (true);
        setVisible (true);
        toFront (false);
        layoutPanel();
        wake();
    }

    void close() { if (isVisible() && ! closing) { closing = true; wake(); } }
    void tick() { curve.repaint(); }
    void resized() override { layoutPanel(); }

    void paint (juce::Graphics& g) override
    {
        const auto& P = pal();
        const float a = juce::jlimit (0.f, 1.f, t.x);
        if (blurred.isValid())
        {
            g.setOpacity (a);
            g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
            g.drawImage (blurred, getLocalBounds().toFloat(), juce::RectanglePlacement::stretchToFit);
        }
        g.setColour (P.bg.withAlpha (0.5f * a));
        g.fillAll();

        const auto pr = panelRect().toFloat();
        g.setColour (juce::Colours::black.withAlpha (0.22f * a));
        g.fillRoundedRectangle (pr.translated (0.f, 6.f).expanded (2.f), 26.f);
        g.setColour (P.container.withAlpha (a));
        g.fillRoundedRectangle (pr, 24.f);

        g.setColour (P.onSurfaceVariant.withAlpha (a));
        g.setFont (font (12.5f, true));
        g.drawText ((oto::mod::typeOf (code) == oto::mod::env ? "ENV " : "LFO ") + juce::String (oto::mod::indexOf (code) + 1), juce::Rectangle<int> ((int) pr.getX() + 22, (int) pr.getY(), 200, kHeaderH), juce::Justification::centredLeft);
        g.setColour (P.outline.withAlpha (a));
        g.setFont (font (11.5f));
        g.drawText ("Esc or click outside to close", juce::Rectangle<int> ((int) pr.getX() + 200, (int) pr.getY(),
                    juce::jmax (10, (int) pr.getWidth() - 200 - 64), kHeaderH), juce::Justification::centredRight);

        const auto cr = closeRect().toFloat();
        if (hoverClose)
        {
            g.setColour (P.onSurfaceVariant.withAlpha (0.16f * a));
            g.fillEllipse (cr);
        }
        g.setColour (P.onSurfaceVariant.withAlpha (a));
        const auto c = cr.getCentre();
        juce::Path x;
        x.startNewSubPath (c.x - 5.f, c.y - 5.f); x.lineTo (c.x + 5.f, c.y + 5.f);
        x.startNewSubPath (c.x - 5.f, c.y + 5.f); x.lineTo (c.x + 5.f, c.y - 5.f);
        g.strokePath (x, juce::PathStrokeType (2.f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const auto p = e.getPosition();
        downOutside = ! panelRect().contains (p) && ! e.mods.isPopupMenu();
        downClose = closeRect().contains (p);
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        const auto p = e.getPosition();
        if ((downOutside && ! panelRect().contains (p)) || (downClose && closeRect().contains (p))) close();
        downOutside = downClose = false;
    }
    void mouseMove (const juce::MouseEvent& e) override { setHoverClose (closeRect().contains (e.getPosition())); }
    void mouseExit (const juce::MouseEvent&) override { setHoverClose (false); }
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override {}   // the wheel must not scroll the page behind
    bool keyPressed (const juce::KeyPress& k) override
    {
        if (k == juce::KeyPress::escapeKey) { close(); return true; }
        return false;
    }

private:
    static constexpr int kHeaderH = 52;

    juce::Rectangle<int> panelRect() const
    {
        const auto b = getLocalBounds();
        return b.reduced (juce::jmax (40, b.getWidth() / 10), juce::jmax (28, b.getHeight() / 10));
    }
    juce::Rectangle<int> closeRect() const
    {
        const auto pr = panelRect();
        return { pr.getRight() - 16 - 32, pr.getY() + (kHeaderH - 32) / 2, 32, 32 };
    }
    void layoutPanel() { curve.setBounds (panelRect().withTrimmedTop (kHeaderH).reduced (16, 0).withTrimmedBottom (16)); }
    void setHoverClose (bool h) { if (h != hoverClose) { hoverClose = h; repaint(); } }

    // a small picture, blurred, drawn scaled up with smooth resampling: a cheap and soft blur
    void makeBlur (const juce::Image& src)
    {
        blurred = juce::Image();
        if (! src.isValid()) return;
        juce::Image dst (juce::Image::ARGB, src.getWidth(), src.getHeight(), true);
        juce::ImageConvolutionKernel k (7);
        k.createGaussianBlur (2.5f);
        k.applyToImage (dst, src, src.getBounds());
        blurred = dst;
    }

    bool stepAnimation (float dt) override
    {
        const float target = closing ? 0.f : 1.f;
        t.step (target, 320.f, 30.f, dt);
        curve.setAlpha (juce::jlimit (0.f, 1.f, t.x));
        repaint();
        if (closing && (t.settled (0.f) || t.x < 0.02f))
        {
            closing = false;
            t.snap (0.f);
            curve.setVisible (false);
            setVisible (false);
            blurred = juce::Image();
            if (onClosed) onClosed();
            return false;
        }
        return ! t.settled (target);
    }

    CurveView curve;
    juce::Image blurred;
    Spring t;
    int code = 0;
    bool closing = false, hoverClose = false, downOutside = false, downClose = false;
};
}
