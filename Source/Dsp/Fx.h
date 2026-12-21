// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>
#include "Biquad.h"

// Global effect chain: up to kMaxFx inserts in series. Each insert is one effect chosen by the user (Distortion with Auto Gain, Phaser,
// Vintage Chorus, Reverb or Delay, the last two with Ducking, the Transient Shaper with Auto Gain, the Parametric EQ, the Flanger, the Ring Modulator, or the Compressor); the order is the order of the slots and the same effect can be inserted several times.
// An insert is an FxUnit that runs with only the stage of its own kind switched on. The reverb adds its wet signal on top of the
// signal that enters it, so the signal that reaches it stays as it is.
// Plain C++ (no JUCE types), so it can be tested on its own.
namespace oto
{
// ---- Wave Shaper curve: a list of control points (x, y), both in -1..+1, x increasing. The first point sits at x = -1 and the
//      last at x = +1 (only their y can move). Straight lines connect the points (a polyline); with two points it is a
//      single straight line. Outside -1..1 the curve is held flat.
inline constexpr int kWsMaxPoints = 48;
struct WsCurve
{
    int n = 2;
    std::array<float, (size_t) kWsMaxPoints> x {}, y {};

    WsCurve() { x[0] = -1.f; y[0] = -1.f; x[1] = 1.f; y[1] = 1.f; }   // default: line from bottom left to top right

    bool operator== (const WsCurve& o) const noexcept
    {
        if (n != o.n) return false;
        for (size_t i = 0; i < (size_t) n; ++i)
            if (x[i] != o.x[i] || y[i] != o.y[i]) return false;
        return true;
    }
    bool operator!= (const WsCurve& o) const noexcept { return ! (*this == o); }
};

// Makes any curve valid: 2..kWsMaxPoints points, sorted, x of the ends fixed at -1 / +1, y limited to -1..1
inline void wsSanitize (WsCurve& c)
{
    struct P { float x, y; };
    std::array<P, (size_t) kWsMaxPoints> t {};
    int m = 0;
    const int n = std::min (kWsMaxPoints, std::max (0, c.n));
    for (int i = 0; i < n; ++i) t[(size_t) m++] = { c.x[(size_t) i], c.y[(size_t) i] };
    std::sort (t.begin(), t.begin() + m, [] (const P& a, const P& b) { return a.x < b.x; });
    WsCurve r;
    r.n = 0;
    auto add = [&] (float px, float py)
    {
        if (! std::isfinite (px) || ! std::isfinite (py)) return;
        r.x[(size_t) r.n] = px; r.y[(size_t) r.n] = std::min (1.f, std::max (-1.f, py)); ++r.n;
    };
    const float first = m > 0 ? t[0].y : -1.f, last = m > 0 ? t[(size_t) m - 1].y : 1.f;
    add (-1.f, first);
    for (int i = 1; i < m - 1; ++i)   // interior points: strictly between the ends and apart from each other
        if (t[(size_t) i].x > r.x[(size_t) r.n - 1] + 0.004f && t[(size_t) i].x < 0.996f && r.n < kWsMaxPoints - 1)
            add (t[(size_t) i].x, t[(size_t) i].y);
    add (1.f, last);
    c = r;
}

inline double wsInterp (const WsCurve& c, double x) noexcept
{
    const int n = c.n;
    if (x <= (double) c.x[0]) return (double) c.y[0];
    if (x >= (double) c.x[(size_t) n - 1]) return (double) c.y[(size_t) n - 1];
    int k = 0;
    while (k < n - 2 && x >= (double) c.x[(size_t) k + 1]) ++k;
    const double x0 = (double) c.x[(size_t) k], x1 = (double) c.x[(size_t) k + 1];
    const double y0 = (double) c.y[(size_t) k], y1 = (double) c.y[(size_t) k + 1];
    const double t = x1 > x0 ? (x - x0) / (x1 - x0) : 0.0;
    return y0 + (y1 - y0) * t;      // straight line between neighbouring points
}

// Preset curves: 0 Line, 1 Soft, 2 Hard Clip, 3 Wave Fold, 4 Half-Wave
inline WsCurve wsPreset (int kind)
{
    WsCurve c;
    auto setN = [&] (int n, auto fn)
    {
        c.n = n;
        for (int i = 0; i < n; ++i) { float px, py; fn (i, px, py); c.x[(size_t) i] = px; c.y[(size_t) i] = py; }
    };
    switch (kind)
    {
        case 1: setN (17, [] (int i, float& px, float& py) { px = -1.f + 0.125f * (float) i; py = (float) (std::tanh (2.0 * (double) px) / std::tanh (2.0)); }); break;
        case 2: { const float xs[4] = { -1.f, -0.555f, 0.555f, 1.f }, ys[4] = { -1.f, -1.f, 1.f, 1.f };
                  setN (4, [&] (int i, float& px, float& py) { px = xs[i]; py = ys[i]; }); break; }
        case 3: setN (33, [] (int i, float& px, float& py) { px = -1.f + 0.0625f * (float) i; py = (float) std::sin (1.5 * 3.14159265358979323846 * (double) px); }); break;
        case 4: { const float xs[3] = { -1.f, 0.f, 1.f }, ys[3] = { 0.f, 0.f, 1.f };
                  setN (3, [&] (int i, float& px, float& py) { px = xs[i]; py = ys[i]; }); break; }
        default: break;
    }
    return c;
}

// Parametric EQ: four bands (Low, Mid 1, Mid 2, High) and an output gain. Every band can be any of the types below.
namespace eqtype { enum { lowShelf = 0, highShelf, lowPass, highPass, peak, count }; }

struct EqBand
{
    int type = eqtype::peak;
    float hz = 1000.f, db = 0.f, q = 1.f;     // db is not used by Low Pass and High Pass
};

struct EqBands
{
    static constexpr int kCount = 4;
    EqBand band[kCount] = { { eqtype::lowShelf, 120.f, 0.f, 0.7071f },
                            { eqtype::peak, 500.f, 0.f, 1.f },
                            { eqtype::peak, 3000.f, 0.f, 1.f },
                            { eqtype::highShelf, 8000.f, 0.f, 0.7071f } };
    float outDb = 0.f;
};

struct FxParams
{
    // distortion (distType: 0 = Tube, 1 = Fuzz, 2 = Wave Shaper)
    bool  distOn = false;
    int   distType = 0;
    WsCurve wsCurve;   // curve of the Wave Shaper (default: straight line)
    float distDriveDb = 6.f, distBody = 0.3f, distWarm = 0.25f, distToneHz = 12000.f, distMix = 0.7f;
    // auto gain (matches the loudness after distortion to the loudness before it)
    bool  agOn = true;
    float agSpeedMs = 400.f, agRangeDb = 18.f;
    float outDb = 0.f;
    // phaser
    bool  phOn = false;
    int   phStages = 8;            // 4, 6, 8 or 12
    float phRateHz = 0.5f, phDepth = 0.6f, phCenterHz = 800.f, phFeedback = 0.4f, phSpread = 0.5f, phMix = 0.5f;
    // vintage chorus (two push buttons like the hardware: I, II, both = I+II, none = off)
    bool  choI = false, choII = false;
    float choMix = 0.5f, choLevelDb = 0.f, choWidth = 1.f;
    // reverb
    bool  revOn = false;
    float revLevel = 0.25f, revSize = 0.5f, revDecay = 1.8f, revPreMs = 20.f, revDampHz = 7000.f,
          revLowHz = 180.f, revHighHz = 20000.f, revWidth = 1.f;
    // delay (stereo; ping-pong 0 = two independent channels, 1 = the echoes bounce between left and right)
    bool  delOn = false;
    float delTimeMs = 350.f, delFeedback = 0.4f, delLevel = 0.35f, delDampHz = 6000.f, delLowHz = 60.f, delPingPong = 0.f;
    // transient shaper (attack / sustain -1..1; speed 0..1: 0.5 = normal, more = faster detectors; uses agOn like the distortion)
    bool  tsOn = false;
    float tsAttack = 0.f, tsSustain = 0.f, tsSpeed = 0.5f, tsMix = 1.f, tsOutDb = 0.f;
    // parametric EQ
    bool  eqOn = false;
    EqBands eq;
    // flanger
    bool  flOn = false;
    float flRateHz = 0.3f, flDepth = 0.7f, flDelayMs = 2.f, flFeedback = 0.5f, flSpread = 0.5f, flMix = 0.5f;
    // ring modulator (rmWave: 0 sine, 1 triangle, 2 square, 3 saw)
    bool  rmOn = false;
    int   rmWave = 0;
    float rmHz = 440.f, rmBias = 0.f, rmSpread = 0.f, rmMix = 1.f;
    // compressor (three bands or one band, downward and upward compression like OTT; time 0..1: 0 = fast, 1 = slow)
    bool  cpOn = false;
    float cpDepth = 1.f, cpTime = 0.35f, cpLowDb = 0.f, cpMidDb = 0.f, cpHighDb = 0.f, cpX1 = 88.f, cpX2 = 2500.f, cpInDb = 0.f, cpOutDb = 0.f, cpMix = 1.f;
    // compressor: the thresholds are the same for every band, the gain is set per band (cpLowDb / cpMidDb / cpHighDb; Single band: cpGainDb). Multiband splits the signal (cpX1, cpX2), Single does not.
    // cpDnDb: threshold above which loud parts are turned down, cpUpDb: threshold below which quiet parts are turned up (both in dB)
    // Auto gain (agOn) keeps the loudness after the compressor close to the loudness before it (the Gain knob stays audible).
    bool  cpSingle = false;
    float cpDnDb = -14.f, cpUpDb = -30.f, cpGainDb = 0.f;
    // stereo imager: Mid (L + R) and Side (L - R) levels, overall width, bass mono (Side removed below siBassHz, 0 = off), balance -1..1
    bool  siOn = false;
    float siWidth = 1.f, siMidDb = 0.f, siSideDb = 0.f, siBassHz = 0.f, siBalance = 0.f, siOutDb = 0.f, siMix = 1.f;
    // ducking of the reverb and of the delay (wet) by the voice
    bool  duckOn = true;
    float duckAmt = 0.7f, duckThrDb = -36.f, duckAtkMs = 8.f, duckRelMs = 300.f;

    bool isOff() const noexcept { return ! distOn && ! phOn && ! choI && ! choII && ! revOn && ! delOn && ! tsOn && ! eqOn && ! flOn && ! rmOn && ! cpOn && ! siOn; }   // every effect of the insert is off
};

// Static curve of the compressor, used by the audio and by the graph of the editor. lev: input level (dB), the result is the gain (dB)
// that is applied at that level: loud parts above dn are turned DOWN, quiet parts below up are turned UP (but not below the noise floor).
struct CompCurve
{
    static constexpr float kSlopeDown = 0.8f, kSlopeUp = 0.8f, kMaxUp = 36.f, kFloorLo = -85.f, kFloorHi = -65.f, kMinGap = 3.f;

    static float fixDn (float dn, float up) noexcept { return std::max (dn, up + kMinGap); }

