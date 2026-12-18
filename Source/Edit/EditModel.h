#pragma once

#include "../Common.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace oto
{
constexpr int kHop = 256;          // analysis hop in samples
constexpr int kPeakBlock = 128;    // waveform overview block
constexpr double kMinOutGap = 16.0;       // min distance (output samples) between two time points
constexpr double kMaxStretch = 32.0;      // max total out/src length ratio
constexpr double kMaxOutSeconds = 300.0;  // hard cap of the edited sample length

constexpr float kAnalysisMinHz = 40.0f;   // lowest pitch the analysis looks for (about E1)
constexpr float kAnalysisMaxHz = 2000.0f; // highest pitch the analysis looks for (about B6)
constexpr float kPitchMinMidi = 24.0f;    // lowest editable pitch (C1)
constexpr float kPitchMaxMidi = 108.0f;   // highest editable pitch (C8)
constexpr float kDefaultPitchSpan = 24.0f; // semitones shown at once in the pitch editor (two octaves)

// Longest allowed output (in samples) for a source of the given length.
inline int maxOutLength(double sampleRate, int srcLen)
{
    const double byRatio = std::ceil((double) srcLen * kMaxStretch) + 64.0;
    const double bySeconds = sampleRate * kMaxOutSeconds;
    return (int) std::max((double) srcLen + 64.0, std::min(byRatio, bySeconds));
}

struct Anchor
{
    double src = 0.0; // position in source samples
    double out = 0.0; // position in output samples
};

struct Analysis
{
    int numFrames = 0;
    std::vector<float> f0;               // Hz, 0 when unvoiced
    std::vector<float> midi;             // midi note (held over unvoiced frames)
    std::vector<float> db;               // loudness in dB (-90..0)
    std::vector<unsigned char> voiced;   // 1 when voiced
    std::vector<int> marks;              // pitch marks (sample positions)
    std::vector<float> markPeriod;       // local period at each mark (samples)
    std::vector<float> peakMin, peakMax; // waveform overview
    float pitchLo = 48.0f;
    float pitchHi = 72.0f;
};

// ---- pitch of unvoiced frames ----
// The pitch curve is one line over the whole sample. Unvoiced frames (consonants, breath) follow the voiced frame before them
// (same shift from the analysed pitch), so moving a part of the curve does not make them sound pitched. Only an unvoiced frame
// that was drawn on by hand (its shift differs from that of the voiced frame it follows) is made to sound at the drawn pitch.
inline std::vector<int> nearestVoiced(const std::vector<unsigned char>& voiced)
{
    // The reference of an unvoiced frame is the voiced frame before it (the analysed pitch is held from there, so the edited
    // line continues flat), or the first voiced frame after it when the sample starts unvoiced.
    const int n = (int) voiced.size();
    std::vector<int> nv((size_t) n, -1);
    int last = -1;
    for (int i = 0; i < n; ++i)
    {
        if (voiced[(size_t) i])
            last = i;
        nv[(size_t) i] = last;
    }
    int next = -1;
    for (int i = n - 1; i >= 0; --i)
    {
        if (voiced[(size_t) i])
            next = i;
        if (nv[(size_t) i] < 0)
            nv[(size_t) i] = next;
    }
    return nv;
}

constexpr float kFollowTolerance = 0.05f;   // semitones

inline bool unvoicedPitched(const Analysis& an, const std::vector<float>& pitch, const std::vector<int>& nv, int i)
{
    if (an.voiced[(size_t) i])
        return false;
    const int n = nv[(size_t) i];
    const float d = pitch[(size_t) i] - an.midi[(size_t) i];
    const float ref = n >= 0 ? pitch[(size_t) n] - an.midi[(size_t) n] : 0.0f;
    return std::abs(d - ref) > kFollowTolerance;
}

// After the voiced part of the curve was changed: unvoiced frames that followed the nearest voiced frame in "before" follow it
// in "v" as well (frames that were drawn on by hand stay as they are).
inline void relinkUnvoiced(std::vector<float>& v, const std::vector<float>& before, const Analysis& an, const std::vector<int>& nv)
{
    const int n = (int) v.size();
    if ((int) before.size() != n || an.numFrames != n)
        return;
    for (int i = 0; i < n; ++i)
    {
        const int k = nv[(size_t) i];
        if (an.voiced[(size_t) i] || k < 0)
            continue;
        const float dBefore = before[(size_t) i] - an.midi[(size_t) i];
        const float refBefore = before[(size_t) k] - an.midi[(size_t) k];
        if (std::abs(dBefore - refBefore) <= kFollowTolerance)
            v[(size_t) i] = an.midi[(size_t) i] + (v[(size_t) k] - an.midi[(size_t) k]);
    }
}

struct SourceData
{
    juce::AudioBuffer<float> audio;
    double sampleRate = 44100.0;
    juce::String name;
    juce::String path;
    Analysis an;

    int length() const { return audio.getNumSamples(); }
};

struct EditState
{
    std::vector<float> pitch;   // target midi note per frame
    std::vector<float> dyn;     // target loudness in dB per frame
    std::vector<float> formant; // formant shift in semitones per frame
    std::vector<Anchor> anchors; // first = (0,0), last = (srcLength, outLength)
};

inline double srcToOut(const std::vector<Anchor>& a, double s)
{
    if (a.size() < 2)
        return s;
    if (s <= a.front().src)
        return a.front().out + (s - a.front().src);
    for (size_t i = 1; i < a.size(); ++i)
    {
        if (s <= a[i].src)
        {
            const Anchor& p = a[i - 1];
            const Anchor& q = a[i];
            const double t = (s - p.src) / (q.src - p.src);
            return p.out + t * (q.out - p.out);
        }
    }
    const Anchor& l = a.back();
    const Anchor& p = a[a.size() - 2];
    const double slope = (l.out - p.out) / (l.src - p.src);
    return l.out + (s - l.src) * slope;
}

inline double outToSrc(const std::vector<Anchor>& a, double o)
{
    if (a.size() < 2)
        return o;
    if (o <= a.front().out)
        return a.front().src + (o - a.front().out);
    for (size_t i = 1; i < a.size(); ++i)
    {
        if (o <= a[i].out)
        {
            const Anchor& p = a[i - 1];
            const Anchor& q = a[i];
            const double t = (o - p.out) / (q.out - p.out);
            return p.src + t * (q.src - p.src);
        }
    }
    const Anchor& l = a.back();
    const Anchor& p = a[a.size() - 2];
    const double slope = (l.src - p.src) / (l.out - p.out);
    return l.src + (o - l.out) * slope;
}

inline float valueAtFrame(const std::vector<float>& v, double frame)
{
    if (v.empty())
        return 0.0f;
    if (frame <= 0.0)
        return v.front();
    const double maxf = (double) v.size() - 1.0;
    if (frame >= maxf)
        return v.back();
    const int i = (int) frame;
    const float t = (float) (frame - (double) i);
    return v[(size_t) i] + (v[(size_t) i + 1] - v[(size_t) i]) * t;
}

// Curve value at a (fractional) frame, interpolating only between frames that belong to the same part (the part between two
// time points). A part moved up / down on its own then keeps its straight shape and ends with a clean vertical step at the
// time point, instead of a slanted ramp that leans into the neighbouring part. The frame ranges match the ones used when a
// part is picked (first frame at or after the start point, up to the frame before the end point; the last part runs to the end).
inline float valueAtFrameSeg(const std::vector<float>& v, double frame, const std::vector<Anchor>& anchors)
{
    const int n = (int) v.size();
    if (n == 0)
        return 0.0f;
    if (anchors.size() < 3)
        return valueAtFrame(v, frame);

    const double hop = (double) kHop;
    const double s = frame * hop;
    for (size_t i = 1; i < anchors.size(); ++i)
    {
        const bool last = (i + 1 == anchors.size());
        if (! last && s >= anchors[i].src)
            continue;
        const int fa = juce::jlimit(0, n - 1, (int) std::ceil(anchors[i - 1].src / hop));
        const int fb = last ? n - 1 : juce::jlimit(0, n - 1, (int) std::ceil(anchors[i].src / hop) - 1);
        if (fb < fa)
            return valueAtFrame(v, frame);
        if (i == 1 && frame < (double) fa)
            return v[(size_t) fa];
        const double f = juce::jlimit((double) fa, (double) fb, frame);
        return valueAtFrame(v, f);
    }
    return valueAtFrame(v, frame);
}

inline int frameIndex(double frame, int n)
{
    return juce::jlimit(0, juce::jmax(0, n - 1), (int) std::lround(frame));
}

inline EditState makeDefaultEdit(const SourceData& sd)
{
    EditState e;
    e.pitch = sd.an.midi;
    e.dyn = sd.an.db;
    e.formant.assign(sd.an.db.size(), 0.0f);
    e.anchors.push_back({ 0.0, 0.0 });
    e.anchors.push_back({ (double) sd.length(), (double) sd.length() });
    return e;
}
} // namespace oto
