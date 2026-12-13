// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "../PluginProcessor.h"
#include "Widgets.h"

namespace oto::ui
{
// ------------------------- page switch (Main / FX) -------------------------
class ModeSwitch : public SegmentedBase
{
public:
    std::function<void (int)> onChange;

    explicit ModeSwitch (juce::StringArray names) : SegmentedBase (std::move (names), true, 13.f) { snapPill(); }

private:
    void select (int i) override
    {
        if (i == index) return;
        index = i;
        wake();
        if (onChange) onChange (index);
    }
};

// ------------------------- distortion: transfer curve (Tube / Fuzz) and curve editor (Wave Shaper) -------------------------
// Tube and Fuzz: the curve shows the drive and warmth. Wave Shaper: the curve IS the shaper (input -1..+1 on the x axis,
// output on the y axis). It starts as a line from the bottom left to the top right. Click on empty space to add a point,
// drag a point to move it, double-click a point to delete it, right-click for presets.
class DistView : public juce::Component
{
public:
    std::function<void (juce::Point<int>)> onContext;    // right-click (Wave Shaper): the editor shows its menu
    std::function<void()> onOpen;                        // click on the small view (Wave Shaper): the big editor is opened

    // compact (default): the small graph in the effect card. A click opens the big editor instead of editing.
    // not compact: the big editor; clicks edit the curve.
    void setCompact (bool c) { compact = c; hotPoint = -1; updateCursor(); repaint(); }

    // preset 1..5 = Line, Soft, Hard Clip, Wave Fold, Half-Wave; 6 = Invert
    void applyPreset (int id)
    {
        if (id >= 1 && id <= 5) curve = oto::wsPreset (id - 1);
        else if (id == 6) for (int i = 0; i < curve.n; ++i) curve.y[(size_t) i] = -curve.y[(size_t) i];
        else return;
        hotPoint = -1;
        commit();
    }

    DistView (OtoProcessor& p, int slotIndex, juce::RangedAudioParameter& on, juce::RangedAudioParameter& type,
              juce::RangedAudioParameter& drive, juce::RangedAudioParameter& warm)
        : proc (p), slot (slotIndex), curve (p.getWsCurve (slotIndex)),
          aOn (on, [this] (float v) { isOn = v > 0.5f; repaint(); }, nullptr),
          aType (type, [this] (float v)
                 {
                     kind = juce::jlimit (0, 2, (int) std::lround (v));
                     hotPoint = -1;
                     updateCursor();
                     repaint();
                 }, nullptr),
          aDrive (drive, [this] (float v) { driveDb = v; repaint(); }, nullptr),
          aWarm (warm, [this] (float v) { warmth = v; repaint(); }, nullptr)
    {
        aOn.sendInitialUpdate(); aType.sendInitialUpdate(); aDrive.sendInitialUpdate(); aWarm.sendInitialUpdate();
    }

    // Called by the editor timer: follows changes of the curve that did not come from this view (project load)
    void refresh()
    {
        if (dragIdx >= 0) return;
        const auto now = proc.getWsCurve (slot);
        if (now != curve) { curve = now; hotPoint = -1; repaint(); }
    }

    void paint (juce::Graphics& g) override
    {
        const auto& P = pal();
        const auto b = getLocalBounds().toFloat();
        g.setColour (P.containerHigh);
        g.fillRoundedRectangle (b, 16.f);

        const auto in = plotArea();
        const auto c = in.getCentre();
        const bool shaper = kind == 2;
        const float ys = yScale();

        g.setColour (P.outlineVariant);
        g.fillRect (in.getX(), c.y - 0.5f, in.getWidth(), 1.f);
        g.fillRect (c.x - 0.5f, in.getY(), 1.f, in.getHeight());
        if (! compact)      // big editor: a finer grid
        {
            g.setColour (P.outlineVariant.withAlpha (0.55f));
            for (float v : { -1.f, -0.5f, 0.5f, 1.f })
            {
                g.fillRect (in.getX() + (v + 1.f) * 0.5f * in.getWidth() - 0.5f, in.getY(), 1.f, in.getHeight());
                g.fillRect (in.getX(), c.y - v * ys - 0.5f, in.getWidth(), 1.f);
            }
        }
        if (! shaper)
        {
            g.setColour (P.outline.withAlpha (0.5f));
            g.drawLine (in.getX(), c.y + ys, in.getRight(), c.y - ys, 1.f);   // the straight line = no distortion
        }

        const auto col = isOn ? P.primary : P.outline;
        juce::Path line;
        if (shaper)     // straight lines from point to point (exactly what the DSP does)
        {
            for (int i = 0; i < curve.n; ++i)
            {
                const auto pt = toScreen (i);
                if (i == 0) line.startNewSubPath (pt); else line.lineTo (pt);
            }
        }
        const int steps = shaper ? -1 : juce::jmax (16, (int) in.getWidth() / 2);
        for (int i = 0; i <= steps; ++i)
        {
            const float t = (float) i / (float) steps;
            const float x = -1.f + 2.f * t;
            float y;
            {
                const float gain = std::pow (10.f, driveDb * 0.05f);
                const float bias = warmth * 0.6f;
                auto clip = [] (float u) { return u > 1.f ? 1.f : (u < -0.7f ? -0.7f : u); };   // same asymmetric clipper as the Fuzz DSP
                if (kind == 1) y = (clip (x * gain * 4.f + bias) - clip (bias)) * 0.8f;
                else           y = std::tanh (x * gain + bias) - std::tanh (bias);
            }
            const float px = in.getX() + t * in.getWidth(), py = c.y - y * ys;
            if (i == 0) line.startNewSubPath (px, py); else line.lineTo (px, py);
        }
        g.saveState();
        g.reduceClipRegion (in.toNearestInt());
        g.setColour (col);
        g.strokePath (line, juce::PathStrokeType (2.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.restoreState();

        if (shaper)
        {
            for (int i = 0; i < curve.n; ++i)
            {
                const auto pt = toScreen (i);
                const bool hot = i == hotPoint || i == dragIdx;
                const float r = hot ? 6.f : 4.5f;
                g.setColour (P.containerHigh);
                g.fillEllipse (pt.x - r - 2.f, pt.y - r - 2.f, 2.f * r + 4.f, 2.f * r + 4.f);
                g.setColour (hot ? P.tertiary : col);
                g.fillEllipse (pt.x - r, pt.y - r, 2.f * r, 2.f * r);
            }
            g.setColour (P.outline);
            g.setFont (font (10.5f));
            if (compact)
            {
                g.drawText ("Click to edit", getLocalBounds().withTrimmedLeft (10).withTrimmedTop (8).removeFromTop (16), juce::Justification::topLeft);
                if (hoverBox)
                {
                    g.setColour (P.primary.withAlpha (0.7f));
                    g.drawRoundedRectangle (b.reduced (1.f), 16.f, 2.f);
                }
            }
            else
                g.drawFittedText ("Click: add point\nDrag: move\nDouble-click: delete\nRight-click: presets",
                                  getLocalBounds().withTrimmedRight (10).withTrimmedTop (8).removeFromTop (58), juce::Justification::topRight, 4);
        }
    }

    void mouseEnter (const juce::MouseEvent&) override { if (compact && kind == 2) { hoverBox = true; repaint(); } }
    void mouseMove (const juce::MouseEvent& e) override
    {
        if (kind != 2 || compact) return;
        const int h = hitPoint (e.position);
        if (h != hotPoint) { hotPoint = h; repaint(); }
    }
    void mouseExit (const juce::MouseEvent&) override
    {
        hoverBox = false;
        if (hotPoint >= 0 && dragIdx < 0) hotPoint = -1;
        repaint();
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (kind != 2) return;
        if (e.mods.isPopupMenu()) { if (onContext) onContext (e.getPosition()); return; }
        if (compact) { if (onOpen) onOpen(); return; }        // small view: open the big editor
        dragIdx = hitPoint (e.position);
        if (dragIdx < 0)   // empty space: add a point there and drag it right away
        {
            if (curve.n >= oto::kWsMaxPoints) return;
            const auto v = fromScreen (e.position);
            int at = 1;
            while (at < curve.n - 1 && curve.x[(size_t) at] < v.x) ++at;
            for (int i = curve.n; i > at; --i) { curve.x[(size_t) i] = curve.x[(size_t) i - 1]; curve.y[(size_t) i] = curve.y[(size_t) i - 1]; }
            curve.x[(size_t) at] = v.x; curve.y[(size_t) at] = v.y;
            ++curve.n;
            dragIdx = at;
            commit();
        }
        hotPoint = dragIdx;
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragIdx < 0) return;
        const auto v = fromScreen (e.position);
        curve.y[(size_t) dragIdx] = v.y;
        if (dragIdx > 0 && dragIdx < curve.n - 1)   // the end points keep x = -1 / +1
        {
            const float gap = 0.01f;
            curve.x[(size_t) dragIdx] = juce::jlimit (curve.x[(size_t) dragIdx - 1] + gap, curve.x[(size_t) dragIdx + 1] - gap, v.x);
        }
        commit();
    }

    void mouseUp (const juce::MouseEvent&) override { dragIdx = -1; }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (kind != 2 || compact || e.mods.isPopupMenu()) return;
        const int i = hitPoint (e.position);
        if (i <= 0 || i >= curve.n - 1) return;   // the two end points cannot be deleted
        for (int k = i; k < curve.n - 1; ++k) { curve.x[(size_t) k] = curve.x[(size_t) k + 1]; curve.y[(size_t) k] = curve.y[(size_t) k + 1]; }
        --curve.n;
        dragIdx = -1; hotPoint = -1;
        commit();
    }

private:
    juce::Rectangle<float> plotArea() const { return getLocalBounds().toFloat().reduced (14.f, 10.f); }
    float yScale() const { return kind == 2 ? plotArea().getHeight() * 0.5f / 1.1f : plotArea().getHeight() * 0.5f / 1.6f; }

    juce::Point<float> toScreen (int i) const
    {
        const auto in = plotArea();
        return { in.getX() + (curve.x[(size_t) i] + 1.f) * 0.5f * in.getWidth(), in.getCentreY() - curve.y[(size_t) i] * yScale() };
    }
    juce::Point<float> fromScreen (juce::Point<float> p) const
    {
        const auto in = plotArea();
        return { juce::jlimit (-1.f, 1.f, (p.x - in.getX()) / in.getWidth() * 2.f - 1.f),
                 juce::jlimit (-1.f, 1.f, (in.getCentreY() - p.y) / yScale()) };
    }
    int hitPoint (juce::Point<float> p) const
    {
        int best = -1;
        float bd = 11.f;   // pick radius in pixels
        for (int i = 0; i < curve.n; ++i)
        {
            const float d = toScreen (i).getDistanceFrom (p);
            if (d < bd) { bd = d; best = i; }
        }
        return best;
    }

    void commit()
    {
        proc.setWsCurve (slot, curve);
        repaint();
    }
    void updateCursor()
    {
        setMouseCursor (kind != 2 ? juce::MouseCursor::NormalCursor
                                  : (compact ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::CrosshairCursor));
    }

    OtoProcessor& proc;
    int slot;
    oto::WsCurve curve;
    bool isOn = false;
    int kind = 0, dragIdx = -1, hotPoint = -1;
    bool compact = true, hoverBox = false;
    float driveDb = 6.f, warmth = 0.f;
    juce::ParameterAttachment aOn, aType, aDrive, aWarm;
};

// ------------------------- phaser: frequency response with the moving notches -------------------------
// Shows the response of the phaser (dry + all-pass chain, feedback included) at the current LFO position.
// The faint band is the range the sweep covers.
class PhaserView : public juce::Component
{
public:
    PhaserView (juce::RangedAudioParameter& on, juce::RangedAudioParameter& center, juce::RangedAudioParameter& depth,
                juce::RangedAudioParameter& fb, juce::RangedAudioParameter& stages, juce::RangedAudioParameter& mix)
        : aOn (on, [this] (float v) { isOn = v > 0.5f; repaint(); }, nullptr),
          aCenter (center, [this] (float v) { centerHz = v; repaint(); }, nullptr),
          aDepth (depth, [this] (float v) { depth_ = v; repaint(); }, nullptr),
          aFb (fb, [this] (float v) { feedback = v; repaint(); }, nullptr),
          aStages (stages, [this] (float v) { nStages = kStageCounts[juce::jlimit (0, 3, (int) std::lround (v))]; repaint(); }, nullptr),
          aMix (mix, [this] (float v) { mixAmt = v; repaint(); }, nullptr)
    {
        aOn.sendInitialUpdate(); aCenter.sendInitialUpdate(); aDepth.sendInitialUpdate();
        aFb.sendInitialUpdate(); aStages.sendInitialUpdate(); aMix.sendInitialUpdate();
    }

