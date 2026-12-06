// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "FxPage.h"

namespace oto::ui
{
// ------------------------- Wave Shaper: big editor -------------------------
// Covers the whole canvas. Everything behind the editor panel is shown blurred and dimmed (a small snapshot of the canvas,
// blurred and scaled up). The panel holds a second, large DistView of the same insert: it edits the same curve as the small
// graph in the effect card (the curve lives in the processor). Close: Esc, the cross, or a click outside the panel.
class WsOverlay : public AnimatedBase
{
public:
    std::function<void (juce::Point<int>)> onContext;   // right-click on the curve (position in this component)
    std::function<void()> onClosed;                     // the editor has been closed (fade-out finished)

    WsOverlay() { setWantsKeyboardFocus (true); }

    bool isOpen() const noexcept { return big != nullptr && ! closing; }
    int getSlot() const noexcept { return slot; }

    // snapshot: small picture of the canvas taken before this component was shown
    void open (OtoProcessor& p, int slotIndex, const juce::Image& snapshot)
    {
        big.reset();
        slot = slotIndex;
        closing = false;
        makeBlur (snapshot);

        auto P = [&] (const char* id) -> juce::RangedAudioParameter& { return *p.apvts.getParameter (fxParamId (id, slotIndex)); };
        big = std::make_unique<DistView> (p, slotIndex, P (ids::fxDistOn), P (ids::fxDistType), P (ids::fxDistDrive), P (ids::fxDistWarm));
        big->setCompact (false);
        big->onContext = [this] (juce::Point<int> pt) { if (onContext) onContext (getLocalPoint (big.get(), pt)); };
        addAndMakeVisible (*big);
        t.snap (0.f);
        big->setAlpha (0.f);
        setVisible (true);
        layoutPanel();
        wake();
    }

    void close()
    {
        if (big == nullptr || closing) return;
        closing = true;
        wake();
    }

    void applyPreset (int id) { if (big != nullptr) big->applyPreset (id); }
    void tick() { if (big != nullptr) big->refresh(); }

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
        g.drawText ("WAVE SHAPER", juce::Rectangle<int> ((int) pr.getX() + 22, (int) pr.getY(), 200, kHeaderH), juce::Justification::centredLeft);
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
    void layoutPanel()
    {
        if (big == nullptr) return;
        big->setBounds (panelRect().withTrimmedTop (kHeaderH).reduced (16, 0).withTrimmedBottom (16));
    }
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
        if (big == nullptr) return false;
        const float target = closing ? 0.f : 1.f;
        t.step (target, 320.f, 30.f, dt);
        big->setAlpha (juce::jlimit (0.f, 1.f, t.x));
        if (closing && (t.settled (0.f) || t.x < 0.02f))
        {
            closing = false;
            t.snap (0.f);
            setVisible (false);
            big.reset();
            blurred = juce::Image();
            if (onClosed) onClosed();
            return false;
        }
        return ! t.settled (target);
    }

    std::unique_ptr<DistView> big;
    juce::Image blurred;
    Spring t;
    int slot = 0;
    bool closing = false, hoverClose = false, downOutside = false, downClose = false;
};
}