    static float gainDb (float lev, float dn, float up, float depth) noexcept
    {
        dn = fixDn (dn, up);
        float g = 0.f;
        if (lev > dn)       g = -(lev - dn) * kSlopeDown;
        else if (lev < up)
        {
            const float t = std::min (1.f, std::max (0.f, (lev - kFloorLo) / (kFloorHi - kFloorLo)));
            g = std::min (kMaxUp, (up - lev) * kSlopeUp) * t * t * (3.f - 2.f * t);   // no boost of the noise floor
        }
        return g * depth;
    }
};

namespace fxdetail
{
inline float dbToGain (float db) noexcept { return std::pow (10.f, db * 0.05f); }

inline float coefMs (double sr, float ms) noexcept
{
    return (float) (1.0 - std::exp (-1.0 / (0.001 * (double) std::max (0.01f, ms) * sr)));
}

// Auto gain warm-up. A plain one-pole follower starts from 0 with the gain at 1.0, so the first part of a sound is not corrected yet and is too loud
// (the wet signal is louder than the dry one). After silence the energies are therefore averaged over the time since the onset (a running mean)
// and the gain jumps to the first valid value, then both fall back to the speed of the knob. The mean forgets the first samples quickly
// (weight 4 / (n + 4)), so a start-up ramp of the effect itself does not stay in the average.
struct AgWarm
{
    int n = 0, k = 0, quiet = 0;
    void reset() noexcept { n = 0; k = 0; quiet = 0; }
};

// eIn / eOut: smoothed energy before / after the effect; gain: the auto gain; inE / outE: the energy of this sample
inline void agStep (AgWarm& w, float inE, float outE, float& eIn, float& eOut, float& gain,
                    float aE, float aG, bool on, float gMin, float gMax, int quietN) noexcept
{
    if (inE < 1.0e-9f) { if (w.quiet < quietN) ++w.quiet; }
    else w.quiet = 0;
    if (w.quiet >= quietN) { eIn = 0.f; eOut = 0.f; w.n = 0; w.k = 0; }       // silence: the next onset starts the warm-up again

    const float cE = std::max (aE, 4.f / (float) (w.n + 4));
    if (w.n < (1 << 20)) ++w.n;
    eIn  += cE * (inE - eIn);
    eOut += cE * (outE - eOut);

    float target = gain;
    bool valid = false;
    if (! on) { target = 1.f; w.k = 0; }
    else if (eIn > 1e-7f && eOut > 1e-10f)
    {
        target = std::min (gMax, std::max (gMin, std::sqrt (eIn / eOut)));
        valid = true;
    }
    const float cG = valid ? std::max (aG, 4.f / (float) (w.k + 4)) : aG;
    if (valid && w.k < (1 << 20)) ++w.k;
    gain += cG * (target - gain);
}

inline int nextPow2 (int v) noexcept
{
    int p = 1;
    while (p < v) p <<= 1;
    return p;
}

inline double logCosh (double x) noexcept
{
    const double a = std::fabs (x);
    return a + std::log1p (std::exp (-2.0 * a)) - 0.6931471805599453;
}

// ------------------------- distortion -------------------------
// Low band boost (body) -> drive -> shaper -> DC blocker -> tone low-pass.
// Three shapers can run side by side and are cross-faded when the type changes (no click):
//   Tube:        asymmetric tanh (warmth = bias = even harmonics)
//   Fuzz:        asymmetric hard clipper with extra gain (warmth = asymmetry, sputtery and bright)
//   Wave Shaper: transfer curve drawn by the user (warmth = bias, shifts the working point on the curve)
// All use first order antiderivative anti-aliasing (ADAA), so there is no latency.
class Distortion
{
public:
    static constexpr int kTab = 1024;   // Wave Shaper lookup table: kTab segments over -1..1

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        dcR = 1.0 - 6.283185307179586 * 15.0 / sr;
        smooth = coefMs (sr, 10.f);
        for (auto& b : lowBand) b.set (0, sr, 220.0, 0.707);
        lastTone = -1.f;
        buildTable (WsCurve());
        reset();
        driveS = drive; bodyS = bodyGain; biasS = bias;
        for (int k = 0; k < 3; ++k) wS[k] = wT[k];
    }

    void reset()
    {
        for (auto& c : st) c = Ch();
        for (auto& b : lowBand) { b.z1 = 0; b.z2 = 0; }
        for (auto& b : tone) { b.z1 = 0; b.z2 = 0; }
    }

    void setParams (int type, float driveDb, float body, float warm, float toneHz, const WsCurve& curve)
    {
        const int t = type < 0 ? 0 : (type > 2 ? 2 : type);
        for (int k = 0; k < 3; ++k) wT[k] = k == t ? 1.f : 0.f;
        drive = dbToGain (driveDb);
        bodyGain = body * 2.f;
        bias = warm * 0.6f;
        if (curve != lastCurve) buildTable (curve);
        if (std::fabs (toneHz - lastTone) > 0.5f)
        {
            lastTone = toneHz;
            toneOn = toneHz < 19000.f;
            if (toneOn) for (auto& b : tone) b.set (0, sr, (double) toneHz, 0.707);
        }
    }

    // the smoothed values jump to their targets (no ramp from the defaults)
    void snap() noexcept
    {
        driveS = drive; bodyS = bodyGain; biasS = bias;
        for (int k = 0; k < 3; ++k) wS[k] = wT[k];
    }

    void tick() noexcept
    {
        driveS += (drive - driveS) * smooth;
        bodyS  += (bodyGain - bodyS) * smooth;
        biasS  += (bias - biasS) * smooth;
        for (int k = 0; k < 3; ++k) wS[k] += (wT[k] - wS[k]) * smooth;
        tubeBias = std::tanh ((double) biasS);
        fuzzBias = clipFn ((double) biasS);
        if (wS[2] > kOff) wsBias = wsEval ((double) biasS);
    }

    float process (int c, float x) noexcept
    {
        auto& s = st[(size_t) c];
        const double lo = lowBand[(size_t) c].process ((double) x);
        const double pre = (double) x + (double) bodyS * lo;

        double y = 0.0;
        if (wS[0] > kOff)   // tube
        {
            const double u = pre * (double) driveS + (double) biasS;
            const double du = u - s.tu1;
            const double fu = logCosh (u);
            const double t = std::fabs (du) < 1e-5 ? std::tanh (0.5 * (u + s.tu1)) : (fu - s.tf1) / du;
            s.tu1 = u; s.tf1 = fu;
            y += (double) wS[0] * (t - tubeBias);
        }
        if (wS[1] > kOff)   // fuzz
        {
            const double u = pre * (double) driveS * kFuzzBoost + (double) biasS;
            const double du = u - s.fu1;
            const double fu = clipInt (u);
            const double t = std::fabs (du) < 1e-5 ? clipFn (0.5 * (u + s.fu1)) : (fu - s.ff1) / du;
            s.fu1 = u; s.ff1 = fu;
            y += (double) wS[1] * (t - fuzzBias) * kFuzzOut;
        }
        if (wS[2] > kOff)   // wave shaper
        {
            const double u = pre * (double) driveS + (double) biasS;
            const double du = u - s.wu1;
            const double fu = wsInt (u);
            const double t = std::fabs (du) < 1e-5 ? wsEval (0.5 * (u + s.wu1)) : (fu - s.wf1) / du;
            s.wu1 = u; s.wf1 = fu;
            y += (double) wS[2] * (t - wsBias);
        }

        const double d = y - s.dcX + dcR * s.dcY;
        s.dcX = y; s.dcY = d;
        return (float) (toneOn ? tone[(size_t) c].process (d) : d);
    }

private:
    static constexpr float kOff = 0.0001f;
    // Asymmetric hard clipper: +1.0 on the top, -0.7 on the bottom, and its antiderivative
    static constexpr double kPos = 1.0, kNeg = 0.7, kFuzzBoost = 4.0, kFuzzOut = 0.8;
    static double clipFn (double u) noexcept { return u > kPos ? kPos : (u < -kNeg ? -kNeg : u); }
    static double clipInt (double u) noexcept
    {
        if (u > kPos) return kPos * u - 0.5 * kPos * kPos;
        if (u < -kNeg) return -kNeg * u - 0.5 * kNeg * kNeg;
        return 0.5 * u * u;
    }

    // ---- Wave Shaper table: piecewise linear curve + its exact antiderivative (outside -1..1 the curve is held flat) ----
    void buildTable (const WsCurve& curve)
    {
        lastCurve = curve;
        const double h = 2.0 / (double) kTab;
        for (int i = 0; i <= kTab; ++i) wsY[(size_t) i] = wsInterp (curve, -1.0 + (double) i * h);
        wsF[0] = 0.0;
        for (int i = 0; i < kTab; ++i) wsF[(size_t) i + 1] = wsF[(size_t) i] + 0.5 * (wsY[(size_t) i] + wsY[(size_t) i + 1]) * h;
    }
    double wsEval (double u) const noexcept
    {
        if (u >= 1.0) return wsY[(size_t) kTab];
        if (u <= -1.0) return wsY[0];
        const double t = (u + 1.0) * 0.5 * (double) kTab;
        const int i = std::min (kTab - 1, (int) t);
        return wsY[(size_t) i] + (wsY[(size_t) i + 1] - wsY[(size_t) i]) * (t - (double) i);
    }
    double wsInt (double u) const noexcept
    {
        if (u >= 1.0) return wsF[(size_t) kTab] + wsY[(size_t) kTab] * (u - 1.0);
        if (u <= -1.0) return wsF[0] + wsY[0] * (u + 1.0);
        const double h = 2.0 / (double) kTab;
        const double t = (u + 1.0) * 0.5 * (double) kTab;
        const int i = std::min (kTab - 1, (int) t);
        const double d = (t - (double) i) * h;
        const double slope = (wsY[(size_t) i + 1] - wsY[(size_t) i]) / h;
        return wsF[(size_t) i] + wsY[(size_t) i] * d + 0.5 * slope * d * d;
    }

    struct Ch { double tu1 = 0, tf1 = 0, fu1 = 0, ff1 = 0, wu1 = 0, wf1 = 0, dcX = 0, dcY = 0; };
    std::array<Ch, 2> st;
    std::array<Biquad, 2> lowBand, tone;
    std::array<double, (size_t) kTab + 1> wsY {}, wsF {};
    WsCurve lastCurve;
    double sr = 44100.0, dcR = 0.998, tubeBias = 0.0, fuzzBias = 0.0, wsBias = 0.0;
    float drive = 2.f, bodyGain = 0.f, bias = 0.f, driveS = 2.f, bodyS = 0.f, biasS = 0.f,
          smooth = 0.002f, lastTone = -1.f;
    float wT[3] = { 1.f, 0.f, 0.f }, wS[3] = { 1.f, 0.f, 0.f };
    bool toneOn = false;
};

// ------------------------- phaser -------------------------
// Chain of first order all-pass stages (4 / 6 / 8 / 12) swept by a sine LFO (exponential frequency sweep around Center),
// with feedback and a stereo spread (the right channel LFO is shifted by up to 180 degrees).
class Phaser
{
public:
    static constexpr int kMaxStages = 12;

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        smooth = coefMs (sr, 10.f);
        reset();
        rateS = rate; depthS = depth; centerS = center; fbS = feedback; spreadS = spread; mixS = mix;
    }

    void reset()
    {
        for (auto& c : ch) c = Ch();
        phase = 0.0;
        lfoL = 0.f;
    }

    void setParams (int nStages, float rateHz, float depth_, float centerHz, float fb, float spread_, float mix_)
    {
        const int n = nStages >= 12 ? 12 : (nStages >= 8 ? 8 : (nStages >= 6 ? 6 : 4));
        if (n != stages)
        {
            // stages that join the chain start from silence
            for (auto& c : ch) for (int k = stages; k < n; ++k) { c.zx[k] = 0.0; c.zy[k] = 0.0; }
            stages = n;
        }
        rate = rateHz; depth = depth_; center = centerHz; feedback = std::min (0.9f, std::max (-0.9f, fb));
        spread = spread_; mix = mix_;
    }

    void tick() noexcept
    {
        rateS   += (rate - rateS) * smooth;
        depthS  += (depth - depthS) * smooth;
        centerS += (center - centerS) * smooth;
        fbS     += (feedback - fbS) * smooth;
        spreadS += (spread - spreadS) * smooth;
        mixS    += (mix - mixS) * smooth;
        phase += (double) rateS / sr;
        if (phase >= 1.0) phase -= 1.0;
        lfoL = (float) std::sin (6.283185307179586 * phase);
        lfoR = (float) std::sin (6.283185307179586 * (phase + 0.5 * (double) spreadS));
        coefL = coef (lfoL);
        coefR = coef (lfoR);
    }

    float lfo() const noexcept { return lfoL; }   // for the UI

    float process (int c, float x) noexcept
    {
        auto& s = ch[(size_t) c];
        const double a = c == 0 ? coefL : coefR;
        double v = (double) x + (double) fbS * s.fb;
        for (int k = 0; k < stages; ++k)
        {
            // y[n] = a x[n] + x[n-1] - a y[n-1]
            const double y = a * v + s.zx[k] - a * s.zy[k];
            s.zx[k] = v; s.zy[k] = y;
            v = y;
        }
        if (std::fabs (v) < 1e-18) v = 0.0;
        s.fb = std::fmax (-8.0, std::fmin (8.0, v));
        return (float) ((double) x + (double) mixS * 0.5 * (v - (double) x));
    }

private:
    struct Ch { double zx[kMaxStages] = {}, zy[kMaxStages] = {}, fb = 0; };