    // lfo: current LFO value (-1..1)
    void push (float lfo)
    {
        if (std::abs (lfo - lfoNow) < 1.0e-4f) return;
        lfoNow = lfo;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto& P = pal();
        const auto b = getLocalBounds().toFloat();
        g.setColour (P.containerHigh);
        g.fillRoundedRectangle (b, 16.f);

        const auto in = b.reduced (14.f, 10.f).withTrimmedBottom (12.f);
        constexpr float fMin = 20.f, fMax = 20000.f, dbTop = 9.f, dbBottom = -30.f;
        auto xOf = [&] (float f) { return in.getX() + std::log (f / fMin) / std::log (fMax / fMin) * in.getWidth(); };
        auto yOf = [&] (float db) { return in.getY() + (dbTop - juce::jlimit (dbBottom, dbTop, db)) / (dbTop - dbBottom) * in.getHeight(); };

        // grid: 0 dB line and decade lines
        g.setColour (P.outlineVariant);
        g.fillRect (in.getX(), yOf (0.f) - 0.5f, in.getWidth(), 1.f);
        g.setFont (font (10.f));
        for (float f : { 100.f, 1000.f, 10000.f })
        {
            g.setColour (P.outlineVariant);
            g.fillRect (xOf (f) - 0.5f, in.getY(), 1.f, in.getHeight());
            g.setColour (P.onSurfaceVariant);
            g.drawText (f >= 1000.f ? juce::String ((int) (f / 1000.f)) + "k" : juce::String ((int) f),
                        juce::Rectangle<float> (xOf (f) - 16.f, in.getBottom() + 1.f, 32.f, 12.f), juce::Justification::centred);
        }

        const auto col = isOn ? P.primary : P.outline;
        const float span = depth_ * 2.5f;
        const float fLo = centerHz * std::exp2 (-span), fHi = centerHz * std::exp2 (span);
        const float xLo = xOf (juce::jlimit (fMin, fMax, fLo)), xHi = xOf (juce::jlimit (fMin, fMax, fHi));
        g.setColour (col.withAlpha (0.10f));
        g.fillRect (juce::Rectangle<float> (xLo, in.getY(), juce::jmax (1.f, xHi - xLo), in.getHeight()));

        // response at the current sweep position (48 kHz is assumed for the drawing)
        constexpr double fs = 48000.0;
        const double fNow = juce::jlimit (20.0, fs * 0.45, (double) centerHz * std::exp2 ((double) (span * lfoNow)));
        const double tn = std::tan (3.14159265358979323846 * fNow / fs);
        const double a = (tn - 1.0) / (tn + 1.0);

        juce::Path line;
        const int steps = juce::jmax (32, (int) in.getWidth() / 2);
        for (int i = 0; i <= steps; ++i)
        {
            const float t = (float) i / (float) steps;
            const double f = (double) fMin * std::pow ((double) fMax / (double) fMin, (double) t);
            const double w = 6.283185307179586 * f / fs;
            const std::complex<double> z1 = std::polar (1.0, -w);
            std::complex<double> h = (a + z1) / (1.0 + a * z1), gch (1.0, 0.0);
            for (int k = 0; k < nStages; ++k) gch *= h;
            const std::complex<double> wet = gch / (1.0 - (double) feedback * z1 * gch);
            const std::complex<double> tot = 1.0 + (double) mixAmt * 0.5 * (wet - 1.0);
            const float db = (float) (20.0 * std::log10 (std::max (1.0e-6, std::abs (tot))));
            const float px = in.getX() + t * in.getWidth(), py = yOf (db);
            if (i == 0) line.startNewSubPath (px, py); else line.lineTo (px, py);
        }
        g.saveState();
        g.reduceClipRegion (in.toNearestInt());
        g.setColour (col);
        g.strokePath (line, juce::PathStrokeType (2.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.restoreState();
    }

private:
    static constexpr int kStageCounts[4] = { 4, 6, 8, 12 };
    bool isOn = false;
    int nStages = 8;
    float centerHz = 800.f, depth_ = 0.6f, feedback = 0.4f, mixAmt = 0.5f, lfoNow = 0.f;
    juce::ParameterAttachment aOn, aCenter, aDepth, aFb, aStages, aMix;
};

// ------------------------- reverb: decay curve + ducking in one graph -------------------------
// The faint outline is the reverb as set (pre-delay, then the decay to silence). The solid curve is the same shape scaled by
// what Ducking does to the reverb right now, so it shrinks while the voice plays. The bar on the left is the voice level
// (dB scale) with the fixed detector threshold.
class ReverbView : public juce::Component
{
public:
    ReverbView (juce::RangedAudioParameter& on, juce::RangedAudioParameter& decay, juce::RangedAudioParameter& pre,
                juce::RangedAudioParameter& duck)
        : aOn (on, [this] (float v) { isOn = v > 0.5f; repaint(); }, nullptr),
          aDecay (decay, [this] (float v) { decaySec = v; repaint(); }, nullptr),
          aPre (pre, [this] (float v) { preSec = v * 0.001f; repaint(); }, nullptr),
          aDuck (duck, [this] (float v) { duckOn = v > 0.005f; repaint(); }, nullptr)
    {
        aOn.sendInitialUpdate(); aDecay.sendInitialUpdate(); aPre.sendInitialUpdate(); aDuck.sendInitialUpdate();
    }

    // level: peak entering the reverb (0..1), reduction: how much the reverb is lowered right now (0..1)
    void push (float level, float reduction)
    {
        lvl = juce::jmax (level, lvl * 0.85f);
        const float target = duckOn ? 1.f - juce::jlimit (0.f, 1.f, reduction) : 1.f;
        gain += (target - gain) * 0.5f;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto& P = pal();
        const auto b = getLocalBounds().toFloat();
        g.setColour (P.containerHigh);
        g.fillRoundedRectangle (b, 16.f);

        const auto in = b.reduced (14.f, 10.f).withTrimmedBottom (12.f);

        // voice level bar
        const auto bar = juce::Rectangle<float> (in.getX(), in.getY(), 8.f, in.getHeight());
        g.setColour (P.outlineVariant);
        g.fillRoundedRectangle (bar, 4.f);
        const float n = juce::jlimit (0.f, 1.f, (20.f * std::log10 (juce::jmax (1.0e-4f, lvl)) + 60.f) / 60.f);
        g.setColour (P.onSurfaceVariant);
        g.fillRoundedRectangle (bar.withTop (bar.getBottom() - n * bar.getHeight()), 4.f);
        const float ty = bar.getBottom() - juce::jlimit (0.f, 1.f, (thrDb + 60.f) / 60.f) * bar.getHeight();
        g.setColour (duckOn ? P.primary : P.outline);
        g.fillRect (bar.getX() - 3.f, ty - 1.f, bar.getWidth() + 6.f, 2.f);

        const auto cv = in.withTrimmedLeft (24.f);
        const float tMax = juce::jmax (2.f, (preSec + decaySec) * 1.25f);
        auto xOf = [&] (float t) { return cv.getX() + t / tMax * cv.getWidth(); };

        const float step = tMax <= 3.f ? 0.5f : (tMax <= 6.f ? 1.f : 2.f);
        g.setFont (font (10.f));
        for (float t = step; t < tMax - 0.01f; t += step)
        {
            g.setColour (P.outlineVariant);
            g.fillRect (xOf (t) - 0.5f, cv.getY(), 1.f, cv.getHeight());
            g.setColour (P.onSurfaceVariant);
            g.drawText (juce::String (t, step < 1.f ? 1 : 0) + "s",
                        juce::Rectangle<float> (xOf (t) - 16.f, cv.getBottom() + 1.f, 32.f, 12.f), juce::Justification::centred);
        }

        juce::Path line;
        line.startNewSubPath (xOf (0.f), cv.getBottom());
        line.lineTo (xOf (preSec), cv.getBottom());
        line.lineTo (xOf (preSec), cv.getY() + 2.f);
        line.lineTo (xOf (preSec + decaySec), cv.getBottom());
        const auto col = isOn ? P.primary : P.outline;

        // reverb as set
        g.setColour (col.withAlpha (0.35f));
        g.strokePath (line, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // reverb after ducking
        juce::Path shape (line);
        shape.applyTransform (juce::AffineTransform::scale (1.f, gain, 0.f, cv.getBottom()));
        juce::Path fill (shape);
        fill.closeSubPath();
        g.setColour (col.withAlpha (0.18f));
        g.fillPath (fill);
        g.setColour (col);
        g.strokePath (shape, juce::PathStrokeType (2.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        if (duckOn && gain < 0.98f)
        {
            g.setFont (font (11.f, true));
            g.drawText ("DUCK -" + juce::String (juce::roundToInt ((1.f - gain) * 100.f)) + "%",
                        juce::Rectangle<float> (cv.getRight() - 90.f, cv.getY(), 90.f, 14.f), juce::Justification::centredRight);
        }
    }

private:
    bool isOn = false, duckOn = true;
    float decaySec = 1.8f, preSec = 0.02f, lvl = 0.f, gain = 1.f;
    const float thrDb = FxParams().duckThrDb;   // fixed detector threshold
    juce::ParameterAttachment aOn, aDecay, aPre, aDuck;
};

// ------------------------- delay: the echoes and the ducking -------------------------
// The echoes as bars on a time axis: the first one at the delay time, every next one lower by the feedback. A faint bar shows the
// echo as set, the solid bar the echo after ducking (it moves live while the voice is playing). Ping-Pong moves the bars left / right
// alternately. The bar at the left is the level that enters the delay with the ducking threshold, like the reverb.
class DelayView : public juce::Component
{
public:
    DelayView (juce::RangedAudioParameter& on, juce::RangedAudioParameter& time, juce::RangedAudioParameter& fb,
               juce::RangedAudioParameter& level, juce::RangedAudioParameter& ping, juce::RangedAudioParameter& duck)
        : aOn (on, [this] (float v) { isOn = v > 0.5f; repaint(); }, nullptr),
          aTime (time, [this] (float v) { timeMs = v; repaint(); }, nullptr),
          aFb (fb, [this] (float v) { feedback = v; repaint(); }, nullptr),
          aLevel (level, [this] (float v) { wet = v; repaint(); }, nullptr),
          aPing (ping, [this] (float v) { pingPong = v; repaint(); }, nullptr),
          aDuck (duck, [this] (float v) { duckOn = v > 0.005f; repaint(); }, nullptr)
    {
        aOn.sendInitialUpdate(); aTime.sendInitialUpdate(); aFb.sendInitialUpdate();
        aLevel.sendInitialUpdate(); aPing.sendInitialUpdate(); aDuck.sendInitialUpdate();
    }

    // level: peak entering the delay (0..1), reduction: how much the echoes are lowered right now (0..1)
    void push (float level, float reduction)
    {
        lvl = juce::jmax (level, lvl * 0.85f);
        const float target = duckOn ? 1.f - juce::jlimit (0.f, 1.f, reduction) : 1.f;
        gain += (target - gain) * 0.5f;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto& P = pal();
        const auto b = getLocalBounds().toFloat();
        g.setColour (P.containerHigh);
        g.fillRoundedRectangle (b, 16.f);

        const auto in = b.reduced (14.f, 10.f).withTrimmedBottom (12.f);

        // voice level bar
        const auto bar = juce::Rectangle<float> (in.getX(), in.getY(), 8.f, in.getHeight());
        g.setColour (P.outlineVariant);
        g.fillRoundedRectangle (bar, 4.f);
        const float n = juce::jlimit (0.f, 1.f, (20.f * std::log10 (juce::jmax (1.0e-4f, lvl)) + 60.f) / 60.f);
        g.setColour (P.onSurfaceVariant);
        g.fillRoundedRectangle (bar.withTop (bar.getBottom() - n * bar.getHeight()), 4.f);
        const float ty = bar.getBottom() - juce::jlimit (0.f, 1.f, (thrDb + 60.f) / 60.f) * bar.getHeight();
        g.setColour (duckOn ? P.primary : P.outline);
        g.fillRect (bar.getX() - 3.f, ty - 1.f, bar.getWidth() + 6.f, 2.f);

        const auto cv = in.withTrimmedLeft (24.f);
        g.setColour (P.outlineVariant);
        g.fillRect (cv.getX(), cv.getBottom() - 0.5f, cv.getWidth(), 1.f);

        // echoes that are still audible (above about -28 dB), at most 8
        int taps = 1;
        for (float a = 1.f; taps < 8 && a * feedback > 0.04f; ++taps) a *= feedback;
        const float t1 = juce::jmax (1.f, timeMs);
        const float tMax = t1 * ((float) taps + 0.6f);
        const float x0 = cv.getX() + 10.f, span = cv.getWidth() - 20.f;
        auto xOf = [&] (float t) { return x0 + t / tMax * span; };
        auto bar_ = [&] (float cx, float h, juce::Colour c)
        {
            if (h < 1.f) return;
            g.setColour (c);
            g.fillRoundedRectangle (juce::Rectangle<float> (cx - 5.f, cv.getBottom() - h, 10.f, h), 3.f);
        };

        // the dry signal that enters the delay
        bar_ (xOf (0.f), cv.getHeight(), P.onSurfaceVariant.withAlpha (0.25f));

        const auto col = isOn ? P.primary : P.outline;
        float amp = 0.1f + 0.9f * wet;
        for (int k = 1; k <= taps; ++k)
        {
            const float side = (k % 2 == 1 ? -1.f : 1.f) * pingPong * 6.f;
            const float cx = xOf (t1 * (float) k) + side;
            const float h = cv.getHeight() * juce::jlimit (0.f, 1.f, amp);
            bar_ (cx, h, col.withAlpha (0.28f));            // as set
            bar_ (cx, h * gain, col);                       // after ducking
            amp *= feedback;
        }

        g.setFont (font (10.f));
        g.setColour (P.onSurfaceVariant);
        g.drawText (timeMs < 1000.f ? juce::String (juce::roundToInt (timeMs)) + " ms" : juce::String (timeMs / 1000.f, 2) + " s",
                    juce::Rectangle<float> (xOf (t1) - 30.f, cv.getBottom() + 1.f, 60.f, 12.f), juce::Justification::centred);

        if (duckOn && gain < 0.98f)
        {
            g.setColour (col);
            g.setFont (font (11.f, true));
            g.drawText ("DUCK -" + juce::String (juce::roundToInt ((1.f - gain) * 100.f)) + "%",
                        juce::Rectangle<float> (cv.getRight() - 90.f, cv.getY(), 90.f, 14.f), juce::Justification::centredRight);
        }
    }

private:
    bool isOn = false, duckOn = true;
    float timeMs = 350.f, feedback = 0.4f, wet = 0.35f, pingPong = 0.f, lvl = 0.f, gain = 1.f;
    const float thrDb = FxParams().duckThrDb;   // fixed detector threshold
    juce::ParameterAttachment aOn, aTime, aFb, aLevel, aPing, aDuck;
};

// ------------------------- transient shaper: a drum hit before and after -------------------------
// Two synthetic hits go through the same detector and gain computer as the audio (fxdetail::TransientShaper), so the picture is what
// the settings do: the faint line is the signal as it is, the solid shape the signal after the shaper. The text shows the gain the
// shaper applies right now to the audio.
class TransientView : public juce::Component
{
public:
    TransientView (juce::RangedAudioParameter& on, juce::RangedAudioParameter& attack, juce::RangedAudioParameter& sustain,
                   juce::RangedAudioParameter& speed, juce::RangedAudioParameter& mix)
        : aOn (on, [this] (float v) { isOn = v > 0.5f; repaint(); }, nullptr),
          aAtt (attack, [this] (float v) { att = v; dirty = true; repaint(); }, nullptr),
          aSus (sustain, [this] (float v) { sus = v; dirty = true; repaint(); }, nullptr),
          aSpd (speed, [this] (float v) { spd = v; dirty = true; repaint(); }, nullptr),
          aMix (mix, [this] (float v) { mixV = v; dirty = true; repaint(); }, nullptr)
    {
        aOn.sendInitialUpdate(); aAtt.sendInitialUpdate(); aSus.sendInitialUpdate(); aSpd.sendInitialUpdate(); aMix.sendInitialUpdate();
    }

    // gainDb: gain that the shaper applies to the audio right now
    void push (float gainDb)
    {
        live += (gainDb - live) * 0.4f;
        if (std::fabs (live - shown) > 0.05f) { shown = live; repaint(); }
    }

    void paint (juce::Graphics& g) override
    {
        const auto& P = pal();
        const auto b = getLocalBounds().toFloat();
        g.setColour (P.containerHigh);
        g.fillRoundedRectangle (b, 16.f);
        if (dirty) rebuild();

        const auto cv = b.reduced (14.f, 12.f);
        g.setColour (P.outlineVariant);
        g.fillRect (cv.getX(), cv.getBottom() - 0.5f, cv.getWidth(), 1.f);

        const float yMax = juce::jmax (1.f, peak * 1.08f);
        auto path = [&] (const std::array<float, kN>& v, bool closed)
        {
            juce::Path p;
            p.startNewSubPath (cv.getX(), cv.getBottom());
            for (int i = 0; i < kN; ++i)
                p.lineTo (cv.getX() + (float) i / (float) (kN - 1) * cv.getWidth(), cv.getBottom() - v[(size_t) i] / yMax * (cv.getHeight() - 4.f));
            p.lineTo (cv.getRight(), cv.getBottom());
            if (closed) p.closeSubPath();
            return p;
        };

        const auto col = isOn ? P.primary : P.outline;
        g.setColour (P.onSurfaceVariant.withAlpha (0.45f));
        g.strokePath (path (orig, false), juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (col.withAlpha (0.2f));
        g.fillPath (path (shaped, true));
        g.setColour (col);
        g.strokePath (path (shaped, false), juce::PathStrokeType (2.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        if (isOn && std::fabs (shown) > 0.1f)
        {
            g.setFont (font (11.f, true));
            g.drawText ((shown > 0.f ? "+" : "") + juce::String (shown, 1) + " dB",
                        juce::Rectangle<float> (cv.getRight() - 90.f, cv.getY() - 2.f, 90.f, 14.f), juce::Justification::centredRight);
        }
    }

private:
    static constexpr int kN = 240;

    static float hit (double t, double t0, double a, double tau)
    {
        if (t < t0) return 0.f;
        const double dt = t - t0;
        return (float) (a * (1.0 - std::exp (-dt / 0.0006)) * std::exp (-dt / tau));
    }

    void rebuild()
    {
        dirty = false;
        constexpr double sr = 4000.0, len = 0.5;          // a low rate is enough for an envelope
        const int n = (int) (sr * len);
        fxdetail::TransientShaper ts;
        ts.prepare (sr);
        ts.setParams (att, sus, spd);
        orig.fill (0.f); shaped.fill (0.f);
        peak = 0.f;
        for (int i = 0; i < n; ++i)
        {
            const double t = (double) i / sr;
            const float x = hit (t, 0.03, 1.0, 0.09) + hit (t, 0.28, 0.7, 0.07);
            const float gl = std::exp (ts.process (x) * 0.11512925f);
            const float y = x + (x * gl - x) * mixV;
            const int bin = juce::jmin (kN - 1, i * kN / n);
            orig[(size_t) bin] = juce::jmax (orig[(size_t) bin], x);
            shaped[(size_t) bin] = juce::jmax (shaped[(size_t) bin], y);
            peak = juce::jmax (peak, y);
        }
    }

    bool isOn = false, dirty = true;
    float att = 0.f, sus = 0.f, spd = 0.5f, mixV = 1.f, peak = 1.f, live = 0.f, shown = 0.f;
    std::array<float, kN> orig {}, shaped {};
    juce::ParameterAttachment aOn, aAtt, aSus, aSpd, aMix;
};

// ------------------------- parametric EQ: frequency response and band editor -------------------------
// The curve is the response of the same filters that run in the audio (fxdetail::ParametricEq::responseDb; 48 kHz is assumed for the
// drawing). Every band has a dot at its frequency (and its gain, for the types that have one).
//   click / drag a dot   select the band and move it: left / right = frequency, up / down = gain (Low Pass and High Pass: frequency only)
//   double-click a dot   reset the band (frequency, gain and Q; the type stays)
//   wheel over a dot     change the Q of the band (Ctrl / Cmd + wheel: Q of the selected band anywhere in the graph)
class EqView : public juce::Component
{
public:
    static constexpr int kBands = 4;
    std::function<void (int)> onSelect;     // a dot was clicked: the card shows the knobs of that band

    // params: for band k at [k * 4 + 0 .. 3] = type, frequency, gain, Q
    EqView (juce::RangedAudioParameter& on, const std::array<juce::RangedAudioParameter*, kBands * 4>& bandParams)
        : params (bandParams), aOn (on, [this] (float v) { isOn = v > 0.5f; repaint(); }, nullptr)
    {
        for (int k = 0; k < kBands; ++k)
        {
            auto* bd = &bands.band[k];
            for (int j = 0; j < 4; ++j)
            {
                std::function<void (float)> cb;
                if (j == 0)      cb = [this, bd] (float v) { bd->type = juce::jlimit (0, (int) eqtype::count - 1, (int) std::lround (v)); repaint(); };
                else if (j == 1) cb = [this, bd] (float v) { bd->hz = v; repaint(); };
                else if (j == 2) cb = [this, bd] (float v) { bd->db = v; repaint(); };
                else             cb = [this, bd] (float v) { bd->q = v; repaint(); };
                atts[(size_t) idx (k, j)] = std::make_unique<juce::ParameterAttachment> (*params[(size_t) idx (k, j)], std::move (cb), nullptr);
                atts[(size_t) idx (k, j)]->sendInitialUpdate();
            }
        }
        aOn.sendInitialUpdate();
    }

    // select a band from the outside (no callback)
    void setSelected (int k) { k = juce::jlimit (0, kBands - 1, k); if (k != selected) { selected = k; repaint(); } }

    void paint (juce::Graphics& g) override
    {
        const auto& P = pal();
        const auto b = getLocalBounds().toFloat();
        g.setColour (P.containerHigh);
        g.fillRoundedRectangle (b, 16.f);

        const auto in = plot();

        // grid: 0 dB, +-12 dB and the decade lines
        g.setColour (P.outlineVariant);
        g.fillRect (in.getX(), yOf (0.f) - 0.5f, in.getWidth(), 1.f);
        for (float db : { -12.f, 12.f })
            g.fillRect (in.getX(), yOf (db) - 0.5f, in.getWidth(), 1.f);
        g.setFont (font (10.f));
        for (float f : { 100.f, 1000.f, 10000.f })
        {
            g.setColour (P.outlineVariant);
            g.fillRect (xOf (f) - 0.5f, in.getY(), 1.f, in.getHeight());
            g.setColour (P.onSurfaceVariant);
            g.drawText (f >= 1000.f ? juce::String ((int) (f / 1000.f)) + "k" : juce::String ((int) f),
                        juce::Rectangle<float> (xOf (f) - 16.f, in.getBottom() + 1.f, 32.f, 12.f), juce::Justification::centred);
        }

        const auto col = isOn ? P.primary : P.outline;
        constexpr double fs = 48000.0;
        juce::Path line, fill, bandLine;
        const int steps = juce::jmax (32, (int) in.getWidth() / 2);
        for (int i = 0; i <= steps; ++i)
        {
            const float t = (float) i / (float) steps;
            const double f = (double) kFMin * std::pow ((double) kFMax / (double) kFMin, (double) t);
            const float px = in.getX() + t * in.getWidth(), py = yOf ((float) fxdetail::ParametricEq::responseDb (bands, fs, f));
            const float pb = yOf ((float) fxdetail::ParametricEq::bandResponseDb (bands.band[selected], fs, f));
            if (i == 0) { line.startNewSubPath (px, py); fill.startNewSubPath (px, yOf (0.f)); fill.lineTo (px, py); bandLine.startNewSubPath (px, pb); }
            else        { line.lineTo (px, py); fill.lineTo (px, py); bandLine.lineTo (px, pb); }
        }
        fill.lineTo (in.getRight(), yOf (0.f));
        fill.closeSubPath();

        g.saveState();
        g.reduceClipRegion (in.toNearestInt());
        g.setColour (col.withAlpha (0.16f));
        g.fillPath (fill);
        g.setColour (col.withAlpha (0.45f));                     // the selected band on its own
        g.strokePath (bandLine, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (col);
        g.strokePath (line, juce::PathStrokeType (2.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.restoreState();

        // band dots (the selected band is a filled dot)
        static const char* names[kBands] = { "L", "1", "2", "H" };
        g.setFont (font (10.f, true));
        for (int k = 0; k < kBands; ++k)
        {
            const auto c = dotPos (k);
            const bool sel = k == selected, hot = k == hovered || k == dragging;
            const float r = sel ? 7.f : (hot ? 6.5f : 5.5f);
            g.setColour (P.containerHigh);
            g.fillEllipse (c.x - r - 1.f, c.y - r - 1.f, (r + 1.f) * 2.f, (r + 1.f) * 2.f);
            if (sel) { g.setColour (col); g.fillEllipse (c.x - r, c.y - r, r * 2.f, r * 2.f); }
            else     { g.setColour (col); g.drawEllipse (c.x - r + 1.f, c.y - r + 1.f, (r - 1.f) * 2.f, (r - 1.f) * 2.f, 2.f); }
            g.setColour (sel ? P.onPrimary : P.onSurfaceVariant);
            if (sel) g.drawText (names[k], juce::Rectangle<float> (c.x - 8.f, c.y - 6.f, 16.f, 12.f), juce::Justification::centred);
            else     g.drawText (names[k], juce::Rectangle<float> (c.x - 8.f, c.y - r - 15.f, 16.f, 12.f), juce::Justification::centred);
        }
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const int h = hitDot (e.position);
        if (h != hovered) { hovered = h; repaint(); }
        setMouseCursor (h >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    }
    void mouseExit (const juce::MouseEvent&) override { if (hovered != -1) { hovered = -1; repaint(); } }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragging = -1;
        if (e.mods.isPopupMenu()) return;
        const int k = hitDot (e.position);
        if (k < 0) return;
        selectBand (k);
        dragging = k;
        grab = e.position - dotPos (k);
        dragGain = hasGain (bands.band[k].type);
        atts[(size_t) idx (k, 1)]->beginGesture();
        if (dragGain) atts[(size_t) idx (k, 2)]->beginGesture();
        repaint();
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragging < 0) return;
        const auto p = e.position - grab;
        setPartOfGesture (idx (dragging, 1), hzOf (p.x));
        if (dragGain) setPartOfGesture (idx (dragging, 2), dbOf (p.y));
    }
    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragging < 0) return;
        atts[(size_t) idx (dragging, 1)]->endGesture();
        if (dragGain) atts[(size_t) idx (dragging, 2)]->endGesture();
        dragging = -1;
        repaint();
    }
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu()) return;
        const int k = hitDot (e.position);
        if (k < 0) return;
        for (int j = 1; j < 4; ++j)
        {
            auto* pr = params[(size_t) idx (k, j)];
            atts[(size_t) idx (k, j)]->setValueAsCompleteGesture (pr->convertFrom0to1 (pr->getDefaultValue()));
        }
    }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        int k = hitDot (e.position);
        if (k < 0 && (e.mods.isCtrlDown() || e.mods.isCommandDown())) k = selected;
        if (k < 0) { juce::Component::mouseWheelMove (e, w); return; }      // everywhere else the wheel scrolls the stack
        float dy = w.deltaY != 0.f ? w.deltaY : w.deltaX;
        if (w.isReversed) dy = -dy;
        if (dy == 0.f) return;
        selectBand (k);
        auto* pr = params[(size_t) idx (k, 3)];
        const auto range = pr->getNormalisableRange();
        const float next = juce::jlimit (range.start, range.end, bands.band[k].q * std::exp (dy * 1.2f));
        atts[(size_t) idx (k, 3)]->setValueAsCompleteGesture (range.snapToLegalValue (next));
    }

private:
    static constexpr float kFMin = 20.f, kFMax = 20000.f, kDbRange = 21.f;

    static int idx (int band, int j) noexcept { return band * 4 + j; }
    static bool hasGain (int type) noexcept { return type == eqtype::lowShelf || type == eqtype::highShelf || type == eqtype::peak; }

    juce::Rectangle<float> plot() const { return getLocalBounds().toFloat().reduced (14.f, 10.f).withTrimmedBottom (12.f); }
    float xOf (float f) const
    {
        const auto in = plot();
        return in.getX() + std::log (juce::jlimit (kFMin, kFMax, f) / kFMin) / std::log (kFMax / kFMin) * in.getWidth();
    }
    float yOf (float db) const
    {
        const auto in = plot();
        return in.getCentreY() - juce::jlimit (-kDbRange, kDbRange, db) / kDbRange * (in.getHeight() * 0.5f);
    }
    float hzOf (float x) const
    {
        const auto in = plot();
        const float t = juce::jlimit (0.f, 1.f, (x - in.getX()) / juce::jmax (1.f, in.getWidth()));
        return kFMin * std::pow (kFMax / kFMin, t);
    }
    float dbOf (float y) const
    {
        const auto in = plot();
        return (in.getCentreY() - y) / juce::jmax (1.f, in.getHeight() * 0.5f) * kDbRange;
    }

    // Position of the dot of a band. Low Pass and High Pass have no gain: their dot sits on the curve of the band itself.
    juce::Point<float> dotPos (int k) const
    {
        const auto& b = bands.band[k];
        const float db = hasGain (b.type) ? b.db : (float) fxdetail::ParametricEq::bandResponseDb (b, 48000.0, (double) b.hz);
        return { xOf (b.hz), yOf (db) };
    }

    // nearest dot within 14 px of the point (the selected band wins a tie), -1 = none
    int hitDot (juce::Point<float> p) const
    {
        int best = -1;
        float bestD = 14.f;
        for (int k = 0; k < kBands; ++k)
        {
            const float d = dotPos (k).getDistanceFrom (p) - (k == selected ? 1.5f : 0.f);
            if (d < bestD) { best = k; bestD = d; }
        }
        return best;
    }

    void selectBand (int k)
    {
        if (k == selected) return;
        selected = k;
        repaint();
        if (onSelect) onSelect (k);
    }

    void setPartOfGesture (int i, float v)
    {
        const auto range = params[(size_t) i]->getNormalisableRange();
        atts[(size_t) i]->setValueAsPartOfGesture (range.snapToLegalValue (juce::jlimit (range.start, range.end, v)));
    }

    std::array<juce::RangedAudioParameter*, kBands * 4> params;
    bool isOn = false;
    oto::EqBands bands;
    int selected = 0, hovered = -1, dragging = -1;
    bool dragGain = true;
    juce::Point<float> grab;
    juce::ParameterAttachment aOn;
    std::array<std::unique_ptr<juce::ParameterAttachment>, kBands * 4> atts;
};

// ------------------------- flanger: comb filter response -------------------------
// The curve is the response at the current LFO position (frequency axis in kHz, linear, so the comb teeth are evenly spaced).
// Feedback makes the peaks sharper, a negative feedback moves the peaks to where the notches were. 48 kHz is assumed for the drawing.
class FlangerView : public juce::Component
{
public:
    FlangerView (juce::RangedAudioParameter& on, juce::RangedAudioParameter& delay, juce::RangedAudioParameter& depth,
                 juce::RangedAudioParameter& fb, juce::RangedAudioParameter& mix)
        : aOn (on, [this] (float v) { isOn = v > 0.5f; repaint(); }, nullptr),
          aDelay (delay, [this] (float v) { delayMs = v; repaint(); }, nullptr),
          aDepth (depth, [this] (float v) { depth_ = v; repaint(); }, nullptr),
          aFb (fb, [this] (float v) { feedback = v; repaint(); }, nullptr),
          aMix (mix, [this] (float v) { mixAmt = v; repaint(); }, nullptr)
    {
        aOn.sendInitialUpdate(); aDelay.sendInitialUpdate(); aDepth.sendInitialUpdate(); aFb.sendInitialUpdate(); aMix.sendInitialUpdate();
    }

    // lfo: current LFO value (-1..1)
    void push (float lfo)
    {
        if (std::abs (lfo - lfoNow) < 1.0e-4f) return;
        lfoNow = lfo;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto& P = pal();
        const auto b = getLocalBounds().toFloat();
        g.setColour (P.containerHigh);
        g.fillRoundedRectangle (b, 16.f);

        const auto in = b.reduced (14.f, 10.f).withTrimmedBottom (12.f);
        constexpr float fMaxHz = 10000.f, dbTop = 18.f, dbBottom = -30.f;
        auto xOf = [&] (float f) { return in.getX() + f / fMaxHz * in.getWidth(); };
        auto yOf = [&] (float db) { return in.getY() + (dbTop - juce::jlimit (dbBottom, dbTop, db)) / (dbTop - dbBottom) * in.getHeight(); };

        g.setColour (P.outlineVariant);
        g.fillRect (in.getX(), yOf (0.f) - 0.5f, in.getWidth(), 1.f);
        g.setFont (font (10.f));
        for (float f : { 2000.f, 4000.f, 6000.f, 8000.f })
        {
            g.setColour (P.outlineVariant);
            g.fillRect (xOf (f) - 0.5f, in.getY(), 1.f, in.getHeight());
            g.setColour (P.onSurfaceVariant);
            g.drawText (juce::String ((int) (f / 1000.f)) + "k",
                        juce::Rectangle<float> (xOf (f) - 16.f, in.getBottom() + 1.f, 32.f, 12.f), juce::Justification::centred);
        }

        constexpr double fs = 48000.0;
        const double dSamples = std::max (1.0, (double) delayMs * (1.0 + 0.9 * (double) depth_ * (double) lfoNow) * 0.001 * fs);
        juce::Path line;
        const int steps = juce::jmax (64, (int) in.getWidth() * 2);
        for (int i = 0; i <= steps; ++i)
        {
            const float t = (float) i / (float) steps;
            const double w = 6.283185307179586 * (double) (t * fMaxHz) / fs;
            const std::complex<double> zd = std::polar (1.0, -w * dSamples);
            const std::complex<double> wet = zd / (1.0 - (double) feedback * zd);
            const std::complex<double> tot = 1.0 + (double) mixAmt * 0.5 * (wet - 1.0);
            const float db = (float) (20.0 * std::log10 (std::max (1.0e-6, std::abs (tot))));
            const float px = in.getX() + t * in.getWidth(), py = yOf (db);
            if (i == 0) line.startNewSubPath (px, py); else line.lineTo (px, py);
        }
        g.saveState();
        g.reduceClipRegion (in.toNearestInt());
        g.setColour (isOn ? P.primary : P.outline);
        g.strokePath (line, juce::PathStrokeType (2.f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.restoreState();
    }

private:
    bool isOn = false;
    float delayMs = 2.f, depth_ = 0.7f, feedback = 0.5f, mixAmt = 0.5f, lfoNow = 0.f;
    juce::ParameterAttachment aOn, aDelay, aDepth, aFb, aMix;
};

// ------------------------- ring modulator: the multiplier (carrier) -------------------------
// Two cycles of what the input is multiplied by: carrier * (1 - bias) + bias. Bias moves the shape up towards 1 (the input unchanged).
class RingModView : public juce::Component
{
public:
    RingModView (juce::RangedAudioParameter& on, juce::RangedAudioParameter& wave, juce::RangedAudioParameter& bias)
        : aOn (on, [this] (float v) { isOn = v > 0.5f; repaint(); }, nullptr),
          aWave (wave, [this] (float v) { waveIdx = juce::jlimit (0, 3, (int) std::lround (v)); repaint(); }, nullptr),
          aBias (bias, [this] (float v) { biasAmt = v; repaint(); }, nullptr)
    {
        aOn.sendInitialUpdate(); aWave.sendInitialUpdate(); aBias.sendInitialUpdate();
    }

    void paint (juce::Graphics& g) override
    {
        const auto& P = pal();
        const auto b = getLocalBounds().toFloat();
        g.setColour (P.containerHigh);
        g.fillRoundedRectangle (b, 16.f);

        const auto in = b.reduced (14.f, 12.f);
        auto yOf = [&] (float v) { return in.getCentreY() - juce::jlimit (-1.f, 1.f, v) * in.getHeight() * 0.5f; };
        g.setColour (P.outlineVariant);
        g.fillRect (in.getX(), yOf (0.f) - 0.5f, in.getWidth(), 1.f);
        g.fillRect (in.getX(), yOf (1.f) - 0.5f, in.getWidth(), 1.f);
        g.fillRect (in.getX(), yOf (-1.f) - 0.5f, in.getWidth(), 1.f);

        juce::Path line, fill;
        const int steps = juce::jmax (64, (int) in.getWidth() * 2);
        for (int i = 0; i <= steps; ++i)
        {
            const float t = (float) i / (float) steps;
            double ph = (double) t * 2.0;
            ph -= std::floor (ph);
            const double c = fxdetail::RingMod::carrier (waveIdx, ph, 0.004);
            const float m = (float) (c * (1.0 - (double) biasAmt) + (double) biasAmt);
            const float px = in.getX() + t * in.getWidth(), py = yOf (m);
            if (i == 0) { line.startNewSubPath (px, py); fill.startNewSubPath (px, yOf (0.f)); fill.lineTo (px, py); }
            else        { line.lineTo (px, py); fill.lineTo (px, py); }
        }
        fill.lineTo (in.getRight(), yOf (0.f));
        fill.closeSubPath();

        const auto col = isOn ? P.primary : P.outline;
        g.saveState();
        g.reduceClipRegion (in.expanded (0.f, 3.f).toNearestInt());
        g.setColour (col.withAlpha (0.16f));
        g.fillPath (fill);
        g.setColour (col);
        g.strokePath (line, juce::PathStrokeType (2.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.restoreState();
    }

private:
    bool isOn = false;
    int waveIdx = 0;
    float biasAmt = 0.f;
    juce::ParameterAttachment aOn, aWave, aBias;
};

// ------------------------- compressor: band view (frequency axis) -------------------------
// Multiband: the frequency range is split into Low / Mid / High by two crossover lines. Single: one band for the whole range.
//   drag a crossover line     change the crossover frequency (left / right)
//   drag the dot of a band    change the gain of that band (up / down)
//   double-click              reset the crossover or the gain
// The bar next to the dot shows what the compressor does right now: up = quiet parts are turned up, down = loud parts are turned down.
// The crossovers and the band choice have no knobs or selector: they are changed in this view only.
class CompBandView : public juce::Component
{
public:
    // gainParams: gain of the low / mid / high band and of the single band
    CompBandView (juce::RangedAudioParameter& on, juce::RangedAudioParameter& mode,
                  const std::array<juce::RangedAudioParameter*, 4>& gainParams,
                  juce::RangedAudioParameter& x1Param, juce::RangedAudioParameter& x2Param)
        : gainP (gainParams), xP { { &x1Param, &x2Param } },
          aOn (on, [this] (float v) { isOn = v > 0.5f; repaint(); }, nullptr),
          aMode (mode, [this] (float v) { single = v > 0.5f; repaint(); }, nullptr)
    {
        for (int k = 0; k < 4; ++k)
        {
            gainAtt[(size_t) k] = std::make_unique<juce::ParameterAttachment> (*gainP[(size_t) k], [this, k] (float v) { gain[k] = v; repaint(); }, nullptr);
            gainAtt[(size_t) k]->sendInitialUpdate();
        }
        for (int j = 0; j < 2; ++j)
        {
            xAtt[(size_t) j] = std::make_unique<juce::ParameterAttachment> (*xP[(size_t) j], [this, j] (float v) { xo[j] = v; repaint(); }, nullptr);
            xAtt[(size_t) j]->sendInitialUpdate();
        }
        aOn.sendInitialUpdate();
        aMode.sendInitialUpdate();
    }

    // gain applied by the compression right now (dB): low / mid / high band and single band
    void push (const float* grDb)
    {
        bool changed = false;
        for (int k = 0; k < 4; ++k)
        {
            const float n = shown[k] + (grDb[k] - shown[k]) * 0.4f;
            if (std::abs (n - shown[k]) > 0.02f) changed = true;
            shown[k] = std::abs (grDb[k] - n) < 0.02f ? grDb[k] : n;
        }
        if (changed) repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto& P = pal();
        g.setColour (P.containerHigh);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 16.f);

        const auto in = plot();
        const auto col = isOn ? P.primary : P.outline;
        const int nb = bandCount();

        // every band is tinted a little (the thresholds are shared, the gain is per band)
        for (int k = 0; k < nb; ++k)
        {
            g.setColour (col.withAlpha (0.10f));
            g.fillRect (juce::Rectangle<float> (regionL (k), in.getY(), juce::jmax (0.f, regionR (k) - regionL (k)), in.getHeight()));
        }

        // grid: 0 dB and +-6 / +-12 dB, decade lines of the frequency axis
        g.setColour (P.outlineVariant);
        for (float db : { -12.f, -6.f, 6.f, 12.f })
            g.fillRect (in.getX(), yOf (db) - 0.5f, in.getWidth(), 1.f);
        g.setFont (font (10.f));
        for (float f : { 100.f, 1000.f, 10000.f })
        {
            g.setColour (P.outlineVariant);
            g.fillRect (xOf (f) - 0.5f, in.getY(), 1.f, in.getHeight());
            g.setColour (P.onSurfaceVariant);
            g.drawText (f >= 1000.f ? juce::String ((int) (f / 1000.f)) + "k" : juce::String ((int) f),
                        juce::Rectangle<float> (xOf (f) - 16.f, in.getBottom() + 1.f, 32.f, 12.f), juce::Justification::centred);
        }
        g.setColour (P.outline);
        g.fillRect (in.getX(), yOf (0.f) - 0.5f, in.getWidth(), 1.f);

        // band names
        static const char* names[3] = { "Low", "Mid", "High" };
        g.setFont (font (10.f, true));
        for (int k = 0; k < nb; ++k)
        {
            g.setColour (col);
            g.drawText (single ? "All" : names[k], juce::Rectangle<float> (regionL (k) + 4.f, in.getY() + 2.f, juce::jmax (0.f, regionR (k) - regionL (k) - 8.f), 12.f),
                        juce::Justification::centred);
        }

        // gain line, live bar and dot of every band
        for (int k = 0; k < nb; ++k)
        {
            const int s = setOf (k);
            const bool sel = true, hot = k == hoverDot || k == dragDot;
            const auto c = dotPos (k);
            const auto region = juce::Rectangle<float> (regionL (k), in.getY(), juce::jmax (0.f, regionR (k) - regionL (k)), in.getHeight());

            g.saveState();
            g.reduceClipRegion (region.toNearestInt());
            g.setColour (col.withAlpha (sel ? 0.9f : 0.5f));
            g.fillRect (region.getX() + 6.f, c.y - 1.f, juce::jmax (0.f, region.getWidth() - 12.f), 2.f);
            const float y1 = yOf (gain[s] + shown[s]);
            g.setColour (col.withAlpha (isOn ? 0.55f : 0.3f));
            g.fillRoundedRectangle (juce::Rectangle<float> (c.x + 11.f, juce::jmin (c.y, y1), 8.f, juce::jmax (2.f, std::abs (y1 - c.y))), 3.f);
            g.restoreState();

            const float r = sel ? 7.f : (hot ? 6.5f : 5.5f);
            g.setColour (P.containerHigh);
            g.fillEllipse (c.x - r - 1.f, c.y - r - 1.f, (r + 1.f) * 2.f, (r + 1.f) * 2.f);
            if (sel) { g.setColour (col); g.fillEllipse (c.x - r, c.y - r, r * 2.f, r * 2.f); }
            else     { g.setColour (col); g.drawEllipse (c.x - r + 1.f, c.y - r + 1.f, (r - 1.f) * 2.f, (r - 1.f) * 2.f, 2.f); }

            if (sel || hot)
            {
                g.setColour (P.onSurface);
                g.setFont (font (10.f, true));
                const float ty = c.y - r - 15.f > in.getY() + 14.f ? c.y - r - 15.f : c.y + r + 3.f;
                g.drawText (dbText (gain[s]), juce::Rectangle<float> (c.x - 32.f, ty, 64.f, 12.f), juce::Justification::centred);
            }
        }

        // crossover lines (Multiband only)
        if (! single)
            for (int j = 0; j < 2; ++j)
            {
                const float x = xOf (xo[j]);
                const bool hot = j == hoverX || j == dragX;
                g.setColour (hot ? col : col.withAlpha (0.65f));
                g.fillRect (x - 1.f, in.getY(), 2.f, in.getHeight());
                g.fillRoundedRectangle (x - 3.5f, in.getY() + 16.f, 7.f, 20.f, 3.5f);
                if (hot)
                {
                    g.setColour (P.onSurface);
                    g.setFont (font (10.f, true));
                    const float tx = juce::jlimit (in.getX(), in.getRight() - 56.f, x - 28.f);
                    g.drawText (hzText (xo[j]), juce::Rectangle<float> (tx, in.getBottom() - 16.f, 56.f, 12.f), juce::Justification::centred);
                }
            }
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const int d = hitDot (e.position), x = d >= 0 ? -1 : hitCross (e.position);
        if (d != hoverDot || x != hoverX) { hoverDot = d; hoverX = x; repaint(); }
        setMouseCursor (d >= 0 ? juce::MouseCursor::UpDownResizeCursor : (x >= 0 ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor));
    }
    void mouseExit (const juce::MouseEvent&) override { if (hoverDot != -1 || hoverX != -1) { hoverDot = hoverX = -1; repaint(); } }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragDot = dragX = -1;
        if (e.mods.isPopupMenu()) return;
        const int d = hitDot (e.position);
        if (d >= 0)
        {
            dragDot = d;
            grab = e.position - dotPos (d);
            gainAtt[(size_t) setOf (d)]->beginGesture();
            repaint();
            return;
        }
        const int x = hitCross (e.position);
        if (x >= 0)
        {
            dragX = x;
            grab = { e.position.x - xOf (xo[x]), 0.f };
            xAtt[(size_t) x]->beginGesture();
            repaint();
            return;
        }
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragDot >= 0)
        {
            const int s = setOf (dragDot);
            setPart (*gainAtt[(size_t) s], *gainP[(size_t) s], dbOf (e.position.y - grab.y));
        }
        else if (dragX >= 0)
        {
            float f = hzOf (e.position.x - grab.x);
            if (dragX == 0) f = juce::jmin (f, xo[1] / 1.5f);
            else            f = juce::jmax (f, xo[0] * 1.5f);
            setPart (*xAtt[(size_t) dragX], *xP[(size_t) dragX], f);
        }
    }
    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragDot >= 0) gainAtt[(size_t) setOf (dragDot)]->endGesture();
        if (dragX >= 0) xAtt[(size_t) dragX]->endGesture();
        dragDot = dragX = -1;
        repaint();
    }
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu()) return;
        const int d = hitDot (e.position);
        if (d >= 0)
        {
            const int s = setOf (d);
            gainAtt[(size_t) s]->setValueAsCompleteGesture (gainP[(size_t) s]->convertFrom0to1 (gainP[(size_t) s]->getDefaultValue()));
            return;
        }
        const int x = hitCross (e.position);
        if (x >= 0)
            xAtt[(size_t) x]->setValueAsCompleteGesture (xP[(size_t) x]->convertFrom0to1 (xP[(size_t) x]->getDefaultValue()));
    }

private:
    static constexpr float kFMin = 20.f, kFMax = 20000.f, kRange = 15.f;

    static juce::String dbText (float v) { return (v >= 0.f ? "+" : "") + juce::String (v, 1) + " dB"; }
    static juce::String hzText (float f) { return f >= 1000.f ? juce::String (f / 1000.f, 2) + " kHz" : juce::String ((int) std::lround (f)) + " Hz"; }

    static void setPart (juce::ParameterAttachment& a, juce::RangedAudioParameter& p, float v)
    {
        const auto range = p.getNormalisableRange();
        a.setValueAsPartOfGesture (range.snapToLegalValue (juce::jlimit (range.start, range.end, v)));
    }

    juce::Rectangle<float> plot() const { return getLocalBounds().toFloat().reduced (12.f, 10.f).withTrimmedBottom (12.f); }
    float xOf (float f) const
    {
        const auto in = plot();
        return in.getX() + std::log (juce::jlimit (kFMin, kFMax, f) / kFMin) / std::log (kFMax / kFMin) * in.getWidth();
    }
    float hzOf (float x) const
    {
        const auto in = plot();
        const float t = juce::jlimit (0.f, 1.f, (x - in.getX()) / juce::jmax (1.f, in.getWidth()));
        return kFMin * std::pow (kFMax / kFMin, t);
    }
    float yOf (float db) const
    {
        const auto in = plot();
        return in.getCentreY() - juce::jlimit (-kRange, kRange, db) / kRange * (in.getHeight() * 0.5f);
    }
    float dbOf (float y) const
    {
        const auto in = plot();
        return (in.getCentreY() - y) / juce::jmax (1.f, in.getHeight() * 0.5f) * kRange;
    }

    int bandCount() const noexcept { return single ? 1 : 3; }
    int setOf (int band) const noexcept { return single ? 3 : juce::jlimit (0, 2, band); }
    float regionL (int k) const { return (single || k == 0) ? plot().getX() : xOf (xo[k - 1]); }
    float regionR (int k) const { return (single || k == 2) ? plot().getRight() : xOf (xo[k]); }
    juce::Point<float> dotPos (int k) const { return { 0.5f * (regionL (k) + regionR (k)), yOf (gain[setOf (k)]) }; }

    int hitDot (juce::Point<float> p) const
    {
        int best = -1;
        float bestD = 13.f;
        for (int k = 0; k < bandCount(); ++k)
        {
            const float d = dotPos (k).getDistanceFrom (p);
            if (d < bestD) { best = k; bestD = d; }
        }
        return best;
    }
    int hitCross (juce::Point<float> p) const
    {
        if (single) return -1;
        const auto in = plot();
        if (p.y < in.getY() - 4.f || p.y > in.getBottom() + 4.f) return -1;
        int best = -1;
        float bestD = 7.f;
        for (int j = 0; j < 2; ++j)
        {
            const float d = std::abs (p.x - xOf (xo[j]));
            if (d < bestD) { best = j; bestD = d; }
        }
        return best;
    }

    std::array<juce::RangedAudioParameter*, 4> gainP;
    std::array<juce::RangedAudioParameter*, 2> xP;
    bool isOn = false, single = false;
    int hoverDot = -1, hoverX = -1, dragDot = -1, dragX = -1;
    float gain[4] = { 0.f, 0.f, 0.f, 0.f }, xo[2] = { 88.f, 2500.f }, shown[4] = { 0.f, 0.f, 0.f, 0.f };
    juce::Point<float> grab;
    juce::ParameterAttachment aOn, aMode;
    std::array<std::unique_ptr<juce::ParameterAttachment>, 4> gainAtt;
    std::array<std::unique_ptr<juce::ParameterAttachment>, 2> xAtt;
};

// ------------------------- stereo imager: Mid / Side view -------------------------
// The dot sets the level of the Mid signal (up / down) and of the Side signal (left / right). The centre is "no change", the edges are
// +-18 dB, and the lowest value is a full mute. The two bars at the right show the level of Mid (M) and Side (S) after the imager.
//   drag (anywhere in the field)   move the dot: Mid up / down, Side left / right
//   double-click                   reset Mid and Side
class StereoImagerView : public juce::Component
{
public:
    StereoImagerView (juce::RangedAudioParameter& on, juce::RangedAudioParameter& midParam, juce::RangedAudioParameter& sideParam)
        : midP (&midParam), sideP (&sideParam),
          aOn (on, [this] (float v) { isOn = v > 0.5f; repaint(); }, nullptr),
          aMid (midParam, [this] (float v) { mid = v; repaint(); }, nullptr),
          aSide (sideParam, [this] (float v) { side = v; repaint(); }, nullptr)
    {
        aOn.sendInitialUpdate(); aMid.sendInitialUpdate(); aSide.sendInitialUpdate();
    }

    // level of the Mid and of the Side signal after the imager (dB)
    void push (float midDb, float sideDb)
    {
        const float nm = shownM + (midDb - shownM) * 0.45f, ns = shownS + (sideDb - shownS) * 0.45f;
        const bool changed = std::abs (nm - shownM) > 0.05f || std::abs (ns - shownS) > 0.05f;
        shownM = std::abs (midDb - nm) < 0.05f ? midDb : nm;
        shownS = std::abs (sideDb - ns) < 0.05f ? sideDb : ns;
        if (changed) repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto& P = pal();
        g.setColour (P.containerHigh);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 16.f);

        const auto in = plot();
        const auto col = isOn ? P.primary : P.outline;
        const auto sideCol = isOn ? P.tertiary : P.outline;

        // grid every 6 dB, the centre lines are the "no change" lines
        g.setColour (P.outlineVariant);
        for (float db : { -12.f, -6.f, 6.f, 12.f })
        {
            g.fillRect (in.getX(), yOf (db) - 0.5f, in.getWidth(), 1.f);
            g.fillRect (xOf (db) - 0.5f, in.getY(), 1.f, in.getHeight());
        }
        g.setColour (P.outline);
        g.fillRect (in.getX(), yOf (0.f) - 0.5f, in.getWidth(), 1.f);
        g.fillRect (xOf (0.f) - 0.5f, in.getY(), 1.f, in.getHeight());

        g.setFont (font (10.f, true));
        g.setColour (P.onSurfaceVariant);
        g.drawText ("MID", juce::Rectangle<float> (xOf (0.f) + 5.f, in.getY() + 2.f, 40.f, 12.f), juce::Justification::centredLeft);
        g.drawText ("SIDE", juce::Rectangle<float> (in.getRight() - 44.f, yOf (0.f) + 3.f, 40.f, 12.f), juce::Justification::centredRight);

        // lines to the dot, and the dot
        const auto c = dotPos();
        g.setColour (col.withAlpha (0.35f));
        g.fillRect (c.x - 0.5f, in.getY(), 1.f, in.getHeight());
        g.fillRect (in.getX(), c.y - 0.5f, in.getWidth(), 1.f);
        const float r = (hover || dragging) ? 8.f : 7.f;
        g.setColour (P.containerHigh);
        g.fillEllipse (c.x - r - 1.f, c.y - r - 1.f, (r + 1.f) * 2.f, (r + 1.f) * 2.f);
        g.setColour (col);
        g.fillEllipse (c.x - r, c.y - r, r * 2.f, r * 2.f);

        g.setColour (P.onSurface);
        g.drawText ("Mid " + dbText (mid), juce::Rectangle<float> (in.getX() + 4.f, in.getBottom() - 28.f, 110.f, 12.f), juce::Justification::centredLeft);
        g.drawText ("Side " + dbText (side), juce::Rectangle<float> (in.getX() + 4.f, in.getBottom() - 15.f, 110.f, 12.f), juce::Justification::centredLeft);

        // live level of Mid and Side after the imager
        const float bx = in.getRight() + 14.f, bw = 11.f;
        const float lv[2] = { shownM, shownS };
        const char* names[2] = { "M", "S" };
        for (int k = 0; k < 2; ++k)
        {
            const auto bar = juce::Rectangle<float> (bx + (float) k * (bw + 6.f), in.getY(), bw, in.getHeight());
            g.setColour (P.outlineVariant);
            g.fillRoundedRectangle (bar, 4.f);
            const float n = juce::jlimit (0.f, 1.f, (lv[k] + 60.f) / 60.f);
            g.setColour ((k == 0 ? col : sideCol).withAlpha (isOn ? 0.9f : 0.4f));
            if (n > 0.f) g.fillRoundedRectangle (bar.withTop (bar.getBottom() - n * bar.getHeight()), 4.f);
            g.setColour (P.onSurfaceVariant);
            g.drawText (names[k], juce::Rectangle<float> (bar.getX() - 4.f, in.getBottom() + 1.f, bw + 8.f, 12.f), juce::Justification::centred);
        }
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const bool h = dotPos().getDistanceFrom (e.position) < 14.f;
        if (h != hover) { hover = h; repaint(); }
        setMouseCursor (juce::MouseCursor::UpDownLeftRightResizeCursor);
    }
    void mouseExit (const juce::MouseEvent&) override { if (hover) { hover = false; repaint(); } }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragging = false;
        if (e.mods.isPopupMenu()) return;
        if (! plot().expanded (10.f).contains (e.position)) return;
        dragging = true;
        grab = dotPos().getDistanceFrom (e.position) < 14.f ? e.position - dotPos() : juce::Point<float>();    // grabbing the dot keeps its offset, elsewhere it jumps
        aMid.beginGesture();
        aSide.beginGesture();
        move (e.position - grab);
        repaint();
    }
    void mouseDrag (const juce::MouseEvent& e) override { if (dragging) move (e.position - grab); }
    void mouseUp (const juce::MouseEvent&) override
    {
        if (! dragging) return;
        aMid.endGesture();
        aSide.endGesture();
        dragging = false;
        repaint();
    }
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu()) return;
        aMid.setValueAsCompleteGesture (midP->convertFrom0to1 (midP->getDefaultValue()));
        aSide.setValueAsCompleteGesture (sideP->convertFrom0to1 (sideP->getDefaultValue()));
    }

