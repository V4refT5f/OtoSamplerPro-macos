// SPDX-License-Identifier: AGPL-3.0-only
#include "Slicer.h"
#include <algorithm>
#include <cmath>

namespace oto
{
std::vector<float> sanitizeSlices (std::vector<float> v, float minGap)
{
    for (auto& x : v) x = std::clamp (x, 0.0f, 0.9999f);
    std::sort (v.begin(), v.end());
    std::vector<float> out;
    for (float x : v)
        if (out.empty() || x - out.back() >= minGap) out.push_back (x);
    if (out.size() > (size_t) kMaxSlices) out.resize ((size_t) kMaxSlices);
    return out;
}

namespace
{
struct Env
{
    int hop = 1;
    std::vector<float> db;       // smoothed level per frame (dB, floored)
    float peakDb = -120.f;
};

Env buildEnvelope (const std::vector<float>& mono, double sr)
{
    Env e;
    const int N = (int) mono.size();
    e.hop = std::max (1, (int) std::lround (sr * 0.005));
    const int win = e.hop * 2;
    const int frames = std::max (1, N / e.hop);

    std::vector<float> raw ((size_t) frames, -120.f);
    float peak = -120.f;
    for (int f = 0; f < frames; ++f)
    {
        const int s0 = f * e.hop, s1 = std::min (N, s0 + win);
        double acc = 0.0;
        for (int i = s0; i < s1; ++i) acc += (double) mono[(size_t) i] * (double) mono[(size_t) i];
        const double rms = std::sqrt (acc / (double) std::max (1, s1 - s0));
        raw[(size_t) f] = 20.0f * std::log10 ((float) rms + 1.0e-7f);
        peak = std::max (peak, raw[(size_t) f]);
    }
    e.peakDb = peak;
    const float floorDb = peak - 55.f;
    for (auto& v : raw) v = std::max (v, floorDb);

    e.db.assign ((size_t) frames, floorDb);
    for (int f = 0; f < frames; ++f)   // 3 tap smoothing
    {
        const float a = raw[(size_t) std::max (0, f - 1)], b = raw[(size_t) f], c = raw[(size_t) std::min (frames - 1, f + 1)];
        e.db[(size_t) f] = (a + 2.f * b + c) * 0.25f;
    }
    return e;
}

// Onset frames: the level rises by more than thrDb within 20 ms; onsets closer than minGapFrames keep the stronger one.
std::vector<int> findOnsets (const Env& e, float thrDb, int minGapFrames)
{
    const int F = (int) e.db.size();
    const int span = 4;
    const float floorDb = e.peakDb - 55.f;
    std::vector<float> o ((size_t) F, 0.f);
    for (int f = 0; f < F; ++f)
    {
        const float prev = f >= span ? e.db[(size_t) (f - span)] : floorDb;
        o[(size_t) f] = e.db[(size_t) f] - prev;
    }

    std::vector<int> on;
    for (int f = 0; f < F; ++f)
    {
        const float v = o[(size_t) f];
        if (v < thrDb) continue;
        if (e.db[(size_t) f] < e.peakDb - 42.f) continue;                       // too quiet to matter
        if (f > 0 && o[(size_t) f - 1] > v) continue;                           // not the top of the rise
        if (f + 1 < F && o[(size_t) f + 1] > v) continue;
        if (! on.empty() && f - on.back() < minGapFrames)
        {
            if (v > o[(size_t) on.back()]) on.back() = f;
            continue;
        }
        on.push_back (f);
    }
    return on;
}
}

std::vector<float> detectSlices (const SampleSource& s, float sensitivity)
{
    const int N = s.numSamples();
    if (N < 256 || s.channels.empty()) return { 0.f };

    std::vector<float> mono ((size_t) N, 0.f);
    for (auto& ch : s.channels)
        for (int i = 0; i < N; ++i) mono[(size_t) i] += ch[(size_t) i];
    const float inv = 1.f / (float) s.channels.size();
    for (auto& v : mono) v *= inv;

    const double sr = s.sampleRate > 0.0 ? s.sampleRate : 44100.0;
    const Env env = buildEnvelope (mono, sr);
    if (env.db.size() < 8 || env.peakDb < -90.f) return { 0.f };

    const float sens = std::clamp (sensitivity, 0.f, 1.f);
    float thr = 18.f - 13.f * sens;                                              // 18 dB .. 5 dB
    const double gapSec = 0.20 - 0.14 * (double) sens;                           // 200 ms .. 60 ms
    const int gapFrames = std::max (2, (int) std::lround (gapSec * sr / (double) env.hop));

    std::vector<int> on = findOnsets (env, thr, gapFrames);
    for (int guard = 0; (int) on.size() > kMaxSlices - 1 && guard < 20; ++guard)
    {
        thr += 2.f;
        on = findOnsets (env, thr, gapFrames);
    }

    // refine: go back to the quietest frame before the rise, then to a zero crossing
    std::vector<float> out;
    const int hop = env.hop;
    auto toSample = [&] (int frame)
    {
        int pos = std::clamp (frame * hop + hop / 2, 0, N - 1);
        const int lo = std::max (1, pos - hop);
        for (int i = pos; i >= lo; --i)
            if (mono[(size_t) i - 1] <= 0.f && mono[(size_t) i] > 0.f) { pos = i; break; }
        return pos;
    };
    for (int f : on)
    {
        const int a = std::max (0, f - 6);
        int m = f;
        for (int k = a; k <= f; ++k) if (env.db[(size_t) k] < env.db[(size_t) m]) m = k;
        out.push_back ((float) toSample (m) / (float) N);
    }

    // does the sample start with sound (then the first Playhead sits at 0) or with silence (first onset is the start)?
    bool startsLoud = true;
    {
        float mx = -120.f;
        for (int k = 0; k < std::min ((int) env.db.size(), 4); ++k) mx = std::max (mx, env.db[(size_t) k]);
        startsLoud = mx > env.peakDb - 40.f;
    }
    if (startsLoud || out.empty())
    {
        const float minStart = (float) (0.04 * sr) / (float) N;
        out.erase (std::remove_if (out.begin(), out.end(), [&] (float x) { return x < minStart; }), out.end());
        out.insert (out.begin(), 0.f);
    }

    // continuous material without any clear onset: equal parts
    if (out.size() < 2 && (double) N / sr > 1.0)
    {
        out.clear();
        for (int i = 0; i < 8; ++i) out.push_back ((float) i / 8.f);
    }

    const float minGap = std::max (1.0e-5f, (float) (0.005 * sr) / (float) N);
    return sanitizeSlices (std::move (out), minGap);
}
}
