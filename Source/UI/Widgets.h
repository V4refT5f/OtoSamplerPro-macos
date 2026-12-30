// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "ModHost.h"

namespace oto::ui
{
// Rounded value box used by the knobs (same shape language as the buttons and panels)
class ValueBox : public juce::TextEditor
{
public:
    using juce::TextEditor::newTransaction;

    // Right click: the editor draws the context menu (same UI as the OSC tabs) instead of the stock JUCE popup
    std::function<void (juce::Point<int>)> onContext;
    std::function<bool (const juce::KeyPress&)> onMenuKey;   // keys go to the open menu first

    void mouseDown (const juce::MouseEvent& e) override
    {
        popupClick = e.mods.isPopupMenu();
        if (popupClick) { if (onContext) onContext (e.getPosition()); return; }
        juce::TextEditor::mouseDown (e);
    }
    void mouseDrag (const juce::MouseEvent& e) override { if (! popupClick) juce::TextEditor::mouseDrag (e); }
    void mouseUp (const juce::MouseEvent& e) override { if (! popupClick) juce::TextEditor::mouseUp (e); }
    void mouseDoubleClick (const juce::MouseEvent& e) override { if (! e.mods.isPopupMenu()) juce::TextEditor::mouseDoubleClick (e); }
    bool keyPressed (const juce::KeyPress& k) override
    {
        if (onMenuKey && onMenuKey (k)) return true;
        return juce::TextEditor::keyPressed (k);
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (pal().containerHigh);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), radius());
        juce::TextEditor::paint (g);
    }
    void paintOverChildren (juce::Graphics& g) override
    {
        g.setColour (pal().primary);
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.75f), radius() - 0.75f, 1.5f);
    }

private:
    float radius() const { return (float) getHeight() * 0.5f; }
    bool popupClick = false;
};