private:
    static constexpr float kRange = 18.f;

    static juce::String dbText (float v) { return v <= -17.95f ? juce::String ("-inf dB") : (v > 0.05f ? "+" : "") + juce::String (v, 1) + " dB"; }

    static void setPart (juce::ParameterAttachment& a, juce::RangedAudioParameter& p, float v)
    {
        if (std::abs (v) < 0.4f) v = 0.f;                       // a little magnet at "no change"
        const auto range = p.getNormalisableRange();
        a.setValueAsPartOfGesture (range.snapToLegalValue (juce::jlimit (range.start, range.end, v)));
    }
    void move (juce::Point<float> p)
    {
        setPart (aSide, *sideP, dbOfX (p.x));
        setPart (aMid, *midP, dbOfY (p.y));
    }

    juce::Rectangle<float> plot() const { return getLocalBounds().toFloat().reduced (12.f, 10.f).withTrimmedRight (44.f).withTrimmedBottom (12.f); }
    float xOf (float db) const { const auto in = plot(); return in.getCentreX() + juce::jlimit (-kRange, kRange, db) / kRange * in.getWidth() * 0.5f; }
    float yOf (float db) const { const auto in = plot(); return in.getCentreY() - juce::jlimit (-kRange, kRange, db) / kRange * in.getHeight() * 0.5f; }
    float dbOfX (float x) const { const auto in = plot(); return (x - in.getCentreX()) / juce::jmax (1.f, in.getWidth() * 0.5f) * kRange; }
    float dbOfY (float y) const { const auto in = plot(); return (in.getCentreY() - y) / juce::jmax (1.f, in.getHeight() * 0.5f) * kRange; }
    juce::Point<float> dotPos() const { return { xOf (side), yOf (mid) }; }

    juce::RangedAudioParameter *midP, *sideP;
    juce::ParameterAttachment aOn, aMid, aSide;
    bool isOn = false, hover = false, dragging = false;
    float mid = 0.f, side = 0.f, shownM = -120.f, shownS = -120.f;
    juce::Point<float> grab;
};