    double coef (float lfoValue) const noexcept
    {
        const double oct = (double) depthS * 2.5 * (double) lfoValue;   // +-2.5 octaves at full depth
        double f = (double) centerS * std::exp2 (oct);
        f = std::fmin (std::fmax (f, 20.0), sr * 0.45);
        const double t = std::tan (3.14159265358979323846 * f / sr);
        return (t - 1.0) / (t + 1.0);
    }

    std::array<Ch, 2> ch;
    double sr = 44100.0, phase = 0.0, coefL = 0.0, coefR = 0.0;
    int stages = 8;
    float rate = 0.5f, depth = 0.6f, center = 800.f, feedback = 0.4f, spread = 0.5f, mix = 0.5f;
    float rateS = 0.5f, depthS = 0.6f, centerS = 800.f, fbS = 0.4f, spreadS = 0.5f, mixS = 0.5f;
    float smooth = 0.002f, lfoL = 0.f, lfoR = 0.f;
};

// ------------------------- reverb (8 line feedback delay network) -------------------------
struct DelayBuf
{
    std::vector<float> buf;
    int mask = 0, w = 0;
    void init (int minSize) { buf.assign ((size_t) nextPow2 (minSize), 0.f); mask = (int) buf.size() - 1; w = 0; }
    void clear() { std::fill (buf.begin(), buf.end(), 0.f); w = 0; }
    void write (float x) noexcept { buf[(size_t) w] = x; w = (w + 1) & mask; }
    // value written d samples ago (d >= 1), linear interpolation
    float read (float d) const noexcept
    {
        const int di = (int) d;
        const float fr = d - (float) di;
        const float a = buf[(size_t) ((w - di) & mask)];
        const float b = buf[(size_t) ((w - di - 1) & mask)];
        return a + (b - a) * fr;
    }
};

struct Allpass
{
    DelayBuf dl;
    int d = 1;
    float g = 0.6f;
    void init (int size, int delay) { dl.init (size); d = std::max (1, delay); }
    float process (float x) noexcept
    {
        const float z = dl.buf[(size_t) ((dl.w - d) & dl.mask)];
        const float v = x - g * z;
        dl.write (v);
        return z + g * v;
    }
};

// ------------------------- delay (stereo, ping-pong, filtered feedback) -------------------------
// Wet signal only (the unit adds it to the dry signal). Every echo passes a low-pass (Damping) and a high-pass (Low Cut) in the
// feedback loop, so the repeats get darker and thinner. Ping-Pong crosses the feedback between the channels; at 100 % the mono sum
// of the input enters the left line only and the echoes bounce right, left, right...
class StereoDelay
{
public:
    static constexpr float kMaxMs = 2000.f;

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        const int size = (int) std::ceil ((double) kMaxMs * 0.001 * sr) + 8;
        dl[0].init (size);
        dl[1].init (size);
        glide = coefMs (sr, 60.f);       // the time follows the knob smoothly (tape like pitch glide, no clicks)
        ppGlide = coefMs (sr, 20.f);
        reset();
    }

    void reset()
    {
        dl[0].clear(); dl[1].clear();
        for (int c = 0; c < 2; ++c) { lpS[c] = 0.f; hpS[c] = 0.f; }
        dS = -1.f;                       // jumps to the time that is set next
        ppS = ppT;
    }

    void setParams (float timeMs, float feedback, float dampHz, float lowHz, float pingPong)
    {
        const double maxSamples = (double) kMaxMs * 0.001 * sr;
        dT = (float) std::min (maxSamples, std::max (1.0, (double) timeMs * 0.001 * sr));
        const bool first = dS < 0.f;      // first call after a reset: nothing glides, everything starts at the set values
        if (first) dS = dT;
        fb = std::min (0.95f, std::max (0.f, feedback));
        aLp = 1.f - (float) std::exp (-6.283185307179586 * (double) dampHz / sr);
        aHp = 1.f - (float) std::exp (-6.283185307179586 * (double) lowHz / sr);
        ppT = std::min (1.f, std::max (0.f, pingPong));
        if (first) ppS = ppT;
    }

    // l / r in, wet echoes out (wl / wr)
    void process (float l, float r, float& wl, float& wr) noexcept
    {
        dS += (dT - dS) * glide;
        ppS += (ppT - ppS) * ppGlide;
        const float d = std::max (1.f, dS);
        const float yl = dl[0].read (d), yr = dl[1].read (d);
        wl = yl; wr = yr;

        // feedback: crossed by the ping-pong amount, then Damping (low-pass) and Low Cut (high-pass)
        float fl = yl + (yr - yl) * ppS;
        float fr = yr + (yl - yr) * ppS;
        lpS[0] += aLp * (fl - lpS[0]); fl = lpS[0];
        lpS[1] += aLp * (fr - lpS[1]); fr = lpS[1];
        hpS[0] += aHp * (fl - hpS[0]); fl -= hpS[0];
        hpS[1] += aHp * (fr - hpS[1]); fr -= hpS[1];

        const float m = 0.5f * (l + r);
        dl[0].write ((l + (m - l) * ppS) + fb * fl);
        dl[1].write (r * (1.f - ppS) + fb * fr);
    }

private:
    double sr = 44100.0;
    DelayBuf dl[2];
    float dS = -1.f, dT = 1.f, glide = 0.001f, ppS = 0.f, ppT = 0.f, ppGlide = 0.002f;
    float fb = 0.4f, aLp = 0.5f, aHp = 0.01f;
    float lpS[2] = {}, hpS[2] = {};
};

// ------------------------- transient shaper -------------------------
// Differential envelope: a fast and a slow envelope follower look at the loudest channel. While the fast one is above the slow one
// (the first part of a note) the Attack control works, while it is below (the decay after it) the Sustain control works. Both use
// the difference in dB, so the result does not depend on the level of the signal. Below about -60 dB nothing is changed, so the
// noise floor is not lifted. The gain is the same for both channels (the stereo image stays).
class TransientShaper
{
public:
    void prepare (double sampleRate) { sr = sampleRate; reset(); }
    void reset() { ef = es = 0.f; gS = 0.f; }

    // attack / sustain: -1..1, speed: 0..1 (0.5 = times as below; 0 = four times slower, 1 = four times faster)
    void setParams (float attack, float sustain, float speed)
    {
        const float s = std::pow (4.f, 1.f - 2.f * std::min (1.f, std::max (0.f, speed)));
        fA = coefMs (sr, 0.8f * s);   fR = coefMs (sr, 30.f * s);       // fast follower
        sA = coefMs (sr, 30.f * s);   sR = coefMs (sr, 150.f * s);      // slow follower
        cG = coefMs (sr, 0.4f);                                          // smoothing of the gain
        att = std::min (1.f, std::max (-1.f, attack));
        sus = std::min (1.f, std::max (-1.f, sustain));
    }

    // x: level of the signal (absolute value, loudest channel). Returns the gain in dB (+-15 dB at most).
    float process (float x) noexcept
    {
        ef += (x > ef ? fA : fR) * (x - ef);
        es += (x > es ? sA : sR) * (x - es);
        const float d = 20.f * std::log10 ((ef + 1.0e-5f) / (es + 1.0e-5f));
        float w = (es - 3.0e-4f) / (2.0e-3f - 3.0e-4f);                 // fades in between about -70 dB and -54 dB
        w = std::min (1.f, std::max (0.f, w));
        w = w * w * (3.f - 2.f * w);
        const float target = w * 15.f * (att * std::tanh (std::max (d, 0.f) * 0.1f) + sus * std::tanh (std::max (-d, 0.f) * 0.1f));
        gS += cG * (target - gS);
        return gS;
    }

private:
    double sr = 44100.0;
    float ef = 0.f, es = 0.f, gS = 0.f;
    float fA = 0.1f, fR = 0.01f, sA = 0.01f, sR = 0.001f, cG = 0.1f, att = 0.f, sus = 0.f;
};

// ------------------------- flanger -------------------------
// Short modulated delay with feedback, one line per channel. The delay is Manual * (1 + 0.9 * Depth * LFO), so it never reaches zero.
// The wet signal is the delay output, the feedback loop is y = x(n-d) + Feedback * y(n-d) (negative feedback = hollow, metallic tone).
// Output = dry + Mix * 0.5 * (wet - dry): at 50 % dry and wet are equal, which gives the deepest notches. Spread shifts the right LFO
// by up to 180 degrees.
class Flanger
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        const int size = (int) std::ceil (0.025 * sr) + 8;
        line[0].init (size);
        line[1].init (size);
        smooth = coefMs (sr, 10.f);
        delaySmooth = coefMs (sr, 30.f);
        reset();
        rateS = rate; depthS = depth; delayS = delayMs; fbS = feedback; spreadS = spread; mixS = mix;
    }

    void reset()
    {
        line[0].clear(); line[1].clear();
        phase = 0.0;
        lfoL = 0.f;
    }

    void setParams (float rateHz, float depth_, float delayMs_, float fb, float spread_, float mix_)
    {
        auto lim = [] (float v, float lo, float hi) { return std::isfinite (v) ? std::min (hi, std::max (lo, v)) : lo; };
        rate = lim (rateHz, 0.01f, 20.f);
        depth = lim (depth_, 0.f, 1.f);
        delayMs = lim (delayMs_, 0.1f, 10.f);
        feedback = lim (fb, -0.95f, 0.95f);
        spread = lim (spread_, 0.f, 1.f);
        mix = lim (mix_, 0.f, 1.f);
    }

    void tick() noexcept
    {
        rateS   += (rate - rateS) * smooth;
        depthS  += (depth - depthS) * smooth;
        delayS  += (delayMs - delayS) * delaySmooth;
        fbS     += (feedback - fbS) * smooth;
        spreadS += (spread - spreadS) * smooth;
        mixS    += (mix - mixS) * smooth;
        phase += (double) rateS / sr;
        if (phase >= 1.0) phase -= 1.0;
        lfoL = (float) std::sin (6.283185307179586 * phase);
        const float lfoR = (float) std::sin (6.283185307179586 * (phase + 0.5 * (double) spreadS));
        const float toSamples = (float) (0.001 * sr);
        dL = std::max (1.f, delayS * (1.f + 0.9f * depthS * lfoL) * toSamples);
        dR = std::max (1.f, delayS * (1.f + 0.9f * depthS * lfoR) * toSamples);
    }

    float lfo() const noexcept { return lfoL; }   // for the UI

    float process (int c, float x) noexcept
    {
        auto& dl = line[(size_t) c];
        const float y = dl.read (c == 0 ? dL : dR);
        float v = x + fbS * y;
        if (std::fabs (v) < 1.0e-18f) v = 0.f;
        dl.write (std::min (16.f, std::max (-16.f, v)));
        return x + mixS * 0.5f * (y - x);
    }

private:
    DelayBuf line[2];
    double sr = 44100.0, phase = 0.0;
    float rate = 0.3f, depth = 0.7f, delayMs = 2.f, feedback = 0.5f, spread = 0.5f, mix = 0.5f;
    float rateS = 0.3f, depthS = 0.7f, delayS = 2.f, fbS = 0.5f, spreadS = 0.5f, mixS = 0.5f;
    float smooth = 0.002f, delaySmooth = 0.001f, lfoL = 0.f, dL = 96.f, dR = 96.f;
};

// ------------------------- parametric EQ -------------------------
// Four RBJ biquads in series per channel. Every band is a low shelf, high shelf, low pass (12 dB/oct), high pass (12 dB/oct) or peak.
// The frequency, gain and Q follow the knobs through a smoother (updated every kStep samples, only while something moves), so turning
// a knob makes no zipper noise. With every gain at 0 dB the shelves and peaks pass the signal unchanged.
class ParametricEq
{
public:
    static constexpr int kBands = EqBands::kCount;
    static constexpr int kStep = 32;

    // Sets the biquad to the filter of one band
    static void configure (Biquad& f, int type, double fs, double hz, double db, double q) noexcept
    {
        switch (type)
        {
            case eqtype::lowShelf:  f.setLowShelf (fs, hz, db, q); break;
            case eqtype::highShelf: f.setHighShelf (fs, hz, db, q); break;
            case eqtype::lowPass:   f.set (0, fs, hz, q); break;
            case eqtype::highPass:  f.set (1, fs, hz, q); break;
            default:                f.setPeak (fs, hz, db, q); break;
        }
    }