// ------------------------- Knob -------------------------
class Knob : public AnimatedBase,
             public juce::DragAndDropTarget
{
public:
    static constexpr int kWidth = 80, kHeight = 106;

    Knob (juce::RangedAudioParameter& p, juce::String name, bool bipolarArc = false)
        : param (p), label (std::move (name)), bipolar (bipolarArc),
          attachment (p, [this] (float v) { normTarget = param.convertTo0to1 (v); wake(); }, nullptr)
    {
        attachment.sendInitialUpdate();
        normDisp = normTarget;
        setSize (kWidth, kHeight);
    }

    // ---- modulation: drop an LFO / ENV / Macro on the knob ----
    void refreshMod() { wake(); repaint(); }
    void parentHierarchyChanged() override { wake(); }

    bool isInterestedInDragSource (const SourceDetails& d) override
    {
        auto* h = host();
        return h != nullptr && isEnabled() && d.description.toString().startsWith (kDragPrefix) && h->mods().canModulate (param.paramID);
    }
    void itemDragEnter (const SourceDetails&) override { dropHover = true; repaint(); }
    void itemDragExit (const SourceDetails&) override { dropHover = false; repaint(); }
    void itemDropped (const SourceDetails& d) override
    {
        dropHover = false;
        if (auto* h = host())
            if (h->mods().connect (d.description.toString().substring (4).getIntValue(), param.paramID))
                h->modsChanged();
        refreshMod();
    }

    void paint (juce::Graphics& g) override
    {
        const auto& P = pal();
        const auto b = getLocalBounds().toFloat();
        const float dial = 58.f;
        const auto dialBox = juce::Rectangle<float> (b.getX(), b.getY(), b.getWidth(), 74.f).withSizeKeepingCentre (dial, dial);
        const auto c = dialBox.getCentre();
        const float R = dial * 0.5f - 2.f, bodyR = R - 8.f;
        constexpr float a0 = -2.35619449f, span = 4.71238898f;

        g.saveState();
        g.addTransform (juce::AffineTransform::scale (scale.x, scale.x, c.x, c.y));

        juce::Path track;
        track.addCentredArc (c.x, c.y, R, R, 0.f, a0, a0 + span, true);
        g.setColour (P.outlineVariant);
        g.strokePath (track, juce::PathStrokeType (4.f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        const float origin = bipolar ? 0.5f : 0.f;
        const float lo = juce::jmin (origin, normDisp), hi = juce::jmax (origin, normDisp);
        if (hi - lo > 0.003f)
        {
            juce::Path v;
            v.addCentredArc (c.x, c.y, R, R, 0.f, a0 + span * lo, a0 + span * hi, true);
            g.setColour (P.primary);
            g.strokePath (v, juce::PathStrokeType (4.f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        g.setColour (P.containerHigh.interpolatedWith (P.primaryContainer, hoverMix));
        g.fillEllipse (c.x - bodyR, c.y - bodyR, bodyR * 2.f, bodyR * 2.f);

        const float ang = a0 + span * normDisp;
        juce::Path ind;
        ind.startNewSubPath (c.x + std::sin (ang) * bodyR * 0.32f, c.y - std::cos (ang) * bodyR * 0.32f);
        ind.lineTo (c.x + std::sin (ang) * bodyR * 0.82f, c.y - std::cos (ang) * bodyR * 0.82f);
        g.setColour (P.onSurface.interpolatedWith (P.onPrimaryContainer, hoverMix));
        g.strokePath (ind, juce::PathStrokeType (3.f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.restoreState();
        paintModulation (g, c, R);

        if (box == nullptr)
        {
            g.setColour (P.onSurface);
            g.setFont (font (12.5f, true));
            g.drawText (depthSource >= 0 ? depthText() : param.getCurrentValueAsText(), juce::Rectangle<int> (0, 75, getWidth(), 16), juce::Justification::centred);
        }
        g.setColour (P.onSurfaceVariant);
        g.setFont (font (11.5f));
        g.drawText (label, juce::Rectangle<int> (0, 91, getWidth(), 14), juce::Justification::centred);
    }

    // Optional limiter applied to every value this knob writes (real parameter units)
    std::function<float (float)> limitValue;

    // Optional coarse step (real parameter units). While Shift is held, dragging / wheel only lands on multiples of
    // this step (0 = disabled, Shift = fine drag).
    float shiftStep = 0.f;

    // Drag distance (pixels) for the full range of the parameter; wide ranges use a larger value to keep the
    // resolution per unit the same
    float dragPixels = 240.f;
    bool wheelAdjusts = true;       // false: the mouse wheel is passed on to the parent (it scrolls the page that holds the knob)

    void mouseEnter (const juce::MouseEvent&) override { hover = true; wake(); }
    void mouseExit  (const juce::MouseEvent&) override { hover = false; wake(); }

    void mouseMove (const juce::MouseEvent& e) override
    {
        setMouseCursor (valueArea().contains (e.position) ? juce::MouseCursor::IBeamCursor : juce::MouseCursor::NormalCursor);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const int badge = badgeAt (e.position);
        if (badge >= 0)
        {
            oto::ModConnection con[4];
            const int n = host()->mods().connectionsFor (param.paramID, con, 4);
            if (badge >= n) return;
            if (e.mods.isPopupMenu()) { host()->showModMenu (con[badge].source, param.paramID, *this, e.getPosition()); return; }
            depthSource = con[badge].source;
            depthStart = con[badge].depth;
            repaint();
            return;
        }
        if (e.mods.isPopupMenu()) return;
        if (e.mods.isCtrlDown() || e.mods.isCommandDown())   // Ctrl+click = reset
        {
            attachment.setValueAsCompleteGesture (param.convertFrom0to1 (param.getDefaultValue()));
            return;
        }
        if (valueArea().contains (e.position))               // left click on the number = type a value
        {
            openTextBox();
            return;
        }
        pressed = true; dragStart = normTarget;
        attachment.beginGesture();
        e.source.enableUnboundedMouseMovement (true);
        wake();
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (depthSource >= 0)
        {
            const float d = (float) (e.getDistanceFromDragStartX() - e.getDistanceFromDragStartY()) / (e.mods.isShiftDown() ? 600.f : 160.f);
            host()->mods().setDepth (depthSource, param.paramID, depthStart + d);
            repaint();
            return;
        }
        if (! pressed) return;
        const bool stepped = shiftStep > 0.f && e.mods.isShiftDown();
        const float d = (float) (e.getDistanceFromDragStartX() - e.getDistanceFromDragStartY())
                        / ((e.mods.isShiftDown() && ! stepped) ? dragPixels * 3.75f : dragPixels);
        if (stepped) setStepped (dragStart + d);
        else         setNorm (dragStart + d, true);
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (depthSource >= 0) { depthSource = -1; repaint(); return; }
        if (! pressed) return;
        pressed = false;
        attachment.endGesture();
        e.source.enableUnboundedMouseMovement (false);
        wake();
    }
    void mouseDoubleClick (const juce::MouseEvent& e) override   // double click = reset to the default value
    {
        if (e.mods.isPopupMenu() || valueArea().contains (e.position)) return;
        const int badge = badgeAt (e.position);
        if (badge >= 0)                                      // double click on a badge = remove the modulation
        {
            oto::ModConnection con[4];
            if (badge < host()->mods().connectionsFor (param.paramID, con, 4))
            {
                host()->mods().disconnect (con[badge].source, param.paramID);
                depthSource = -1;
                host()->modsChanged();
            }
            return;
        }
        const float def = param.convertFrom0to1 (param.getDefaultValue());
        if (pressed) { attachment.setValueAsPartOfGesture (def); dragStart = normTarget; }
        else         attachment.setValueAsCompleteGesture (def);
    }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (! wheelAdjusts) { juce::Component::mouseWheelMove (e, w); return; }
        if (shiftStep > 0.f && e.mods.isShiftDown())        // Shift + wheel = one step per notch
        {
            const float dy = w.deltaY != 0.f ? w.deltaY : w.deltaX;
            wheelAcc += w.isReversed ? -dy : dy;            // smooth-scrolling devices send many tiny deltas
            const int n = (int) (wheelAcc / 0.3f);
            if (n == 0) return;
            wheelAcc -= (float) n * 0.3f;
            const auto range = param.getNormalisableRange();
            const float cur = param.convertFrom0to1 (normTarget);
            float k = n > 0 ? std::floor (cur / shiftStep) + (float) n : std::ceil (cur / shiftStep) + (float) n;
            k = juce::jlimit (std::ceil (range.start / shiftStep), std::floor (range.end / shiftStep), k);
            float real = range.snapToLegalValue (k * shiftStep);
            if (limitValue) real = limitValue (real);
            attachment.setValueAsCompleteGesture (real);
            return;
        }
        setNorm (normTarget + w.deltaY * (w.isReversed ? -0.15f : 0.15f) * (240.f / dragPixels), false);
    }

private:
    ModHost* host() const { return findParentComponentOfClass<ModHost>(); }

    juce::Rectangle<float> valueArea() const { return { 0.f, 73.f, (float) getWidth(), 18.f }; }   // the number under the dial
    juce::Rectangle<float> badgeRect (int i) const { return { (float) getWidth() - 15.f, 1.f + 16.f * (float) i, 15.f, 15.f }; }
    int badgeAt (juce::Point<float> p) const
    {
        auto* h = host();
        if (h == nullptr) return -1;
        oto::ModConnection con[4];
        const int n = h->mods().connectionsFor (param.paramID, con, 4);
        for (int i = 0; i < n; ++i) if (badgeRect (i).contains (p)) return i;
        return -1;
    }
    juce::String depthText() const
    {
        oto::ModConnection con[4];
        const int n = host() != nullptr ? host()->mods().connectionsFor (param.paramID, con, 4) : 0;
        for (int i = 0; i < n; ++i)
            if (con[i].source == depthSource)
                return oto::mod::sourceName (depthSource) + (con[i].depth >= 0.f ? " +" : " ") + juce::String (juce::roundToInt (con[i].depth * 100.f)) + " %";
        return {};
    }

    // range arcs, live value dot and the source badges
    void paintModulation (juce::Graphics& g, juce::Point<float> c, float R)
    {
        auto* h = host();
        if (h == nullptr) return;
        constexpr float a0 = -2.35619449f, span = 4.71238898f;
        if (dropHover)
        {
            g.setColour (pal().primary);
            g.drawEllipse (c.x - R - 5.f, c.y - R - 5.f, (R + 5.f) * 2.f, (R + 5.f) * 2.f, 2.f);
        }
        oto::ModConnection con[4];
        const int n = h->mods().connectionsFor (param.paramID, con, 4);
        for (int i = 0; i < n; ++i)
        {
            const float d = con[i].depth;
            float from = normDisp, to = normDisp + d;
            if (con[i].bipolar) { from = normDisp - d * 0.5f; to = normDisp + d * 0.5f; }
            const float lo = juce::jlimit (0.f, 1.f, juce::jmin (from, to)), hi = juce::jlimit (0.f, 1.f, juce::jmax (from, to));
            const auto col = sourceColour (con[i].source);
            if (hi - lo > 0.003f)
            {
                juce::Path arc;
                arc.addCentredArc (c.x, c.y, R + 4.5f, R + 4.5f, 0.f, a0 + span * lo, a0 + span * hi, true);
                g.setColour (col);
                g.strokePath (arc, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
            const auto r = badgeRect (i);
            g.setColour (col);
            g.fillEllipse (r);
            g.setColour (pal().bg);
            g.setFont (font (8.5f, true));
            g.drawText (oto::mod::sourceName (con[i].source), r.expanded (2.f, 0.f), juce::Justification::centred, false);
        }
        if (n > 0)
        {
            const auto* mp = h->mods().param (param.paramID);
            if (mp->modulated.load())
            {
                const float a = a0 + span * param.convertTo0to1 (mp->load());
                g.setColour (pal().onSurface);
                g.fillEllipse (c.x + std::sin (a) * R - 3.f, c.y - std::cos (a) * R - 3.f, 6.f, 6.f);
            }
        }
    }

    void setNorm (float n, bool partOfGesture)
    {
        n = juce::jlimit (0.f, 1.f, n);
        float real = param.getNormalisableRange().snapToLegalValue (param.convertFrom0to1 (n));
        if (limitValue) real = limitValue (real);
        if (partOfGesture) attachment.setValueAsPartOfGesture (real);
        else               attachment.setValueAsCompleteGesture (real);
    }

    // Shift drag: only multiples of shiftStep, kept inside the parameter range
    void setStepped (float n)
    {
        const auto range = param.getNormalisableRange();
        const float raw = param.convertFrom0to1 (juce::jlimit (0.f, 1.f, n));
        const float lo = std::ceil (range.start / shiftStep), hi = std::floor (range.end / shiftStep);
        float k = std::round (raw / shiftStep);
        k = lo <= hi ? juce::jlimit (lo, hi, k) : k;
        float real = range.snapToLegalValue (k * shiftStep);
        if (limitValue) real = limitValue (real);
        attachment.setValueAsPartOfGesture (real);
    }

    bool stepAnimation (float dt) override
    {
        const float target = anim (pressed ? 1.07f : (hover ? 1.16f : 1.f));
        scale.step (target, 260.f, 15.f, dt);
        if (animationsEnabled())
        {
            hoverMix += ((hover ? 1.f : 0.f) - hoverMix) * 0.12f;
            normDisp += (normTarget - normDisp) * 0.18f;
        }
        else { hoverMix = hover ? 1.f : 0.f; normDisp = normTarget; }
        const bool busy = ! scale.settled (target) || std::abs (hoverMix - (hover ? 1.f : 0.f)) > 0.004f
                          || std::abs (normDisp - normTarget) > 0.0006f;
        if (! busy) { scale.snap (target); hoverMix = hover ? 1.f : 0.f; normDisp = normTarget; }
        oto::ModConnection con[1];
        auto* h = host();
        const bool live = h != nullptr && h->mods().connectionsFor (param.paramID, con, 1) > 0;   // keeps the live dot moving
        return busy || live;
    }

    void openTextBox()
    {
        if (box != nullptr) { box->grabKeyboardFocus(); return; }
        box = std::make_unique<ValueBox>();
        box->setPopupMenuEnabled (false);
        box->onContext = [this] (juce::Point<int> p) { if (auto* h = host()) h->showTextMenu (*box, p); };
        box->onMenuKey = [this] (const juce::KeyPress& k) { auto* h = host(); return h != nullptr && h->textMenuKey (k); };
        const auto& P = pal();
        box->setFont (font (13.f, true));
        box->setJustification (juce::Justification::centred);
        box->setColour (juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
        box->setIndents (4, 0);
        box->setBorder ({});
        box->setColour (juce::TextEditor::textColourId, P.onSurface);
        box->setColour (juce::CaretComponent::caretColourId, P.primary);
        box->setColour (juce::TextEditor::highlightColourId, P.primaryContainer);
        box->setColour (juce::TextEditor::highlightedTextColourId, P.onPrimaryContainer);
        boxStartText = param.getCurrentValueAsText();
        box->setText (boxStartText, false);
        box->setBounds (2, 72, getWidth() - 4, 20);
        addAndMakeVisible (*box);
        box->grabKeyboardFocus();
        box->selectAll();
        box->onReturnKey = [this] { finish (true); };
        box->onEscapeKey = [this] { finish (false); };
        box->onFocusLost = [this] { finish (true); };
        repaint();
    }
    void finish (bool commit)
    {
        if (box == nullptr) return;
        const auto text = box->getText().trim();
        // unchanged or empty text keeps the value (the shown text is rounded, so writing it back would move the value)
        commit = commit && text.isNotEmpty() && text != boxStartText;
        juce::Component::SafePointer<Knob> safe (this);
        juce::MessageManager::callAsync ([safe, text, commit]
        {
            if (safe == nullptr || safe->box == nullptr) return;
            if (auto* h = safe->host()) h->hideTextMenu();
            safe->box.reset();
            if (commit)
            {
                const float n = safe->param.getValueForText (text);
                float real = safe->param.getNormalisableRange().snapToLegalValue (safe->param.convertFrom0to1 (n));
                if (safe->limitValue) real = safe->limitValue (real);
                safe->attachment.setValueAsCompleteGesture (real);
            }
            safe->repaint();
        });
    }

    juce::RangedAudioParameter& param;
    juce::String label;
    bool bipolar;
    float normTarget = 0.f, normDisp = 0.f, dragStart = 0.f, hoverMix = 0.f, wheelAcc = 0.f;
    bool hover = false, pressed = false, dropHover = false;
    int depthSource = -1;
    float depthStart = 0.f;
    Spring scale { 1.f, 0.f };
    std::unique_ptr<ValueBox> box;
    juce::String boxStartText;
    juce::ParameterAttachment attachment;
};

// ------------------------- Switch (M3 style) -------------------------
class ToggleSwitch : public AnimatedBase
{
public:
    ToggleSwitch (juce::RangedAudioParameter& p, juce::String text = {})
        : label (std::move (text))
    {
        attachment.emplace (p, [this] (float v) { on = v > 0.5f; wake(); }, nullptr);
        attachment->sendInitialUpdate();
        thumb.snap (on ? 1.f : 0.f);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    // the same switch for a state that is not a parameter
    ToggleSwitch (bool initial, std::function<void (bool)> changed, juce::String text = {})
        : label (std::move (text)), on (initial), onToggle (std::move (changed))
    {
        thumb.snap (on ? 1.f : 0.f);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }
    void setState (bool b) { if (b != on) { on = b; wake(); } }

    int getIdealWidth() const { return 44 + (label.isEmpty() ? 0 : 10 + (int) std::ceil (juce::GlyphArrangement::getStringWidth (font (13.f), label))); }

    static constexpr int kTrackW = 40, kTrackH = 24;

    // The switch itself (track + thumb). Shared by every on / off switch of the plugin: the Main panel and the FX insert list.
    // tr: track rectangle (kTrackW x kTrackH), t: 0 = off .. 1 = on, thumbGrow: thumb scale (1 = rest, > 1 = hover / pressed)
    static void drawSwitch (juce::Graphics& g, juce::Rectangle<float> tr, float t, float thumbGrow, float alpha = 1.f)
    {
        const auto& P = pal();
        const float pos = t;                      // raw spring value: the thumb may overshoot a little
        t = juce::jlimit (0.f, 1.f, t);
        g.setColour (P.containerHigh.interpolatedWith (P.primary, t).withMultipliedAlpha (alpha));
        g.fillRoundedRectangle (tr, 12.f);
        if (t < 0.99f)
        {
            g.setColour (P.outline.withAlpha (1.f - t).withMultipliedAlpha (alpha));
            g.drawRoundedRectangle (tr.reduced (1.f), 11.f, 2.f);
        }
        const float cx = tr.getX() + 12.f + 16.f * pos;
        const float rad = (6.5f + 2.5f * t) * juce::jmax (0.6f, thumbGrow);
        g.setColour (P.outline.interpolatedWith (P.onPrimary, t).withMultipliedAlpha (alpha));
        g.fillEllipse (cx - rad, tr.getCentreY() - rad, rad * 2.f, rad * 2.f);
    }

    void paint (juce::Graphics& g) override
    {
        const auto& P = pal();
        drawSwitch (g, juce::Rectangle<float> (2.f, ((float) getHeight() - (float) kTrackH) * 0.5f, (float) kTrackW, (float) kTrackH), thumb.x, grow.x);

        if (label.isNotEmpty())
        {
            g.setColour (P.onSurface);
            g.setFont (font (13.f));
            g.drawText (label, juce::Rectangle<int> (54, 0, getWidth() - 54, getHeight()), juce::Justification::centredLeft);
        }
    }
    void mouseEnter (const juce::MouseEvent&) override { hover = true; wake(); }
    void mouseExit  (const juce::MouseEvent&) override { hover = false; pressed = false; wake(); }
    void mouseDown  (const juce::MouseEvent&) override { pressed = true; wake(); }
    void mouseUp (const juce::MouseEvent& e) override
    {
        const bool inside = getLocalBounds().contains (e.getPosition());
        pressed = false;
        wake();
        if (! inside) return;
        if (attachment) attachment->setValueAsCompleteGesture (on ? 0.f : 1.f);
        else { on = ! on; if (onToggle) onToggle (on); }
    }

private:
    bool stepAnimation (float dt) override
    {
        const float tt = on ? 1.f : 0.f, tg = anim (pressed ? 1.3f : (hover ? 1.18f : 1.f));
        thumb.step (tt, 420.f, 22.f, dt);
        grow.step (tg, 300.f, 16.f, dt);
        return ! thumb.settled (tt) || ! grow.settled (tg);
    }
    juce::String label;
    bool on = false, hover = false, pressed = false;
    Spring thumb, grow { 1.f, 0.f };
    std::function<void (bool)> onToggle;
    std::optional<juce::ParameterAttachment> attachment;
};

// ------------------------- parts of the insert lists (effects, modulators) -------------------------
inline void drawGripDots (juce::Graphics& g, float x, float cy, juce::Colour colour)
{
    g.setColour (colour);
    for (int i = 0; i < 2; ++i)
        for (int k = 0; k < 3; ++k)
            g.fillEllipse (x + (float) i * 5.f - 1.5f, cy + ((float) k - 1.f) * 5.5f - 1.5f, 3.f, 3.f);
}

inline void drawRemoveCross (juce::Graphics& g, juce::Point<float> c, juce::Colour colour, float hover, float alpha)
{
    if (hover > 0.f)
    {
        g.setColour (colour.withAlpha (0.16f * alpha));
        g.fillEllipse (c.x - 10.f, c.y - 10.f, 20.f, 20.f);
    }
    g.setColour (colour.withMultipliedAlpha (alpha * (0.6f + 0.4f * hover)));
    juce::Path x;
    x.startNewSubPath (c.x - 3.6f, c.y - 3.6f); x.lineTo (c.x + 3.6f, c.y + 3.6f);
    x.startNewSubPath (c.x - 3.6f, c.y + 3.6f); x.lineTo (c.x + 3.6f, c.y - 3.6f);
    g.strokePath (x, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

// The cross that closes the big editors (same look as in the curve editor of the modulators): a round highlight on hover
class CloseCross : public juce::Component
{
public:
    std::function<void()> onClick;

    CloseCross() { setMouseCursor (juce::MouseCursor::PointingHandCursor); }

    void paint (juce::Graphics& g) override
    {
        const auto& P = pal();
        const auto r = getLocalBounds().toFloat();
        if (hover)
        {
            g.setColour (P.onSurfaceVariant.withAlpha (0.16f));
            g.fillEllipse (r);
        }
        g.setColour (P.onSurfaceVariant);
        const auto c = r.getCentre();
        juce::Path x;
        x.startNewSubPath (c.x - 5.f, c.y - 5.f); x.lineTo (c.x + 5.f, c.y + 5.f);
        x.startNewSubPath (c.x - 5.f, c.y + 5.f); x.lineTo (c.x + 5.f, c.y - 5.f);
        g.strokePath (x, juce::PathStrokeType (2.f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    void mouseEnter (const juce::MouseEvent&) override { setHover (true); }
    void mouseExit (const juce::MouseEvent&) override { setHover (false); down = false; }
    void mouseDown (const juce::MouseEvent&) override { down = true; }
    void mouseUp (const juce::MouseEvent& e) override
    {
        const bool fire = down && getLocalBounds().contains (e.getPosition());
        down = false;
        if (fire && onClick) onClick();
    }

private:
    void setHover (bool h) { if (h != hover) { hover = h; repaint(); } }
    bool hover = false, down = false;
};

// dashed Add bar; hm: hover 0 .. 1, rot: angle of the plus, press: scale while pressed
inline void drawAddBar (juce::Graphics& g, juce::Rectangle<float> r, float hm, float rot, float press, float vis)
{
    const auto& P = pal();
    g.saveState();
    g.addTransform (juce::AffineTransform::scale (press, press, r.getCentreX(), r.getCentreY()));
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
        const float a = rot + (float) k * juce::MathConstants<float>::halfPi;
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

// ------------------------- Segmented selector / page switch -------------------------
// Shared by every segmented control (Main / FX, Tube / Fuzz / Wave Shaper, Phaser stages, Sampler / Slicer).
// The pill is a "liquid" blob: its leading edge runs ahead and the trailing edge follows, so it stretches while it travels and
// then settles with a small bounce. It never leaves the track (an overshoot at the first / last item pushes the whole pill back
// inside instead of cutting one side off). Pressing squeezes the pill, hovering lights the item under the pointer and the label
// that the pill covers pops a little.
class SegmentedBase : public AnimatedBase
{
public:
    int getIndex() const noexcept { return index; }

    void paint (juce::Graphics& g) override
    {
        const auto& P = pal();
        const auto b = getLocalBounds().toFloat();
        const int n = items.size();
        if (n <= 0) return;
        const float w = b.getWidth() / (float) n, h = b.getHeight();

        if (filledTrack) { g.setColour (P.container); g.fillRoundedRectangle (b, h * 0.5f); }
        else             { g.setColour (P.outline); g.drawRoundedRectangle (b.reduced (0.5f), h * 0.5f, 1.f); }

        if (hoverShown >= 0 && hoverShown != index && hoverA > 0.01f)
        {
            g.setColour (P.onSurface.withAlpha (0.09f * hoverA));
            g.fillRoundedRectangle (juce::Rectangle<float> ((float) hoverShown * w + 3.f, 3.f, w - 6.f, h - 6.f), (h - 6.f) * 0.5f);
        }

        // pill: keep its width, but never outside the track
        float l = left.x, r = right.x;
        if (l < 0.f)        { r -= l; l = 0.f; }
        if (r > (float) n)  { l -= r - (float) n; r = (float) n; }
        l = juce::jmax (0.f, l);
        const float stretch = juce::jlimit (0.f, 1.f, (r - l) - 1.f);          // how much longer than one item
        const float sq = juce::jlimit (0.f, 1.f, press.x);
        const float inX = 3.f + 1.8f * sq, inY = 3.f + 1.6f * stretch + 1.4f * sq;   // longer -> a bit thinner, pressed -> smaller
        const auto pill = juce::Rectangle<float> (l * w + inX, inY, juce::jmax (6.f, (r - l) * w - 2.f * inX), juce::jmax (6.f, h - 2.f * inY));
        g.setColour (filledTrack ? P.primary : P.primaryContainer);
        g.fillRoundedRectangle (pill, pill.getHeight() * 0.5f);

        g.setFont (font (fontSize, true));
        const auto selCol = filledTrack ? P.onPrimary : P.onPrimaryContainer;
        for (int i = 0; i < n; ++i)
        {
            const float cover = juce::jlimit (0.f, 1.f, juce::jmin (r, (float) i + 1.f) - juce::jmax (l, (float) i));   // how much of the item the pill covers
            const auto cell = juce::Rectangle<float> ((float) i * w, 0.f, w, h);
            g.saveState();
            const float s = 1.f + 0.06f * cover * (1.f - sq);
            g.addTransform (juce::AffineTransform::scale (s, s, cell.getCentreX(), cell.getCentreY()));
            g.setColour (P.onSurfaceVariant.interpolatedWith (selCol, cover));
            g.drawText (items[i], cell, juce::Justification::centred);
            g.restoreState();
        }
    }

    void mouseEnter (const juce::MouseEvent& e) override { setHover (itemAt (e.x)); }
    void mouseMove (const juce::MouseEvent& e) override { setHover (itemAt (e.x)); }
    void mouseExit (const juce::MouseEvent&) override { setHover (-1); }
    void mouseDown (const juce::MouseEvent&) override { pressed = true; wake(); }
    void mouseUp (const juce::MouseEvent& e) override
    {
        pressed = false;
        wake();
        if (! getLocalBounds().contains (e.getPosition())) return;
        select (itemAt (e.x));
    }

protected:
    SegmentedBase (juce::StringArray names, bool filled, float fontPx)
        : items (std::move (names)), filledTrack (filled), fontSize (fontPx)
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    virtual void select (int i) = 0;                  // the user picked item i
    void snapPill() { left.snap ((float) index); right.snap ((float) index + 1.f); press.snap (0.f); }

    int itemAt (int x) const
    {
        return juce::jlimit (0, juce::jmax (0, items.size() - 1), (int) ((float) x / ((float) juce::jmax (1, getWidth()) / (float) juce::jmax (1, items.size()))));
    }
    void setHover (int i)
    {
        if (i == hoverIdx) return;
        hoverIdx = i;
        if (i >= 0) hoverShown = i;
        wake();
    }

    juce::StringArray items;
    int index = 0;

private:
    bool stepAnimation (float dt) override
    {
        const float tl = (float) index, tr = (float) index + 1.f;
        const bool toRight = (float) index + 0.5f >= 0.5f * (left.x + right.x);
        // the edge that leads is stiff and lightly damped (runs ahead and bounces), the other one follows lazily
        constexpr float kLead = 640.f, cLead = 25.f, kTrail = 220.f, cTrail = 20.f;
        right.step (tr, toRight ? kLead : kTrail, toRight ? cLead : cTrail, dt);
        left.step  (tl, toRight ? kTrail : kLead, toRight ? cTrail : cLead, dt);
        const float pt = (pressed && animationsEnabled()) ? 1.f : 0.f;
        press.step (pt, 700.f, 34.f, dt);

        const float ht = hoverIdx >= 0 ? 1.f : 0.f;
        if (animationsEnabled()) hoverA += (ht - hoverA) * 0.18f; else hoverA = ht;
        const bool hoverBusy = std::abs (hoverA - ht) > 0.01f;
        if (! hoverBusy) hoverA = ht;

        return ! left.settled (tl) || ! right.settled (tr) || ! press.settled (pt) || hoverBusy;
    }

    bool filledTrack;
    float fontSize;
    bool pressed = false;
    int hoverIdx = -1, hoverShown = -1;
    float hoverA = 0.f;
    Spring left, right, press;
};

class Segmented : public SegmentedBase
{
public:
    Segmented (juce::RangedAudioParameter& p, juce::StringArray names)
        : SegmentedBase (std::move (names), false, 12.5f),
          attachment (p, [this] (float v) { index = juce::jlimit (0, items.size() - 1, (int) std::lround (v)); wake(); }, nullptr)
    {
        attachment.sendInitialUpdate();
        snapPill();
    }
private:
    void select (int i) override { attachment.setValueAsCompleteGesture ((float) i); }
    juce::ParameterAttachment attachment;
};

// Segmented selector that is not bound to a parameter (plain callback). Same look as Segmented.
class SegmentedChoice : public SegmentedBase
{
public:
    std::function<void (int)> onChange;

    explicit SegmentedChoice (juce::StringArray names) : SegmentedBase (std::move (names), false, 12.5f) { snapPill(); }

    // without animation and without a callback
    void setIndexImmediate (int i)
    {
        index = juce::jlimit (0, juce::jmax (0, items.size() - 1), i);
        snapPill();
        repaint();
    }
    void setIndex (int i, bool notify)
    {
        i = juce::jlimit (0, juce::jmax (0, items.size() - 1), i);
        if (i == index) return;
        index = i;
        wake();
        if (notify && onChange) onChange (index);
    }
private:
    void select (int i) override { setIndex (i, true); }
};

// ------------------------- Buttons -------------------------
class PillButton : public AnimatedBase
{
public:
    explicit PillButton (juce::String t) : text (std::move (t)), shown (text) { setMouseCursor (juce::MouseCursor::PointingHandCursor); }
    std::function<void()> onClick;

    // shows a short message on the button for a moment
    void flash (const juce::String& message, int ms = 1500)
    {
        shown = message; repaint();
        const int id = ++flashId;
        juce::Component::SafePointer<PillButton> safe (this);
        juce::Timer::callAfterDelay (ms, [safe, id]
        {
            if (safe == nullptr || safe->flashId != id) return;
            safe->shown = safe->text; safe->repaint();
        });
    }
    void paint (juce::Graphics& g) override
    {
        const auto& P = pal();
        const auto b = getLocalBounds().toFloat().reduced (4.f);
        g.saveState();
        g.addTransform (juce::AffineTransform::scale (scale.x, scale.x, b.getCentreX(), b.getCentreY()));
        g.setColour (P.primary.interpolatedWith (P.primary.brighter (0.15f), hoverMix));
        g.fillRoundedRectangle (b, b.getHeight() * 0.5f);
        g.setColour (P.onPrimary);
        g.setFont (font (13.5f, true));
        g.drawText (shown, b, juce::Justification::centred);
        g.restoreState();
    }
    void mouseEnter (const juce::MouseEvent&) override { hover = true; wake(); }
    void mouseExit  (const juce::MouseEvent&) override { hover = false; pressed = false; wake(); }
    void mouseDown  (const juce::MouseEvent&) override { pressed = true; wake(); }
    void mouseUp (const juce::MouseEvent& e) override
    {
        const bool inside = getLocalBounds().contains (e.getPosition());
        pressed = false; wake();
        if (inside && onClick) onClick();
    }
private:
    bool stepAnimation (float dt) override
    {
        const float tg = anim (pressed ? 0.95f : (hover ? 1.06f : 1.f));
        scale.step (tg, 300.f, 16.f, dt);
        if (animationsEnabled()) hoverMix += ((hover ? 1.f : 0.f) - hoverMix) * 0.15f;
        else hoverMix = hover ? 1.f : 0.f;
        return ! scale.settled (tg) || std::abs (hoverMix - (hover ? 1.f : 0.f)) > 0.004f;
    }
    juce::String text, shown;
    int flashId = 0;
    bool hover = false, pressed = false;
    float hoverMix = 0.f;
    Spring scale { 1.f, 0.f };
};

// Small tonal pill for card headers. flash() shows a short message on the button for a moment.
class TonalButton : public AnimatedBase
{
public:
    explicit TonalButton (juce::String t) : text (std::move (t)), shown (text)
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }
    std::function<void()> onClick;

    void flash (const juce::String& message, int ms = 1500)
    {
        shown = message; flashing = true; repaint();
        const int id = ++flashId;
        juce::Component::SafePointer<TonalButton> safe (this);
        juce::Timer::callAfterDelay (ms, [safe, id]
        {
            if (safe == nullptr || safe->flashId != id) return;
            safe->shown = safe->text; safe->flashing = false; safe->repaint();
        });
    }

    void paint (juce::Graphics& g) override
    {
        const auto& P = pal();
        const auto b = getLocalBounds().toFloat().reduced (2.f);
        g.saveState();
        g.addTransform (juce::AffineTransform::scale (scale.x, scale.x, b.getCentreX(), b.getCentreY()));
        const auto fill = flashing ? P.primaryContainer : P.containerHigh.interpolatedWith (P.primaryContainer, hoverMix);
        g.setColour (fill);
        g.fillRoundedRectangle (b, b.getHeight() * 0.5f);
        g.setColour (flashing ? P.onPrimaryContainer : P.onSurface.interpolatedWith (P.onPrimaryContainer, hoverMix));
        g.setFont (font (12.5f, true));
        g.drawText (shown, b.reduced (6.f, 0.f), juce::Justification::centred, true);
        g.restoreState();
    }
    void mouseEnter (const juce::MouseEvent&) override { hover = true; wake(); }
    void mouseExit  (const juce::MouseEvent&) override { hover = false; pressed = false; wake(); }
    void mouseDown  (const juce::MouseEvent&) override { pressed = true; wake(); }
    void mouseUp (const juce::MouseEvent& e) override
    {
        const bool inside = getLocalBounds().contains (e.getPosition());
        pressed = false; wake();
        if (inside && onClick) onClick();
    }
private:
    bool stepAnimation (float dt) override
    {
        const float tg = anim (pressed ? 0.94f : (hover ? 1.05f : 1.f));
        scale.step (tg, 300.f, 16.f, dt);
        if (animationsEnabled()) hoverMix += ((hover ? 1.f : 0.f) - hoverMix) * 0.15f;
        else hoverMix = hover ? 1.f : 0.f;
        return ! scale.settled (tg) || std::abs (hoverMix - (hover ? 1.f : 0.f)) > 0.004f;
    }
    juce::String text, shown;
    bool hover = false, pressed = false, flashing = false;
    int flashId = 0;
    float hoverMix = 0.f;
    Spring scale { 1.f, 0.f };
};

class ThemeButton : public AnimatedBase
{
public:
    enum class Icon { Theme, Options, Keyboard, Pencil, Cursor };
    explicit ThemeButton (Icon i = Icon::Theme) : icon (i) { setMouseCursor (juce::MouseCursor::PointingHandCursor); }
    std::function<void()> onClick;
    void setActive (bool a) { if (a != active) { active = a; repaint(); } }
    void paint (juce::Graphics& g) override
    {
        const auto& P = pal();
        const auto b = getLocalBounds().toFloat().reduced (4.f);
        const auto c = b.getCentre();
        g.saveState();
        g.addTransform (juce::AffineTransform::scale (scale.x, scale.x, c.x, c.y));
        const bool toggled = icon == Icon::Keyboard || icon == Icon::Pencil || icon == Icon::Cursor;   // these keep their state
        const auto fill = (active && toggled) ? P.primaryContainer : P.containerHigh;
        g.setColour (fill);
        if (icon == Icon::Pencil || icon == Icon::Cursor)
            g.fillRoundedRectangle (b, 10.f);     // the tools are rounded squares
        else
            g.fillEllipse (b);
        g.setColour ((active && toggled) ? P.onPrimaryContainer : P.onSurface);
        if (icon == Icon::Pencil)     // pencil with a round body and a round tip, tip at the lower left
        {
            juce::Path pen;
            pen.startNewSubPath (-3.2f, -8.f);
            pen.lineTo (3.2f, -8.f);
            pen.lineTo (3.2f, 4.5f);
            pen.lineTo (0.f, 9.5f);
            pen.lineTo (-3.2f, 4.5f);
            pen.closeSubPath();
            pen = pen.createPathWithRoundedCorners (3.f);
            pen.startNewSubPath (-3.2f, 2.5f);       // line between the body and the tip
            pen.lineTo (3.2f, 2.5f);
            g.strokePath (pen, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded),
                          juce::AffineTransform::rotation (juce::MathConstants<float>::pi * 0.25f).translated (c.x, c.y));
        }
        else if (icon == Icon::Cursor)   // soft pointer arrow
        {
            juce::Path arrow;
            arrow.startNewSubPath (-5.f, -8.f);
            arrow.lineTo (-5.f, 6.5f); arrow.lineTo (-1.2f, 3.f); arrow.lineTo (1.5f, 9.f);
            arrow.lineTo (4.5f, 7.7f); arrow.lineTo (1.8f, 2.f); arrow.lineTo (6.5f, 1.8f);
            arrow.closeSubPath();
            arrow = arrow.createPathWithRoundedCorners (2.6f);
            g.strokePath (arrow, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded),
                          juce::AffineTransform::translation (c.x - 0.5f, c.y - 0.5f));
        }
        else if (icon == Icon::Keyboard)   // little piano
        {
            const auto r = juce::Rectangle<float> (c.x - 10.f, c.y - 6.5f, 20.f, 13.f);
            g.drawRoundedRectangle (r, 2.5f, 1.6f);
            for (int i = 1; i < 4; ++i) g.drawLine (r.getX() + 5.f * (float) i, r.getY() + 7.f, r.getX() + 5.f * (float) i, r.getBottom(), 1.2f);
            for (int i = 1; i < 4; ++i) g.fillRect (r.getX() + 5.f * (float) i - 1.5f, r.getY() + 1.f, 3.f, 7.5f);
        }
        else if (icon == Icon::Options)   // three sliders
        {
            const float dots[3] = { -3.f, 4.f, -1.f };
            for (int i = 0; i < 3; ++i)
            {
                const float y = c.y - 6.f + 6.f * (float) i;
                g.setColour (P.onSurface);
                g.fillRoundedRectangle (c.x - 8.f, y - 1.f, 16.f, 2.f, 1.f);
                g.setColour (P.primary);
                g.fillEllipse (c.x + dots[i] - 3.f, y - 3.f, 6.f, 6.f);
            }
        }
        else if (isDark())   // sun
        {
            g.fillEllipse (c.x - 5.f, c.y - 5.f, 10.f, 10.f);
            for (int i = 0; i < 8; ++i)
            {
                const float a = (float) i * juce::MathConstants<float>::pi / 4.f;
                g.drawLine (c.x + std::cos (a) * 8.f, c.y + std::sin (a) * 8.f, c.x + std::cos (a) * 10.5f, c.y + std::sin (a) * 10.5f, 2.f);
            }
        }
        else            // moon
        {
            g.fillEllipse (c.x - 8.f, c.y - 8.f, 16.f, 16.f);
            g.setColour (fill);
            g.fillEllipse (c.x - 1.f, c.y - 10.f, 14.f, 14.f);
        }
        g.restoreState();
    }
    void mouseEnter (const juce::MouseEvent&) override { hover = true; wake(); }
    void mouseExit  (const juce::MouseEvent&) override { hover = false; pressed = false; wake(); }
    void mouseDown  (const juce::MouseEvent&) override { pressed = true; wake(); }
    void mouseUp (const juce::MouseEvent& e) override
    {
        const bool inside = getLocalBounds().contains (e.getPosition());
        pressed = false; wake();
        if (inside && onClick) onClick();
    }
private:
    bool stepAnimation (float dt) override
    {
        const float tg = anim (pressed ? 0.92f : (hover ? 1.12f : 1.f));
        scale.step (tg, 300.f, 16.f, dt);
        return ! scale.settled (tg);
    }
    bool active = false;
    Icon icon;
    bool hover = false, pressed = false;
    Spring scale { 1.f, 0.f };
};
}