// ------------------------- chorus mode button (I / II) -------------------------
// Flat rounded square in the theme colors. On = filled with the accent color. Like the hardware, the two buttons are
// independent: I, II, or both (I+II); none = chorus off.
class ChorusButton : public AnimatedBase
{
public:
    ChorusButton (juce::RangedAudioParameter& p, juce::String text)
        : label (std::move (text)),
          attachment (p, [this] (float v) { on = v > 0.5f; wake(); }, nullptr)
    {
        attachment.sendInitialUpdate();
        t.snap (on ? 1.f : 0.f);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    static constexpr int kSize = 64;

    void paint (juce::Graphics& g) override
    {
        const auto& P = pal();
        const float v = juce::jlimit (0.f, 1.f, t.x);
        const auto b = getLocalBounds().toFloat().reduced (1.f);

        g.setColour (P.containerHigh.interpolatedWith (P.primary, v).brighter (hover && ! on ? 0.06f : 0.f));
        g.fillRoundedRectangle (b, 14.f);
        g.setColour (P.outlineVariant.withAlpha (1.f - v));
        g.drawRoundedRectangle (b.reduced (0.5f), 14.f, 1.f);

        g.setColour (P.onSurfaceVariant.interpolatedWith (P.onPrimary, v));
        g.setFont (font (22.f, true));
        g.drawText (label, getLocalBounds(), juce::Justification::centred);
    }

    void mouseEnter (const juce::MouseEvent&) override { hover = true; wake(); }
    void mouseExit  (const juce::MouseEvent&) override { hover = false; wake(); }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (getLocalBounds().contains (e.getPosition())) attachment.setValueAsCompleteGesture (on ? 0.f : 1.f);
    }

private:
    bool stepAnimation (float dt) override
    {
        const float tt = on ? 1.f : 0.f;
        t.step (tt, 520.f, 30.f, dt);
        return ! t.settled (tt);
    }