    // Frequency response (dB) of one band at one frequency
    static double bandResponseDb (const EqBand& b, double fs, double hz) noexcept
    {
        Biquad f;
        configure (f, b.type, fs, (double) b.hz, (double) b.db, (double) b.q);
        const double w = 6.283185307179586 * hz / fs;
        return 20.0 * std::log10 (std::max (1.0e-9, std::abs (f.response (w))));
    }

    // Frequency response (dB) of the four bands at one frequency. Used by the UI, so the graph is the filter that runs in the audio.
    static double responseDb (const EqBands& b, double fs, double hz) noexcept
    {
        const double w = 6.283185307179586 * hz / fs;
        std::complex<double> h (1.0, 0.0);
        for (const auto& band : b.band)
        {
            Biquad f;
            configure (f, band.type, fs, (double) band.hz, (double) band.db, (double) band.q);
            h *= f.response (w);
        }
        return 20.0 * std::log10 (std::max (1.0e-9, std::abs (h)));
    }

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        stepCoef = (float) (1.0 - std::exp (-(double) kStep / (0.015 * sr)));
        outCoef = coefMs (sr, 10.f);
        setParams (EqBands());
        snap();
        reset();
    }

    void reset()
    {
        for (auto& ch : bq) for (auto& b : ch) { b.z1 = 0.0; b.z2 = 0.0; }
    }

    void setParams (const EqBands& b)
    {
        auto lim = [] (float v, float lo, float hi) { return std::isfinite (v) ? std::min (hi, std::max (lo, v)) : lo; };
        for (int k = 0; k < kBands; ++k)
        {
            const auto& bd = b.band[k];
            const int ty = std::min (eqtype::count - 1, std::max (0, bd.type));
            if (ty != tType[k]) { tType[k] = ty; typeDirty[k] = true; }
            tLogF[k] = std::log (lim (bd.hz, 20.f, 20000.f));
            tGain[k] = lim (bd.db, -24.f, 24.f);
            tQ[k] = lim (bd.q, 0.1f, 18.f);
        }
        outT = dbToGain (lim (b.outDb, -24.f, 24.f));
    }

    // Jump to the set values at once (used when the EQ is switched on, so it does not glide from old values)
    void snap()
    {
        for (int k = 0; k < kBands; ++k) { sLogF[k] = tLogF[k]; sGain[k] = tGain[k]; sQ[k] = tQ[k]; typeDirty[k] = false; calc (k); }
        outS = outT;
        count = 0;
    }

    void tick() noexcept
    {
        outS += (outT - outS) * outCoef;
        if (++count < kStep) return;
        count = 0;
        for (int k = 0; k < kBands; ++k)
        {
            const float df = tLogF[k] - sLogF[k], dg = tGain[k] - sGain[k], dq = tQ[k] - sQ[k];
            const bool force = typeDirty[k];     // the type changed: the coefficients are needed even when nothing else moves
            typeDirty[k] = false;
            if (std::fabs (df) < 1.0e-5f && std::fabs (dg) < 1.0e-5f && std::fabs (dq) < 1.0e-5f)
            {
                if (! force && df == 0.f && dg == 0.f && dq == 0.f) continue;
                sLogF[k] = tLogF[k]; sGain[k] = tGain[k]; sQ[k] = tQ[k];
            }
            else
            {
                sLogF[k] += df * stepCoef; sGain[k] += dg * stepCoef; sQ[k] += dq * stepCoef;
            }
            calc (k);
        }
    }

    // l / r in place, including the output gain
    void process (float& l, float& r) noexcept
    {
        double x = (double) l, y = (double) r;
        for (int k = 0; k < kBands; ++k) { x = bq[0][(size_t) k].process (x); y = bq[1][(size_t) k].process (y); }
        l = (float) (x * (double) outS);
        r = (float) (y * (double) outS);
    }

private:
    void calc (int k) noexcept
    {
        const double f = std::exp ((double) sLogF[k]), g = (double) sGain[k], q = (double) sQ[k];
        auto& b = bq[0][(size_t) k];
        configure (b, tType[k], sr, f, g, q);
        bq[1][(size_t) k].copyCoefficients (b);
    }

    double sr = 44100.0;
    std::array<std::array<Biquad, kBands>, 2> bq;
    float tLogF[kBands] = {}, tGain[kBands] = {}, tQ[kBands] = {};
    int tType[kBands] = { -1, -1, -1, -1 };
    bool typeDirty[kBands] = { true, true, true, true };
    float sLogF[kBands] = {}, sGain[kBands] = {}, sQ[kBands] = {};
    float outT = 1.f, outS = 1.f, stepCoef = 0.04f, outCoef = 0.002f;
    int count = 0;
};

// ------------------------- ring modulator -------------------------
// out = in * (carrier * (1 - bias) + bias). Bias 0 = ring modulation (the input itself is gone, only the sum and difference
// frequencies stay), Bias 1 = the input unchanged, in between = the input plus the ring modulated sound (amplitude modulation).
// Sine, triangle, square and saw carriers (square and saw with PolyBLEP, so they do not alias much). Spread shifts the phase of the
// right carrier (100 % = half a cycle). Frequency, bias, spread and mix follow the knobs through smoothers.
class RingMod
{
public:
    static double carrier (int wave, double ph, double dt) noexcept
    {
        auto blep = [] (double t, double d) noexcept
        {
            if (t < d)       { t /= d; return t + t - t * t - 1.0; }
            if (t > 1.0 - d) { t = (t - 1.0) / d; return t * t + t + t + 1.0; }
            return 0.0;
        };
        switch (wave)
        {
            case 1:  return 4.0 * std::fabs (ph - 0.5) - 1.0;
            case 2:
            {
                double t2 = ph + 0.5; if (t2 >= 1.0) t2 -= 1.0;
                return (ph < 0.5 ? 1.0 : -1.0) + blep (ph, dt) - blep (t2, dt);
            }
            case 3:  return 2.0 * ph - 1.0 - blep (ph, dt);
            default: return std::sin (6.283185307179586 * ph);
        }
    }

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        smooth = coefMs (sr, 15.f);
        reset();
        hzS = hzT; biasS = biasT; spreadS = spreadT; mixS = mixT;
    }

    void reset() { phase = 0.0; }

    void setParams (float hz, int wave, float bias, float spread, float mix)
    {
        auto lim = [] (float v, float lo, float hi) { return std::isfinite (v) ? std::min (hi, std::max (lo, v)) : lo; };
        hzT = lim (hz, 0.5f, (float) (sr * 0.45));
        waveT = std::min (3, std::max (0, wave));
        biasT = lim (bias, 0.f, 1.f);
        spreadT = lim (spread, 0.f, 1.f);
        mixT = lim (mix, 0.f, 1.f);
    }

    void tick() noexcept
    {
        hzS += (hzT - hzS) * smooth;
        biasS += (biasT - biasS) * smooth;
        spreadS += (spreadT - spreadS) * smooth;
        mixS += (mixT - mixS) * smooth;
        phase += (double) hzS / sr;
        if (phase >= 1.0) phase -= std::floor (phase);
    }

    // ch 0 = left, 1 = right (call tick() once per sample before)
    float process (int ch, float x) const noexcept
    {
        double ph = phase + (ch != 0 ? 0.5 * (double) spreadS : 0.0);
        if (ph >= 1.0) ph -= 1.0;
        const double dt = std::min (0.45, (double) hzS / sr);
        const double c = carrier (waveT, ph, dt);
        const double m = c * (1.0 - (double) biasS) + (double) biasS;
        const float wet = (float) ((double) x * m);
        return x + (wet - x) * mixS;
    }

private:
    double sr = 44100.0, phase = 0.0;
    float smooth = 0.002f;
    int waveT = 0;
    float hzT = 440.f, biasT = 0.f, spreadT = 0.f, mixT = 1.f;
    float hzS = 440.f, biasS = 0.f, spreadS = 0.f, mixS = 1.f;
};

