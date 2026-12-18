#include "EditAnalysis.h"

namespace oto
{
void analyze(SourceData& sd)
{
    Analysis& an = sd.an;
    an = Analysis{};

    const int n = sd.audio.getNumSamples();
    const int nch = sd.audio.getNumChannels();
    const double sr = sd.sampleRate;

    std::vector<float> mono((size_t) n, 0.0f);
    for (int ch = 0; ch < nch; ++ch)
    {
        const float* r = sd.audio.getReadPointer(ch);
        for (int i = 0; i < n; ++i)
            mono[(size_t) i] += r[i];
    }
    const float invCh = 1.0f / (float) juce::jmax(1, nch);
    for (auto& s : mono)
        s *= invCh;

    an.numFrames = n / kHop + 2;
    const int nf = an.numFrames;

    // waveform overview
    const int nb = (n + kPeakBlock - 1) / kPeakBlock;
    an.peakMin.assign((size_t) nb, 0.0f);
    an.peakMax.assign((size_t) nb, 0.0f);
    for (int b = 0; b < nb; ++b)
    {
        const int a = b * kPeakBlock;
        const int e = juce::jmin(n, a + kPeakBlock);
        float lo = mono[(size_t) a];
        float hi = lo;
        for (int i = a; i < e; ++i)
        {
            lo = juce::jmin(lo, mono[(size_t) i]);
            hi = juce::jmax(hi, mono[(size_t) i]);
        }
        an.peakMin[(size_t) b] = lo;
        an.peakMax[(size_t) b] = hi;
    }

    // loudness
    std::vector<double> cum((size_t) n + 1, 0.0);
    for (int i = 0; i < n; ++i)
        cum[(size_t) i + 1] = cum[(size_t) i] + (double) mono[(size_t) i] * (double) mono[(size_t) i];

    an.db.assign((size_t) nf, -90.0f);
    for (int i = 0; i < nf; ++i)
    {
        const int c = i * kHop;
        const int a = juce::jmax(0, c - 512);
        const int b = juce::jmin(n, c + 512);
        if (b > a)
        {
            const double ms = (cum[(size_t) b] - cum[(size_t) a]) / (double) (b - a);
            const double rms = std::sqrt(juce::jmax(0.0, ms));
            const float db = (float) (20.0 * std::log10(rms + 1.0e-5));
            an.db[(size_t) i] = juce::jlimit(-90.0f, 0.0f, db);
        }
    }

    // pitch (YIN on a decimated copy)
    const int dec = juce::jmax(1, (int) std::lround(sr / 12000.0));
    const int nd = n / dec;
    std::vector<float> x((size_t) juce::jmax(1, nd), 0.0f);
    for (int j = 0; j < nd; ++j)
    {
        float s = 0.0f;
        for (int k = 0; k < dec; ++k)
            s += mono[(size_t) (j * dec + k)];
        x[(size_t) j] = s / (float) dec;
    }

    const double srd = sr / (double) dec;
    const int W = 512;
    const int tauMax = (int) (srd / (double) kAnalysisMinHz) + 2;
    const int tauMin = juce::jmax(2, (int) (srd / (double) kAnalysisMaxHz));

    std::vector<float> seg((size_t) (W + tauMax + 2), 0.0f);
    std::vector<double> diff((size_t) tauMax + 1, 0.0);
    std::vector<double> cmnd((size_t) tauMax + 1, 1.0);

    an.f0.assign((size_t) nf, 0.0f);
    an.voiced.assign((size_t) nf, 0);
    an.midi.assign((size_t) nf, 60.0f);

    for (int i = 0; i < nf; ++i)
    {
        if (an.db[(size_t) i] < -55.0f)
            continue;

        const int cd = (int) (((double) i * kHop) / (double) dec);
        const int start = cd - W / 2;
        for (int j = 0; j < (int) seg.size(); ++j)
        {
            const int idx = start + j;
            seg[(size_t) j] = (idx >= 0 && idx < nd) ? x[(size_t) idx] : 0.0f;
        }

        diff[0] = 0.0;
        for (int tau = 1; tau <= tauMax; ++tau)
        {
            double s = 0.0;
            for (int j = 0; j < W; ++j)
            {
                const double d = (double) seg[(size_t) j] - (double) seg[(size_t) (j + tau)];
                s += d * d;
            }
            diff[(size_t) tau] = s;
        }

        double running = 0.0;
        cmnd[0] = 1.0;
        for (int tau = 1; tau <= tauMax; ++tau)
        {
            running += diff[(size_t) tau];
            cmnd[(size_t) tau] = running > 0.0 ? diff[(size_t) tau] * (double) tau / running : 1.0;
        }

        int best = -1;
        for (int tau = tauMin; tau < tauMax; ++tau)
        {
            if (cmnd[(size_t) tau] < 0.15)
            {
                while (tau + 1 < tauMax && cmnd[(size_t) tau + 1] < cmnd[(size_t) tau])
                    ++tau;
                best = tau;
                break;
            }
        }
        if (best < 0)
        {
            double m = 1.0e9;
            int mi = -1;
            for (int tau = tauMin; tau < tauMax; ++tau)
            {
                if (cmnd[(size_t) tau] < m)
                {
                    m = cmnd[(size_t) tau];
                    mi = tau;
                }
            }
            if (mi >= 0 && m < 0.3)
                best = mi;
        }
        if (best < 0)
            continue;

        double tauF = (double) best;
        if (best > 1 && best < tauMax)
        {
            const double a = cmnd[(size_t) best - 1];
            const double b = cmnd[(size_t) best];
            const double c = cmnd[(size_t) best + 1];
            const double denom = a - 2.0 * b + c;
            if (std::abs(denom) > 1.0e-9)
                tauF += 0.5 * (a - c) / denom;
        }
        const double f0 = srd / tauF;
        if (f0 < (double) kAnalysisMinHz || f0 > (double) kAnalysisMaxHz)
            continue;

        an.f0[(size_t) i] = (float) f0;
        an.voiced[(size_t) i] = 1;
        an.midi[(size_t) i] = (float) (69.0 + 12.0 * std::log2(f0 / 440.0));
    }

    // octave errors: a frame one (or more) octaves away from its neighbours is moved onto their octave
    for (int pass = 0; pass < 2; ++pass)
    {
        for (int i = 0; i < nf; ++i)
        {
            if (! an.voiced[(size_t) i])
                continue;
            std::vector<float> nb;
            for (int j = juce::jmax(0, i - 6); j <= juce::jmin(nf - 1, i + 6); ++j)
                if (j != i && an.voiced[(size_t) j])
                    nb.push_back(an.midi[(size_t) j]);
            if (nb.size() < 3)
                continue;
            std::nth_element(nb.begin(), nb.begin() + (long) (nb.size() / 2), nb.end());
            const float med = nb[nb.size() / 2];
            const float d = an.midi[(size_t) i] - med;
            const float k = std::round(d / 12.0f);
            if (k != 0.0f && std::abs(d - 12.0f * k) < 2.5f)
            {
                an.midi[(size_t) i] -= 12.0f * k;
                an.f0[(size_t) i] = (float) (440.0 * std::pow(2.0, ((double) an.midi[(size_t) i] - 69.0) / 12.0));
            }
        }
    }

    // remove isolated octave errors
    {
        std::vector<int> kill;
        for (int i = 0; i < nf; ++i)
        {
            if (! an.voiced[(size_t) i])
                continue;
            std::vector<float> nb2;
            for (int j = juce::jmax(0, i - 4); j <= juce::jmin(nf - 1, i + 4); ++j)
                if (j != i && an.voiced[(size_t) j])
                    nb2.push_back(an.midi[(size_t) j]);
            if (nb2.size() >= 2)
            {
                std::nth_element(nb2.begin(), nb2.begin() + (long) (nb2.size() / 2), nb2.end());
                const float med = nb2[nb2.size() / 2];
                if (std::abs(an.midi[(size_t) i] - med) > 4.0f)
                    kill.push_back(i);
            }
        }
        for (int i : kill)
            an.voiced[(size_t) i] = 0;
    }

    // remove very short voiced runs
    {
        int i = 0;
        while (i < nf)
        {
            if (! an.voiced[(size_t) i])
            {
                ++i;
                continue;
            }
            int j = i;
            while (j < nf && an.voiced[(size_t) j])
                ++j;
            if (j - i < 3)
                for (int k = i; k < j; ++k)
                    an.voiced[(size_t) k] = 0;
            i = j;
        }
    }

    // short holes inside a voiced sound (the tracker lost the pitch for a moment) are bridged, so that the curve is one
    // line that can be edited. Real consonants and pauses are longer or too quiet and stay unvoiced.
    {
        const int maxGap = juce::jmax(2, (int) std::lround(0.045 * sr / (double) kHop));
        int i = 0;
        while (i < nf)
        {
            if (an.voiced[(size_t) i])
            {
                ++i;
                continue;
            }
            int j = i;
            while (j < nf && ! an.voiced[(size_t) j])
                ++j;
            if (i > 0 && j < nf && j - i <= maxGap)
            {
                const float a = an.midi[(size_t) i - 1];
                const float b = an.midi[(size_t) j];
                bool loud = true;
                for (int k = i; k < j; ++k)
                    loud = loud && an.db[(size_t) k] > -50.0f;
                if (loud && std::abs(a - b) <= 5.0f)
                    for (int k = i; k < j; ++k)
                    {
                        const float t = (float) (k - i + 1) / (float) (j - i + 1);
                        an.midi[(size_t) k] = a + (b - a) * t;
                        an.f0[(size_t) k] = (float) (440.0 * std::pow(2.0, ((double) an.midi[(size_t) k] - 69.0) / 12.0));
                        an.voiced[(size_t) k] = 1;
                    }
            }
            i = j;
        }
    }

    // fill midi over unvoiced frames, compute range
    {
        float lo = 1.0e9f, hi = -1.0e9f;
        int first = -1;
        std::vector<float> vals;
        for (int i = 0; i < nf; ++i)
        {
            if (an.voiced[(size_t) i])
            {
                vals.push_back(an.midi[(size_t) i]);
                if (first < 0)
                    first = i;
            }
        }
        if (! vals.empty())
        {
            // the visible band is fitted to the 2nd..98th percentile, a few stray frames must not make it huge
            std::sort(vals.begin(), vals.end());
            lo = vals[(size_t) ((double) (vals.size() - 1) * 0.02)];
            hi = vals[(size_t) ((double) (vals.size() - 1) * 0.98)];
        }
        if (first < 0)
        {
            std::fill(an.midi.begin(), an.midi.end(), 60.0f);
            an.pitchLo = 48.0f;
            an.pitchHi = 72.0f;
        }
        else
        {
            float held = an.midi[(size_t) first];
            for (int i = 0; i < nf; ++i)
            {
                if (an.voiced[(size_t) i])
                    held = an.midi[(size_t) i];
                else
                    an.midi[(size_t) i] = held;
            }
            float a = std::floor(lo) - 3.0f;
            float b = std::ceil(hi) + 3.0f;
            if (b - a < kDefaultPitchSpan)
            {
                const float mid = 0.5f * (a + b);
                a = mid - 0.5f * kDefaultPitchSpan;
                b = mid + 0.5f * kDefaultPitchSpan;
            }
            an.pitchLo = a;
            an.pitchHi = b;
        }
    }

    // pitch marks
    const double defaultPeriod = sr * 0.008;
    auto periodAt = [&](double pos, bool& v) -> double
    {
        const int f = frameIndex(pos / (double) kHop, nf);
        v = an.voiced[(size_t) f] != 0;
        return v ? sr / (double) an.f0[(size_t) f] : defaultPeriod;
    };

    double pos = 0.0;
    int last = -1;
    while (pos < (double) n)
    {
        bool v = false;
        const double T = periodAt(pos, v);
        int m = (int) std::lround(pos);
        if (v)
        {
            const int a = juce::jmax(0, m - (int) (T * 0.25));
            const int b = juce::jmin(n - 1, m + (int) (T * 0.25));
            float bestVal = -1.0e9f;
            int bi = m;
            for (int k = a; k <= b; ++k)
            {
                if (mono[(size_t) k] > bestVal)
                {
                    bestVal = mono[(size_t) k];
                    bi = k;
                }
            }
            m = bi;
        }
        m = juce::jlimit(0, n - 1, m);
        if (m <= last)
            m = last + 1;
        if (m >= n)
            break;
        an.marks.push_back(m);
        an.markPeriod.push_back((float) T);
        last = m;
        pos = (double) m + T;
    }
    if (an.marks.empty())
    {
        an.marks.push_back(0);
        an.markPeriod.push_back((float) defaultPeriod);
    }
}
} // namespace oto