    juce::String label;
    bool on = false, hover = false;
    Spring t;
    juce::ParameterAttachment attachment;
};

// ------------------------- one effect insert: the editor of its settings -------------------------
// One unit of the stack on the right side of the FX page: header (name, selectors) and the settings of the effect.
// Switching an effect on / off is done in the list on the left only.
// It owns the controls of every effect kind for one insert slot; only the controls of the kind inserted in that slot are shown.
// Local coordinates: 0, 0, width, height of this component.
class FxCard : public juce::Component
{
public:
    static constexpr int kHeaderH = 34;       // height of the header row
    static constexpr int kTitleX = 16;        // where the name starts in the header

    std::function<void (juce::Point<int>)> onWsContext;     // right-click on the Wave Shaper curve (position in this component)
    std::function<void()> onWsOpen;                         // click on the small Wave Shaper graph: open the big editor
    void applyWsPreset (int id) { distView.applyPreset (id); }

    // Layout plan of the body of a unit for a given width. The knobs sit in one row next to the graph when they fit.
    // When the width is too small for all knobs, they wrap into more rows and the unit gets taller (the stack scrolls),
    // so every knob is always shown and can be changed.
    struct Plan
    {
        int rows = 1, cols = 1;     // knob grid
        int bodyH = 122;            // height of the body (below the header)
        int x0 = 8;                 // left edge of the knob grid
        int cell = Knob::kWidth + 2;// width of one knob cell
        int graphW = 0, graphH = 0; // graph size (0 = no graph)
        int topPad = 0;             // space at the top of the body for a row of selectors (the EQ: band type) above the knobs
    };
    static constexpr int kCellMin = Knob::kWidth, kCellMax = 92;         // knob cell width limits (about the same density as the main tab)
    static constexpr int kRowGap = 4;                                    // gap between knob rows
    static constexpr int kPadTop = 4, kPadBottom = 8;                    // space above / below the knobs in the body (the main tab: knobs 38 px below the card top)
    static constexpr int kCpBandW = 290;                                 // compressor: width of the band view (small enough for all 7 knobs in one row)
    static constexpr int kRightPad = 10;                                 // keeps the knobs clear of the scroll bar

    static int knobCount (int kind)
    {
        switch (kind)
        {
            case fxkind::dist:   return 5;
            case fxkind::phaser: return 6;
            case fxkind::chorus: return 3;
            case fxkind::reverb: return 9;
            case fxkind::delay:  return 7;
            case fxkind::transient: return 5;
            case fxkind::eq:     return 4;        // frequency, gain, Q of the selected band and the output (the gain is hidden for Low Pass / High Pass)
            case fxkind::flanger: return 6;
            case fxkind::ringmod: return 4;
            case fxkind::stereo: return 7;       // width, mid, side, bass mono, balance, output, mix
            case fxkind::compressor: return 7;      // thresholds (the same for every band), depth, time, input, output, mix; the gains are set in the graph
            default:             return 0;
        }
    }

    static Plan makePlan (int kind, int width)
    {
        Plan pl;
        const bool chorus = kind == fxkind::chorus;
        const int n = juce::jmax (1, knobCount (kind));
        for (int rows = 1; rows <= n; ++rows)
        {
            pl.rows = rows;
            pl.bodyH = rows * Knob::kHeight + (rows - 1) * kRowGap + kPadTop + kPadBottom;
            const int gh = juce::jmax (40, pl.bodyH - 12);
            pl.graphH = gh;
            pl.graphW = chorus ? 0 : (kind == fxkind::dist ? gh : (kind == fxkind::eq ? 300 : (kind == fxkind::compressor ? kCpBandW : 260)));
            pl.x0 = chorus ? 14 + 2 * ChorusButton::kSize + 14 + 8 : 8 + pl.graphW + 8;
            const int avail = width - kRightPad - pl.x0;
            const int fit = juce::jmax (1, avail / kCellMin);
            pl.cols = (n + rows - 1) / rows;
            pl.cell = juce::jlimit (kCellMin, kCellMax, avail / juce::jmax (1, pl.cols));
            if (fit * rows >= n) break;      // everything fits with this number of rows
        }
        if (kind == fxkind::eq)              // a row for the band type above the knobs; the graph gets the extra height
        {
            pl.topPad = 40;
            pl.bodyH += pl.topPad;
            pl.graphH = juce::jmax (40, pl.bodyH - 12);
        }
        return pl;
    }

    // height of a unit at the given width: the graph is a square for the distortion, the knobs sit next to it.
    static int unitHeight (int kind, int width) { return kHeaderH + makePlan (kind, width).bodyH; }

    FxCard (OtoProcessor& p, int slotIndex)
        : proc (p), slot (slotIndex),
          kDrive (P (ids::fxDistDrive), "Drive"), kBody (P (ids::fxDistBody), "Body"), kWarm (P (ids::fxDistWarm), "Warmth"),
          kTone (P (ids::fxDistTone), "Tone"), kDistMix (P (ids::fxDistMix), "Mix"),
          kPhRate (P (ids::fxPhRate), "Rate"), kPhDepth (P (ids::fxPhDepth), "Depth"), kPhCenter (P (ids::fxPhCenter), "Center"),
          kPhFb (P (ids::fxPhFeedback), "Feedback", true), kPhSpread (P (ids::fxPhSpread), "Spread"), kPhMix (P (ids::fxPhMix), "Mix"),
          kChoMix (P (ids::fxChoMix), "Dry/Wet"), kChoLevel (P (ids::fxChoLevel), "Level"), kChoWidth (P (ids::fxChoWidth), "Width"),
          kRevLevel (P (ids::fxRevLevel), "Level"), kSize (P (ids::fxRevSize), "Size"), kDecay (P (ids::fxRevDecay), "Decay"),
          kPre (P (ids::fxRevPre), "Pre-Delay"), kDamp (P (ids::fxRevDamp), "Damping"), kLow (P (ids::fxRevLow), "Low Cut"),
          kHigh (P (ids::fxRevHigh), "High Cut"), kWidth (P (ids::fxRevWidth), "Width"), kDuck (P (ids::fxDuckAmt), "Ducking"),
          kDelTime (P (ids::fxDelTime), "Time"), kDelFb (P (ids::fxDelFb), "Feedback"), kDelLevel (P (ids::fxDelLevel), "Level"),
          kDelDamp (P (ids::fxDelDamp), "Damping"), kDelLow (P (ids::fxDelLow), "Low Cut"), kDelPing (P (ids::fxDelPing), "Ping-Pong"),
          kDelDuck (P (ids::fxDuckAmt), "Ducking"),
          kTsAttack (P (ids::fxTsAttack), "Attack", true), kTsSustain (P (ids::fxTsSustain), "Sustain", true),
          kTsSpeed (P (ids::fxTsSpeed), "Speed"), kTsMix (P (ids::fxTsMix), "Mix"), kTsOut (P (ids::fxTsOut), "Output"),
          kEqLowF (P (ids::fxEqLowF), "Freq"), kEqLowG (P (ids::fxEqLowG), "Gain", true), kEqLowQ (P (ids::fxEqLowQ), "Q"),
          kEqM1F (P (ids::fxEqM1F), "Freq"), kEqM1G (P (ids::fxEqM1G), "Gain", true), kEqM1Q (P (ids::fxEqM1Q), "Q"),
          kEqM2F (P (ids::fxEqM2F), "Freq"), kEqM2G (P (ids::fxEqM2G), "Gain", true), kEqM2Q (P (ids::fxEqM2Q), "Q"),
          kEqHighF (P (ids::fxEqHighF), "Freq"), kEqHighG (P (ids::fxEqHighG), "Gain", true), kEqHighQ (P (ids::fxEqHighQ), "Q"),
          kEqOut (P (ids::fxEqOut), "Output", true),
          kFlRate (P (ids::fxFlRate), "Rate"), kFlDepth (P (ids::fxFlDepth), "Depth"), kFlDelay (P (ids::fxFlDelay), "Manual"),
          kFlFb (P (ids::fxFlFeedback), "Feedback", true), kFlSpread (P (ids::fxFlSpread), "Spread"), kFlMix (P (ids::fxFlMix), "Mix"),
          kRmFreq (P (ids::fxRmFreq), "Freq"), kRmBias (P (ids::fxRmBias), "Bias"), kRmSpread (P (ids::fxRmSpread), "Spread"), kRmMix (P (ids::fxRmMix), "Mix"),
          kCpDepth (P (ids::fxCpDepth), "Depth"), kCpTime (P (ids::fxCpTime), "Time"),
          kCpIn (P (ids::fxCpIn), "Input", true), kCpOut (P (ids::fxCpOut), "Output", true), kCpMix (P (ids::fxCpMix), "Mix"),
          kCpDn (P (ids::fxCpDnAll), "Down Thr"), kCpUp (P (ids::fxCpUpAll), "Up Thr"),
          kSiWidth (P (ids::fxSiWidth), "Width"), kSiMid (P (ids::fxSiMid), "Mid", true), kSiSide (P (ids::fxSiSide), "Side", true),
          kSiBass (P (ids::fxSiBass), "Bass Mono"), kSiBal (P (ids::fxSiBal), "Balance", true), kSiOut (P (ids::fxSiOut), "Output", true), kSiMix (P (ids::fxSiMix), "Mix"),
          swAg (P (ids::fxAgOn), "Auto Gain"), swAgTs (P (ids::fxAgOn), "Auto Gain"), swAgCp (P (ids::fxAgOn), "Auto Gain"),
          btnI (P (ids::fxChoI), "I"), btnII (P (ids::fxChoII), "II"),
          segType (P (ids::fxDistType), juce::StringArray { "Tube", "Fuzz", "Wave Shaper" }),
          segStages (P (ids::fxPhStages), juce::StringArray { "4", "6", "8", "12" }),
          segEqLowT (P (ids::fxEqLowT), eqTypeNames()), segEqM1T (P (ids::fxEqM1T), eqTypeNames()),
          segEqM2T (P (ids::fxEqM2T), eqTypeNames()), segEqHighT (P (ids::fxEqHighT), eqTypeNames()),
          segRmWave (P (ids::fxRmWave), juce::StringArray { "Sine", "Triangle", "Square", "Saw" }),
          segCpMode (P (ids::fxCpMode), juce::StringArray { "Multiband", "Single" }),
          distView (p, slotIndex, P (ids::fxDistOn), P (ids::fxDistType), P (ids::fxDistDrive), P (ids::fxDistWarm)),
          phView (P (ids::fxPhOn), P (ids::fxPhCenter), P (ids::fxPhDepth), P (ids::fxPhFeedback), P (ids::fxPhStages), P (ids::fxPhMix)),
          revView (P (ids::fxRevOn), P (ids::fxRevDecay), P (ids::fxRevPre), P (ids::fxDuckAmt)),
          delView (P (ids::fxDelOn), P (ids::fxDelTime), P (ids::fxDelFb), P (ids::fxDelLevel), P (ids::fxDelPing), P (ids::fxDuckAmt)),
          tsView (P (ids::fxTsOn), P (ids::fxTsAttack), P (ids::fxTsSustain), P (ids::fxTsSpeed), P (ids::fxTsMix)),
          eqView (P (ids::fxEqOn), std::array<juce::RangedAudioParameter*, 16> {
                      &P (ids::fxEqLowT),  &P (ids::fxEqLowF),  &P (ids::fxEqLowG),  &P (ids::fxEqLowQ),
                      &P (ids::fxEqM1T),   &P (ids::fxEqM1F),   &P (ids::fxEqM1G),   &P (ids::fxEqM1Q),
                      &P (ids::fxEqM2T),   &P (ids::fxEqM2F),   &P (ids::fxEqM2G),   &P (ids::fxEqM2Q),
                      &P (ids::fxEqHighT), &P (ids::fxEqHighF), &P (ids::fxEqHighG), &P (ids::fxEqHighQ) }),
          flView (P (ids::fxFlOn), P (ids::fxFlDelay), P (ids::fxFlDepth), P (ids::fxFlFeedback), P (ids::fxFlMix)),
          rmView (P (ids::fxRmOn), P (ids::fxRmWave), P (ids::fxRmBias)),
          cpBandView (P (ids::fxCpOn), P (ids::fxCpMode),
                      std::array<juce::RangedAudioParameter*, 4> { &P (ids::fxCpLow), &P (ids::fxCpMid), &P (ids::fxCpHigh), &P (ids::fxCpGainAll) },
                      P (ids::fxCpX1), P (ids::fxCpX2)),
          siView (P (ids::fxSiOn), P (ids::fxSiMid), P (ids::fxSiSide))
    {
        setInterceptsMouseClicks (false, true);

        groups[fxkind::dist]   = { &kDrive, &kBody, &kWarm, &kTone, &kDistMix, &swAg, &segType, &distView };
        groups[fxkind::phaser] = { &kPhRate, &kPhDepth, &kPhCenter, &kPhFb, &kPhSpread, &kPhMix, &segStages, &phView };
        groups[fxkind::chorus] = { &kChoMix, &kChoLevel, &kChoWidth, &btnI, &btnII };
        groups[fxkind::reverb] = { &kRevLevel, &kSize, &kDecay, &kPre, &kDamp, &kLow, &kHigh, &kWidth, &kDuck, &revView };
        groups[fxkind::transient] = { &kTsAttack, &kTsSustain, &kTsSpeed, &kTsMix, &kTsOut, &swAgTs, &tsView };
        groups[fxkind::delay]  = { &kDelTime, &kDelFb, &kDelLevel, &kDelDamp, &kDelLow, &kDelPing, &kDelDuck, &delView };
        groups[fxkind::eq]     = { &kEqLowF, &kEqLowG, &kEqLowQ, &kEqM1F, &kEqM1G, &kEqM1Q, &kEqM2F, &kEqM2G, &kEqM2Q, &kEqHighF, &kEqHighG, &kEqHighQ,
                                   &kEqOut, &segEqLowT, &segEqM1T, &segEqM2T, &segEqHighT, &eqView };
        groups[fxkind::flanger] = { &kFlRate, &kFlDepth, &kFlDelay, &kFlFb, &kFlSpread, &kFlMix, &flView };
        groups[fxkind::ringmod] = { &kRmFreq, &kRmBias, &kRmSpread, &kRmMix, &segRmWave, &rmView };
        groups[fxkind::compressor] = { &kCpDepth, &kCpTime, &kCpIn, &kCpOut, &kCpMix, &kCpDn, &kCpUp,
                                       &segCpMode, &swAgCp, &cpBandView };
        groups[fxkind::stereo] = { &kSiWidth, &kSiMid, &kSiSide, &kSiBass, &kSiBal, &kSiOut, &kSiMix, &siView };
        for (auto& gr : groups)
            for (auto* c : gr) addChildComponent (*c);

        kTone.dragPixels = 300.f;
        kPhRate.dragPixels = 300.f;
        kPhCenter.dragPixels = 300.f;
        kFlRate.dragPixels = 300.f;
        kRmFreq.dragPixels = 300.f;
        for (auto* k : { &kEqLowF, &kEqM1F, &kEqM2F, &kEqHighF }) k->dragPixels = 300.f;
        // the mouse wheel never changes a knob of the FX page: it is passed on and scrolls the stack
        for (auto& gr : groups)
            for (auto* c : gr)
                if (auto* k = dynamic_cast<Knob*> (c)) k->wheelAdjusts = false;
        // EQ: the band is chosen by clicking a dot in the graph; the card shows the controls of that band
        eqView.onSelect = [this] (int k) { setEqBand (k); };
        for (const char* id : { ids::fxEqLowT, ids::fxEqM1T, ids::fxEqM2T, ids::fxEqHighT })
            eqTypeAtts.push_back (std::make_unique<juce::ParameterAttachment> (P (id), [this] (float) { updateEq(); }, nullptr));
        distView.onContext = [this] (juce::Point<int> pt) { if (onWsContext) onWsContext (getLocalPoint (&distView, pt)); };
        distView.onOpen = [this] { if (onWsOpen) onWsOpen(); };
    }

    // which effect this insert holds (oto::fxkind): shows its controls
    void setKind (int k)
    {
        if (k == kind) return;
        kind = k;
        for (int i = 0; i < fxkind::count; ++i)
            for (auto* c : groups[(size_t) i]) c->setVisible (i == kind);
        updateEq();
        layoutContent();
        repaint();
    }
    void setSelectedFlag (bool s) { if (s != isSel) { isSel = s; repaint(); } }

    void tick()
    {
        const auto& u = proc.getFx().unit (slot);
        if (kind == fxkind::reverb) revView.push (u.meterIn.load (std::memory_order_relaxed), u.meterDuck.load (std::memory_order_relaxed));
        if (kind == fxkind::transient) tsView.push (u.meterTsDb.load (std::memory_order_relaxed));
        if (kind == fxkind::delay) delView.push (u.meterIn.load (std::memory_order_relaxed), u.meterDuck.load (std::memory_order_relaxed));
        if (kind == fxkind::dist) distView.refresh();
        if (kind == fxkind::phaser) phView.push (u.meterPhLfo.load (std::memory_order_relaxed));
        if (kind == fxkind::compressor)
        {
            float gr[4];
            for (int k = 0; k < 4; ++k)
                gr[k] = u.meterCp[k].load (std::memory_order_relaxed);
            cpBandView.push (gr);
        }
        if (kind == fxkind::stereo) siView.push (u.meterSiMid.load (std::memory_order_relaxed), u.meterSiSide.load (std::memory_order_relaxed));
        if (kind == fxkind::flanger) flView.push (u.meterFlLfo.load (std::memory_order_relaxed));
    }