// ------------------------- compressor (three band or single band, OTT style) -------------------------
// Multiband: the input is split into low / mid / high with Linkwitz-Riley (24 dB/oct) crossovers (the low band goes through an all-pass of the
// upper crossover, so the bands add up flat). Single band: no split, one detector for the whole signal.
// Every band has a level detector (stereo linked) and a static curve (CompCurve) that does two things at once: it turns loud parts DOWN
// (above the Down threshold) and quiet parts UP (below the Up threshold, not below the noise floor). Depth scales both,
// Time sets the speed of the detectors (the low band is a little slower, the high band a little faster).
// Sets (detectors): 0 low, 1 mid, 2 high, 3 single band. All sets use the same thresholds; every set has its own gain.
// Against clipping: (1) the audio path is delayed by kLookMs (look-ahead) and a second, fast detector (fast attack, the same release) removes
// the boost of the quiet-part compression BEFORE a loud onset arrives, even when the Time knob is slow (the Down compression still follows the
// Time knob); (2) the release is never shorter than a few periods of the lowest frequency of the band, so the gain does not follow the waveform
// of bass notes (that distortion was audible with a fast Time); (3) the wet signal goes through a soft limiter that never exceeds 0 dBFS.
// The dry signal of the Mix knob is delayed by the same look-ahead, so dry and wet stay in phase.
class MultibandComp
{
public:
    static constexpr int kBands = 3;
    static constexpr int kSets = 4;

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        smooth = coefMs (sr, 10.f);
        aFast = coefMs (sr, kFastAtkMs);
        lookN = std::max (1, (int) std::lround (kLookMs * 0.001 * sr));
        for (auto& set : dly) for (auto& d : set) d.setSize (lookN);
        for (auto& d : dryDly) d.setSize (lookN);
        refDly.setSize (lookN);
        timeT = -1.f;
        lastX1 = lastX2 = -1.f;
        single = false;
        FxParams d;
        setParams (d);
        depthS = depthT; inS = inT; outS = outT; mixS = mixT;
        for (int k = 0; k < kSets; ++k) { gainS[k] = gainT[k]; dnS[k] = dnT[k]; upS[k] = upT[k]; }
        reset();
    }

    void reset()
    {
        for (auto& ch : xo)
            for (auto* arr : { &ch.lp1, &ch.hp1, &ch.lp2a, &ch.hp2a, &ch.lp2r, &ch.hp2r })
                for (auto& b : *arr) { b.z1 = 0.0; b.z2 = 0.0; }
        for (int k = 0; k < kSets; ++k) { env[k] = 0.f; envF[k] = 0.f; gr[k] = 0.f; lv[k] = -120.f; }
        for (auto& set : dly) for (auto& d : set) d.clear();
        for (auto& d : dryDly) d.clear();
        refDly.clear();
        agIn = agOut = 0.f; agGain = 1.f; agW.reset();
    }

    void setParams (const FxParams& p)
    {
        auto lim = [] (float v, float lo, float hi) { return std::isfinite (v) ? std::min (hi, std::max (lo, v)) : lo; };
        depthT = lim (p.cpDepth, 0.f, 1.f);
        const float uT = lim (p.cpUpDb, -80.f, -6.f);
        const float dT = CompCurve::fixDn (lim (p.cpDnDb, -60.f, 0.f), uT);
        for (int k = 0; k < kSets; ++k) { upT[k] = uT; dnT[k] = dT; }
        gainT[0] = dbToGain (lim (p.cpLowDb, -24.f, 24.f));
        gainT[1] = dbToGain (lim (p.cpMidDb, -24.f, 24.f));
        gainT[2] = dbToGain (lim (p.cpHighDb, -24.f, 24.f));
        gainT[3] = dbToGain (lim (p.cpGainDb, -24.f, 24.f));
        agOn = p.agOn;
        agE = coefMs (sr, p.agSpeedMs);
        agG = coefMs (sr, std::max (40.f, p.agSpeedMs * 0.3f));
        agMin = dbToGain (-p.agRangeDb); agMax = dbToGain (p.agRangeDb);
        inT = dbToGain (lim (p.cpInDb, -24.f, 24.f));
        outT = dbToGain (lim (p.cpOutDb, -24.f, 24.f));
        mixT = lim (p.cpMix, 0.f, 1.f);

        if (p.cpSingle != single)           // the signal path changes: start the detectors and the crossover filters from silence
        {
            single = p.cpSingle;
            reset();
        }

        const float t = lim (p.cpTime, 0.f, 1.f);
        float f1 = lim (p.cpX1, 20.f, 2000.f);
        float f2 = lim (p.cpX2, 200.f, (float) (sr * 0.4));
        f2 = std::max (f2, f1 * 1.5f);
        const bool xoChanged = std::fabs (f1 - lastX1) > 0.001f * lastX1 || std::fabs (f2 - lastX2) > 0.001f * lastX2 || lastX1 < 0.f;
        if (t != timeT || xoChanged)
        {
            timeT = t;
            const float atk = 0.5f + t * 24.5f, rel = 15.f + t * 285.f;          // ms
            static const float mul[kSets] = { 2.f, 1.f, 0.5f, 1.f };
            // lowest frequency of each set: the release must cover a few periods of it, otherwise the gain follows the waveform (distortion)
            const float lowHz[kSets] = { std::max (20.f, f1 * 0.5f), f1, f2, 40.f };
            for (int k = 0; k < kSets; ++k)
            {
                const float relMs = std::max (rel * mul[k], 3000.f / lowHz[k]);
                aAtk[k] = coefMs (sr, atk * mul[k]);
                aRel[k] = coefMs (sr, relMs);
            }
        }
        if (xoChanged)
        {
            lastX1 = f1; lastX2 = f2;
            for (auto& ch : xo)
            {
                cfg (ch.lp1, 0, f1); cfg (ch.hp1, 1, f1);
                cfg (ch.lp2a, 0, f2); cfg (ch.hp2a, 1, f2);
                cfg (ch.lp2r, 0, f2); cfg (ch.hp2r, 1, f2);
            }
        }
    }

    // the smoothed values jump to their targets (no ramp from the defaults)
    void snap() noexcept
    {
        depthS = depthT; inS = inT; outS = outT; mixS = mixT;
        for (int k = 0; k < kSets; ++k) { gainS[k] = gainT[k]; dnS[k] = dnT[k]; upS[k] = upT[k]; }
    }

    // gain applied by the compression to a set at the last sample (dB), and the detected level (dB), for the display
    float grDb (int k) const noexcept { return gr[k]; }
    float levelDb (int k) const noexcept { return lv[k]; }

    // l / r in place
    void process (float& l, float& r) noexcept
    {
        depthS += (depthT - depthS) * smooth;
        inS += (inT - inS) * smooth;
        outS += (outT - outS) * smooth;
        mixS += (mixT - mixS) * smooth;

        double ol = 0.0, orr = 0.0;
        if (single)
        {
            gainS[3] += (gainT[3] - gainS[3]) * smooth;
            dnS[3] += (dnT[3] - dnS[3]) * smooth;
            upS[3] += (upT[3] - upS[3]) * smooth;
            const double xl = (double) l * (double) inS, xr = (double) r * (double) inS;
            const float det = (float) std::max (std::fabs (xl), std::fabs (xr));
            const double gain = (double) dbToGain (detect (3, det)) * (double) gainS[3];
            ol = dly[3][0].process (xl) * gain;       // the audio is delayed, the detector sees the signal now (look-ahead)
            orr = dly[3][1].process (xr) * gain;
            autoGain (0.5 * (xl * xl + xr * xr) * (double) gainS[3] * (double) gainS[3], ol, orr);
        }
        else
        {
            for (int k = 0; k < kBands; ++k)
            {
                gainS[k] += (gainT[k] - gainS[k]) * smooth;
                dnS[k] += (dnT[k] - dnS[k]) * smooth;
                upS[k] += (upT[k] - upS[k]) * smooth;
            }
            double bl[kBands], br[kBands];
            const double xl = (double) l * (double) inS, xr = (double) r * (double) inS;
            split (xo[0], xl, bl);
            split (xo[1], xr, br);
            double ref = 0.0;
            for (int k = 0; k < kBands; ++k)
            {
                ref += 0.5 * (bl[k] * bl[k] + br[k] * br[k]) * (double) gainS[k] * (double) gainS[k];
                const float det = (float) std::max (std::fabs (bl[k]), std::fabs (br[k]));
                const double gain = (double) dbToGain (detect (k, det)) * (double) gainS[k];
                ol += dly[k][0].process (bl[k]) * gain;
                orr += dly[k][1].process (br[k]) * gain;
            }
            autoGain (ref, ol, orr);
        }
        const double dryL = dryDly[0].process ((double) l), dryR = dryDly[1].process ((double) r);   // the dry signal has the same delay
        const float wl = softLimit (ol * (double) outS), wr = softLimit (orr * (double) outS);
        l = (float) (dryL + ((double) wl - dryL) * (double) mixS);
        r = (float) (dryR + ((double) wr - dryR) * (double) mixS);
    }

private:
    // Auto gain: the loudness of the result follows the loudness of the input with only the band gains applied (the gains stay audible).
    // refEnergy: mean square of the input after the Input knob, weighted by the gain of each band; ol / orr: the compressed signal, corrected in place.
    void autoGain (double refEnergy, double& ol, double& orr) noexcept
    {
        // the audio path is delayed by the look-ahead: the reference energy gets the same delay, otherwise the input energy runs ahead of the output energy
        const float refD = (float) refDly.process (refEnergy);
        fxdetail::agStep (agW, refD, (float) (0.5 * (ol * ol + orr * orr)), agIn, agOut, agGain, agE, agG, agOn, agMin, agMax, std::max (1, (int) (0.05 * sr)));
        ol *= (double) agGain;
        orr *= (double) agGain;
    }

    // Soft limiter of the wet signal: untouched up to 0.9, then a smooth knee towards 1.0 (never above 0 dBFS). Not finite -> 0.
    static float softLimit (double x) noexcept
    {
        if (! std::isfinite (x)) return 0.f;
        constexpr double T = 0.9;
        const double a = std::fabs (x);
        if (a <= T) return (float) x;
        const double o = T + (1.0 - T) * std::tanh ((a - T) / (1.0 - T));
        return (float) (x < 0.0 ? -o : o);
    }

    // level detector and static curve of one set; returns the gain in dB
    // env: follows the Time knob. envF: fast attack, the same release. The boost of the Up compression is limited by envF, so it is gone
    // before a loud onset (the look-ahead delay gives the fast attack the time to finish); the reduction of the Down compression comes from env.
    float detect (int k, float det) noexcept
    {
        env[k] += (det - env[k]) * (det > env[k] ? aAtk[k] : aRel[k]);
        envF[k] += (det - envF[k]) * (det > envF[k] ? aFast : aRel[k]);
        if (! std::isfinite (env[k])) env[k] = 0.f;
        if (! std::isfinite (envF[k])) envF[k] = 0.f;
        const float lev = 20.f * std::log10 (env[k] + 1.0e-9f);
        const float levF = 20.f * std::log10 (std::max (envF[k], env[k]) + 1.0e-9f);
        float g = CompCurve::gainDb (lev, dnS[k], upS[k], depthS);
        if (g > 0.f)
            g = std::min (g, std::max (0.f, CompCurve::gainDb (levF, dnS[k], upS[k], depthS)));
        lv[k] = lev;
        gr[k] = g;
        return g;
    }

    struct Split
    {
        std::array<Biquad, 2> lp1, hp1, lp2a, hp2a, lp2r, hp2r;
    };

    void cfg (std::array<Biquad, 2>& a, int type, float f) const
    {
        a[0].set (type, sr, (double) f, 0.7071067811865476);
        a[1].copyCoefficients (a[0]);
    }
    static double run (std::array<Biquad, 2>& a, double x) noexcept { return a[1].process (a[0].process (x)); }

    static void split (Split& s, double x, double* out) noexcept
    {
        const double a = run (s.lp1, x), r = run (s.hp1, x);
        out[0] = run (s.lp2a, a) + run (s.hp2a, a);       // all-pass of the upper crossover: the bands stay in phase
        out[1] = run (s.lp2r, r);
        out[2] = run (s.hp2r, r);
    }

    // fixed delay (look-ahead) of the audio path
    struct Delay
    {
        std::vector<double> buf;
        int pos = 0;
        void setSize (int n) { buf.assign ((size_t) std::max (1, n), 0.0); pos = 0; }
        void clear() { std::fill (buf.begin(), buf.end(), 0.0); pos = 0; }
        double process (double x) noexcept
        {
            const double y = buf[(size_t) pos];
            buf[(size_t) pos] = x;
            if (++pos >= (int) buf.size()) pos = 0;
            return y;
        }
    };

    static constexpr float kLookMs = 1.5f, kFastAtkMs = 0.4f;     // look-ahead time, attack of the fast detector

    double sr = 44100.0;
    bool single = false;
    int lookN = 1;
    float aFast = 0.1f;
    std::array<Split, 2> xo;
    std::array<std::array<Delay, 2>, kSets> dly;
    std::array<Delay, 2> dryDly;
    Delay refDly;
    fxdetail::AgWarm agW;
    float env[kSets] = {}, envF[kSets] = {}, gr[kSets] = {}, lv[kSets] = { -120.f, -120.f, -120.f, -120.f };
    float aAtk[kSets] = { 0.01f, 0.01f, 0.01f, 0.01f }, aRel[kSets] = { 0.001f, 0.001f, 0.001f, 0.001f };
    float gainT[kSets] = { 1.f, 1.f, 1.f, 1.f }, gainS[kSets] = { 1.f, 1.f, 1.f, 1.f };
    float dnT[kSets] = { -14.f, -14.f, -14.f, -14.f }, dnS[kSets] = { -14.f, -14.f, -14.f, -14.f };
    float upT[kSets] = { -30.f, -30.f, -30.f, -30.f }, upS[kSets] = { -30.f, -30.f, -30.f, -30.f };
    float depthT = 1.f, depthS = 1.f, inT = 1.f, inS = 1.f, outT = 1.f, outS = 1.f, mixT = 1.f, mixS = 1.f, smooth = 0.002f;
    float timeT = -1.f, lastX1 = -1.f, lastX2 = -1.f;
    bool agOn = true;
    float agE = 0.001f, agG = 0.001f, agMin = 0.25f, agMax = 4.f, agIn = 0.f, agOut = 0.f, agGain = 1.f;
};

