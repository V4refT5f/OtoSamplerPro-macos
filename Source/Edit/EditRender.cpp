#include "EditRender.h"
#include "../Dsp/Interp.h"

namespace oto
{
namespace
{
// small deterministic noise source: the same edit always renders to the same sound
struct Rng
{
    std::uint32_t s = 0x9E3779B9u;
    std::uint32_t next() noexcept { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float unit() noexcept { return (float) (next() >> 8) * (1.0f / 16777216.0f); }   // 0..1
};

// Sub-sample position of the waveform peak near the integer pitch mark c (parabola through three points of the channel sum).
double refinePeak(const std::vector<const float*>& src, int srcLen, int c)
{
    if (c < 1 || c + 1 >= srcLen)
        return (double) c;
    double y0 = 0.0, y1 = 0.0, y2 = 0.0;
    for (const float* p : src)
    {
        y0 += (double) p[c - 1];
        y1 += (double) p[c];
        y2 += (double) p[c + 1];
    }
    const double den = y0 - 2.0 * y1 + y2;
    if (den >= -1.0e-12)
        return (double) c;
    return (double) c + juce::jlimit(-0.5, 0.5, 0.5 * (y0 - y2) / den);
}
} // namespace

std::shared_ptr<juce::AudioBuffer<float>> renderEdit(const SourceData& sd,
                                                     const EditState& es,
                                                     const std::atomic<bool>* cancel)
{
    const Analysis& an = sd.an;
    const int srcLen = sd.length();
    const int nch = sd.audio.getNumChannels();
    const int nf = an.numFrames;

    if (srcLen < 16 || nch < 1 || an.marks.empty() || es.anchors.size() < 2)
        return nullptr;
    if ((int) es.pitch.size() != nf || (int) es.dyn.size() != nf || (int) es.formant.size() != nf)
        return nullptr;

    const double sr = sd.sampleRate;
    const int outLen = juce::jlimit(64, maxOutLength(sr, srcLen), (int) std::ceil(es.anchors.back().out));

    auto out = std::make_shared<juce::AudioBuffer<float>>(nch, outLen);
    out->clear();
    std::vector<float> norm((size_t) outLen, 0.0f);

    const std::vector<int> nvoiced = nearestVoiced(an.voiced);
    std::vector<const float*> src((size_t) nch);
    std::vector<float*> dst((size_t) nch);
    for (int ch = 0; ch < nch; ++ch)
    {
        src[(size_t) ch] = sd.audio.getReadPointer(ch);
        dst[(size_t) ch] = out->getWritePointer(ch);
    }

    const auto& marks = an.marks;
    std::vector<float> win;
    double outPos = 0.0;
    Rng rng;

    while (outPos < (double) outLen)
    {
        if (cancel != nullptr && cancel->load())
            return nullptr;

        double srcT = outToSrc(es.anchors, outPos);
        srcT = juce::jlimit(0.0, (double) (srcLen - 1), srcT);
        const double fr = srcT / (double) kHop;

        // local time stretch (output length / source length) around this point
        const double srcA = outToSrc(es.anchors, outPos - 64.0);
        const double srcB = outToSrc(es.anchors, outPos + 64.0);
        const double stretch = juce::jlimit(0.05, 64.0, 128.0 / juce::jmax(1.0e-3, srcB - srcA));

        // nearest analysis mark
        int idx = (int) (std::lower_bound(marks.begin(), marks.end(), (int) srcT) - marks.begin());
        if (idx >= (int) marks.size())
            idx = (int) marks.size() - 1;
        else if (idx > 0 && (srcT - (double) marks[(size_t) idx - 1]) < ((double) marks[(size_t) idx] - srcT))
            --idx;

        const bool voiced = an.voiced[(size_t) frameIndex(fr, nf)] != 0;
        // unvoiced frame that was drawn on by hand: it sounds at the drawn pitch
        const bool drawnPitch = ! voiced && unvoicedPitched(an, es.pitch, nvoiced, frameIndex(fr, nf));

        // When the sound is stretched the same grain would be repeated over and over, which sounds like a buzz.
        // Vowels / tones: the grain is a blend of the two periods around the source position (their pitch marks are aligned on
        // the waveform peak, so the blend is clean). The sound then moves through the source as slowly as it is stretched and
        // no period is repeated; there are no jumps between periods, so there is no roughness either.
        // Noise: the grain and its spacing change all the time (there is no pitch to disturb).
        const bool stretched = stretch > 1.5;
        const bool blendable = voiced && stretch > 1.15;
        int idx1 = -1;           // second period of the blend (blendable only)
        double blendA = 0.0;     // 0 = first period only, 1 = second period only
        if (blendable)
        {
            int i0 = (int) (std::upper_bound(marks.begin(), marks.end(), (int) srcT) - marks.begin()) - 1;
            i0 = juce::jlimit(0, (int) marks.size() - 1, i0);
            const int i1 = i0 + 1;
            if (i1 < (int) marks.size())
            {
                const double m0 = (double) marks[(size_t) i0], m1 = (double) marks[(size_t) i1];
                const double span = m1 - m0;
                const double Tp = (double) an.markPeriod[(size_t) i0];
                const bool v0 = an.voiced[(size_t) frameIndex(m0 / (double) kHop, nf)] != 0;
                const bool v1 = an.voiced[(size_t) frameIndex(m1 / (double) kHop, nf)] != 0;
                if (v0 && v1 && span > 0.6 * Tp && span < 1.6 * Tp)
                {
                    idx = i0;
                    idx1 = i1;
                    blendA = juce::jlimit(0.0, 1.0, (srcT - m0) / span);
                }
            }
        }
        if (idx1 < 0 && stretched && ! voiced)
        {
            int offset = 0;
            const int maxJ = juce::jlimit(1, 8, (int) std::lround((stretch - 1.0) * 3.0));
            offset = (int) (rng.next() % (std::uint32_t) (2 * maxJ + 1)) - maxJ;
            const int k = juce::jlimit(0, (int) marks.size() - 1, idx + offset);
            const bool kVoiced = an.voiced[(size_t) frameIndex((double) marks[(size_t) k] / (double) kHop, nf)] != 0;
            if (k != idx && kVoiced == voiced)       // never jump into another kind of sound
                idx = k;
        }
        else if (idx1 < 0 && stretched && voiced)
        {
            // a voiced place where no blend is possible (edge of a voiced part): keep the nearest period
        }

        const int c = marks[(size_t) idx];
        const bool refine = voiced || drawnPitch;
        const double cPos = refine ? refinePeak(src, srcLen, c) : (double) c;
        const double cPos1 = idx1 >= 0 ? refinePeak(src, srcLen, marks[(size_t) idx1]) : cPos;
        double T0 = (double) an.markPeriod[(size_t) idx];
        if (idx1 >= 0)
            T0 = (1.0 - blendA) * T0 + blendA * (double) an.markPeriod[(size_t) idx1];

        // The period of the output comes from the pitch curve itself (not from the period of the grain that is used), so the
        // sound follows the line exactly, whichever neighbouring grain was picked. A flat line is a flat pitch.
        double Tt = T0;
        if (voiced || drawnPitch)
            Tt = sr / (440.0 * std::pow(2.0, ((double) valueAtFrameSeg(es.pitch, fr, es.anchors) - 69.0) / 12.0));
        if (stretched && ! voiced && ! drawnPitch)
            Tt *= 0.85 + 0.3 * (double) rng.unit();
        Tt = juce::jlimit(sr / 4500.0, sr / 25.0, Tt);

        const double fs = std::pow(2.0, (double) valueAtFrameSeg(es.formant, fr, es.anchors) / 12.0);
        const float gDb = juce::jlimit(-60.0f, 24.0f, valueAtFrameSeg(es.dyn, fr, es.anchors) - valueAtFrame(an.db, fr));
        const float g = std::pow(10.0f, gDb / 20.0f);

        int L = juce::jmax(4, (int) std::lround(juce::jmax(T0, Tt)));
        if (stretched && ! voiced && ! drawnPitch)
            L = juce::jmax(L, (int) std::lround(Tt * 1.5));     // longer grains: a smoother noise
        win.resize((size_t) (2 * L + 1));
        for (int n = -L; n <= L; ++n)
            win[(size_t) (n + L)] = 0.5f + 0.5f * std::cos(juce::MathConstants<float>::pi * (float) n / (float) L);

        const int centerOut = (int) std::lround(outPos);
        for (int n = -L; n <= L; ++n)
        {
            const int o = centerOut + n;
            if (o < 0 || o >= outLen)
                continue;
            const float w = win[(size_t) (n + L)];
            const double sp = cPos + (double) n * fs;
            if (idx1 >= 0)
            {
                const double sp1 = cPos1 + (double) n * fs;
                for (int ch = 0; ch < nch; ++ch)
                    dst[(size_t) ch][o] += w * g * (float) ((1.0 - blendA) * (double) readSample(src[(size_t) ch], srcLen, sp)
                                                            + blendA * (double) readSample(src[(size_t) ch], srcLen, sp1));
            }
            else
            {
                for (int ch = 0; ch < nch; ++ch)
                    dst[(size_t) ch][o] += w * g * readSample(src[(size_t) ch], srcLen, sp);
            }
            norm[(size_t) o] += w;
        }

        outPos += Tt;
    }

    for (int ch = 0; ch < nch; ++ch)
        for (int i = 0; i < outLen; ++i)
            dst[(size_t) ch][i] /= juce::jmax(norm[(size_t) i], 0.5f);

    // Where the edit changes nothing (same pitch, loudness and formant, time running at speed 1) the original sound is used
    // as it is: PSOLA would only make it a little worse. Changed parts are crossfaded into it over a few milliseconds.
    {
        std::vector<unsigned char> same((size_t) nf, 0);
        for (int i = 0; i < nf; ++i)
        {
            const size_t k = (size_t) i;
            const bool pitchSame = an.voiced[k] ? std::abs(es.pitch[k] - an.midi[k]) < 1.0e-3f : ! unvoicedPitched(an, es.pitch, nvoiced, i);
            same[k] = (pitchSame && std::abs(es.dyn[k] - an.db[k]) < 0.01f && std::abs(es.formant[k]) < 1.0e-3f) ? 1 : 0;
        }

        constexpr int kBlock = 32;
        std::vector<float> keep((size_t) outLen, 0.0f);
        bool any = false;
        for (int o = 0; o < outLen; o += kBlock)
        {
            if (cancel != nullptr && cancel->load())
                return nullptr;
            const int n = juce::jmin(kBlock, outLen - o);
            const double s0 = outToSrc(es.anchors, (double) o);
            const double s1 = outToSrc(es.anchors, (double) (o + n));
            if (std::abs((s1 - s0) - (double) n) > 0.05 || s0 < 0.0 || s1 > (double) (srcLen - 1))
                continue;
            const int f0 = juce::jmax(0, (int) std::floor(s0 / (double) kHop) - 1);
            const int f1 = juce::jmin(nf - 1, (int) std::ceil(s1 / (double) kHop) + 1);
            bool ok = true;
            for (int f = f0; f <= f1 && ok; ++f)
                ok = same[(size_t) f] != 0;
            if (! ok)
                continue;
            for (int i = 0; i < n; ++i)
                keep[(size_t) (o + i)] = 1.0f;
            any = true;
        }

        if (any)
        {
            // smooth the mask (moving average, 129 samples): 1 only where the whole neighbourhood is unchanged
            constexpr int kHalf = 64;
            std::vector<float> w((size_t) outLen, 0.0f);
            double acc = 0.0;
            for (int i = 0; i < juce::jmin(outLen, kHalf); ++i)
                acc += (double) keep[(size_t) i];
            for (int i = 0; i < outLen; ++i)
            {
                const int add = i + kHalf, sub = i - kHalf - 1;
                if (add < outLen) acc += (double) keep[(size_t) add];
                if (sub >= 0) acc -= (double) keep[(size_t) sub];
                w[(size_t) i] = (float) (acc / (double) (2 * kHalf + 1));
            }
            for (int i = 0; i < outLen; ++i)
            {
                if (w[(size_t) i] <= 0.0f)
                    continue;
                const float a = w[(size_t) i] >= 0.9999f ? 1.0f : w[(size_t) i];
                const double sp = outToSrc(es.anchors, (double) i);
                for (int ch = 0; ch < nch; ++ch)
                    dst[(size_t) ch][i] = a * readSample(src[(size_t) ch], srcLen, sp) + (1.0f - a) * dst[(size_t) ch][i];
            }
        }
    }

    const int fade = juce::jmin(32, outLen / 4);
    for (int ch = 0; ch < nch; ++ch)
    {
        for (int i = 0; i < fade; ++i)
        {
            const float f = (float) i / (float) fade;
            dst[(size_t) ch][i] *= f;
            dst[(size_t) ch][outLen - 1 - i] *= f;
        }
    }

    return out;
}
} // namespace oto