    void resized() override { layoutContent(); }

    void paint (juce::Graphics& g) override
    {
        if (kind == fxkind::none) return;
        const auto& Pl = pal();
        static const char* titles[] = { "", "Distortion", "Phaser", "Vintage Chorus", "Reverb", "Delay", "Transient Shaper", "Parametric EQ", "Flanger", "Ring Modulator", "Compressor", "Stereo Imager" };
        const int tk = juce::jlimit (0, (int) fxkind::count - 1, kind);
        const auto r = getLocalBounds().toFloat();
        g.setColour (Pl.container);
        g.fillRoundedRectangle (r, 18.f);
        if (isSel)
        {
            g.setColour (Pl.primary.withAlpha (0.55f));
            g.drawRoundedRectangle (r.reduced (0.75f), 17.f, 1.5f);
        }
        g.setColour (Pl.onSurfaceVariant);
        g.setFont (font (12.5f, true));
        g.drawText (juce::String (titles[tk]).toUpperCase(), kTitleX, 0, titleW (titles[tk]), kHeaderH,
                    juce::Justification::centredLeft);
        if (kind == fxkind::phaser)   // small caption left of the stage selector
        {
            g.setColour (Pl.outline);
            g.setFont (font (11.5f));
            g.drawText ("Stages", juce::Rectangle<int> (segStages.getX() - 50, segStages.getY(), 46, segStages.getHeight()), juce::Justification::centredRight);
        }
    }

private:
    juce::RangedAudioParameter& P (const char* id) { return *proc.apvts.getParameter (fxParamId (id, slot)); }
    static int titleW (const juce::String& t)
    {
        return (int) std::ceil (juce::GlyphArrangement::getStringWidth (font (12.5f, true), t.toUpperCase())) + 4;
    }

    static juce::StringArray eqTypeNames() { return juce::StringArray { "Low Shelf", "High Shelf", "Low Pass", "High Pass", "Peak" }; }

    int eqTypeOf (int band) const
    {
        static const char* tid[4] = { ids::fxEqLowT, ids::fxEqM1T, ids::fxEqM2T, ids::fxEqHighT };
        if (auto* v = proc.apvts.getRawParameterValue (fxParamId (tid[juce::jlimit (0, 3, band)], slot)))
            return juce::jlimit (0, (int) eqtype::count - 1, (int) std::lround (v->load()));
        return eqtype::peak;
    }

    void setEqBand (int k)
    {
        eqBand = juce::jlimit (0, 3, k);
        eqView.setSelected (eqBand);
        updateEq();
    }

    // Shows the controls of the selected EQ band only: its type selector, frequency, Q and (not for Low Pass / High Pass) gain
    void updateEq()
    {
        if (kind != fxkind::eq) return;
        Knob* kf[4] = { &kEqLowF, &kEqM1F, &kEqM2F, &kEqHighF };
        Knob* kg[4] = { &kEqLowG, &kEqM1G, &kEqM2G, &kEqHighG };
        Knob* kq[4] = { &kEqLowQ, &kEqM1Q, &kEqM2Q, &kEqHighQ };
        Segmented* st[4] = { &segEqLowT, &segEqM1T, &segEqM2T, &segEqHighT };
        for (int i = 0; i < 4; ++i)
        {
            const int ty = eqTypeOf (i);
            const bool sel = i == eqBand, gain = ty == eqtype::lowShelf || ty == eqtype::highShelf || ty == eqtype::peak;
            st[i]->setVisible (sel);
            kf[i]->setVisible (sel);
            kq[i]->setVisible (sel);
            kg[i]->setVisible (sel && gain);
        }
        layoutContent();
        repaint();
    }

    void layoutContent()
    {
        const int w = getWidth(), h = getHeight();
        if (w <= 0 || h <= 0 || kind == fxkind::none) return;
        const int bodyTop = kHeaderH;
        const auto pl = makePlan (kind, w);
        const int gy = bodyTop + (pl.bodyH - pl.graphH) / 2;             // graph: centred in the body

        // knobs in a grid from pl.x0: the cell is as wide as the knob needs plus a little air; extra rows when the width is small
        auto placeKnobs = [&] (const std::vector<Knob*>& ks)
        {
            const int y0 = bodyTop + pl.topPad + kPadTop;       // top aligned, like the cards of the main tab
            int i = 0;
            for (auto* k : ks)
            {
                const int r = i / pl.cols, c = i % pl.cols;
                if (k != nullptr)     // nullptr = an empty cell
                    k->setTopLeftPosition (pl.x0 + c * pl.cell + (pl.cell - Knob::kWidth) / 2, y0 + r * (Knob::kHeight + kRowGap));
                ++i;
            }
        };
        const int hdrRight = w - 12;                 // the on / off switch is in the list on the left, not here

        if (kind == fxkind::dist)        // distortion: type selector and Auto Gain in the header, square curve, knobs
        {
            distView.setBounds (8, gy, pl.graphW, pl.graphH);
            placeKnobs ({ &kDrive, &kBody, &kWarm, &kTone, &kDistMix });
            swAg.setBounds (hdrRight - swAg.getIdealWidth(), 3, swAg.getIdealWidth(), 28);
            segType.setBounds (kTitleX + titleW ("DISTORTION") + 14, 3, 255, 28);
        }
        else if (kind == fxkind::phaser) // phaser: stage selector in the header, response graph, knobs
        {
            phView.setBounds (8, gy, pl.graphW, pl.graphH);
            placeKnobs ({ &kPhRate, &kPhDepth, &kPhCenter, &kPhFb, &kPhSpread, &kPhMix });
            segStages.setBounds (hdrRight - 168, 3, 168, 28);
        }
        else if (kind == fxkind::chorus) // vintage chorus: the two push buttons and the knobs
        {
            const int by = bodyTop + (pl.bodyH - ChorusButton::kSize) / 2;
            const int gap = 14, bx = 14;
            btnI.setBounds (bx, by, ChorusButton::kSize, ChorusButton::kSize);
            btnII.setBounds (bx + ChorusButton::kSize + gap, by, ChorusButton::kSize, ChorusButton::kSize);
            placeKnobs ({ &kChoMix, &kChoLevel, &kChoWidth });
        }
        else if (kind == fxkind::reverb) // reverb: decay curve + ducking graph, knobs (9 knobs wrap into two rows when needed)
        {
            revView.setBounds (8, gy, pl.graphW, pl.graphH);
            placeKnobs ({ &kRevLevel, &kSize, &kDecay, &kPre, &kDamp, &kLow, &kHigh, &kWidth, &kDuck });
        }
        else if (kind == fxkind::transient) // transient shaper: Auto Gain in the header, before / after graph, knobs
        {
            tsView.setBounds (8, gy, pl.graphW, pl.graphH);
            placeKnobs ({ &kTsAttack, &kTsSustain, &kTsSpeed, &kTsMix, &kTsOut });
            swAgTs.setBounds (hdrRight - swAgTs.getIdealWidth(), 3, swAgTs.getIdealWidth(), 28);
        }
        else if (kind == fxkind::delay)  // delay: echo graph with the ducking, knobs
        {
            delView.setBounds (8, gy, pl.graphW, pl.graphH);
            placeKnobs ({ &kDelTime, &kDelFb, &kDelLevel, &kDelDamp, &kDelLow, &kDelPing, &kDelDuck });
        }
        else if (kind == fxkind::eq)     // parametric EQ: response graph, knobs (low shelf, mid 1, mid 2, high shelf, output)
        {
            eqView.setBounds (8, gy, pl.graphW, pl.graphH);
            const int typeW = juce::jlimit (290, 380, w - kRightPad - pl.x0);
            for (auto* sg : { &segEqLowT, &segEqM1T, &segEqM2T, &segEqHighT })
                sg->setBounds (pl.x0, bodyTop + 8, typeW, 28);
            const int b = juce::jlimit (0, 3, eqBand), ty = eqTypeOf (b);
            Knob* kf[4] = { &kEqLowF, &kEqM1F, &kEqM2F, &kEqHighF };
            Knob* kg[4] = { &kEqLowG, &kEqM1G, &kEqM2G, &kEqHighG };
            Knob* kq[4] = { &kEqLowQ, &kEqM1Q, &kEqM2Q, &kEqHighQ };
            std::vector<Knob*> ks { kf[b] };
            if (ty == eqtype::lowShelf || ty == eqtype::highShelf || ty == eqtype::peak) ks.push_back (kg[b]);
            ks.push_back (kq[b]);
            ks.push_back (&kEqOut);
            placeKnobs (ks);
        }
        else if (kind == fxkind::flanger) // flanger: comb response graph, knobs
        {
            flView.setBounds (8, gy, pl.graphW, pl.graphH);
            placeKnobs ({ &kFlRate, &kFlDepth, &kFlDelay, &kFlFb, &kFlSpread, &kFlMix });
        }
        else if (kind == fxkind::ringmod) // ring modulator: carrier shape selector in the header, multiplier graph, knobs
        {
            rmView.setBounds (8, gy, pl.graphW, pl.graphH);
            placeKnobs ({ &kRmFreq, &kRmBias, &kRmSpread, &kRmMix });
            segRmWave.setBounds (kTitleX + titleW ("Ring Modulator") + 14, 3, 280, 28);
        }
        else if (kind == fxkind::compressor) // compressor: band view (crossovers and the gain of each band are set there), mode switch and Auto Gain in the header, knobs
        {
            cpBandView.setBounds (8, gy, kCpBandW, pl.graphH);
            const int sx = kTitleX + titleW ("Compressor") + 14;
            segCpMode.setBounds (sx, 3, 190, 28);
            swAgCp.setBounds (hdrRight - swAgCp.getIdealWidth(), 3, swAgCp.getIdealWidth(), 28);
            // the thresholds are the same for every band; the gain of each band is set in the graph
            placeKnobs ({ &kCpDn, &kCpUp, &kCpDepth, &kCpTime, &kCpIn, &kCpOut, &kCpMix });
        }
        else if (kind == fxkind::stereo) // stereo imager: Mid / Side field with level bars, knobs
        {
            siView.setBounds (8, gy, pl.graphW, pl.graphH);
            placeKnobs ({ &kSiWidth, &kSiMid, &kSiSide, &kSiBass, &kSiBal, &kSiOut, &kSiMix });
        }
    }

    OtoProcessor& proc;
    int slot;
    int kind = fxkind::none;
    bool isSel = false;

    Knob kDrive, kBody, kWarm, kTone, kDistMix;
    Knob kPhRate, kPhDepth, kPhCenter, kPhFb, kPhSpread, kPhMix;
    Knob kChoMix, kChoLevel, kChoWidth;
    Knob kRevLevel, kSize, kDecay, kPre, kDamp, kLow, kHigh, kWidth, kDuck;
    Knob kDelTime, kDelFb, kDelLevel, kDelDamp, kDelLow, kDelPing, kDelDuck;
    Knob kTsAttack, kTsSustain, kTsSpeed, kTsMix, kTsOut;
    Knob kEqLowF, kEqLowG, kEqLowQ, kEqM1F, kEqM1G, kEqM1Q, kEqM2F, kEqM2G, kEqM2Q, kEqHighF, kEqHighG, kEqHighQ, kEqOut;
    Knob kFlRate, kFlDepth, kFlDelay, kFlFb, kFlSpread, kFlMix;
    Knob kRmFreq, kRmBias, kRmSpread, kRmMix;
    Knob kCpDepth, kCpTime, kCpIn, kCpOut, kCpMix, kCpDn, kCpUp;   // thresholds: the same for every band
    Knob kSiWidth, kSiMid, kSiSide, kSiBass, kSiBal, kSiOut, kSiMix;
    ToggleSwitch swAg, swAgTs, swAgCp;
    ChorusButton btnI, btnII;
    Segmented segType, segStages;
    Segmented segEqLowT, segEqM1T, segEqM2T, segEqHighT;   // type of each EQ band (only the selected band shows its selector)
    Segmented segRmWave;
    Segmented segCpMode;       // Multiband / Single
    DistView distView;
    PhaserView phView;
    ReverbView revView;
    DelayView delView;
    TransientView tsView;
    EqView eqView;
    FlangerView flView;
    RingModView rmView;
    CompBandView cpBandView;
    StereoImagerView siView;
    std::array<std::vector<juce::Component*>, fxkind::count> groups;
    int eqBand = 0;                                                         // EQ band shown (0 Low, 1 Mid 1, 2 Mid 2, 3 High)
    std::vector<std::unique_ptr<juce::ParameterAttachment>> eqTypeAtts;   // a type change re-lays out the knobs
};

// ------------------------- the list of inserts: the effects in the order they run, top to bottom -------------------------
// One row per inserted effect, packed from the top. Click a row to edit that effect (shown on the right), drag a row up or down to
// change the order, the switch turns the effect on / off, the cross removes it, right click opens a context menu. Below the last
// row a bar adds the next effect. The rows move with the springs of the other controls: they glide to their places, the selection
// slides in and the other rows make room for the one that is dragged. The list scrolls (mouse wheel, bar at the right edge, or
// dragging a row to the top / bottom edge) when the rows do not fit.
class FxRack : public AnimatedBase
{
public:
    std::function<void (int)> onSelect;                       // row i was clicked / dragged / used for the menu
    std::function<void (int)> onJump;                         // row i was clicked (not dragged): the stack scrolls to that effect
    std::function<void (int, int)> onMove;                    // row from -> place to
    std::function<void (int)> onRemove;
    std::function<void (int)> onPower;
    std::function<void (int, juce::Point<int>)> onContext;    // right click on row i (position inside this component)
    std::function<void (juce::Point<int>)> onAdd;             // click on the Add bar (position inside this component)

    static constexpr int kScrollW = 14;                       // width of the strip at the right edge that grabs the scroll bar