// ------------------------- stereo imager (Mid / Side) -------------------------
// L / R are turned into Mid = (L + R) / 2 and Side = (L - R) / 2, each gets its own level, and they are turned back (L = Mid + Side, R = Mid - Side).
// With everything at the default the signal passes unchanged. Width multiplies the Side level (0 = mono, 200 % = twice as wide).
// Above 100 % the width also works on mono (or nearly mono) material, which has no Side signal of its own: a decorrelated copy of
// the Mid signal (a chain of Schroeder all-pass filters, high-passed so the low end stays in the centre) is added as Side. It is
// faded out by the amount of real Side signal that is already there, and the Mid level is lowered so that the loudness stays
// the same. The synthetic Side cancels in the sum L + R, so the result still folds down to the original mono signal.
// Bass mono removes the Side signal below a frequency (24 dB/oct), so the low end stays in the centre. Balance lowers one channel.
// The minimum of the Mid / Side level is a full mute (Mid mute = only the sides are left, Side mute = mono).
class StereoImager
{
public:
    static constexpr float kMuteDb = -17.95f;

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        smooth = coefMs (sr, 10.f);
        lvCoef = coefMs (sr, 80.f);
        monoCoef = coefMs (sr, 60.f);
        lastHz = -1.f;
        static constexpr double kApMs[kApStages] = { 1.7, 3.1, 5.3, 8.9 };
        for (int i = 0; i < kApStages; ++i)
        {
            const int len = std::max (1, (int) std::lround (kApMs[(size_t) i] * 0.001 * sr));
            ap[i].buf.assign ((size_t) len, 0.f);
            ap[i].pos = 0;
        }
        synHp.set (1, sr, 200.0, 0.7071067811865476);
        setParams (1.f, 0.f, 0.f, 0.f, 0.f, 0.f, 1.f);
        gM = gMT; gS = gST; gX = gXT; balL = balLT; balR = balRT; outS = outT; mixS = mixT;
        reset();
    }

    void reset()
    {
        for (auto* b : { &hp1, &hp2, &synHp }) { b->z1 = 0.0; b->z2 = 0.0; }
        for (auto& a : ap) { std::fill (a.buf.begin(), a.buf.end(), 0.f); a.pos = 0; }
        lvM = lvS = 0.f;
        enM = enS = 0.f;
    }

    void setParams (float width, float midDb, float sideDb, float bassHz, float balance, float outDb, float mix)
    {
        auto lim = [] (float v, float lo, float hi) { return std::isfinite (v) ? std::min (hi, std::max (lo, v)) : lo; };
        auto gainOf = [&] (float db) { db = lim (db, -18.f, 18.f); return db <= kMuteDb ? 0.f : dbToGain (db); };
        const float w = lim (width, 0.f, 2.f);
        const float sideLv = gainOf (sideDb);
        gMT = gainOf (midDb);
        gST = sideLv * w;
        gXT = sideLv * std::max (0.f, w - 1.f);      // synthetic Side (only above 100 %)
        const float b = lim (balance, -1.f, 1.f);
        balLT = b > 0.f ? 1.f - b : 1.f;
        balRT = b < 0.f ? 1.f + b : 1.f;
        outT = dbToGain (lim (outDb, -18.f, 18.f));
        mixT = lim (mix, 0.f, 1.f);

        const float hz = lim (bassHz, 0.f, 500.f);
        if (hz >= 20.f)
        {
            if (! bassOn) { hp1.z1 = hp1.z2 = hp2.z1 = hp2.z2 = 0.0; }     // the filter starts from silence
            bassOn = true;
            if (std::fabs (hz - lastHz) > 0.01f)
            {
                lastHz = hz;
                hp1.set (1, sr, (double) hz, 0.7071067811865476);
                hp2.set (1, sr, (double) hz, 0.7071067811865476);
            }
        }
        else bassOn = false, lastHz = -1.f;
    }

    // level of the Mid and of the Side signal after the imager (dB, for the display)
    float midDb() const noexcept { return 10.f * std::log10 (lvM + 1.0e-12f); }
    float sideDb() const noexcept { return 10.f * std::log10 (lvS + 1.0e-12f); }

    // l / r in place
    void process (float& l, float& r) noexcept
    {
        gM += (gMT - gM) * smooth;
        gS += (gST - gS) * smooth;
        gX += (gXT - gX) * smooth;
        balL += (balLT - balL) * smooth;
        balR += (balRT - balR) * smooth;
        outS += (outT - outS) * smooth;
        mixS += (mixT - mixS) * smooth;

        const double m = 0.5 * ((double) l + (double) r), s = 0.5 * ((double) l - (double) r);

        // how mono the input is: share of the Side energy in the whole (0 = mono, 0.5 = one channel only, 1 = out of phase)
        enM += monoCoef * ((float) (m * m) - enM);
        enS += monoCoef * ((float) (s * s) - enS);
        if (! std::isfinite (enM)) enM = 0.f;
        if (! std::isfinite (enS)) enS = 0.f;
        const float sideShare = enS / (enM + enS + 1.0e-12f);
        const float monoW = std::max (0.f, 1.f - 2.5f * sideShare);

        // synthetic Side: decorrelated Mid (flat magnitude, the phase changes with the frequency)
        double syn = synHp.process (m);
        for (auto& a : ap) syn = a.process (syn);

        const double ex = (double) gX * (double) monoW;                 // amount of synthetic Side
        const double k = 1.0 / std::sqrt (1.0 + ex * ex);                // keeps the loudness of mono material
        const double sIn = ((double) s * (double) gS + syn * ex) * k;
        const double ss = bassOn ? hp2.process (hp1.process (sIn)) : sIn;
        const double mm = m * (double) gM * k;
        lvM += lvCoef * ((float) (mm * mm) - lvM);
        lvS += lvCoef * ((float) (ss * ss) - lvS);
        if (! std::isfinite (lvM)) lvM = 0.f;
        if (! std::isfinite (lvS)) lvS = 0.f;
        const float wl = (float) ((mm + ss) * (double) balL * (double) outS);
        const float wr = (float) ((mm - ss) * (double) balR * (double) outS);
        l += (wl - l) * mixS;
        r += (wr - r) * mixS;
    }

private:
    static constexpr int kApStages = 4;
    // Schroeder all-pass filter: w[n] = x[n] + g w[n-D], y[n] = -g w[n] + w[n-D] (gain 1 at every frequency)
    struct Allpass
    {
        std::vector<float> buf;
        size_t pos = 0;
        static constexpr double g = 0.5;
        double process (double x) noexcept
        {
            const double d = (double) buf[pos];
            const double w = x + g * d;
            buf[pos] = (float) w;
            if (++pos >= buf.size()) pos = 0;
            return -g * w + d;
        }
    };

    double sr = 44100.0;
    Biquad hp1, hp2, synHp;
    Allpass ap[kApStages];
    bool bassOn = false;
    float lastHz = -1.f;
    float gMT = 1.f, gM = 1.f, gST = 1.f, gS = 1.f, gXT = 0.f, gX = 0.f, balLT = 1.f, balL = 1.f, balRT = 1.f, balR = 1.f, outT = 1.f, outS = 1.f, mixT = 1.f, mixS = 1.f;
    float smooth = 0.002f, lvCoef = 0.0003f, monoCoef = 0.0004f, lvM = 0.f, lvS = 0.f, enM = 0.f, enS = 0.f;
};

// ------------------------- vintage chorus (JUNO-60 style) -------------------------
// Mono in, stereo out, like the hardware: the input is summed to mono, goes through a bandwidth limited delay (a bucket brigade
// device is modelled by low-pass filters before and after the delay plus a touch of soft clipping) and is read twice with two
// LFOs of opposite direction (left = delay up, right = delay down).
//   I      slow triangle LFO, wide sweep
//   II     a bit faster, same sweep
//   I + II fast, shallow sweep (the well known shimmer)
// Mix: 0 = dry, 50 % = dry and wet at full level (the hardware setting), 100 % = wet only. Level: output of the whole stage.
class VintageChorus
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        line.init ((int) (0.03 * sr) + 8);
        smooth = coefMs (sr, 20.f);
        modSmooth = coefMs (sr, 40.f);
        lfoSmooth = (float) (1.0 - std::exp (-6.283185307179586 * 40.0 / sr));
        for (auto& b : inLp) b.set (0, sr, 9000.0, 0.707);
        for (auto& b : outLp) b.set (0, sr, 9000.0, 0.707);
        reset();
        rateS = rate; centerS = centerMs; depthS = depthMs; mixS = mix; levelS = level; widthS = width;
    }

    void reset()
    {
        line.clear();
        for (auto& b : inLp) { b.z1 = 0; b.z2 = 0; }
        for (auto& b : outLp) { b.z1 = 0; b.z2 = 0; }
        phase = 0.0; lfo = 0.f;
    }

    void setParams (bool i, bool ii, float mix_, float levelDb, float width_)
    {
        if (i && ii)   { rate = 9.75f;  centerMs = 3.35f; depthMs = 0.35f; }   // I + II
        else if (ii)   { rate = 0.83f;  centerMs = 3.35f; depthMs = 1.80f; }   // II
        else           { rate = 0.513f; centerMs = 3.35f; depthMs = 1.80f; }   // I
        mix = std::min (1.f, std::max (0.f, mix_));
        level = dbToGain (levelDb);
        width = std::min (1.f, std::max (0.f, width_));
    }

    void tick() noexcept
    {
        rateS   += (rate - rateS) * modSmooth;
        centerS += (centerMs - centerS) * modSmooth;
        depthS  += (depthMs - depthS) * modSmooth;
        mixS    += (mix - mixS) * smooth;
        levelS  += (level - levelS) * smooth;
        widthS  += (width - widthS) * smooth;
        phase += (double) rateS / sr;
        if (phase >= 1.0) phase -= 1.0;
        const float tri = (float) (4.0 * std::fabs (phase - 0.5) - 1.0);   // triangle, -1..1
        lfo += (tri - lfo) * lfoSmooth;                                     // the hardware triangle is slightly rounded
    }

    // inL / inR: dry stereo. outL / outR: dry + chorus, already scaled by Level.
    void process (float inL, float inR, float& outL, float& outR) noexcept
    {
        const double mono = 0.5 * ((double) inL + (double) inR);
        double x = inLp[1].process (inLp[0].process (mono));
        x = std::tanh (x * 0.9) / 0.9;                                      // soft clipping of the BBD input stage
        line.write ((float) x);

        const float msToSamples = (float) (0.001 * sr);
        const float dL = std::max (1.f, (centerS + depthS * lfo) * msToSamples);
        const float dR = std::max (1.f, (centerS - depthS * lfo) * msToSamples);
        const double wl = outLp[1].process (outLp[0].process ((double) line.read (dL)));
        const double wr = outLp[3].process (outLp[2].process ((double) line.read (dR)));

        const double m = 0.5 * (wl + wr), sd = 0.5 * (wl - wr) * (double) widthS;
        const float dryG = std::min (1.f, 2.f * (1.f - mixS)), wetG = std::min (1.f, 2.f * mixS);
        outL = (float) ((double) inL * dryG + (m + sd) * wetG) * levelS;
        outR = (float) ((double) inR * dryG + (m - sd) * wetG) * levelS;
    }

private:
    DelayBuf line;
    std::array<Biquad, 2> inLp;
    std::array<Biquad, 4> outLp;
    double sr = 44100.0, phase = 0.0;
    float rate = 0.513f, centerMs = 3.35f, depthMs = 1.8f, mix = 0.5f, level = 1.f, width = 1.f;
    float rateS = 0.513f, centerS = 3.35f, depthS = 1.8f, mixS = 0.5f, levelS = 1.f, widthS = 1.f;
    float smooth = 0.002f, modSmooth = 0.001f, lfoSmooth = 0.005f, lfo = 0.f;
};

