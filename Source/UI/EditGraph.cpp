#include "EditGraph.h"

namespace oto::ui
{
namespace
{
const char* kNoteNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

juce::String noteNameOf(int n)
{
    return juce::String(kNoteNames[((n % 12) + 12) % 12]) + juce::String(n / 12 - 1);
}

constexpr int kPadX = 16;
constexpr int kHeaderH = 50;     // target selector, tools, Grid snapping, length info, (Export and the cross)
constexpr int kExportReserve = 110;   // room that the owner needs for the Export button left of the cross
constexpr int kRulerH = 18;
constexpr int kStripH = 30;
constexpr int kGap = 6;
constexpr int kBottomPad = 14;
constexpr float kHandleHit = 10.0f;
} // namespace

//==============================================================================
GraphPanel::GraphPanel(oto::EditSession& p) : proc(p)
{
    for (auto* c : std::initializer_list<juce::Component*> { &targetSel, &btnDraw, &btnSelect, &gridSw, &btnClose })
        addAndMakeVisible(*c);

    setTool(1); // Select mode is the default

    targetSel.onChange = [this](int)
    {
        updateHeader();
        repaint();
    };
    btnDraw.onClick = [this] { setTool(0); };
    btnSelect.onClick = [this] { setTool(1); };
    btnClose.onClick = [this] { if (onClose) onClose(); };
}

GraphPanel::~GraphPanel()
{
    stopTimer();
}

void GraphPanel::refreshSource()
{
    stopTimer();
    frozenView = 0.0;
    zoom = 1.0;
    viewOffset = 0.0;
    selA = selB = 0.0;
    selSeg = false;
    dragMode = DragMode::None;
    dragIndex = -1;
    hoverAnchor = -1;

    waveScale = 1.0f;
    if (auto src = proc.getSource())
    {
        float m = 1.0e-6f;
        for (float v : src->an.peakMax)
            m = juce::jmax(m, std::abs(v));
        for (float v : src->an.peakMin)
            m = juce::jmax(m, std::abs(v));
        waveScale = 0.95f / m;
    }
    resetPitchView();
    repaint();
}

// Fits the visible pitch band to the analysed sample (at least two octaves); the wheel scrolls it from there.
void GraphPanel::resetPitchView()
{
    float lo = 48.0f, hi = 48.0f + kDefaultPitchSpan;
    if (auto src = proc.getSource())
    {
        lo = src->an.pitchLo;
        hi = src->an.pitchHi;
    }
    pitchViewSpan = juce::jlimit(kDefaultPitchSpan, kPitchMaxMidi - kPitchMinMidi, hi - lo);
    pitchViewLo = 0.5f * (lo + hi) - 0.5f * pitchViewSpan;
    scrollPitch(0.0f);
}

void GraphPanel::scrollPitch(float semitones)
{
    pitchViewLo = juce::jlimit(kPitchMinMidi, kPitchMaxMidi - pitchViewSpan, pitchViewLo + semitones);
}

void GraphPanel::setPlayhead(double outPos, bool playingNow, double cue, double end)
{
    if (playingNow == isPlaying && cue == cueOut && end == endOut && (! playingNow || outPos == playOut))
        return;
    isPlaying = playingNow;
    cueOut = cue;
    endOut = end;
    if (playingNow)
        playOut = outPos;
    repaint();
}

//==============================================================================
void GraphPanel::setTool(int m)
{
    toolMode = m;
    btnDraw.setActive(m == 0);
    btnSelect.setActive(m == 1);
    repaint();
}

void GraphPanel::updateHeader()
{
    btnClose.setBounds(getWidth() - kPadX - 32, (kHeaderH - 32) / 2, 32, 32);
    // right of the target selector: the two tools, then the Grid snapping switch
    btnDraw.setBounds(kPadX + 240 + 10, (kHeaderH - 40) / 2, 40, 40);
    btnSelect.setBounds(btnDraw.getRight() + 2, (kHeaderH - 40) / 2, 40, 40);
    gridSw.setBounds(btnSelect.getRight() + 14, 8, gridSw.getIdealWidth(), 34);
}

void GraphPanel::resized()
{
    const int W = getWidth();
    const int H = getHeight();

    targetSel.setBounds(kPadX, 8, 240, 34);
    updateHeader();

    const int w = juce::jmax(1, W - 2 * kPadX);
    plotX0 = (float) kPadX;
    plotW = (float) w;

    int y = kHeaderH;
    rulerRect = { kPadX, y, w, kRulerH };
    y += kRulerH;
    stripRect = { kPadX, y, w, kStripH };
    y += kStripH + kGap;

    const int remain = H - y - kBottomPad;
    const int waveH = juce::jlimit(60, 220, (int) ((float) remain * 0.32f));
    waveRect = { kPadX, y, w, waveH };
    y += waveH + kGap;
    curveRect = { kPadX, y, w, juce::jmax(40, H - y - kBottomPad) };
}

//==============================================================================
double GraphPanel::viewLen() const
{
    if (frozenView > 0.0)
        return frozenView;
    auto src = proc.getSource();
    if (src == nullptr)
        return 1.0;
    const auto& A = proc.getEdit().anchors;
    const double outEnd = A.empty() ? 0.0 : A.back().out;
    // always keep empty room on the right so that the end marker can be dragged out to lengthen the sample
    return juce::jmax(1.0, juce::jmax((double) src->length() * 1.5, outEnd * 1.25));
}

double GraphPanel::maxOutPos() const
{
    auto src = proc.getSource();
    if (src == nullptr)
        return 1.0;
    return (double) oto::maxOutLength(src->sampleRate, src->length()) - 64.0;
}

double GraphPanel::visSpan() const
{
    return viewLen() / juce::jmax(1.0, zoom);
}

double GraphPanel::offset() const
{
    const double base = viewLen();
    return juce::jlimit(0.0, juce::jmax(0.0, base - base / juce::jmax(1.0, zoom)), viewOffset);
}

double GraphPanel::xToOut(float x) const
{
    return offset() + (double) (x - plotX0) / (double) plotW * visSpan();
}

float GraphPanel::outToX(double out) const
{
    return plotX0 + (float) ((out - offset()) / visSpan()) * plotW;
}

double GraphPanel::srcAt(float x) const
{
    auto src = proc.getSource();
    if (src == nullptr)
        return 0.0;
    const auto& A = proc.getEdit().anchors;
    const double o = juce::jlimit(0.0, A.back().out, xToOut(x));
    return juce::jlimit(0.0, (double) (src->length() - 1), outToSrc(A, o));
}

GraphPanel::Region GraphPanel::regionAt(juce::Point<float> p) const
{
    if (rulerRect.toFloat().contains(p))
        return Region::Ruler;
    if (stripRect.toFloat().contains(p))
        return Region::Strip;
    if (waveRect.toFloat().contains(p))
        return Region::Wave;
    if (curveRect.toFloat().contains(p))
        return Region::Curve;
    return Region::None;
}

void GraphPanel::getRange(int t, float& lo, float& hi) const
{
    if (t == TargetPitch)
    {
        lo = pitchViewLo;
        hi = pitchViewLo + pitchViewSpan;
    }
    else if (t == TargetDynamics)
    {
        lo = -90.0f;
        hi = 0.0f;
    }
    else
    {
        lo = -12.0f;
        hi = 12.0f;
    }
}

void GraphPanel::getLimits(int t, float& lo, float& hi) const
{
    if (t == TargetPitch)
    {
        lo = kPitchMinMidi;
        hi = kPitchMaxMidi;
    }
    else
    {
        getRange(t, lo, hi);
    }
}

float GraphPanel::valueToY(int t, float v) const
{
    float lo, hi;
    getRange(t, lo, hi);
    const auto r = curveRect.toFloat().reduced(0.0f, 10.0f);
    return r.getBottom() - (v - lo) / (hi - lo) * r.getHeight();
}

float GraphPanel::yToValue(int t, float y) const
{
    float lo, hi;
    getRange(t, lo, hi);
    const auto r = curveRect.toFloat().reduced(0.0f, 10.0f);
    const float f = juce::jlimit(0.0f, 1.0f, (r.getBottom() - y) / r.getHeight());
    return lo + f * (hi - lo);
}

// The value of the nearest grid line of the target (the lines drawn in the curve area)
float GraphPanel::snapToGrid(int t, float v) const
{
    float lo, hi, limLo, limHi;
    getRange(t, lo, hi);
    getLimits(t, limLo, limHi);
    const float step = gridStep(t);
    const float base = (t == TargetPitch) ? 0.0f : lo;
    const float snapped = base + std::round((v - base) / step) * step;
    return juce::jlimit(limLo, limHi, snapped);
}

juce::Colour GraphPanel::targetColour(int t) const
{
    const auto& P = pal();
    if (t == TargetPitch)
        return P.primary;
    if (t == TargetFormant)
        return P.tertiary;
    return P.onSurfaceVariant;
}

std::vector<float>& GraphPanel::curveOf(oto::EditState& e, int t) const
{
    return t == TargetPitch ? e.pitch : (t == TargetFormant ? e.formant : e.dyn);
}

const std::vector<float>& GraphPanel::curveOf(const oto::EditState& e, int t) const
{
    return t == TargetPitch ? e.pitch : (t == TargetFormant ? e.formant : e.dyn);
}

//==============================================================================
void GraphPanel::paint(juce::Graphics& g)
{
    const auto& P = pal();
    g.setColour(P.container);
    g.fillRoundedRectangle(getLocalBounds().toFloat(), 22.0f);

    for (const auto& r : { stripRect, waveRect, curveRect })
    {
        g.setColour(P.containerHigh.withAlpha(0.65f));
        g.fillRoundedRectangle(r.toFloat(), 12.0f);
    }

    auto src = proc.getSource();
    if (src == nullptr)
    {
        g.setColour(P.onSurfaceVariant);
        g.setFont(font(15.0f, true));
        g.drawText("No sample", waveRect.getUnion(curveRect), juce::Justification::centred);
        return;
    }

    const auto& es = proc.getEdit();
    if (es.anchors.size() < 2)
        return;

    // length info next to the header buttons
    {
        const double outEnd = es.anchors.back().out;
        const double sec = outEnd / src->sampleRate;
        const double ratio = outEnd / (double) juce::jmax(1, src->length());
        const int x0 = gridSw.getRight() + 10;
        const int x1 = btnClose.getX() - 10 - kExportReserve;
        if (x1 - x0 > 90)
        {
            g.setColour(P.onSurfaceVariant);
            g.setFont(font(12.5f));
            g.drawText("Length  " + juce::String(sec, 2) + " s    x" + juce::String(ratio, 2),
                       juce::Rectangle<int>(x0, 8, x1 - x0, 34), juce::Justification::centredRight);
        }
    }

    drawRuler(g, *src);
    drawWave(g, waveRect, false, *src, es);
    drawCurveArea(g, *src, es);
    drawSelection(g);
    drawAnchors(g, es);
    drawRange(g);
    drawPlayhead(g);
}

void GraphPanel::drawRuler(juce::Graphics& g, const SourceData& sd)
{
    const auto& P = pal();
    const double sr = sd.sampleRate;
    const double t0 = offset() / sr;
    const double span = visSpan() / sr;
    static const double steps[] = { 0.001, 0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0, 30.0, 60.0 };
    double step = steps[14];
    for (double s : steps)
        if (s / span * (double) plotW >= 70.0)
        {
            step = s;
            break;
        }
    const int decimals = step >= 1.0 ? 1 : (step >= 0.01 ? 2 : 3);

    // scroll indicator while zoomed in
    if (zoom > 1.001)
    {
        const double base = viewLen();
        g.setColour(P.outline.withAlpha(0.25f));
        g.fillRoundedRectangle(plotX0, (float) rulerRect.getY(), plotW, 3.0f, 1.5f);
        g.setColour(P.primary.withAlpha(0.75f));
        g.fillRoundedRectangle(plotX0 + (float) (offset() / base) * plotW, (float) rulerRect.getY(),
                               juce::jmax(6.0f, plotW / (float) zoom), 3.0f, 1.5f);
    }

    g.setFont(font(11.0f));
    for (double t = std::ceil(t0 / step) * step; t <= t0 + span; t += step)
    {
        const float x = plotX0 + (float) ((t - t0) / span) * plotW;
        g.setColour(P.outline);
        g.fillRect(x - 0.5f, (float) rulerRect.getBottom() - 5.0f, 1.0f, 5.0f);
        g.setColour(P.onSurfaceVariant);
        g.drawText(juce::String(t, decimals) + "s", (int) x + 4, rulerRect.getY() + 2, 64, rulerRect.getHeight() - 2,
                   juce::Justification::centredLeft);
    }
}

void GraphPanel::drawWave(juce::Graphics& g, juce::Rectangle<int> r, bool faint, const SourceData& sd,
                          const EditState& es)
{
    const auto& P = pal();
    const auto& A = es.anchors;
    const int nb = (int) sd.an.peakMin.size();
    if (nb <= 0 || A.size() < 2)
        return;

    const double outEnd = A.back().out;
    const float midY = (float) r.getCentreY();
    const float halfH = (float) r.getHeight() * 0.46f;
    const float cueX = outToX(cueOut);
    const float endX = outToX(endOut);

    g.saveState();
    g.reduceClipRegion(r);

    if (! faint)
    {
        g.setColour(P.outlineVariant.withAlpha(0.7f));
        g.fillRect((float) r.getX(), midY - 0.5f, (float) r.getWidth(), 1.0f);
    }

    for (float x = (float) r.getX() + 2.0f; x < (float) r.getRight() - 2.0f; x += 3.0f)
    {
        const double o0 = xToOut(x);
        if (o0 >= outEnd)
            break;
        const double o1 = juce::jmin(xToOut(x + 2.0f), outEnd);
        const double s0 = outToSrc(A, juce::jmax(0.0, o0));
        const double s1 = outToSrc(A, o1);
        float mn = 1.0e9f, mx = -1.0e9f;
        if (s1 - s0 < (double) kPeakBlock)
        {
            // zoomed in: read the real samples so the shape stays smooth
            const int n = sd.audio.getNumSamples();
            const int i0 = juce::jlimit(0, n - 1, (int) std::floor(s0));
            const int i1 = juce::jlimit(i0, n - 1, (int) std::ceil(s1));
            for (int ch = 0; ch < sd.audio.getNumChannels(); ++ch)
            {
                const float* d = sd.audio.getReadPointer(ch);
                for (int i = i0; i <= i1; ++i)
                {
                    mn = juce::jmin(mn, d[i]);
                    mx = juce::jmax(mx, d[i]);
                }
            }
        }
        else
        {
            const int b0 = juce::jlimit(0, nb - 1, (int) (s0 / kPeakBlock));
            const int b1 = juce::jlimit(b0, nb - 1, (int) (s1 / kPeakBlock));
            for (int b = b0; b <= b1; ++b)
            {
                mn = juce::jmin(mn, sd.an.peakMin[(size_t) b]);
                mx = juce::jmax(mx, sd.an.peakMax[(size_t) b]);
            }
        }
        const float y1 = midY - mx * waveScale * halfH;
        const float y2 = midY - mn * waveScale * halfH;

        if (faint)
            g.setColour(P.outlineVariant.withAlpha(0.8f));
        else
            g.setColour((x < cueX || x > endX) ? P.outlineVariant : P.primary.withAlpha(0.9f));
        g.fillRoundedRectangle(x, y1, 2.0f, juce::jmax(2.0f, y2 - y1), 1.0f);
    }
    g.restoreState();
}

juce::Path GraphPanel::buildPath(int t, const std::vector<float>& vals, const SourceData& sd, const EditState& es,
                                 bool voicedOnly) const
{
    juce::Path p;
    bool pen = false;
    const auto& an = sd.an;
    const auto& A = es.anchors;
    const double outEnd = A.back().out;
    const int x0 = curveRect.getX();
    const int x1 = curveRect.getRight();

    for (int x = x0; x <= x1; ++x)
    {
        const double o = xToOut((float) x);
        if (o > outEnd)
            break;
        const double fr = outToSrc(A, juce::jmax(0.0, o)) / (double) kHop;
        if (voicedOnly && ! an.voiced[(size_t) frameIndex(fr, an.numFrames)])
        {
            pen = false;
            continue;
        }
        const float y = valueToY(t, valueAtFrameSeg(vals, fr, A));
        if (! pen)
        {
            p.startNewSubPath((float) x, y);
            pen = true;
        }
        else
        {
            p.lineTo((float) x, y);
        }
    }
    return p;
}

void GraphPanel::drawCurveArea(juce::Graphics& g, const SourceData& sd, const EditState& es)
{
    const auto& P = pal();
    const auto r = curveRect;
    const int tgt = target();

    g.saveState();
    g.reduceClipRegion(r);

    drawWave(g, r, true, sd, es);

    float lo, hi;
    getRange(tgt, lo, hi);

    // grid of the active target
    g.setFont(font(11.0f));
    if (tgt == TargetPitch)
    {
        const float pxPerSemi = (float) r.getHeight() / (hi - lo);
        for (int m = (int) std::ceil(lo); m <= (int) std::floor(hi); ++m)
        {
            const bool major = (m % 12) == 0;
            if (! major && pxPerSemi < 9.0f)
                continue;
            const float y = valueToY(tgt, (float) m);
            g.setColour(P.outline.withAlpha(major ? 0.55f : 0.2f));
            g.fillRect((float) r.getX(), y - 0.5f, (float) r.getWidth(), 1.0f);
            if (major)
            {
                g.setColour(P.onSurfaceVariant);
                g.drawText(noteNameOf(m), r.getX() + 8, (int) y - 13, 40, 12, juce::Justification::left);
            }
        }
    }
    else
    {
        const float step = (tgt == TargetDynamics) ? 15.0f : 6.0f;
        for (float v = lo; v <= hi + 0.01f; v += step)
        {
            const float y = valueToY(tgt, v);
            const bool zero = (tgt == TargetFormant && std::abs(v) < 0.01f);
            g.setColour(P.outline.withAlpha(zero ? 0.6f : 0.25f));
            g.fillRect((float) r.getX(), y - 0.5f, (float) r.getWidth(), 1.0f);
            g.setColour(P.onSurfaceVariant);
            g.drawText(juce::String((int) std::lround(v)) + (tgt == TargetDynamics ? " dB" : " st"), r.getX() + 8,
                       (int) y - 13, 60, 12, juce::Justification::left);
        }
    }

    // target title
    {
        static const char* titles[NumTargets] = { "PITCH", "FORMANT", "DYNAMICS" };
        g.setColour(targetColour(tgt));
        g.setFont(font(11.5f, true));
        g.drawText(titles[tgt], r.getRight() - 110, r.getY() + 6, 100, 14, juce::Justification::centredRight);
    }

    // pitch: where the visible band sits inside the whole editable range
    if (tgt == TargetPitch)
    {
        const float full = kPitchMaxMidi - kPitchMinMidi;
        const float h = (float) r.getHeight() - 8.0f;
        const float top = (float) r.getY() + 4.0f;
        const float x = (float) r.getRight() - 6.0f;
        const float thumbH = juce::jmax(10.0f, h * pitchViewSpan / full);
        const float thumbY = top + (h - thumbH) * (1.0f - (pitchViewLo - kPitchMinMidi) / juce::jmax(1.0f, full - pitchViewSpan));
        g.setColour(P.outline.withAlpha(0.25f));
        g.fillRoundedRectangle(x, top, 3.0f, h, 1.5f);
        g.setColour(P.primary.withAlpha(0.7f));
        g.fillRoundedRectangle(x, thumbY, 3.0f, thumbH, 1.5f);
    }

    // other targets: dimmed
    for (int t = 0; t < NumTargets; ++t)
    {
        if (t == tgt)
            continue;
        g.setColour(targetColour(t).withAlpha(0.4f));
        g.strokePath(buildPath(t, curveOf(es, t), sd, es, false),
                     juce::PathStrokeType(1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // analysed original of the active target
    if (tgt == TargetPitch)
    {
        g.setColour(P.onSurfaceVariant.withAlpha(0.5f));
        g.strokePath(buildPath(tgt, sd.an.midi, sd, es, true), juce::PathStrokeType(1.5f));
    }
    else if (tgt == TargetDynamics)
    {
        g.setColour(P.onSurfaceVariant.withAlpha(0.5f));
        g.strokePath(buildPath(tgt, sd.an.db, sd, es, false), juce::PathStrokeType(1.5f));
    }

    // edited line of the active target
    g.setColour(targetColour(tgt));
    g.strokePath(buildPath(tgt, curveOf(es, tgt), sd, es, false),
                 juce::PathStrokeType(2.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    g.restoreState();
}

void GraphPanel::drawSelection(juce::Graphics& g)
{
    if (! hasSelection())
    {
        // Select mode: highlight the part between two points that a click would pick
        if (selectMode() && hoverSegB > hoverSegA)
        {
            const auto& Ah = proc.getEdit().anchors;
            if (Ah.size() >= 2)
            {
                const float hx0 = outToX(srcToOut(Ah, hoverSegA));
                const float hx1 = outToX(srcToOut(Ah, hoverSegB));
                const auto rr = juce::Rectangle<float>(hx0, (float) curveRect.getY(), hx1 - hx0, (float) curveRect.getHeight())
                                    .getIntersection(curveRect.toFloat());
                g.setColour(pal().primary.withAlpha(0.10f));
                g.fillRect(rr);
            }
        }
        return;
    }
    const auto& P = pal();
    const auto& A = proc.getEdit().anchors;
    const float x0 = outToX(srcToOut(A, selA));
    const float x1 = outToX(srcToOut(A, selB));
    for (const auto& r : { stripRect, waveRect, curveRect })
    {
        const auto rr = juce::Rectangle<float>(x0, (float) r.getY(), x1 - x0, (float) r.getHeight())
                            .getIntersection(r.toFloat());
        g.setColour(P.primary.withAlpha(0.16f));
        g.fillRect(rr);
        g.setColour(P.primary.withAlpha(0.6f));
        g.fillRect(rr.getX(), rr.getY(), 1.0f, rr.getHeight());
        g.fillRect(rr.getRight() - 1.0f, rr.getY(), 1.0f, rr.getHeight());
    }
}

void GraphPanel::drawAnchors(juce::Graphics& g, const EditState& es)
{
    const auto& P = pal();
    const auto& A = es.anchors;
    const float cy = (float) stripRect.getCentreY();
    const float xEnd = outToX(A.back().out);

    // area beyond the end of the edited sample
    for (const auto& r : { waveRect, curveRect })
        if (xEnd < (float) r.getRight())
        {
            g.setColour(P.container.withAlpha(0.55f));
            g.fillRect(juce::Rectangle<float>(xEnd, (float) r.getY(), (float) r.getRight() - xEnd, (float) r.getHeight())
                           .getIntersection(r.toFloat()));
        }

    // time strip: bar showing the current length
    g.setColour(P.primary.withAlpha(0.3f));
    {
        const float xs = juce::jmax(plotX0, outToX(0.0));
        const float xe = juce::jmin(xEnd, plotX0 + plotW);
        if (xe > xs)
            g.fillRoundedRectangle(juce::Rectangle<float>(xs, cy - 2.0f, xe - xs, 4.0f), 2.0f);
    }

    g.setColour(P.onSurfaceVariant);
    g.setFont(font(10.5f, true));
    g.drawText("TIME", stripRect.getX() + 8, stripRect.getY() + 2, 44, 12, juce::Justification::centredLeft);

    // stretch ratio of each segment
    g.setFont(font(10.5f));
    for (size_t i = 1; i < A.size(); ++i)
    {
        const float xa = juce::jmax(plotX0, outToX(A[i - 1].out));
        const float xb = juce::jmin(plotX0 + plotW, outToX(A[i].out));
        if (xb - xa > 90.0f)
        {
            const double ratio = (A[i].out - A[i - 1].out) / (A[i].src - A[i - 1].src);
            g.setColour(P.onSurfaceVariant);
            g.drawText("x" + juce::String(ratio, 2),
                       juce::Rectangle<float>(xa + 30.0f, (float) stripRect.getY() + 12.0f, xb - xa - 30.0f, 16.0f),
                       juce::Justification::centred);
        }
    }

    // markers
    const float top = (float) waveRect.getY();
    const float bottom = (float) curveRect.getBottom();

    // ghost: where a click on the time strip would add a point, with its time
    if (hoverStripX >= 0.0f && dragMode == DragMode::None)
    {
        const double o = xToOut(hoverStripX);
        if (o > 0.0 && o < A.back().out)
        {
            g.setColour(P.primary.withAlpha(0.35f));
            g.fillRect(hoverStripX - 0.5f, top, 1.0f, bottom - top);
            const auto gh = juce::Rectangle<float>(0.0f, 0.0f, 12.0f, 20.0f).withCentre({ hoverStripX, cy });
            g.fillRoundedRectangle(gh, 6.0f);
            if (auto srcPtr = proc.getSource())
            {
                g.setColour(P.onSurface);
                g.setFont(font(10.5f, true));
                const bool left = hoverStripX > plotX0 + plotW - 80.0f;
                g.drawText(juce::String(o / srcPtr->sampleRate, 4) + " s",
                           juce::Rectangle<float>(left ? hoverStripX - 78.0f : hoverStripX + 10.0f, cy - 8.0f, 68.0f, 16.0f),
                           left ? juce::Justification::centredRight : juce::Justification::centredLeft);
            }
        }
    }
    for (size_t i = 1; i < A.size(); ++i)
    {
        const float x = outToX(A[i].out);
        if (x < plotX0 - 2.0f || x > plotX0 + plotW + 2.0f)
            continue;
        const bool last = (i == A.size() - 1);
        const auto col = last ? P.tertiary : P.primary;

        g.setColour(col.withAlpha(0.55f));
        g.fillRect(x - 0.5f, top, 1.0f, bottom - top);

        const float s = ((int) i == hoverAnchor || (int) i == dragIndex) ? 1.18f : 1.0f;
        const auto h = juce::Rectangle<float>(0.0f, 0.0f, 14.0f * s, 22.0f * s).withCentre({ x, cy });
        g.setColour(col);
        g.fillRoundedRectangle(h, h.getWidth() * 0.5f);
        g.setColour(P.onPrimary);
        g.fillRect(h.getCentreX() - 1.0f, h.getCentreY() - 4.0f, 2.0f, 8.0f);
    }
}

// Start / End: the part outside the range is dimmed, End gets its own marker.
void GraphPanel::drawRange(juce::Graphics& g)
{
    const auto& P = pal();
    const auto& A = proc.getEdit().anchors;
    if (A.size() < 2)
        return;
    const float xStart = outToX(cueOut);
    const float xEnd = outToX(endOut);
    const float xLen = outToX(A.back().out);

    for (const auto& r : { waveRect, curveRect })
    {
        g.setColour(P.container.withAlpha(0.6f));
        if (xStart > (float) r.getX())
            g.fillRect(juce::Rectangle<float>((float) r.getX(), (float) r.getY(),
                                              juce::jmin(xStart, (float) r.getRight()) - (float) r.getX(),
                                              (float) r.getHeight()));
        if (xEnd < xLen)
            g.fillRect(juce::Rectangle<float>(xEnd, (float) r.getY(), xLen - xEnd, (float) r.getHeight())
                           .getIntersection(r.toFloat()));
    }

    // Start line: always visible, also while playing (the playhead is drawn separately)
    if (xStart >= plotX0 - 1.0f && xStart <= plotX0 + plotW + 1.0f)
    {
        g.setColour(P.primary);
        g.fillRect(xStart - 1.0f, (float) stripRect.getY(), 2.0f, (float) (curveRect.getBottom() - stripRect.getY()));
        juce::Path flag;
        const float yb = (float) rulerRect.getBottom();
        flag.addTriangle(xStart - 1.0f, yb - 10.0f, xStart + 7.0f, yb - 10.0f, xStart - 1.0f, yb - 1.0f);
        g.fillPath(flag);
    }

    if (xEnd >= plotX0 - 1.0f && xEnd <= plotX0 + plotW + 1.0f)
    {
        g.setColour(P.tertiary);
        g.fillRect(xEnd - 1.0f, (float) stripRect.getY(), 2.0f, (float) (curveRect.getBottom() - stripRect.getY()));
        juce::Path flag;
        const float yb = (float) rulerRect.getBottom();
        flag.addTriangle(xEnd - 7.0f, yb - 10.0f, xEnd + 1.0f, yb - 10.0f, xEnd + 1.0f, yb - 1.0f);
        g.fillPath(flag);
    }
}

void GraphPanel::drawPlayhead(juce::Graphics& g)
{
    const auto& P = pal();
    if (! isPlaying)
        return; // while stopped the Start line is the only marker
    const double pos = playOut;
    const float x = outToX(pos);
    if (x < plotX0 - 1.0f || x > plotX0 + plotW + 1.0f)
        return;

    const float top = (float) stripRect.getY();
    const float bottom = (float) curveRect.getBottom();
    g.setColour(P.onSurface.withAlpha(isPlaying ? 0.9f : 0.5f));
    g.fillRect(x - 1.0f, top, 2.0f, bottom - top);

    juce::Path tri;
    const float yb = (float) rulerRect.getBottom();
    tri.addTriangle(x - 6.0f, yb - 10.0f, x + 6.0f, yb - 10.0f, x, yb - 1.0f);
    g.fillPath(tri);

    if (isPlaying)
    {
        const float cy = (float) waveRect.getCentreY();
        g.fillEllipse(x - 4.5f, cy - 4.5f, 9.0f, 9.0f);
        g.setColour(P.container);
        g.fillEllipse(x - 2.0f, cy - 2.0f, 4.0f, 4.0f);
    }
}

//==============================================================================
int GraphPanel::hitAnchor(float x) const
{
    const auto& A = proc.getEdit().anchors;
    int best = -1;
    float bestD = kHandleHit;
    for (int i = 1; i < (int) A.size(); ++i)
    {
        const float d = std::abs(outToX(A[(size_t) i].out) - x);
        if (d <= bestD) // on a tie the later point (drawn on top, e.g. End) wins
        {
            bestD = d;
            best = i;
        }
    }
    return best;
}

void GraphPanel::startAnchorDrag(int idx, float mouseX)
{
    const auto& A = proc.getEdit().anchors;
    if (idx < 1 || idx >= (int) A.size())
        return;
    dragIndex = idx;
    pinNext = false;
    dragStartX = mouseX;
    dragMoved = false;
    dragMode = DragMode::Anchor;
    frozenView = viewLen();
    grabDx = outToX(A[(size_t) idx].out) - mouseX;
    lastMouseX = mouseX;
    if (idx == (int) A.size() - 1)
        startTimerHz(30); // auto-extends the view while the end marker is held at the right edge
}

void GraphPanel::dragAnchor(float x, bool pin)
{
    if (dragIndex < 1)
        return;
    const double newOut = juce::jmax(0.0, xToOut(x + grabDx));
    const double cap = maxOutPos();
    const double gap = kMinOutGap;
    const size_t i = (size_t) dragIndex;

    proc.modifyEdit(
        [&](EditState& e)
        {
            auto& A = e.anchors;
            if (i >= A.size())
                return;

            // There is no per-segment stretch limit: a point can be pulled as far as it likes. A point (the End
            // marker included) stops when it reaches the point before it, and the whole edited sample has a
            // maximum length.
            const double lo = A[i - 1].out + gap;
            const bool keepNext = pin && i + 1 < A.size();
            double hi;
            if (keepNext)
                hi = A[i + 1].out - gap; // Shift held: the next point stays where it is
            else
                hi = cap - (A.back().out - A[i].out); // default: later points move along (ripple)
            if (hi < lo)
                return;

            const double target = juce::jlimit(lo, hi, newOut);
            const double d = target - A[i].out;
            A[i].out = target;

            if (! keepNext)
                for (size_t j = i + 1; j < A.size(); ++j)
                    A[j].out += d;
        });
}

void GraphPanel::timerCallback()
{
    if (dragMode != DragMode::Anchor || dragIndex < 1)
    {
        stopTimer();
        return;
    }
    const auto& A = proc.getEdit().anchors;
    if (dragIndex != (int) A.size() - 1 || ! dragMoved)
        return;

    // Auto-extend only while the mouse itself is pushed against the right edge of the graph and was moved to the
    // right of where it was pressed. (Looking at the marker position instead made the view grow under the cursor
    // whenever the End marker sat near the right edge, which pushed it back and made it impossible to shorten.)
    const float u = (lastMouseX - plotX0) / plotW;
    if (u > 0.97f && lastMouseX > dragStartX + 4.0f)
    {
        const double cap = maxOutPos() * 1.1;
        frozenView = juce::jmax(frozenView, juce::jmin(frozenView * 1.03, cap));
        dragAnchor(lastMouseX, pinNext);
        repaint();
    }
}

int GraphPanel::addAnchor(float x)
{
    auto src = proc.getSource();
    if (src == nullptr)
        return -1;

    const double s = srcAt(x);
    const double len = (double) src->length();
    const double minGap = 64.0; // samples; zoom in to place points close together
    int result = -1;

    proc.modifyEdit(
        [&](EditState& e)
        {
            auto& A = e.anchors;
            if (s < minGap || s > len - minGap)
                return;
            size_t pos = 1;
            while (pos < A.size() && A[pos].src < s)
                ++pos;
            if (pos >= A.size())
                return;
            if (s - A[pos - 1].src < minGap || A[pos].src - s < minGap)
                return;
            Anchor a;
            a.src = s;
            a.out = srcToOut(A, s);
            A.insert(A.begin() + (long) pos, a);
            result = (int) pos;
        });
    repaint();
    return result;
}

void GraphPanel::removeAnchor(int idx)
{
    proc.modifyEdit(
        [idx](EditState& e)
        {
            auto& A = e.anchors;
            if (idx > 0 && idx < (int) A.size() - 1)
                A.erase(A.begin() + idx);
        });
    hoverAnchor = -1;
    repaint();
}

void GraphPanel::resetTime()
{
    proc.beginGesture();
    auto src = proc.getSource();
    if (src == nullptr)
        return;
    const int len = src->length();
    proc.modifyEdit(
        [len](EditState& e)
        {
            e.anchors.clear();
            e.anchors.push_back({ 0.0, 0.0 });
            e.anchors.push_back({ (double) len, (double) len });
        });
    repaint();
}

void GraphPanel::clearSelection()
{
    selA = selB = 0.0;
    selSeg = false;
    repaint();
}

void GraphPanel::seekTo(float x)
{
    const auto& A = proc.getEdit().anchors;
    if (A.size() < 2)
        return;
    const double out = juce::jlimit(0.0, juce::jmax(0.0, A.back().out - 2.0), xToOut(x));
    proc.playFrom(out);
    lastSeekX = x;
    lastSeekMs = juce::Time::getMillisecondCounter();
    cueOut = out;
    playOut = out;
    isPlaying = true;
    repaint();
}

// Range View: removes everything outside Start..End from the edit (there is no way back).
void GraphPanel::applyRangeView()
{
    proc.cropToRange();      // does nothing when there is no range
    repaint();
}

// Frame range of the current selection. A part picked between two time points covers exactly the frames of that
// part (the frame that starts the next part is not included); a hand-made selection covers the frames inside it.
bool GraphPanel::selectionFrames(int n, int& f0, int& f1) const
{
    if (n <= 0 || ! hasSelection())
        return false;
    f0 = juce::jlimit(0, n - 1, (int) std::ceil(selA / (double) kHop));
    if (selSeg)
    {
        const auto& A = proc.getEdit().anchors;
        const bool lastSeg = ! A.empty() && selB >= A.back().src - 0.5;
        f1 = lastSeg ? n - 1 : juce::jlimit(0, n - 1, (int) std::ceil(selB / (double) kHop) - 1);
        return f1 >= f0;
    }
    f1 = juce::jlimit(0, n - 1, (int) std::floor(selB / (double) kHop));
    if (f1 < f0)
        f1 = f0;
    return true;
}

bool GraphPanel::segmentAt(float x, double& a, double& b) const
{
    const auto& A = proc.getEdit().anchors;
    if (A.size() < 2)
        return false;
    const double s = srcAt(x);
    for (size_t i = 1; i < A.size(); ++i)
    {
        if (s <= A[i].src || i + 1 == A.size())
        {
            a = A[i - 1].src;
            b = A[i].src;
            return true;
        }
    }
    return false;
}

bool GraphPanel::insideSelection(float x) const
{
    if (! hasSelection())
        return false;
    const auto& A = proc.getEdit().anchors;
    if (A.size() < 2)
        return false;
    const float x0 = outToX(srcToOut(A, selA));
    const float x1 = outToX(srcToOut(A, selB));
    return x >= x0 && x <= x1;
}

// Moves every value of the selected range up or down by the same amount (shape is kept).
void GraphPanel::applyMove(float y, bool stepped)
{
    const int tgt = target();
    const int n = (int) moveBase.size();
    if (n == 0)
        return;

    float lo, hi, limLo, limHi;
    getRange(tgt, lo, hi);
    getLimits(tgt, limLo, limHi);
    const auto r = curveRect.toFloat().reduced(0.0f, 10.0f);
    float delta = (moveStartY - y) / r.getHeight() * (hi - lo);

    // no selection: the whole curve moves; with a selection only the selected part moves
    int f0 = 0, f1 = n - 1;
    if (! moveWhole && hasSelection())
    {
        if (! selectionFrames(n, f0, f1))
            return;
    }

    if (gridSnap())
    {
        // Grid snapping: the part lands on a grid line and then goes up / down one grid step (one semitone for
        // Pitch) at a time. The curve is analysed, so its values are not on the grid; the average of the moved
        // frames is what is snapped, and the shape of the part is kept.
        // (Pitch: only voiced frames count, the unvoiced ones follow them)
        const auto srcData = proc.getSource();
        const bool useVoiced = tgt == TargetPitch && srcData != nullptr && (int) srcData->an.voiced.size() == n;
        double sum = 0.0;
        int cnt = 0;
        for (int k = f0; k <= f1; ++k)
            if (! useVoiced || srcData->an.voiced[(size_t) k])
            {
                sum += (double) moveBase[(size_t) k];
                ++cnt;
            }
        if (cnt == 0)
        {
            for (int k = f0; k <= f1; ++k)
                sum += (double) moveBase[(size_t) k];
            cnt = f1 - f0 + 1;
        }
        const float ref = (float) (sum / (double) cnt);
        delta = snapToGrid(tgt, ref + delta) - ref;
    }
    else if (stepped && tgt != TargetDynamics)
        delta = std::round(delta);

    float mn = 1.0e9f, mx = -1.0e9f;
    for (int k = f0; k <= f1; ++k)
    {
        mn = juce::jmin(mn, moveBase[(size_t) k]);
        mx = juce::jmax(mx, moveBase[(size_t) k]);
    }
    // keep the whole range inside the axis, so the shape is never squashed at the edges
    if (mn >= limLo && mx <= limHi)
        delta = juce::jlimit(limLo - mn, limHi - mx, delta);

    proc.modifyEdit(
        [&](EditState& e)
        {
            auto& v = curveOf(e, tgt);
            if ((int) v.size() != n)
                return;
            for (int k = f0; k <= f1; ++k)
                v[(size_t) k] = moveBase[(size_t) k] + delta;
            if (tgt == TargetPitch)
                if (auto src = proc.getSource())
                    relinkUnvoiced(v, moveBase, src->an, nearestVoiced(src->an.voiced));
        });
}

void GraphPanel::drawAt(juce::Point<float> p)
{
    auto src = proc.getSource();
    if (src == nullptr)
        return;

    const auto& A = proc.getEdit().anchors;
    const int tgt = target();
    const double o = juce::jlimit(0.0, A.back().out, xToOut(p.x));
    const double fr = outToSrc(A, o) / (double) kHop;
    float v = yToValue(tgt, p.y);
    if (gridSnap())
        v = snapToGrid(tgt, v);
    const double f0 = lastFrame < 0.0 ? fr : lastFrame;
    const float v0 = lastFrame < 0.0 ? v : lastValue;
    const bool sel = hasSelection();
    const double selF0 = selA / (double) kHop;
    const double selF1 = selB / (double) kHop;

    proc.modifyEdit(
        [&](EditState& e)
        {
            auto& vec = curveOf(e, tgt);
            const int n = (int) vec.size();
            if (n == 0)
                return;
            const int a = juce::jlimit(0, n - 1, (int) std::floor(juce::jmin(f0, fr)));
            const int b = juce::jlimit(0, n - 1, (int) std::ceil(juce::jmax(f0, fr)));
            for (int k = a; k <= b; ++k)
            {
                if (sel && ((double) k < selF0 || (double) k > selF1))
                    continue;
                const double dd = fr - f0;
                const double t = std::abs(dd) < 1.0e-9 ? 1.0 : juce::jlimit(0.0, 1.0, ((double) k - f0) / dd);
                vec[(size_t) k] = v0 + (v - v0) * (float) t;
            }
        });

    lastFrame = fr;
    lastValue = v;
}

void GraphPanel::applyOp(int op)
{
    proc.beginGesture();
    auto src = proc.getSource();
    if (src == nullptr)
        return;

    const int tgt = target();
    const auto& an = src->an;
    const int n = an.numFrames;
    // With a selection (a hand-made range, or the part between two points picked by a click in Select mode)
    // the operation only touches that part; without one it works on the whole curve.
    int f0 = 0, f1 = n - 1;
    if (hasSelection() && ! selectionFrames(n, f0, f1))
        return;

    auto active = [&](int i) -> bool
    {
        if (tgt == TargetPitch)
            return an.voiced[(size_t) i] != 0;
        if (tgt == TargetDynamics)
            return an.db[(size_t) i] > -60.0f;
        return true;
    };

    proc.modifyEdit(
        [&](EditState& e)
        {
            auto& v = curveOf(e, tgt);
            if ((int) v.size() != n)
                return;
            const std::vector<float> before = v;

            if (op == OpFlatten)
            {
                // mean of the active frames in range (voiced for Pitch, audible for Dynamics), then the whole
                // range gets exactly that value. Dynamics keeps silent frames silent.
                double sum = 0.0;
                int cnt = 0;
                for (int i = f0; i <= f1; ++i)
                    if (active(i))
                    {
                        sum += v[(size_t) i];
                        ++cnt;
                    }
                if (cnt > 0)
                {
                    const float m = (float) (sum / cnt);
                    for (int i = f0; i <= f1; ++i)
                    {
                        if (tgt == TargetDynamics && ! active(i))
                            continue;
                        v[(size_t) i] = m;
                    }
                }
            }
            else if (op == OpSmooth)
            {
                const int R = 4;
                for (int pass = 0; pass < 2; ++pass)
                {
                    const std::vector<float> tmp = v;
                    for (int i = f0; i <= f1; ++i)
                    {
                        if (! active(i))
                            continue;
                        double s = 0.0;
                        int c = 0;
                        for (int j = juce::jmax(0, i - R); j <= juce::jmin(n - 1, i + R); ++j)
                            if (active(j))
                            {
                                s += tmp[(size_t) j];
                                ++c;
                            }
                        if (c > 0)
                            v[(size_t) i] = (float) (s / c);
                    }
                }
            }
            else if (op == OpSnap)
            {
                if (tgt == TargetPitch)
                    for (int i = f0; i <= f1; ++i)
                        if (active(i))
                            v[(size_t) i] = std::round(v[(size_t) i]);
            }
            else if (op == OpReset)
            {
                for (int i = f0; i <= f1; ++i)
                {
                    if (tgt == TargetPitch)
                        v[(size_t) i] = an.midi[(size_t) i];
                    else if (tgt == TargetDynamics)
                        v[(size_t) i] = an.db[(size_t) i];
                    else
                        v[(size_t) i] = 0.0f;
                }
            }
            if (tgt == TargetPitch)
                relinkUnvoiced(v, before, an, nearestVoiced(an.voiced));
        });
    repaint();
}

//==============================================================================
void GraphPanel::mouseDown(const juce::MouseEvent& e)
{
    proc.beginGesture();
    dragMode = DragMode::None;
    auto src = proc.getSource();

    // middle button (wheel click): drag scrolls the time axis
    if (e.mods.isMiddleButtonDown() && src != nullptr)
    {
        dragMode = DragMode::Pan;
        panStartX = e.position.x;
        panStartOffset = offset();
        setMouseCursor(juce::MouseCursor::DraggingHandCursor);
        return;
    }
    const auto p = e.position;
    const Region reg = regionAt(p);

    if (src == nullptr)
    {
        if ((reg == Region::Wave || reg == Region::Curve) && onClickEmpty)
            onClickEmpty();
        return;
    }
    if (reg == Region::None)
        return;

    // ruler and waveform: click = play from here (works while playing, any number of times)
    if (reg == Region::Ruler || reg == Region::Wave)
    {
        if (e.mods.isPopupMenu())
        {
            clearSelection();
            return;
        }
        if (e.mods.isShiftDown())
        {
            // Shift+click: set the End position (playback stops there), no playback change
            const auto& A = proc.getEdit().anchors;
            if (A.size() >= 2)
            {
                proc.setEndFromOut(juce::jlimit(0.0, A.back().out, xToOut(p.x)));
            }
            return;
        }
        dragMode = DragMode::Seek;
        seekTo(p.x);
        return;
    }

    // time strip: stretch points
    if (reg == Region::Strip)
    {
        const int idx = hitAnchor(p.x);
        if (e.mods.isPopupMenu())
        {
            if (idx > 0)
                removeAnchor(idx);
            else
                clearSelection();
            return;
        }
        if (idx > 0)
        {
            startAnchorDrag(idx, p.x);
            return;
        }
        const int ni = addAnchor(p.x);
        if (ni > 0)
            startAnchorDrag(ni, p.x);
        return;
    }

    // curve editor: right click opens the menu (Flatten / Smooth / Snap / Reset); a picked part stays picked
    if (e.mods.isPopupMenu())
    {
        if (onContext)
            onContext(e.getPosition(), target() == TargetPitch, hasSelection());
        return;
    }
    if (e.mods.isShiftDown())
    {
        // new selection (Shift+drag in both modes; in Select mode also a drag outside the current selection)
        dragMode = DragMode::Select;
        selAnchor = srcAt(p.x);
        selA = selB = selAnchor;
        selSeg = false;
    }
    else if (selectMode())
    {
        // Select mode: a plain click picks the part between the two time points around the cursor (Flatten /
        // Smooth / Reset then act on it only; click the picked part again to clear). A drag moves the picked
        // part up / down; with nothing picked a drag moves the whole curve. Ctrl+drag always moves the whole curve.
        dragMode = DragMode::Move;
        moveBase = curveOf(proc.getEdit(), target());
        moveStartY = p.y;
        moveStartX = p.x;
        moveStarted = false;
        moveCtrl = e.mods.isCommandDown();
        moveWhole = moveCtrl || ! hasSelection();
        hoverSegA = hoverSegB = -1.0;
    }
    else
    {
        dragMode = DragMode::Draw;
        lastFrame = -1.0;
        drawAt(p);
    }
    repaint();
}

void GraphPanel::mouseDrag(const juce::MouseEvent& e)
{
    lastMouseX = e.position.x;
    switch (dragMode)
    {
        case DragMode::Anchor:
            if (! dragMoved)
            {
                // a plain click only adds / grabs the point; it starts moving after a few pixels of drag
                if (std::abs(e.position.x - dragStartX) < 3.0f)
                    return;
                dragMoved = true;
                const auto& A = proc.getEdit().anchors;
                if (dragIndex >= 1 && dragIndex < (int) A.size())
                    grabDx = outToX(A[(size_t) dragIndex].out) - e.position.x; // continue without a jump
            }
            pinNext = e.mods.isShiftDown();
            dragAnchor(e.position.x, pinNext);
            break;
        case DragMode::Pan:
        {
            const double base = viewLen();
            const double maxOff = juce::jmax(0.0, base - base / juce::jmax(1.0, zoom));
            viewOffset = juce::jlimit(0.0, maxOff, panStartOffset - (double) (e.position.x - panStartX) / (double) plotW * visSpan());
            break;
        }
        case DragMode::Draw:
            drawAt(e.position);
            break;
        case DragMode::Select:
        {
            const double s = srcAt(e.position.x);
            selA = juce::jmin(selAnchor, s);
            selB = juce::jmax(selAnchor, s);
            break;
        }
        case DragMode::Move:
            if (! moveStarted)
            {
                if (std::abs(e.position.x - moveStartX) < 3.0f && std::abs(e.position.y - moveStartY) < 3.0f)
                    return;
                moveStarted = true;
                moveStartY = e.position.y; // continue without a jump
            }
            applyMove(e.position.y, e.mods.isShiftDown());
            break;
        case DragMode::Seek:
        {
            const juce::uint32 now = juce::Time::getMillisecondCounter();
            if (std::abs(e.position.x - lastSeekX) >= 4.0f && now - lastSeekMs >= 70)
                seekTo(e.position.x);
            return;
        }
        case DragMode::None:
            return;
    }
    repaint();
}

void GraphPanel::mouseUp(const juce::MouseEvent& e)
{
    if (dragMode == DragMode::Move && ! moveStarted && ! moveCtrl && ! e.mods.isPopupMenu())
    {
        // a plain click: pick the part between the two points around the cursor, or clear it when it is picked already
        if (selSeg && hasSelection() && insideSelection(moveStartX))
        {
            clearSelection();
        }
        else
        {
            double sa = 0.0, sb = 0.0;
            if (segmentAt(moveStartX, sa, sb))
            {
                selA = sa;
                selB = sb;
                selSeg = true;
            }
        }
    }
    if (dragMode == DragMode::Select && selB - selA < (double) kHop * 2.0)
    {
        selA = selB = 0.0;
        selSeg = false;
    }
    stopTimer();
    moveBase.clear();
    moveWhole = false;
    moveCtrl = false;
    moveStarted = false;
    hoverSegA = hoverSegB = -1.0;
    dragMode = DragMode::None;
    dragIndex = -1;
    frozenView = 0.0;
    lastFrame = -1.0;
    repaint();
}

void GraphPanel::mouseMove(const juce::MouseEvent& e)
{
    const auto p = e.position;
    const Region reg = regionAt(p);
    const bool haveSrc = proc.getSource() != nullptr;

    int h = -1;
    if (haveSrc && reg == Region::Strip)
        h = hitAnchor(p.x);
    const float hx = (haveSrc && reg == Region::Strip && h <= 0) ? p.x : -1.0f;
    if (h != hoverAnchor || hx != hoverStripX)
    {
        hoverAnchor = h;
        hoverStripX = hx;
        repaint();
    }

    double sa = -1.0, sb = -1.0;
    if (haveSrc && reg == Region::Curve && selectMode() && ! hasSelection() && ! juce::ModifierKeys::currentModifiers.isCommandDown())
        if (! segmentAt(p.x, sa, sb))
            sa = sb = -1.0;
    if (sa != hoverSegA || sb != hoverSegB)
    {
        hoverSegA = sa;
        hoverSegB = sb;
        repaint();
    }

    juce::MouseCursor::StandardCursorType c = juce::MouseCursor::NormalCursor;
    if (haveSrc)
    {
        if (reg == Region::Strip)
            c = h > 0 ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::PointingHandCursor;
        else if (reg == Region::Ruler || reg == Region::Wave)
            c = juce::MouseCursor::PointingHandCursor;
        else if (reg == Region::Curve)
        {
            if (! selectMode())
                c = juce::MouseCursor::CrosshairCursor;
            else
                c = juce::MouseCursor::UpDownResizeCursor;
        }
    }
    else if (reg == Region::Wave || reg == Region::Curve)
    {
        c = juce::MouseCursor::PointingHandCursor;
    }
    setMouseCursor(c);
}

void GraphPanel::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (proc.getSource() == nullptr || e.position.y < (float) rulerRect.getY() || e.position.x < plotX0
        || e.position.x > plotX0 + plotW)
        return;

    const bool ctrl = e.mods.isCtrlDown() || e.mods.isCommandDown();
    const bool horizontal = std::abs(w.deltaX) > std::abs(w.deltaY);

    if (! ctrl && ! e.mods.isShiftDown() && ! horizontal)
    {
        // plain wheel: scroll the pitch band up / down
        if (target() == TargetPitch && w.deltaY != 0.0f)
        {
            const float step = juce::jlimit(-0.5f, 0.5f, w.deltaY) * pitchViewSpan;
            scrollPitch(step);
            repaint();
        }
        return;
    }

    const double base = viewLen();

    if (! ctrl && (e.mods.isShiftDown() || horizontal))
    {
        // scroll the visible part
        const float d = horizontal ? w.deltaX : w.deltaY;
        viewOffset = offset() - (double) d * visSpan() * 0.6;
    }
    else
    {
        const float dy = w.deltaY;
        if (dy == 0.0f)
            return;
        // zoom around the mouse position: the sample under the cursor stays under the cursor
        const double step = (double) juce::jlimit(0.08f, 0.3f, std::abs(dy)) * 1.2;
        const double factor = std::exp(dy > 0.0f ? step : -step);
        const double maxZoom = juce::jmax(1.0, base / ((double) plotW * 0.5));
        const double anchorOut = xToOut(e.position.x);
        const double frac = (double) (e.position.x - plotX0) / (double) plotW;
        zoom = juce::jlimit(1.0, maxZoom, zoom * factor);
        viewOffset = anchorOut - frac * (base / zoom);
    }

    if (zoom <= 1.0001)
    {
        zoom = 1.0;
        viewOffset = 0.0;
    }
    viewOffset = juce::jlimit(0.0, juce::jmax(0.0, base - base / zoom), viewOffset);
    repaint();
}

void GraphPanel::mouseExit(const juce::MouseEvent&)
{
    if (hoverAnchor != -1 || hoverStripX >= 0.0f || hoverSegB > hoverSegA)
    {
        hoverAnchor = -1;
        hoverStripX = -1.0f;
        hoverSegA = hoverSegB = -1.0;
        repaint();
    }
}
} // namespace oto::ui