    FxRack()
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        for (auto& s : powGrow) s.snap (1.f);
    }

    void setState (const std::vector<int>& newKinds, int newSelected)
    {
        const int oldCount = (int) kinds.size();
        kinds = newKinds;
        const int n = (int) kinds.size();
        selected = n > 0 ? juce::jlimit (0, n - 1, newSelected) : 0;
        if (firstState && getHeight() > 0) { firstState = false; snapAll(); repaint(); return; }
        for (int i = oldCount; i < n; ++i)
        {
            yS[(size_t) i].snap (targetY (i));
            grow[(size_t) i].snap (0.f);
            selMix[(size_t) i].snap (0.f);
        }
        if (n > oldCount && ! firstState) scrollTarget = maxScroll();       // show the new row
        wake();
    }
    void setOn (int i, bool v)
    {
        if (i < 0 || i >= kMaxFx || on[(size_t) i] == v) return;
        on[(size_t) i] = v;
        wake();
    }
    void sizeChanged() { if (! firstState) wake(); }
    void scrollBy (float dy) { scrollTarget = juce::jlimit (0.f, maxScroll(), scrollTarget + dy); wake(); }

    // the owner moves / removes a row itself (menu): the rows glide instead of jumping
    void prepareMove (int from, int to) { permuteMove (from, to, yS[(size_t) from].x); }
    void prepareRemove (int i)
    {
        for (int k = i; k + 1 < kMaxFx; ++k)
        {
            yS[(size_t) k] = yS[(size_t) k + 1]; selMix[(size_t) k] = selMix[(size_t) k + 1];
            onMix[(size_t) k] = onMix[(size_t) k + 1]; on[(size_t) k] = on[(size_t) k + 1];
            powGrow[(size_t) k] = powGrow[(size_t) k + 1];
        }
        wake();
    }

    void paint (juce::Graphics& g) override
    {
        const auto& P = pal();
        const int n = (int) kinds.size();

        auto drawRow = [&] (int i, bool lifted)
        {
            const float vis = juce::jlimit (0.f, 1.f, grow[(size_t) i].x);
            if (vis < 0.01f) return;
            const auto r = rowRect (i);
            if (r.getBottom() < 0.f || r.getY() > (float) getHeight()) return;
            const float om = juce::jlimit (0.f, 1.f, onMix[(size_t) i].x);
            const float sm = juce::jlimit (0.f, 1.f, selMix[(size_t) i].x);
            const float hv = hoverMix[(size_t) i];

            if (lifted)
            {
                g.setColour (juce::Colours::black.withAlpha (0.30f));
                g.fillRoundedRectangle (r.translated (0.f, 3.f).expanded (1.f), r.getHeight() * 0.5f);
            }
            g.setColour (P.containerHigh.interpolatedWith (P.primaryContainer, sm).interpolatedWith (P.onSurface, 0.05f * hv * (1.f - sm))
                                        .withMultipliedAlpha (vis));
            g.fillRoundedRectangle (r, r.getHeight() * 0.5f);

            const float textA = vis * (0.5f + 0.5f * om);
            const auto textCol = P.onSurfaceVariant.interpolatedWith (P.onPrimaryContainer, sm);

            // grip
            g.setColour (textCol.withMultipliedAlpha (vis * (0.45f + 0.3f * hv)));
            for (int cx = 0; cx < 2; ++cx)
                for (int cy = 0; cy < 3; ++cy)
                    g.fillEllipse (r.getX() + 14.f + (float) cx * 5.f - 1.5f, r.getCentreY() + ((float) cy - 1.f) * 5.5f - 1.5f, 3.f, 3.f);

            // name
            g.setColour (textCol.withMultipliedAlpha (textA));
            g.setFont (font (12.f, true));
            const auto pw = powerRect (r);
            g.drawText (RackNames::name (kinds[(size_t) i]).toUpperCase(), juce::Rectangle<float> (r.getX() + 32.f, r.getY(), pw.getX() - r.getX() - 38.f, r.getHeight()),
                        juce::Justification::centredLeft, true);

            // power switch: the same switch as on the Main panel
            ToggleSwitch::drawSwitch (g, pw, om, powGrow[(size_t) i].x, vis);

            // remove cross
            {
                const auto c = crossRect (r).getCentre();
                const float hx = (hoverUnit == i && hoverPart == 2) ? 1.f : 0.f;
                if (hx > 0.f)
                {
                    g.setColour (textCol.withAlpha (0.16f * vis));
                    g.fillEllipse (c.x - 10.f, c.y - 10.f, 20.f, 20.f);
                }
                g.setColour (textCol.withMultipliedAlpha (vis * (0.6f + 0.4f * hx)));
                juce::Path x;
                x.startNewSubPath (c.x - 3.6f, c.y - 3.6f); x.lineTo (c.x + 3.6f, c.y + 3.6f);
                x.startNewSubPath (c.x - 3.6f, c.y + 3.6f); x.lineTo (c.x + 3.6f, c.y - 3.6f);
                g.strokePath (x, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
        };

        for (int i = 0; i < n; ++i)
            if (i != dragFrom) drawRow (i, false);
        if (dragFrom >= 0 && dragFrom < n) drawRow (dragFrom, true);

        // Add bar
        {
            const float vis = juce::jlimit (0.f, 1.f, addGrow.x);
            const auto r = juce::Rectangle<float> (0.f, addY.x - scrollS.x, (float) getWidth(), kRowH);
            if (vis >= 0.01f && r.getBottom() > 0.f && r.getY() < (float) getHeight())
            {
                const float hm = addHover;
                g.saveState();
                g.addTransform (juce::AffineTransform::scale (addPress.x, addPress.x, r.getCentreX(), r.getCentreY()));
                const float rad = r.getHeight() * 0.5f;
                g.setColour (P.container.interpolatedWith (P.primaryContainer, hm).withMultipliedAlpha (vis));
                g.fillRoundedRectangle (r, rad);
                g.setColour (P.outline.withMultipliedAlpha (vis * (1.f - hm)));
                {
                    juce::Path outline;
                    outline.addRoundedRectangle (r.reduced (0.5f), rad - 0.5f);
                    const float dashes[] = { 5.f, 4.f };
                    juce::Path dashed;
                    juce::PathStrokeType (1.2f).createDashedStroke (dashed, outline, dashes, 2);
                    g.fillPath (dashed);
                }
                const auto font13 = font (13.f, true);
                const juce::String label = "Add";
                const float textW = juce::GlyphArrangement::getStringWidth (font13, label);
                const float iconW = 14.f, gap = 8.f;
                const float x0 = r.getCentreX() - (iconW + gap + textW) * 0.5f;
                const auto ic = juce::Point<float> (x0 + iconW * 0.5f, r.getCentreY());
                g.setColour (P.onSurfaceVariant.interpolatedWith (P.onPrimaryContainer, hm).withMultipliedAlpha (vis));
                for (int k = 0; k < 2; ++k)
                {
                    const float a = plusRot.x + (float) k * juce::MathConstants<float>::halfPi;
                    const float dx = std::cos (a) * 6.f, dy = std::sin (a) * 6.f;
                    juce::Path arm;
                    arm.startNewSubPath (ic.x - dx, ic.y - dy);
                    arm.lineTo (ic.x + dx, ic.y + dy);
                    g.strokePath (arm, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                }
                g.setFont (font13);
                g.drawText (label, juce::Rectangle<float> (x0 + iconW + gap, r.getY(), textW + 4.f, r.getHeight()), juce::Justification::centredLeft);
                g.restoreState();
            }
        }

        // scroll bar
        if (maxScroll() > 0.5f)
        {
            const auto t = thumbRect();
            g.setColour (P.onSurfaceVariant.withAlpha (scrollDrag ? 0.55f : (hoverBar ? 0.42f : 0.26f)));
            g.fillRoundedRectangle (t, t.getWidth() * 0.5f);
        }
    }

    // only the rows, the Add bar and the scroll bar take the mouse
    bool hitTest (int x, int y) override
    {
        if (dragFrom >= 0 || scrollDrag) return true;
        const juce::Point<float> p ((float) x, (float) y);
        return rowAt (p) >= 0 || addContains (p) || barContains (p);
    }

    // the mouse wheel over the list scrolls the list only (the stack on the right has its own scrolling)
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w) override { scrollBy (-w.deltaY * 260.f); }

    void mouseMove (const juce::MouseEvent& e) override { updateHover (e.position); }
    void mouseExit (const juce::MouseEvent&) override
    {
        if (dragFrom < 0 && ! scrollDrag) { pressed = -1; hoverUnit = -1; hoverPart = 0; hoverAdd = false; hoverBar = false; wake(); }
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        const int n = (int) kinds.size();
        if (barContains (e.position) && ! e.mods.isPopupMenu()) { scrollDrag = true; dragScrollTo (e.position.y); return; }
        const int i = rowAt (e.position);
        if (i < 0)
        {
            if (addContains (e.position) && ! e.mods.isPopupMenu()) { pressedAdd = true; wake(); }
            return;
        }
        if (e.mods.isPopupMenu())
        {
            if (i < n && onContext) onContext (i, e.getPosition());
            return;
        }
        pressed = i;
        pressedPart = partAt (i, e.position);
        downY = e.position.y;
        grabOffset = e.position.y - rowRect (i).getY();
        wake();
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (scrollDrag) { dragScrollTo (e.position.y); return; }
        const int n = (int) kinds.size();
        if (pressed < 0 || pressed >= n || pressedPart != 0) return;
        if (dragFrom < 0)
        {
            if (std::abs (e.position.y - downY) < 6.f) return;
            dragFrom = pressed;
            dragTarget = pressed;
            if (onSelect) onSelect (pressed);
        }
        pointerY = e.position.y;
        updateDragTarget();
        wake();
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (scrollDrag) { scrollDrag = false; wake(); return; }
        const int was = pressed, part = pressedPart;
        const bool wasAdd = pressedAdd;
        pressed = -1; pressedPart = 0; pressedAdd = false;
        const int n = (int) kinds.size();
        if (dragFrom >= 0)
        {
            const int from = dragFrom, to = dragTarget;
            const float visualY = draggedY();
            dragFrom = -1;
            if (from != to && from < n)
            {
                permuteMove (from, to, visualY);
                if (onMove) onMove (from, to);
            }
            else if (from < n) yS[(size_t) from].x = visualY;       // dropped on its own place: glides back
            wake();
            return;
        }
        wake();
        if (e.mods.isPopupMenu()) return;
        if (wasAdd) { if (addContains (e.position) && onAdd) { ++turns; onAdd (e.getPosition()); } return; }
        if (was < 0 || was >= n || rowAt (e.position) != was || partAt (was, e.position) != part) return;
        if (part == 1) { if (onPower) onPower (was); }
        else if (part == 2) { prepareRemove (was); if (onRemove) onRemove (was); }
        else
        {
            if (onSelect) onSelect (was);
            if (onJump) onJump (was);
        }
    }

private:
    static constexpr float kGap = 4.f, kRowH = 40.f;

    struct RackNames
    {
        static juce::String name (int kind)
        {
            static const char* names[] = { "", "Distortion", "Phaser", "Vintage Chorus", "Reverb", "Delay", "Transient Shaper", "Parametric EQ", "Flanger", "Ring Modulator", "Compressor", "Stereo Imager" };
            return names[juce::jlimit (0, (int) fxkind::count - 1, kind)];
        }
    };

    float viewH() const { return (float) getHeight(); }
    float contentH() const
    {
        const int n = (int) kinds.size();
        const int rowsN = n + (n < kMaxFx ? 1 : 0);
        return juce::jmax (0.f, (float) rowsN * (kRowH + kGap) - kGap);
    }
    float maxScroll() const { return juce::jmax (0.f, contentH() - viewH()); }

    juce::Rectangle<float> rowRect (int i) const
    {
        const float y = ((i == dragFrom && dragFrom >= 0) ? draggedY() : yS[(size_t) i].x) - scrollS.x;
        return { 0.f, y, (float) getWidth(), kRowH };
    }

    // order of the rows while one is dragged: it sits at its target place
    std::vector<int> order() const
    {
        std::vector<int> o;
        const int n = (int) kinds.size();
        for (int i = 0; i < n; ++i) if (i != dragFrom) o.push_back (i);
        if (dragFrom >= 0 && dragFrom < n) o.insert (o.begin() + juce::jlimit (0, (int) o.size(), dragTarget), dragFrom);
        else { o.clear(); for (int i = 0; i < n; ++i) o.push_back (i); }
        return o;
    }
    float targetY (int unit) const      // content coordinates (scrolling not included)
    {
        float y = 0.f;
        for (int id : order())
        {
            if (id == unit) return y;
            y += kRowH + kGap;
        }
        return y;
    }
    float targetAddY() const { return (float) kinds.size() * (kRowH + kGap); }
    float draggedY() const              // content coordinates
    {
        return juce::jlimit (0.f, juce::jmax (0.f, contentH() - kRowH), pointerY - grabOffset + scrollS.x);
    }
    void updateDragTarget()             // place of the dragged row: counts the other rows that are above its centre
    {
        const int n = (int) kinds.size();
        const float centre = draggedY() + kRowH * 0.5f;
        int t = 0;
        for (int i = 0; i < n; ++i)
        {
            if (i == dragFrom) continue;
            if ((float) (t) * (kRowH + kGap) + kRowH * 0.5f < centre) ++t;
        }
        dragTarget = juce::jlimit (0, juce::jmax (0, n - 1), t);
    }

    juce::Rectangle<float> crossRect (juce::Rectangle<float> r) const
    {
        return { r.getRight() - 12.f - 22.f, r.getY() + (kRowH - 22.f) * 0.5f, 22.f, 22.f };
    }
    juce::Rectangle<float> powerRect (juce::Rectangle<float> r) const
    {
        return { crossRect (r).getX() - 6.f - (float) ToggleSwitch::kTrackW, r.getY() + (kRowH - (float) ToggleSwitch::kTrackH) * 0.5f,
                 (float) ToggleSwitch::kTrackW, (float) ToggleSwitch::kTrackH };
    }
    juce::Rectangle<float> thumbRect() const
    {
        const float h = viewH(), total = contentH();
        const float th = juce::jmax (36.f, h * h / juce::jmax (h, total));
        const float ms = maxScroll();
        const float y = ms > 0.f ? juce::jlimit (0.f, 1.f, scrollS.x / ms) * (h - th) : 0.f;
        return { (float) getWidth() - 7.f, y + 2.f, 4.f, th - 4.f };
    }
    bool barContains (juce::Point<float> p) const { return maxScroll() > 0.5f && p.x >= (float) getWidth() - (float) kScrollW; }
    void dragScrollTo (float y)
    {
        const float h = viewH(), th = thumbRect().getHeight() + 4.f;
        const float f = juce::jlimit (0.f, 1.f, (y - th * 0.5f) / juce::jmax (1.f, h - th));
        scrollTarget = f * maxScroll();
        wake();
    }

    // hit areas follow the current (moving) rectangles
    int rowAt (juce::Point<float> p) const
    {
        const int n = (int) kinds.size();
        for (int i = 0; i < n; ++i)
            if (rowRect (i).contains (p)) return i;
        return -1;
    }
    int partAt (int i, juce::Point<float> p) const     // 0 row, 1 power switch, 2 cross
    {
        const auto r = rowRect (i);
        if (crossRect (r).expanded (3.f).contains (p)) return 2;
        if (powerRect (r).expanded (4.f).contains (p)) return 1;
        return 0;
    }
    bool addContains (juce::Point<float> p) const
    {
        if ((int) kinds.size() >= kMaxFx) return false;
        return juce::Rectangle<float> (0.f, addY.x - scrollS.x, (float) getWidth(), kRowH).contains (p);
    }
    void updateHover (juce::Point<float> p)
    {
        const int i = rowAt (p);
        const int part = i >= 0 ? partAt (i, p) : 0;
        const bool add = i < 0 && addContains (p);
        const bool bar = barContains (p);
        if (i == hoverUnit && part == hoverPart && add == hoverAdd && bar == hoverBar) return;
        if (add && ! hoverAdd) ++turns;                      // the plus icon spins a quarter turn when the pointer arrives
        hoverUnit = i; hoverPart = part; hoverAdd = add; hoverBar = bar;
        wake();
    }

    // row "from" moved to place "to": every row keeps its own springs, so nothing jumps
    void permuteMove (int from, int to, float fromY)
    {
        if (from == to) return;
        auto ys = yS; auto ss = selMix; auto os = onMix; auto gs = grow; auto hs = hoverMix; auto ons = on; auto pgs = powGrow;
        Spring my = ys[(size_t) from]; my.x = fromY;
        const Spring ms = ss[(size_t) from], mo = os[(size_t) from], mg = gs[(size_t) from], mpg = pgs[(size_t) from];
        const float mh = hs[(size_t) from]; const bool mon = ons[(size_t) from];
        auto shift = [&] (int dst, int src)
        {
            ys[(size_t) dst] = ys[(size_t) src]; ss[(size_t) dst] = ss[(size_t) src]; os[(size_t) dst] = os[(size_t) src];
            gs[(size_t) dst] = gs[(size_t) src]; hs[(size_t) dst] = hs[(size_t) src]; ons[(size_t) dst] = ons[(size_t) src];
            pgs[(size_t) dst] = pgs[(size_t) src];
        };
        if (from < to) for (int k = from; k < to; ++k) shift (k, k + 1);
        else           for (int k = from; k > to; --k) shift (k, k - 1);
        ys[(size_t) to] = my; ss[(size_t) to] = ms; os[(size_t) to] = mo; gs[(size_t) to] = mg; hs[(size_t) to] = mh; ons[(size_t) to] = mon; pgs[(size_t) to] = mpg;
        yS = ys; selMix = ss; onMix = os; grow = gs; hoverMix = hs; on = ons; powGrow = pgs;
        wake();
    }

    void snapAll()
    {
        const int n = (int) kinds.size();
        for (int i = 0; i < kMaxFx; ++i)
        {
            selMix[(size_t) i].snap (i == selected && i < n ? 1.f : 0.f);
            grow[(size_t) i].snap (i < n ? 1.f : 0.f);
            onMix[(size_t) i].snap (on[(size_t) i] ? 1.f : 0.f);
            powGrow[(size_t) i].snap (1.f);
            yS[(size_t) i].snap (i < n ? targetY (i) : 0.f);
        }
        addY.snap (targetAddY());
        addGrow.snap (n < kMaxFx ? 1.f : 0.f);
        plusRot.snap ((float) turns * juce::MathConstants<float>::halfPi);
        addPress.snap (1.f);
        scrollTarget = juce::jlimit (0.f, maxScroll(), scrollTarget);
        scrollS.snap (scrollTarget);
    }

    bool stepAnimation (float dt) override
    {
        bool busy = false;
        auto run = [&] (Spring& s, float target, float k, float c) { s.step (target, k, c, dt); busy |= ! s.settled (target); };
        const int n = (int) kinds.size();

        for (int i = 0; i < kMaxFx; ++i)
        {
            run (selMix[(size_t) i], (i == selected && i < n) ? 1.f : 0.f, 380.f, 26.f);
            run (grow[(size_t) i], i < n ? 1.f : 0.f, 300.f, 20.f);
            run (onMix[(size_t) i], on[(size_t) i] ? 1.f : 0.f, 300.f, 22.f);
            {   // the thumb of the switch grows on hover / press, like the switches of the Main panel
                const bool overPower = hoverUnit == i && hoverPart == 1;
                const bool downPower = pressed == i && pressedPart == 1;
                run (powGrow[(size_t) i], anim (downPower ? 1.3f : (overPower ? 1.18f : 1.f)), 300.f, 16.f);
            }
            if (i < n && i != dragFrom) run (yS[(size_t) i], targetY (i), 420.f, 26.f);
            const float th = hoverUnit == i ? 1.f : 0.f;
            auto& hm = hoverMix[(size_t) i];
            if (animationsEnabled()) hm += (th - hm) * 0.18f; else hm = th;
            if (std::abs (hm - th) > 0.004f) busy = true; else hm = th;
        }
        run (addY, targetAddY(), 420.f, 26.f);
        run (addGrow, n < kMaxFx ? 1.f : 0.f, 300.f, 20.f);
        run (plusRot, (float) turns * juce::MathConstants<float>::halfPi, 220.f, 13.f);
        run (addPress, anim (pressedAdd ? 0.97f : 1.f), 300.f, 16.f);
        {
            const float th = hoverAdd ? 1.f : 0.f;
            if (animationsEnabled()) addHover += (th - addHover) * 0.18f; else addHover = th;
            if (std::abs (addHover - th) > 0.004f) busy = true; else addHover = th;
        }

        // a dragged row near the top / bottom edge scrolls the list
        if (dragFrom >= 0)
        {
            if (pointerY < 30.f) scrollTarget -= 4.f;
            else if (pointerY > viewH() - 30.f) scrollTarget += 4.f;
            updateDragTarget();
        }
        scrollTarget = juce::jlimit (0.f, maxScroll(), scrollTarget);
        if (dragFrom >= 0) scrollS.snap (scrollTarget);
        else run (scrollS, scrollTarget, 300.f, 34.f);

        repaint();
        return busy || dragFrom >= 0;
    }

    std::vector<int> kinds;
    int selected = 0, pressed = -1, pressedPart = 0, hoverUnit = -1, hoverPart = 0, turns = 0, dragFrom = -1, dragTarget = 0;
    bool firstState = true, hoverAdd = false, pressedAdd = false, hoverBar = false, scrollDrag = false;
    float downY = 0.f, pointerY = 0.f, grabOffset = 0.f, addHover = 0.f, scrollTarget = 0.f;
    Spring addY, addGrow, plusRot, addPress, scrollS;
    std::array<Spring, kMaxFx> yS, selMix, onMix, grow, powGrow;
    std::array<float, kMaxFx> hoverMix {};
    std::array<bool, kMaxFx> on {};
};

// ------------------------- the stack: every inserted effect with its settings, top to bottom -------------------------
// Keeps the vertical positions of the units (they glide to their places when the order changes), the scrolling (spring) and
// the slim scroll bar at the right edge. It lies over the units; only the scroll bar takes the mouse.
class FxStack : public AnimatedBase
{
public:
    std::function<void()> onLayout;                           // the units moved: the owner places the unit components

    static constexpr int kScrollW = 14;                       // width of the strip at the right edge that grabs the scroll bar

    void setState (const std::vector<int>& newKinds)
    {
        const int oldCount = (int) kinds.size();
        kinds = newKinds;
        const int n = (int) kinds.size();
        if (firstState && getHeight() > 0)
        {
            firstState = false;
            for (int i = 0; i < kMaxFx; ++i) yS[(size_t) i].snap (i < n ? targetY (i) : 0.f);
            scrollTarget = juce::jlimit (0.f, maxScroll(), scrollTarget);
            scrollS.snap (scrollTarget);
            repaint();
            return;
        }
        for (int i = oldCount; i < n; ++i) yS[(size_t) i].snap (targetY (i));
        if (n > oldCount && ! firstState) scrollTarget = maxScroll();       // show the new unit
        wake();
    }
    void sizeChanged()      // the unit heights depend on the width: jump to the new places instead of gliding
    {
        if (firstState) return;
        const int n = (int) kinds.size();
        for (int i = 0; i < n; ++i) yS[(size_t) i].snap (targetY (i));
        scrollTarget = juce::jlimit (0.f, maxScroll(), scrollTarget);
        scrollS.snap (scrollTarget);
        wake();
    }
    void scrollBy (float dy) { scrollTarget = juce::jlimit (0.f, maxScroll(), scrollTarget + dy); wake(); }
    void scrollToUnit (int i)          // scroll so that unit i starts at the top of the view
    {
        if (i < 0 || i >= (int) kinds.size()) return;
        scrollTarget = juce::jlimit (0.f, maxScroll(), targetY (i));
        wake();
    }
    void reveal (int i)                // scroll so that unit i is visible
    {
        if (i < 0 || i >= (int) kinds.size()) return;
        const float y = targetY (i), h = (float) FxCard::unitHeight (kinds[(size_t) i], getWidth());
        if (y < scrollTarget) scrollTarget = y;
        else if (y + h > scrollTarget + viewH()) scrollTarget = y + h - viewH();
        scrollTarget = juce::jlimit (0.f, maxScroll(), scrollTarget);
        wake();
    }

    // the owner moves / removes a unit: the units glide instead of jumping
    void prepareMove (int from, int to)
    {
        if (from == to) return;
        auto ys = yS;
        const Spring moved = ys[(size_t) from];
        if (from < to) for (int k = from; k < to; ++k) ys[(size_t) k] = ys[(size_t) k + 1];
        else           for (int k = from; k > to; --k) ys[(size_t) k] = ys[(size_t) k - 1];
        ys[(size_t) to] = moved;
        yS = ys;
        wake();
    }
    void prepareRemove (int i)
    {
        for (int k = i; k + 1 < kMaxFx; ++k) yS[(size_t) k] = yS[(size_t) k + 1];
        wake();
    }

    // unit rectangle in this component's coordinates (scrolling included)
    juce::Rectangle<int> unitRect (int i) const
    {
        if (i < 0 || i >= (int) kinds.size()) return {};
        return { 0, (int) std::lround (yS[(size_t) i].x - scrollS.x), getWidth(), FxCard::unitHeight (kinds[(size_t) i], getWidth()) };
    }

    void paint (juce::Graphics& g) override
    {
        if (maxScroll() <= 0.5f) return;
        const auto t = thumbRect();
        g.setColour (pal().onSurfaceVariant.withAlpha (scrollDrag ? 0.55f : (hoverBar ? 0.42f : 0.26f)));
        g.fillRoundedRectangle (t, t.getWidth() * 0.5f);
    }

    bool hitTest (int x, int) override { return scrollDrag || (maxScroll() > 0.5f && x >= getWidth() - kScrollW); }
    void mouseMove (const juce::MouseEvent& e) override { setHoverBar (e.position.x >= (float) getWidth() - (float) kScrollW); }
    void mouseExit (const juce::MouseEvent&) override { if (! scrollDrag) setHoverBar (false); }
    void mouseDown (const juce::MouseEvent& e) override { scrollDrag = true; dragScrollTo (e.position.y); }
    void mouseDrag (const juce::MouseEvent& e) override { if (scrollDrag) dragScrollTo (e.position.y); }
    void mouseUp (const juce::MouseEvent&) override { scrollDrag = false; wake(); }

private:
    static constexpr float kGap = 6.f;

    float viewH() const { return (float) getHeight(); }
    float contentH() const
    {
        float h = 0.f;
        for (int k : kinds) h += (float) FxCard::unitHeight (k, getWidth()) + kGap;
        return juce::jmax (0.f, h - kGap);
    }
    float maxScroll() const { return juce::jmax (0.f, contentH() - viewH()); }
    float targetY (int unit) const
    {
        float y = 0.f;
        for (int i = 0; i < unit && i < (int) kinds.size(); ++i) y += (float) FxCard::unitHeight (kinds[(size_t) i], getWidth()) + kGap;
        return y;
    }
    juce::Rectangle<float> thumbRect() const
    {
        const float h = viewH(), total = contentH();
        const float th = juce::jmax (36.f, h * h / juce::jmax (h, total));
        const float ms = maxScroll();
        const float y = ms > 0.f ? juce::jlimit (0.f, 1.f, scrollS.x / ms) * (h - th) : 0.f;
        return { (float) getWidth() - 7.f, y + 2.f, 4.f, th - 4.f };
    }
    void dragScrollTo (float y)
    {
        const float h = viewH(), th = thumbRect().getHeight() + 4.f;
        const float f = juce::jlimit (0.f, 1.f, (y - th * 0.5f) / juce::jmax (1.f, h - th));
        scrollTarget = f * maxScroll();
        wake();
    }
    void setHoverBar (bool b) { if (b != hoverBar) { hoverBar = b; wake(); } }

    bool stepAnimation (float dt) override
    {
        bool busy = false;
        auto run = [&] (Spring& s, float target, float k, float c) { s.step (target, k, c, dt); busy |= ! s.settled (target); };
        const int n = (int) kinds.size();
        for (int i = 0; i < n; ++i) run (yS[(size_t) i], targetY (i), 420.f, 26.f);
        scrollTarget = juce::jlimit (0.f, maxScroll(), scrollTarget);
        run (scrollS, scrollTarget, 300.f, 34.f);
        if (onLayout) onLayout();
        repaint();
        return busy;
    }

    std::vector<int> kinds;
    bool firstState = true, hoverBar = false, scrollDrag = false;
    float scrollTarget = 0.f;
    Spring scrollS;
    std::array<Spring, kMaxFx> yS;
};

// ------------------------- the FX page -------------------------
// Covers the whole canvas (same coordinates as OscPage). Global effects: they apply to the sum of all OSCs.
// Left: the effects that are inserted, in the order they run (top to bottom), where the order can be changed and effects can be
// added and removed. Right: the settings of every inserted effect, one below the other in the same order; the stack scrolls
// (mouse wheel, slim bar at the right edge). Up to kMaxFx inserts (see OTO_MAX_FX); the same effect can be inserted several times.
class FxPage : public juce::Component
{
public:
    std::function<void (juce::Point<int>)> onWsContext;           // right-click on the Wave Shaper curve (canvas coordinates)
    std::function<void (int)> onWsEdit;                           // click on the small Wave Shaper graph of insert i: open the big editor
    std::function<void (juce::Point<int>)> onAddMenu;             // Add pressed (canvas coordinates)
    std::function<void (int, juce::Point<int>)> onChipMenu;       // right-click on row i (canvas coordinates)

    explicit FxPage (OtoProcessor& p) : proc (p)
    {
        setInterceptsMouseClicks (false, true);
        addAndMakeVisible (rack);
        view.setInterceptsMouseClicks (false, true);
        addAndMakeVisible (view);          // clips the stack: units that scroll out of the area are cut off
        view.addAndMakeVisible (stack);    // last: the scroll bar is drawn over the units

        stack.onLayout = [this] { placeCards(); };
        rack.onSelect = [this] (int i) { selected = i; tick(); };    // selecting (also while dragging a row) does not scroll the stack
        rack.onJump = [this] (int i) { stack.scrollToUnit (i); };    // a click on a row takes the stack to that effect
        rack.onMove = [this] (int from, int to) { stack.prepareMove (from, to); proc.moveFx (from, to); selected = to; tick(); };
        rack.onRemove = [this] (int i) { stack.prepareRemove (i); proc.removeFx (i); selected = juce::jmax (0, juce::jmin (i, proc.getFxCount() - 1)); tick(); };
        rack.onPower = [this] (int i) { togglePower (i); };
        rack.onAdd = [this] (juce::Point<int> pt) { if (onAddMenu) onAddMenu (getLocalPoint (&rack, pt)); };
        rack.onContext = [this] (int i, juce::Point<int> pt)
        {
            selected = i; tick();
            if (onChipMenu) onChipMenu (i, getLocalPoint (&rack, pt));
        };
    }

    int getSelected() const noexcept { return selected; }
    void applyWsPreset (int id) { if (selected >= 0 && selected < kMaxFx && cards[(size_t) selected] != nullptr) cards[(size_t) selected]->applyWsPreset (id); }

    // menu actions
    void addFx (int kind)
    {
        const int slot = proc.addFx (kind);
        if (slot < 0) return;
        selected = slot;
        tick();
    }
    void removeFx (int i)
    {
        if (i < 0 || i >= proc.getFxCount()) return;
        rack.prepareRemove (i);
        stack.prepareRemove (i);
        proc.removeFx (i);
        selected = juce::jmax (0, juce::jmin (i, proc.getFxCount() - 1));
        tick();
    }
    void moveFx (int from, int to)
    {
        if (from == to || to < 0 || to >= proc.getFxCount()) return;
        rack.prepareMove (from, to);
        stack.prepareMove (from, to);
        proc.moveFx (from, to);
        selected = to;
        tick();
    }
    int getCount() const { return proc.getFxCount(); }

    // copy / paste / duplicate of inserts. Paste and Duplicate put the new insert right below the given one.
    bool copyFx (int i)
    {
        if (i < 0 || i >= proc.getFxCount()) return false;
        proc.copyFx (i);
        return true;
    }
    int pasteFx()
    {
        const int after = selected;
        return placeNew (proc.pasteFx(), after);
    }
    int duplicateFx (int i)
    {
        if (i < 0 || i >= proc.getFxCount()) return -1;
        return placeNew (proc.duplicateFx (i), i);
    }
    bool hasClipboard() const noexcept { return proc.hasFxClipboard(); }

    // Over the insert list (left) the wheel scrolls the list, everywhere else it scrolls the stack (right): two independent scrolls.
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        wheelAt (e.getEventRelativeTo (this).getPosition(), w.deltaY);
    }
    // posInPage: where the pointer is, in the coordinates of this page
    void wheelAt (juce::Point<int> posInPage, float deltaY)
    {
        if (listArea.contains (posInPage)) rack.scrollBy (-deltaY * 260.f);
        else                               scrollWheel (deltaY);
    }
    void scrollWheel (float deltaY) { stack.scrollBy (-deltaY * 260.f); }

    // Called by the editor timer while this page is shown
    void tick()
    {
        const int n = proc.getFxCount();
        selected = n > 0 ? juce::jlimit (0, n - 1, selected) : 0;
        std::vector<int> kinds;
        for (int i = 0; i < n; ++i) kinds.push_back (proc.getFxKind (i));
        rack.setState (kinds, selected);
        stack.setState (kinds);
        for (int i = 0; i < kMaxFx; ++i)
        {
            rack.setOn (i, i < n && isOn (i));
            if (i < n)
            {
                auto& c = card (i);
                c.setKind (proc.getFxKind (i));
                c.setSelectedFlag (n > 1 && i == selected);
            }
            else if (cards[(size_t) i] != nullptr)
            {
                cards[(size_t) i]->setKind (fxkind::none);
                cards[(size_t) i]->setSelectedFlag (false);
            }
        }
        placeCards();
        for (int i = 0; i < n; ++i)
            if (cards[(size_t) i]->isVisible()) cards[(size_t) i]->tick();
        if (n != lastCount) { lastCount = n; repaint(); }
    }

    // W: canvas width in canvas units. extra: height added on top of the base layout.
    void layoutContent (int W, int extra)
    {
        const int M = 16, top = 64, gap = 12, listW = 250;
        const int H = 540 + extra;
        listArea = { M, top, listW, H };
        cardArea = { M + listW + gap, top, W - 2 * M - listW - gap, H };
        rack.setBounds (listArea.getX() + 8, listArea.getY() + 42, listArea.getWidth() - 16, listArea.getHeight() - 50);
        rack.sizeChanged();
        view.setBounds (cardArea);
        stack.setBounds (view.getLocalBounds());
        stack.sizeChanged();
        placeCards();
    }

    void paint (juce::Graphics& g) override
    {
        const auto& Pl = pal();
        g.setColour (Pl.container);
        g.fillRoundedRectangle (listArea.toFloat(), 22.f);
        g.setColour (Pl.onSurfaceVariant);
        g.setFont (font (12.5f, true));
        g.drawText ("INSERTS", listArea.getX() + 18, listArea.getY() + 12, 100, 20, juce::Justification::centredLeft);
        g.setColour (Pl.outline);
        g.setFont (font (11.5f));
        g.drawText ("top to bottom", listArea.getX() + 100, listArea.getY() + 12, listArea.getWidth() - 100 - 16, 20, juce::Justification::centredRight);

        if (proc.getFxCount() == 0)
        {
            g.setColour (Pl.container);
            g.fillRoundedRectangle (cardArea.toFloat(), 22.f);
            g.setColour (Pl.onSurfaceVariant);
            g.setFont (font (15.f, true));
            g.drawText ("No effects inserted", cardArea.withTrimmedBottom (30), juce::Justification::centred);
            g.setColour (Pl.outline);
            g.setFont (font (12.5f));
            g.drawText ("Press Add to insert Distortion, Phaser, Flanger, Chorus, Reverb, Delay, Transient Shaper, EQ, Ring Modulator, Compressor or Stereo Imager", cardArea.withTrimmedTop (30), juce::Justification::centred);
        }
    }

private:
    // The unit of insert i. Created the first time the insert is used (an insert slot that was never used costs nothing).
    FxCard& card (int i)
    {
        auto& c = cards[(size_t) i];
        if (c == nullptr)
        {
            c = std::make_unique<FxCard> (proc, i);
            c->onWsContext = [this, i] (juce::Point<int> pt)
            {
                selected = i;
                if (onWsContext) onWsContext (getLocalPoint (cards[(size_t) i].get(), pt));
            };
            c->onWsOpen = [this, i] { selected = i; if (onWsEdit) onWsEdit (i); };
            view.addChildComponent (*c);
            stack.toFront (false);         // the scroll bar stays drawn over the units
        }
        return *c;
    }

    // the new insert was made at the end (slot): it glides to the place right below "after"
    int placeNew (int slot, int after)
    {
        if (slot < 0) return -1;
        selected = slot;
        tick();
        const int to = (after >= 0 && after < slot) ? after + 1 : slot;
        if (to != slot)
        {
            rack.prepareMove (slot, to);
            stack.prepareMove (slot, to);
            proc.moveFx (slot, to);
            selected = to;
            tick();
        }
        stack.reveal (to);
        return to;
    }

    // every unit follows its (moving, scrolling) place in the stack
    void placeCards()
    {
        const int n = proc.getFxCount();
        const auto bounds = view.getLocalBounds();
        for (int i = 0; i < kMaxFx; ++i)
        {
            if (i >= n) { if (cards[(size_t) i] != nullptr) cards[(size_t) i]->setVisible (false); continue; }
            const auto r = stack.unitRect (i);
            if (! r.intersects (bounds)) { if (cards[(size_t) i] != nullptr) cards[(size_t) i]->setVisible (false); continue; }
            auto& c = card (i);
            c.setBounds (r);
            c.setVisible (true);
        }
    }

    bool isOn (int i) const
    {
        auto v = [&] (const char* id) { auto* r = proc.apvts.getRawParameterValue (fxParamId (id, i)); return r != nullptr && r->load() > 0.5f; };
        switch (proc.getFxKind (i))
        {
            case fxkind::dist:   return v (ids::fxDistOn);
            case fxkind::phaser: return v (ids::fxPhOn);
            case fxkind::chorus: return v (ids::fxChoI) || v (ids::fxChoII);
            case fxkind::reverb: return v (ids::fxRevOn);
            case fxkind::delay:  return v (ids::fxDelOn);
            case fxkind::transient: return v (ids::fxTsOn);
            case fxkind::eq:     return v (ids::fxEqOn);
            case fxkind::flanger: return v (ids::fxFlOn);
            case fxkind::ringmod: return v (ids::fxRmOn);
            case fxkind::compressor: return v (ids::fxCpOn);
            case fxkind::stereo: return v (ids::fxSiOn);
            default: return false;
        }
    }

    void togglePower (int i)
    {
        auto set = [&] (const char* id, bool on)
        {
            if (auto* p = proc.apvts.getParameter (fxParamId (id, i)))
            {
                p->beginChangeGesture();
                p->setValueNotifyingHost (on ? 1.f : 0.f);
                p->endChangeGesture();
            }
        };
        const bool now = isOn (i);
        switch (proc.getFxKind (i))
        {
            case fxkind::dist:   set (ids::fxDistOn, ! now); break;
            case fxkind::phaser: set (ids::fxPhOn, ! now); break;
            case fxkind::chorus: if (now) { set (ids::fxChoI, false); set (ids::fxChoII, false); } else set (ids::fxChoI, true); break;
            case fxkind::reverb: set (ids::fxRevOn, ! now); break;
            case fxkind::delay:  set (ids::fxDelOn, ! now); break;
            case fxkind::transient: set (ids::fxTsOn, ! now); break;
            case fxkind::eq:     set (ids::fxEqOn, ! now); break;
            case fxkind::flanger: set (ids::fxFlOn, ! now); break;
            case fxkind::ringmod: set (ids::fxRmOn, ! now); break;
            case fxkind::compressor: set (ids::fxCpOn, ! now); break;
            case fxkind::stereo: set (ids::fxSiOn, ! now); break;
            default: break;
        }
        tick();
    }

    OtoProcessor& proc;
    FxRack rack;
    juce::Component view;
    FxStack stack;
    std::array<std::unique_ptr<FxCard>, kMaxFx> cards;
    juce::Rectangle<int> listArea, cardArea;
    int selected = 0, lastCount = -1;
};
}