class FdnReverb
{
public:
    static constexpr int N = 8;

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        const int lineSize = (int) (0.2 * sr) + 16;
        for (auto& l : lines) { l.dl.init (lineSize); l = Line { l.dl }; }
        pdL.init ((int) (0.27 * sr) + 16);
        pdR.init ((int) (0.27 * sr) + 16);
        static const double apL[2] = { 7.3, 2.9 }, apR[2] = { 6.1, 3.7 };
        for (int k = 0; k < 2; ++k)
        {
            ap[0][(size_t) k].init ((int) (0.03 * sr) + 8, (int) std::lround (apL[k] * 0.001 * sr));
            ap[1][(size_t) k].init ((int) (0.03 * sr) + 8, (int) std::lround (apR[k] * 0.001 * sr));
        }
        static const double baseMs[N] = { 29.7, 37.1, 41.1, 43.7, 53.3, 61.7, 67.9, 73.1 };
        for (int i = 0; i < N; ++i)
        {
            lines[(size_t) i].baseSamples = (float) (baseMs[i] * 0.001 * sr);
            lines[(size_t) i].inc = (float) (6.283185307179586 * (0.23 + 0.11 * i) / sr);
            lines[(size_t) i].phase = (float) i * 0.8f;
        }
        modDepth = (float) (0.0004 * sr);
        lenSmooth = coefMs (sr, 60.f);
        preSmooth = coefMs (sr, 50.f);
        lastLow = -1.f; lastHigh = -1.f;
        setParams (0.5f, 1.8f, 7000.f, 180.f, 20000.f, 20.f);
        for (auto& l : lines) l.len = l.target;
        preS = preT;
        clear();
    }

    void clear()
    {
        for (auto& l : lines) { l.dl.clear(); l.lp = 0.f; }
        pdL.clear(); pdR.clear();
        for (auto& r : ap) for (auto& a : r) a.dl.clear();
        for (auto& b : hp) { b.z1 = 0; b.z2 = 0; }
        for (auto& row : lp) for (auto& b : row) { b.z1 = 0; b.z2 = 0; }
    }

    void setParams (float size, float decaySec, float dampHz, float lowHz, float highHz, float preMs)
    {
        const float scale = 0.35f + 1.25f * std::min (1.f, std::max (0.f, size));
        const float rt = std::max (0.1f, decaySec);
        for (auto& l : lines)
        {
            l.target = l.baseSamples * scale;
            l.g = std::pow (10.f, -3.f * (l.target / (float) sr) / rt);
        }
        dampA = 1.f - std::exp (-6.2831853f * std::min (dampHz, (float) (sr * 0.45)) / (float) sr);
        preT = std::max (1.f, preMs * 0.001f * (float) sr);
        if (std::fabs (lowHz - lastLow) > 0.5f)
        {
            lastLow = lowHz;
            for (auto& b : hp) b.set (1, sr, (double) lowHz, 0.707);
        }
        if (std::fabs (highHz - lastHigh) > 0.5f)
        {
            lastHigh = highHz;
            highOn = highHz < 19000.f;
            if (highOn) for (auto& row : lp) for (auto& b : row) b.set (0, sr, (double) std::min (highHz, (float) (sr * 0.45)), 0.707);
        }
    }

    void process (float inL, float inR, float& outL, float& outR) noexcept
    {
        const float xl = (float) hp[0].process ((double) inL), xr = (float) hp[1].process ((double) inR);
        preS += (preT - preS) * preSmooth;
        const float pl = pdL.read (preS), pr = pdR.read (preS);
        pdL.write (xl); pdR.write (xr);
        const float dl = ap[0][1].process (ap[0][0].process (pl));
        const float dr = ap[1][1].process (ap[1][0].process (pr));

        float v[N], d[N], sum = 0.f;
        for (int i = 0; i < N; ++i)
        {
            auto& ln = lines[(size_t) i];
            ln.len += (ln.target - ln.len) * lenSmooth;
            ln.phase += ln.inc;
            if (ln.phase > 6.2831853f) ln.phase -= 6.2831853f;
            const float dly = std::max (2.f, ln.len + modDepth * std::sin (ln.phase));
            v[i] = ln.dl.read (dly);
            ln.lp += dampA * (v[i] - ln.lp);
            d[i] = ln.lp * ln.g;
            sum += d[i];
        }
        const float k = (2.f / (float) N) * sum;
        for (int i = 0; i < N; ++i)
        {
            const float inj = ((i & 1) ? dr : dl) * (((i >> 1) & 1) ? -0.5f : 0.5f);
            lines[(size_t) i].dl.write (d[i] - k + inj);
        }
        outL = 0.5f * (v[0] + v[2] - v[4] - v[6]);
        outR = 0.5f * (v[1] - v[3] + v[5] - v[7]);
        if (highOn)   // High Cut: two low-pass sections (24 dB/oct) on the reverb sound only
        {
            outL = (float) lp[0][1].process (lp[0][0].process ((double) outL));
            outR = (float) lp[1][1].process (lp[1][0].process ((double) outR));
        }
    }

private:
    struct Line
    {
        DelayBuf dl;
        float lp = 0.f, len = 100.f, target = 100.f, g = 0.9f, phase = 0.f, inc = 0.f, baseSamples = 100.f;
    };
    std::array<Line, N> lines;
    DelayBuf pdL, pdR;
    Allpass ap[2][2];
    std::array<Biquad, 2> hp;
    Biquad lp[2][2];
    bool highOn = false;
    double sr = 44100.0;
    float dampA = 0.5f, preT = 100.f, preS = 100.f, modDepth = 10.f, lenSmooth = 0.001f, preSmooth = 0.001f, lastLow = -1.f, lastHigh = -1.f;
};
}

// ------------------------- the whole chain -------------------------
class FxUnit
{
public:
    // meters for the UI (written by the audio thread)
    std::atomic<float> meterIn { 0.f };     // peak level that enters the reverb / delay
    std::atomic<float> meterDuck { 0.f };   // how much the wet signal is lowered right now, 0..1
    std::atomic<float> meterAgDb { 0.f };   // gain applied by Auto Gain (dB)
    std::atomic<float> meterPhLfo { 0.f };  // phaser LFO position, -1..1
    std::atomic<float> meterTsDb { 0.f };   // gain of the transient shaper right now (dB)
    std::atomic<float> meterFlLfo { 0.f };  // flanger LFO position, -1..1
    std::atomic<float> meterCp[4] {};   // compressor: gain applied to the low / mid / high band and to the single band (dB)
    std::atomic<float> meterCpLv[4] {}; // compressor: detected level of the low / mid / high band and of the single band (dB)
    std::atomic<float> meterSiMid { -120.f }, meterSiSide { -120.f };   // stereo imager: level of the Mid and of the Side signal after the imager (dB)

    // Level of the reverb tail relative to the input (calibrated with white noise): Level 100% = same loudness as the dry signal
    static constexpr float kWetScale = 1.85f;

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        dist.prepare (sr);
        phaser.prepare (sr);
        chorus.prepare (sr);
        rev.prepare (sr);
        del.prepare (sr);
        ts.prepare (sr);
        eq.prepare (sr);
        flanger.prepare (sr);
        ring.prepare (sr);
        comp.prepare (sr);
        imager.prepare (sr);
        smooth10 = fxdetail::coefMs (sr, 10.f);
        fadeCoef = fxdetail::coefMs (sr, 30.f);
        envRel = (float) std::exp (-1.0 / (0.02 * sr));
        reset();
    }

    void reset()
    {
        dist.reset(); phaser.reset(); chorus.reset(); rev.clear(); del.reset(); ts.reset(); eq.reset(); flanger.reset(); ring.reset(); comp.reset(); imager.reset();
        rmFade = 0.f; rmActive = false; cpFade = 0.f; cpActive = false; siFade = 0.f; siActive = false;
        eqFade = 0.f; eqActive = false; flFade = 0.f; flActive = false;
        distMixS = 0.f; distActive = false; phFade = 0.f; phActive = false; choFade = 0.f; choActive = false; revFade = 0.f; revActive = false; delFade = 0.f; delActive = false; delLevelS = 0.f;
        tsFade = 0.f; tsActive = false; tsMixS = 1.f; tsOutS = 1.f; tsEIn = tsEOut = 0.f; tsAg = 1.f; tsGdb = 0.f; agWTs.reset();
        eIn = eOut = 0.f; agGain = 1.f; agWDist.reset(); env = 0.f; duckK = 0.f; revLevelS = 0.f; outS = 1.f;
        fresh = true;
    }

    // The unit was skipped by the chain (nothing to do): a later switch-on is a normal fade-in, not a start from scratch
    void markUsed() noexcept { fresh = false; }

    // Nothing is sounding and nothing is fading: the unit passes the signal through unchanged (the chain skips it)
    bool isIdle() const noexcept
    {
        return ! distActive && ! phActive && ! choActive && ! revActive && ! delActive && ! tsActive && ! eqActive && ! flActive && ! rmActive && ! cpActive && ! siActive
               && std::fabs (outS - 1.f) < 1.0e-6f && std::fabs (outT - 1.f) < 1.0e-6f;
    }
    void clearMeters() noexcept
    {
        meterIn.store (0.f, std::memory_order_relaxed);
        meterDuck.store (0.f, std::memory_order_relaxed);
        meterAgDb.store (0.f, std::memory_order_relaxed);
        meterPhLfo.store (0.f, std::memory_order_relaxed);
        meterTsDb.store (0.f, std::memory_order_relaxed);
        meterFlLfo.store (0.f, std::memory_order_relaxed);
        for (auto& m : meterCp) m.store (0.f, std::memory_order_relaxed);
        for (auto& m : meterCpLv) m.store (-120.f, std::memory_order_relaxed);
        meterSiMid.store (-120.f, std::memory_order_relaxed);
        meterSiSide.store (-120.f, std::memory_order_relaxed);
    }

    // L / R: audio in place. R may be null (mono): the stereo reverb is folded back to mono.
    void process (float* L, float* R, int n, const FxParams& p)
    {
        setParams (p);
        float peak = 0.f, duckMax = 0.f;
        for (int i = 0; i < n; ++i)
        {
            float l = L[i], r = R != nullptr ? R[i] : L[i];
            if (! (std::fabs (l) < 1.0e6f)) l = 0.f;
            if (! (std::fabs (r) < 1.0e6f)) r = 0.f;
            frame (l, r, peak, duckMax);
            if (R != nullptr) { L[i] = l; R[i] = r; }
            else L[i] = 0.5f * (l + r);
        }
        meterIn.store (peak, std::memory_order_relaxed);
        meterDuck.store (duckMax, std::memory_order_relaxed);
        meterAgDb.store (20.f * std::log10 (std::max (1e-4f, agGain)), std::memory_order_relaxed);
        meterPhLfo.store (phActive ? phaser.lfo() : 0.f, std::memory_order_relaxed);
        meterTsDb.store (tsActive ? tsGdb : 0.f, std::memory_order_relaxed);
        meterFlLfo.store (flActive ? flanger.lfo() : 0.f, std::memory_order_relaxed);
        for (int k = 0; k < 4; ++k)
        {
            meterCp[k].store (cpActive ? comp.grDb (k) : 0.f, std::memory_order_relaxed);
            meterCpLv[k].store (cpActive ? comp.levelDb (k) : -120.f, std::memory_order_relaxed);
        }
        meterSiMid.store (siActive ? imager.midDb() : -120.f, std::memory_order_relaxed);
        meterSiSide.store (siActive ? imager.sideDb() : -120.f, std::memory_order_relaxed);
    }

private:
    void setParams (const FxParams& p)
    {
        using fxdetail::dbToGain;
        dist.setParams (p.distType, p.distDriveDb, p.distBody, p.distWarm, p.distToneHz, p.wsCurve);
        distMixT = p.distOn ? p.distMix : 0.f;
        const bool nowDist = p.distOn || distMixS > 1e-4f;
        if (distActive && ! nowDist) { dist.reset(); eIn = eOut = 0.f; agGain = 1.f; agWDist.reset(); }
        distActive = nowDist;
        agOn = p.agOn;
        aE = fxdetail::coefMs (sr, p.agSpeedMs);
        aG = fxdetail::coefMs (sr, std::max (40.f, p.agSpeedMs * 0.3f));
        agMin = dbToGain (-p.agRangeDb); agMax = dbToGain (p.agRangeDb);

        phaser.setParams (p.phStages, p.phRateHz, p.phDepth, p.phCenterHz, p.phFeedback, p.phSpread, p.phMix);
        phFadeT = p.phOn ? 1.f : 0.f;
        const bool nowPh = p.phOn || phFade > 1e-4f;
        if (phActive && ! nowPh) phaser.reset();
        phActive = nowPh;

        chorus.setParams (p.choI, p.choII, p.choMix, p.choLevelDb, p.choWidth);
        choFadeT = (p.choI || p.choII) ? 1.f : 0.f;
        const bool nowCho = p.choI || p.choII || choFade > 1e-4f;
        if (choActive && ! nowCho) chorus.reset();
        choActive = nowCho;

        revFadeT = p.revOn ? 1.f : 0.f;
        const bool nowRev = p.revOn || revFade > 1e-4f;
        if (revActive && ! nowRev) { rev.clear(); env = 0.f; duckK = 0.f; }
        revActive = nowRev;
        rev.setParams (p.revSize, p.revDecay, p.revDampHz, p.revLowHz, p.revHighHz, p.revPreMs);
        revLevelT = p.revLevel * kWetScale;
        width = p.revWidth;
        delFadeT = p.delOn ? 1.f : 0.f;
        const bool nowDel = p.delOn || delFade > 1e-4f;
        if (delActive && ! nowDel) { del.reset(); env = 0.f; duckK = 0.f; }
        delActive = nowDel;
        del.setParams (p.delTimeMs, p.delFeedback, p.delDampHz, p.delLowHz, p.delPingPong);
        delLevelT = p.delLevel;
        tsFadeT = p.tsOn ? 1.f : 0.f;
        const bool nowTs = p.tsOn || tsFade > 1e-4f;
        if (tsActive && ! nowTs) { ts.reset(); tsEIn = tsEOut = 0.f; tsAg = 1.f; tsGdb = 0.f; agWTs.reset(); }
        tsActive = nowTs;
        ts.setParams (p.tsAttack, p.tsSustain, p.tsSpeed);
        tsMixT = p.tsMix;
        tsOutT = dbToGain (p.tsOutDb);
        eq.setParams (p.eq);
        eqFadeT = p.eqOn ? 1.f : 0.f;
        const bool nowEq = p.eqOn || eqFade > 1e-4f;
        if (eqActive && ! nowEq) eq.reset();
        if (! eqActive && nowEq) eq.snap();
        eqActive = nowEq;

        flanger.setParams (p.flRateHz, p.flDepth, p.flDelayMs, p.flFeedback, p.flSpread, p.flMix);
        flFadeT = p.flOn ? 1.f : 0.f;
        const bool nowFl = p.flOn || flFade > 1e-4f;
        if (flActive && ! nowFl) flanger.reset();
        flActive = nowFl;

        ring.setParams (p.rmHz, p.rmWave, p.rmBias, p.rmSpread, p.rmMix);
        rmFadeT = p.rmOn ? 1.f : 0.f;
        const bool nowRm = p.rmOn || rmFade > 1e-4f;
        if (rmActive && ! nowRm) ring.reset();
        rmActive = nowRm;

        comp.setParams (p);
        cpFadeT = p.cpOn ? 1.f : 0.f;
        const bool nowCp = p.cpOn || cpFade > 1e-4f;
        if (cpActive && ! nowCp) comp.reset();
        cpActive = nowCp;

        imager.setParams (p.siWidth, p.siMidDb, p.siSideDb, p.siBassHz, p.siBalance, p.siOutDb, p.siMix);
        siFadeT = p.siOn ? 1.f : 0.f;
        const bool nowSi = p.siOn || siFade > 1e-4f;
        if (siActive && ! nowSi) imager.reset();
        siActive = nowSi;

        duckOn = p.duckOn;
        duckAmt = p.duckAmt;
        invThr = 1.f / dbToGain (p.duckThrDb);
        aAtk = fxdetail::coefMs (sr, p.duckAtkMs);
        aRel = fxdetail::coefMs (sr, p.duckRelMs);
        outT = dbToGain (p.outDb);

        // First block after prepare / reset (for example the start of an offline render, where the first note can be in the very first block):
        // the fade-ins and smoothers of the effects with Auto Gain start at their final values. Otherwise the start-up ramp of the effect
        // is measured by the Auto Gain, and the first part of the sound is too loud. The signal is silent at this point in live use.
        if (fresh)
        {
            fresh = false;
            if (distActive) { distMixS = distMixT; dist.snap(); }
            if (tsActive) { tsFade = tsFadeT; tsMixS = tsMixT; tsOutS = tsOutT; }
            if (cpActive) { cpFade = cpFadeT; comp.snap(); }
        }
    }

    void frame (float& l, float& r, float& peak, float& duckMax) noexcept
    {
        float dl = l, dr = r;

        // ---- distortion + auto gain ----
        if (distActive)
        {
            dist.tick();
            distMixS += (distMixT - distMixS) * smooth10;
            const float sl = dist.process (0, l), sr2 = dist.process (1, r);
            dl = l + (sl - l) * distMixS;
            dr = r + (sr2 - r) * distMixS;

            fxdetail::agStep (agWDist, 0.5f * (l * l + r * r), 0.5f * (dl * dl + dr * dr), eIn, eOut, agGain, aE, aG, agOn, agMin, agMax, std::max (1, (int) (0.05 * sr)));
            dl *= agGain; dr *= agGain;
        }

        // ---- transient shaper + auto gain (fades in and out) ----
        if (tsActive)
        {
            tsFade += (tsFadeT - tsFade) * fadeCoef;
            tsMixS += (tsMixT - tsMixS) * smooth10;
            tsOutS += (tsOutT - tsOutS) * smooth10;
            tsGdb = ts.process (std::max (std::fabs (dl), std::fabs (dr)));
            const float gl = std::exp (tsGdb * 0.11512925f);
            const float shl = dl + (dl * gl - dl) * tsMixS, shr = dr + (dr * gl - dr) * tsMixS;

            // auto gain: the loudness after the shaper follows the loudness before it (the same as the distortion's)
            fxdetail::agStep (agWTs, 0.5f * (dl * dl + dr * dr), 0.5f * (shl * shl + shr * shr), tsEIn, tsEOut, tsAg, aE, aG, agOn, agMin, agMax, std::max (1, (int) (0.05 * sr)));

            const float k = tsAg * tsOutS;
            dl += (shl * k - dl) * tsFade;
            dr += (shr * k - dr) * tsFade;
        }

        // ---- phaser (fades in and out, the dry path stays as it is) ----
        if (phActive)
        {
            phFade += (phFadeT - phFade) * fadeCoef;
            phaser.tick();
            const float pl = phaser.process (0, dl), pr = phaser.process (1, dr);
            dl += (pl - dl) * phFade;
            dr += (pr - dr) * phFade;
        }

        // ---- vintage chorus (fades in and out; with both buttons off the signal passes untouched) ----
        if (choActive)
        {
            choFade += (choFadeT - choFade) * fadeCoef;
            chorus.tick();
            float cl, cr;
            chorus.process (dl, dr, cl, cr);
            dl += (cl - dl) * choFade;
            dr += (cr - dr) * choFade;
        }

        // ---- parametric EQ (fades in and out; the dry path stays as it is) ----
        if (eqActive)
        {
            eqFade += (eqFadeT - eqFade) * fadeCoef;
            eq.tick();
            float el = dl, er = dr;
            eq.process (el, er);
            dl += (el - dl) * eqFade;
            dr += (er - dr) * eqFade;
        }

        // ---- flanger (fades in and out, the dry path stays as it is) ----
        if (flActive)
        {
            flFade += (flFadeT - flFade) * fadeCoef;
            flanger.tick();
            const float fl = flanger.process (0, dl), fr = flanger.process (1, dr);
            dl += (fl - dl) * flFade;
            dr += (fr - dr) * flFade;
        }

        // ---- ring modulator (fades in and out, the dry path stays as it is) ----
        if (rmActive)
        {
            rmFade += (rmFadeT - rmFade) * fadeCoef;
            ring.tick();
            const float rl = ring.process (0, dl), rr = ring.process (1, dr);
            dl += (rl - dl) * rmFade;
            dr += (rr - dr) * rmFade;
        }

        // ---- compressor (fades in and out, the dry path stays as it is) ----
        if (cpActive)
        {
            cpFade += (cpFadeT - cpFade) * fadeCoef;
            float cl = dl, cr = dr;
            comp.process (cl, cr);
            dl += (cl - dl) * cpFade;
            dr += (cr - dr) * cpFade;
        }

        // ---- stereo imager (fades in and out, the dry path stays as it is) ----
        if (siActive)
        {
            siFade += (siFadeT - siFade) * fadeCoef;
            float sl = dl, sr2 = dr;
            imager.process (sl, sr2);
            dl += (sl - dl) * siFade;
            dr += (sr2 - dr) * siFade;
        }

        // ---- reverb and delay (wet only) with ducking: the voice lowers the wet signal ----
        float wl = 0.f, wr = 0.f;
        if (revActive || delActive)
        {
            const float a = std::max (std::fabs (dl), std::fabs (dr));
            peak = std::max (peak, a);
            env = a > env ? a : env * envRel;
            const float kT = duckOn ? std::min (1.f, std::max (0.f, env * invThr - 1.f)) : 0.f;
            duckK += (kT - duckK) * (kT > duckK ? aAtk : aRel);
            const float red = duckAmt * duckK;
            duckMax = std::max (duckMax, red);

            if (revActive)
            {
                revFade += (revFadeT - revFade) * fadeCoef;
                revLevelS += (revLevelT - revLevelS) * smooth10;
                float ol, orr;
                rev.process (dl, dr, ol, orr);
                const float m = 0.5f * (ol + orr), s = 0.5f * (ol - orr) * width;
                const float g = revLevelS * revFade * (1.f - red);
                wl = (m + s) * g;
                wr = (m - s) * g;
            }
            if (delActive)
            {
                delFade += (delFadeT - delFade) * fadeCoef;
                delLevelS += (delLevelT - delLevelS) * smooth10;
                float ol, orr;
                del.process (dl, dr, ol, orr);
                const float g = delLevelS * delFade * (1.f - red);
                wl += ol * g;
                wr += orr * g;
            }
        }

        // ---- output ----
        outS += (outT - outS) * smooth10;
        l = (dl + wl) * outS;
        r = (dr + wr) * outS;
    }

    double sr = 44100.0;
    fxdetail::Distortion dist;
    fxdetail::Phaser phaser;
    fxdetail::VintageChorus chorus;
    fxdetail::FdnReverb rev;
    fxdetail::StereoDelay del;
    fxdetail::TransientShaper ts;
    fxdetail::ParametricEq eq;
    fxdetail::Flanger flanger;
    fxdetail::RingMod ring;
    fxdetail::MultibandComp comp;
    fxdetail::StereoImager imager;

    bool distActive = false, agOn = true, phActive = false, choActive = false, revActive = false, delActive = false, duckOn = true;
    float distMixS = 0.f, distMixT = 0.f, phFade = 0.f, phFadeT = 0.f, choFade = 0.f, choFadeT = 0.f, smooth10 = 0.002f, fadeCoef = 0.001f;
    fxdetail::AgWarm agWDist, agWTs;
    bool fresh = true;
    float eIn = 0.f, eOut = 0.f, agGain = 1.f, aE = 0.001f, aG = 0.001f, agMin = 0.25f, agMax = 4.f;
    float revFade = 0.f, revFadeT = 0.f, revLevelS = 0.f, revLevelT = 0.f, width = 1.f;
    float delFade = 0.f, delFadeT = 0.f, delLevelS = 0.f, delLevelT = 0.35f;
    bool tsActive = false, eqActive = false, flActive = false;
    float flFade = 0.f, flFadeT = 0.f;
    bool rmActive = false;
    float rmFade = 0.f, rmFadeT = 0.f;
    bool cpActive = false;
    float cpFade = 0.f, cpFadeT = 0.f;
    bool siActive = false;
    float siFade = 0.f, siFadeT = 0.f;
    float eqFade = 0.f, eqFadeT = 0.f;
    float tsFade = 0.f, tsFadeT = 0.f, tsMixS = 1.f, tsMixT = 1.f, tsOutS = 1.f, tsOutT = 1.f, tsEIn = 0.f, tsEOut = 0.f, tsAg = 1.f, tsGdb = 0.f;
    float env = 0.f, envRel = 0.999f, duckK = 0.f, duckAmt = 0.7f, invThr = 30.f, aAtk = 0.01f, aRel = 0.0005f;
    float outS = 1.f, outT = 1.f;
};

// ---------------- the chain ----------------
// Number of effect slots. The host parameter list is fixed when the plugin loads, so the slots are declared up front
// (about 40 parameters each); the CMake variable OTO_MAX_FX changes it. Slots that hold no effect cost almost nothing.
#ifndef OTO_MAX_FX
#define OTO_MAX_FX 32
#endif
inline constexpr int kMaxFx = OTO_MAX_FX;                // inserts
static_assert (kMaxFx >= 1, "OTO_MAX_FX must be at least 1");
namespace fxkind { enum { none = 0, dist, phaser, chorus, reverb, delay, transient, eq, flanger, ringmod, compressor, stereo, count }; }

class FxEngine
{
public:
    void prepare (double sampleRate) { for (auto& u : units) u.prepare (sampleRate); }
    void reset() { for (auto& u : units) u.reset(); }

    // L / R: audio in place (R may be null). p[i]: parameters of insert i (a stage that is not the kind of the insert is switched off).
    void process (float* L, float* R, int n, const std::array<FxParams, kMaxFx>& p)
    {
        // bad samples are cleaned once for the whole chain
        for (int i = 0; i < n; ++i)
        {
            if (! (std::fabs (L[i]) < 1.0e6f)) L[i] = 0.f;
            if (R != nullptr && ! (std::fabs (R[i]) < 1.0e6f)) R[i] = 0.f;
        }
        for (int i = 0; i < kMaxFx; ++i)
        {
            auto& u = units[(size_t) i];
            if (p[(size_t) i].isOff() && u.isIdle()) { u.clearMeters(); u.markUsed(); continue; }   // empty / switched off insert: no work at all
            u.process (L, R, n, p[(size_t) i]);
        }
    }

    const FxUnit& unit (int i) const noexcept { return units[(size_t) i]; }

private:
    std::array<FxUnit, kMaxFx> units;
};
}
