// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "Common.h"
#include <string>
#include "Dsp/Fx.h"
#include "Mod/ModMatrix.h"

namespace oto
{
// Number of oscillators (sample slots). OSC1 keeps the original parameter ids (old projects load unchanged),
// OSC2 and OSC3 use the same ids with the suffix _2 / _3.
inline constexpr int kMaxOsc = 3;

// Unison: most voices stacked per note, and the widest detune (cents) of the outermost voice
inline constexpr int kMaxUnison = 8;
inline constexpr float kMaxUniDetuneCents = 100.f;

inline juce::String oscParamId (const char* base, int osc)
{
    return osc <= 0 ? juce::String (base) : juce::String (base) + "_" + juce::String (osc + 1);
}

// Effect insert slots (kMaxFx). Slot 1 keeps the original ids (old projects load unchanged), slot 2.. use the suffix _2 ..
inline juce::String fxParamId (const char* base, int slot) { return oscParamId (base, slot); }
}

namespace oto::ids
{
inline constexpr const char* oscOn = "oscOn";           // OSC power: off = silent (notes already sounding fade out)
inline constexpr const char* volume = "volume";
inline constexpr const char* pitch = "pitch";
inline constexpr const char* fine = "fine";
inline constexpr const char* root = "root";
inline constexpr const char* normalize = "normalize";
inline constexpr const char* start = "start";
inline constexpr const char* velocity = "velocity";

inline constexpr const char* loopOn = "loopOn";
inline constexpr const char* loopStart = "loopStart";
inline constexpr const char* loopEnd = "loopEnd";
inline constexpr const char* loopXfade = "loopXfade";

inline constexpr const char* formantHold = "formantHold";
inline constexpr const char* speedHold = "speedHold";
inline constexpr const char* denoise = "denoise";
inline constexpr const char* flatten = "flatten";

inline constexpr const char* attack = "attack";
inline constexpr const char* decay = "decay";
inline constexpr const char* sustain = "sustain";
inline constexpr const char* release = "release";

inline constexpr const char* vibRate = "vibRate";
inline constexpr const char* vibDepth = "vibDepth";
inline constexpr const char* vibDelay = "vibDelay";

inline constexpr const char* glide = "glide";
inline constexpr const char* mono = "mono";
inline constexpr const char* bendRange = "bendRange";

inline constexpr const char* preOn = "preOn";
inline constexpr const char* preHp = "preHp";
inline constexpr const char* preLp = "preLp";
inline constexpr const char* preHpSlope = "preHpSlope";
inline constexpr const char* preLpSlope = "preLpSlope";

inline constexpr const char* formantShift = "formantShift";   // formant shift in semitones (-12..+12), pitch stays
inline constexpr const char* oscType = "oscType";       // 0 = Sampler, 1 = Slicer
inline constexpr const char* sliceSens = "sliceSens";   // Slicer: sensitivity of the automatic Playhead placement
inline constexpr const char* uniVoices = "uniVoices";
inline constexpr const char* uniDetune = "uniDetune";

inline constexpr const char* oscCount = "oscCount";   // global: how many OSCs are in use (1..kMaxOsc)

// ---- sample editor (the Edit screen): the Start / End of the edited sample ----
inline constexpr const char* editStart = "editStart";   // 0..1 of the edited sample (shown in seconds)
inline constexpr const char* editEnd = "editEnd";       // 0..1 of the edited sample (shown in seconds)

// ---- global FX (not per OSC) ----
inline constexpr const char* fxType = "fxType";           // kind of the insert: 0 none, 1 Distortion, 2 Phaser, 3 Vintage Chorus, 4 Reverb, 5 Delay, 6 Transient Shaper, 7 Parametric EQ, 8 Flanger, 9 Ring Modulator, 10 Compressor, 11 Stereo Imager
inline constexpr const char* fxDistOn = "fxSatOn";
inline constexpr const char* fxDistDrive = "fxSatDrive";
inline constexpr const char* fxDistBody = "fxSatBody";
inline constexpr const char* fxDistWarm = "fxSatWarm";
inline constexpr const char* fxDistTone = "fxSatTone";
inline constexpr const char* fxDistMix = "fxSatMix";
inline constexpr const char* fxDistType = "fxDistType";   // 0 = Tube, 1 = Fuzz, 2 = Wave Shaper
inline constexpr const char* fxAgOn = "fxAgOn";
inline constexpr const char* fxPhOn = "fxPhOn";
inline constexpr const char* fxPhRate = "fxPhRate";
inline constexpr const char* fxPhDepth = "fxPhDepth";
inline constexpr const char* fxPhCenter = "fxPhCenter";
inline constexpr const char* fxPhFeedback = "fxPhFeedback";
inline constexpr const char* fxPhStages = "fxPhStages";   // choice: 4 / 6 / 8 / 12 stages
inline constexpr const char* fxPhSpread = "fxPhSpread";
inline constexpr const char* fxPhMix = "fxPhMix";
inline constexpr const char* fxChoI = "fxChoI";           // Vintage Chorus: button I
inline constexpr const char* fxChoII = "fxChoII";         // Vintage Chorus: button II (both = I+II, none = off)
inline constexpr const char* fxChoMix = "fxChoMix";
inline constexpr const char* fxChoLevel = "fxChoLevel";
inline constexpr const char* fxChoWidth = "fxChoWidth";
inline constexpr const char* fxRevOn = "fxRevOn";
inline constexpr const char* fxRevLevel = "fxRevLevel";
inline constexpr const char* fxRevSize = "fxRevSize";
inline constexpr const char* fxRevDecay = "fxRevDecay";
inline constexpr const char* fxRevPre = "fxRevPre";
inline constexpr const char* fxRevDamp = "fxRevDamp";
inline constexpr const char* fxRevLow = "fxRevLow";
inline constexpr const char* fxRevHigh = "fxRevHigh";
inline constexpr const char* fxRevWidth = "fxRevWidth";
inline constexpr const char* fxDelOn = "fxDelOn";
inline constexpr const char* fxDelTime = "fxDelTime";
inline constexpr const char* fxDelFb = "fxDelFb";
inline constexpr const char* fxDelLevel = "fxDelLevel";
inline constexpr const char* fxDelDamp = "fxDelDamp";
inline constexpr const char* fxDelLow = "fxDelLow";
inline constexpr const char* fxDelPing = "fxDelPing";
inline constexpr const char* fxTsOn = "fxTsOn";
inline constexpr const char* fxTsAttack = "fxTsAttack";
inline constexpr const char* fxTsSustain = "fxTsSustain";
inline constexpr const char* fxTsSpeed = "fxTsSpeed";
inline constexpr const char* fxTsMix = "fxTsMix";
inline constexpr const char* fxTsOut = "fxTsOut";
inline constexpr const char* fxEqOn = "fxEqOn";
inline constexpr const char* fxEqLowF = "fxEqLowF";
inline constexpr const char* fxEqLowG = "fxEqLowG";
inline constexpr const char* fxEqM1F = "fxEqM1F";
inline constexpr const char* fxEqM1G = "fxEqM1G";
inline constexpr const char* fxEqM1Q = "fxEqM1Q";
inline constexpr const char* fxEqM2F = "fxEqM2F";
inline constexpr const char* fxEqM2G = "fxEqM2G";
inline constexpr const char* fxEqM2Q = "fxEqM2Q";
inline constexpr const char* fxEqHighF = "fxEqHighF";
inline constexpr const char* fxEqHighG = "fxEqHighG";
inline constexpr const char* fxEqOut = "fxEqOut";
inline constexpr const char* fxRmOn = "fxRmOn";
inline constexpr const char* fxRmFreq = "fxRmFreq";
inline constexpr const char* fxRmWave = "fxRmWave";       // carrier: 0 Sine, 1 Triangle, 2 Square, 3 Saw
inline constexpr const char* fxRmBias = "fxRmBias";       // 0 = ring modulation, 1 = no effect (the carrier is shifted up so the input stays)
inline constexpr const char* fxRmSpread = "fxRmSpread";   // phase offset of the right carrier
inline constexpr const char* fxRmMix = "fxRmMix";
inline constexpr const char* fxCpOn = "fxCpOn";
inline constexpr const char* fxCpDepth = "fxCpDepth";
inline constexpr const char* fxCpTime = "fxCpTime";
inline constexpr const char* fxCpLow = "fxCpLow";       // gain (dB) of the low / mid / high band (Multiband)
inline constexpr const char* fxCpMid = "fxCpMid";
inline constexpr const char* fxCpHigh = "fxCpHigh";
inline constexpr const char* fxCpX1 = "fxCpX1";
inline constexpr const char* fxCpX2 = "fxCpX2";
inline constexpr const char* fxCpIn = "fxCpIn";
inline constexpr const char* fxCpOut = "fxCpOut";
inline constexpr const char* fxCpMix = "fxCpMix";
inline constexpr const char* fxCpMode = "fxCpMode";       // 0 Multiband, 1 Single band
inline constexpr const char* fxCpDnAll = "fxCpDnAll";     // downward threshold (dB), the same for every band
inline constexpr const char* fxCpUpAll = "fxCpUpAll";     // upward threshold (dB), the same for every band
inline constexpr const char* fxCpGainAll = "fxCpGainAll"; // gain (dB) of the single band (Single mode)
inline constexpr const char* fxEqLowQ = "fxEqLowQ";
inline constexpr const char* fxEqHighQ = "fxEqHighQ";
inline constexpr const char* fxEqLowT = "fxEqLowT";       // band type: 0 Low Shelf, 1 High Shelf, 2 Low Pass, 3 High Pass, 4 Peak
inline constexpr const char* fxEqM1T = "fxEqM1T";
inline constexpr const char* fxEqM2T = "fxEqM2T";
inline constexpr const char* fxEqHighT = "fxEqHighT";
inline constexpr const char* fxSiOn = "fxSiOn";
inline constexpr const char* fxSiWidth = "fxSiWidth";     // overall stereo width (the Side signal is multiplied by it), 0 = mono, 1 = as it is, 2 = double
inline constexpr const char* fxSiMid = "fxSiMid";         // level of the Mid signal (L + R) in dB, the minimum is a full mute
inline constexpr const char* fxSiSide = "fxSiSide";       // level of the Side signal (L - R) in dB, the minimum is a full mute
inline constexpr const char* fxSiBass = "fxSiBass";       // Side is removed below this frequency (the bass stays in the centre), 0 = off
inline constexpr const char* fxSiBal = "fxSiBal";         // balance: -1 left ... +1 right
inline constexpr const char* fxSiOut = "fxSiOut";
inline constexpr const char* fxSiMix = "fxSiMix";
inline constexpr const char* fxFlOn = "fxFlOn";
inline constexpr const char* fxFlRate = "fxFlRate";
inline constexpr const char* fxFlDepth = "fxFlDepth";
inline constexpr const char* fxFlDelay = "fxFlDelay";
inline constexpr const char* fxFlFeedback = "fxFlFeedback";
inline constexpr const char* fxFlSpread = "fxFlSpread";
inline constexpr const char* fxFlMix = "fxFlMix";
inline constexpr const char* fxDuckAmt = "fxDuckAmt";   // Ducking amount: used by the Reverb and by the Delay
}

namespace oto
{
// Every per-OSC parameter (used by copy / paste / reset)
inline const std::array<const char*, 36> kOscParamIds = {
    ids::oscOn, ids::volume, ids::pitch, ids::fine, ids::root, ids::normalize, ids::start, ids::velocity,
    ids::loopOn, ids::loopStart, ids::loopEnd, ids::loopXfade,
    ids::formantHold, ids::formantShift, ids::speedHold, ids::denoise, ids::flatten,
    ids::attack, ids::decay, ids::sustain, ids::release,
    ids::vibRate, ids::vibDepth, ids::vibDelay,
    ids::glide, ids::mono, ids::bendRange,
    ids::preOn, ids::preHp, ids::preLp, ids::preHpSlope, ids::preLpSlope,
    ids::oscType, ids::sliceSens,
    ids::uniVoices, ids::uniDetune };

// Every parameter of one effect insert (used when inserts are added, moved or removed)
inline const std::array<const char*, 99> kFxSlotParamIds = {
    ids::fxType,
    ids::fxDistOn, ids::fxDistType, ids::fxDistDrive, ids::fxDistBody, ids::fxDistWarm, ids::fxDistTone, ids::fxDistMix, ids::fxAgOn,
    ids::fxPhOn, ids::fxPhRate, ids::fxPhDepth, ids::fxPhCenter, ids::fxPhFeedback, ids::fxPhStages, ids::fxPhSpread, ids::fxPhMix,
    ids::fxChoI, ids::fxChoII, ids::fxChoMix, ids::fxChoLevel, ids::fxChoWidth,
    ids::fxRevOn, ids::fxRevLevel, ids::fxRevSize, ids::fxRevDecay, ids::fxRevPre, ids::fxRevDamp, ids::fxRevLow, ids::fxRevHigh,
    ids::fxRevWidth,
    ids::fxDelOn, ids::fxDelTime, ids::fxDelFb, ids::fxDelLevel, ids::fxDelDamp, ids::fxDelLow, ids::fxDelPing,
    ids::fxTsOn, ids::fxTsAttack, ids::fxTsSustain, ids::fxTsSpeed, ids::fxTsMix, ids::fxTsOut,
    ids::fxEqOn, ids::fxEqLowF, ids::fxEqLowG, ids::fxEqM1F, ids::fxEqM1G, ids::fxEqM1Q, ids::fxEqM2F, ids::fxEqM2G, ids::fxEqM2Q,
    ids::fxEqHighF, ids::fxEqHighG, ids::fxEqOut,
    ids::fxEqLowQ, ids::fxEqHighQ, ids::fxEqLowT, ids::fxEqM1T, ids::fxEqM2T, ids::fxEqHighT,
    ids::fxRmOn, ids::fxRmFreq, ids::fxRmWave, ids::fxRmBias, ids::fxRmSpread, ids::fxRmMix,
    ids::fxCpOn, ids::fxCpDepth, ids::fxCpTime, ids::fxCpLow, ids::fxCpMid, ids::fxCpHigh, ids::fxCpX1, ids::fxCpX2, ids::fxCpIn, ids::fxCpOut, ids::fxCpMix,
    ids::fxCpMode, ids::fxCpDnAll, ids::fxCpUpAll, ids::fxCpGainAll,
    ids::fxSiOn, ids::fxSiWidth, ids::fxSiMid, ids::fxSiSide, ids::fxSiBass, ids::fxSiBal, ids::fxSiOut, ids::fxSiMix,
    ids::fxFlOn, ids::fxFlRate, ids::fxFlDepth, ids::fxFlDelay, ids::fxFlFeedback, ids::fxFlSpread, ids::fxFlMix,
    ids::fxDuckAmt };
}

namespace oto
{
// Global effect parameters: kMaxFx inserts, every insert has the parameters of all effect kinds (only the kind that is selected is used).
inline void addFxParams (juce::AudioProcessorValueTreeState::ParameterLayout& layout)
{
    using namespace juce;
    using PID = ParameterID;
    using ToText = std::function<String (float, int)>;
    using FromText = std::function<float (const String&)>;

    int slot = 0;
    auto fxName = [&] (const char* name) { return String ("FX") + String (slot + 1) + " " + name; };
    auto addFloat = [&] (const String& id, const char* name, NormalisableRange<float> r, float def,
                         ToText toText, FromText fromText, float centre = -1.f)
    {
        if (centre > 0.f) r.setSkewForCentre (centre);
        layout.add (std::make_unique<AudioParameterFloat> (PID { id, 1 }, fxName (name), r, def,
                    AudioParameterFloatAttributes().withStringFromValueFunction (toText).withValueFromStringFunction (fromText)));
    };
    auto addBool = [&] (const String& id, const char* name, bool def)
    {
        layout.add (std::make_unique<AudioParameterBool> (PID { id, 1 }, fxName (name), def));
    };

    auto sign = [] (float v) { return v > 0.05f ? String ("+") : String(); };
    auto fmtDb = [=] (float v, int) { return sign (v) + String (v, 1) + " dB"; };
    auto parseNum = [] (const String& t) { return t.getFloatValue(); };
    auto fmtPct = [] (float v, int) { return String (juce::roundToInt (v * 100.f)) + " %"; };
    auto parsePct = [] (const String& t) { return t.getFloatValue() / 100.f; };
    auto fmtMs = [] (float ms, int) { return ms < 1000.f ? String (ms, ms < 10.f ? 1 : 0) + " ms" : String (ms / 1000.f, 2) + " s"; };
    auto parseMs = [] (const String& t)
    {
        auto s = t.trim().toLowerCase(); const float v = s.getFloatValue();
        if (s.endsWith ("ms")) return v;
        if (s.endsWith ("s")) return v * 1000.f;
        return v;
    };
    auto fmtHz = [] (float v, int) { return v >= 1000.f ? String (v / 1000.f, 2) + " kHz" : String (v, 0) + " Hz"; };
    auto parseHz = [] (const String& t) { auto s = t.trim().toLowerCase(); return s.contains ("k") ? s.getFloatValue() * 1000.f : s.getFloatValue(); };
    auto fmtDbMute = [=] (float v, int) { return v <= -17.95f ? String ("-inf dB") : sign (v) + String (v, 1) + " dB"; };
    auto fmtBal = [] (float v, int) { const int pc = juce::roundToInt (std::abs (v) * 100.f); return pc == 0 ? String ("C") : (v < 0.f ? String ("L ") : String ("R ")) + String (pc) + " %"; };
    auto parseDbMute = [] (const String& t) { return t.containsIgnoreCase ("inf") ? -18.f : t.getFloatValue(); };
    auto parseBal = [] (const String& t)
    {
        const auto s = t.trim().toUpperCase();
        if (s.startsWithChar ('L')) return -std::abs (s.substring (1).getFloatValue()) / 100.f;
        if (s.startsWithChar ('R')) return  std::abs (s.substring (1).getFloatValue()) / 100.f;
        return s.getFloatValue() / 100.f;
    };
    auto fmtBass = [] (float v, int) { return v < 20.f ? String ("Off") : String (juce::roundToInt (v)) + " Hz"; };
    auto fmtQ = [] (float v, int) { return String (v, 2); };
    auto fmtSec = [] (float v, int) { return String (v, 2) + " s"; };
    auto parseSec = [] (const String& t) { return t.getFloatValue(); };

    for (slot = 0; slot < kMaxFx; ++slot)
    {
    layout.add (std::make_unique<AudioParameterChoice> (PID { fxParamId (ids::fxType, slot), 1 }, fxName ("Type"),
                                                        StringArray { "None", "Distortion", "Phaser", "Vintage Chorus", "Reverb", "Delay", "Transient Shaper", "Parametric EQ", "Flanger", "Ring Modulator", "Compressor", "Stereo Imager" }, 0));

    // ---- distortion (the parameter ids keep the old "fxSat" names so projects saved by older versions still load) ----
    addBool (fxParamId (ids::fxDistOn, slot), "Dist On", false);
    layout.add (std::make_unique<AudioParameterChoice> (PID { fxParamId (ids::fxDistType, slot), 1 }, fxName ("Dist Type"), StringArray { "Tube", "Fuzz", "Wave Shaper" }, 0));
    addFloat (fxParamId (ids::fxDistDrive, slot), "Dist Drive", { 0.f, 30.f, 0.1f }, 6.f, fmtDb, parseNum);
    addFloat (fxParamId (ids::fxDistBody, slot), "Dist Body", { 0.f, 1.f, 0.01f }, 0.3f, fmtPct, parsePct);
    addFloat (fxParamId (ids::fxDistWarm, slot), "Dist Warmth", { 0.f, 1.f, 0.01f }, 0.25f, fmtPct, parsePct);
    addFloat (fxParamId (ids::fxDistTone, slot), "Dist Tone", { 1000.f, 20000.f, 1.f }, 12000.f, fmtHz, parseHz, 5000.f);
    addFloat (fxParamId (ids::fxDistMix, slot), "Dist Mix", { 0.f, 1.f, 0.01f }, 0.7f, fmtPct, parsePct);

    addBool (fxParamId (ids::fxAgOn, slot), "Auto Gain", true);   // on / off only: speed and range are fixed

    // ---- phaser ----
    addBool (fxParamId (ids::fxPhOn, slot), "Phaser On", false);
    addFloat (fxParamId (ids::fxPhRate, slot), "Phaser Rate", { 0.02f, 10.f, 0.01f }, 0.5f,
              [] (float v, int) { return String (v, 2) + " Hz"; }, parseNum, 0.8f);
    addFloat (fxParamId (ids::fxPhDepth, slot), "Phaser Depth", { 0.f, 1.f, 0.01f }, 0.6f, fmtPct, parsePct);
    addFloat (fxParamId (ids::fxPhCenter, slot), "Phaser Center", { 100.f, 5000.f, 1.f }, 800.f, fmtHz, parseHz, 800.f);
    addFloat (fxParamId (ids::fxPhFeedback, slot), "Phaser Feedback", { -0.9f, 0.9f, 0.01f }, 0.4f,
              [] (float v, int) { return String (juce::roundToInt (v * 100.f)) + " %"; }, parsePct);
    layout.add (std::make_unique<AudioParameterChoice> (PID { fxParamId (ids::fxPhStages, slot), 1 }, fxName ("Phaser Stages"), StringArray { "4", "6", "8", "12" }, 2));
    addFloat (fxParamId (ids::fxPhSpread, slot), "Phaser Spread", { 0.f, 1.f, 0.01f }, 0.5f, fmtPct, parsePct);
    addFloat (fxParamId (ids::fxPhMix, slot), "Phaser Mix", { 0.f, 1.f, 0.01f }, 0.5f, fmtPct, parsePct);

    // ---- vintage chorus ----
    addBool (fxParamId (ids::fxChoI, slot), "Chorus I", false);
    addBool (fxParamId (ids::fxChoII, slot), "Chorus II", false);
    addFloat (fxParamId (ids::fxChoMix, slot), "Chorus Dry/Wet", { 0.f, 1.f, 0.01f }, 0.5f, fmtPct, parsePct);
    addFloat (fxParamId (ids::fxChoLevel, slot), "Chorus Level", { -24.f, 12.f, 0.1f }, 0.f, fmtDb, parseNum);
    addFloat (fxParamId (ids::fxChoWidth, slot), "Chorus Width", { 0.f, 1.f, 0.01f }, 1.f, fmtPct, parsePct);

    // ---- reverb ----
    addBool (fxParamId (ids::fxRevOn, slot), "Reverb On", false);
    addFloat (fxParamId (ids::fxRevLevel, slot), "Reverb Level", { 0.f, 1.f, 0.01f }, 0.25f, fmtPct, parsePct);
    addFloat (fxParamId (ids::fxRevSize, slot), "Reverb Size", { 0.f, 1.f, 0.01f }, 0.5f, fmtPct, parsePct);
    addFloat (fxParamId (ids::fxRevDecay, slot), "Reverb Decay", { 0.2f, 10.f, 0.01f }, 1.8f, fmtSec, parseSec, 2.f);
    addFloat (fxParamId (ids::fxRevPre, slot), "Reverb Pre-Delay", { 0.f, 250.f, 0.5f }, 20.f, fmtMs, parseMs, 50.f);
    addFloat (fxParamId (ids::fxRevDamp, slot), "Reverb Damping", { 1000.f, 20000.f, 1.f }, 7000.f, fmtHz, parseHz, 6000.f);
    addFloat (fxParamId (ids::fxRevLow, slot), "Reverb Low Cut", { 20.f, 1000.f, 1.f }, 180.f, fmtHz, parseHz, 150.f);
    addFloat (fxParamId (ids::fxRevHigh, slot), "Reverb High Cut", { 1000.f, 20000.f, 1.f }, 20000.f, fmtHz, parseHz, 6000.f);
    addFloat (fxParamId (ids::fxRevWidth, slot), "Reverb Width", { 0.f, 1.f, 0.01f }, 1.f, fmtPct, parsePct);

    // ---- delay (stereo, ping-pong, filtered feedback; ducked by the Ducking amount below, like the reverb) ----
    addBool (fxParamId (ids::fxDelOn, slot), "Delay On", false);
    addFloat (fxParamId (ids::fxDelTime, slot), "Delay Time", { 1.f, 2000.f, 1.f }, 350.f, fmtMs, parseMs, 400.f);
    addFloat (fxParamId (ids::fxDelFb, slot), "Delay Feedback", { 0.f, 0.95f, 0.01f }, 0.4f, fmtPct, parsePct);
    addFloat (fxParamId (ids::fxDelLevel, slot), "Delay Level", { 0.f, 1.f, 0.01f }, 0.35f, fmtPct, parsePct);
    addFloat (fxParamId (ids::fxDelDamp, slot), "Delay Damping", { 1000.f, 20000.f, 1.f }, 6000.f, fmtHz, parseHz, 6000.f);
    addFloat (fxParamId (ids::fxDelLow, slot), "Delay Low Cut", { 20.f, 1000.f, 1.f }, 60.f, fmtHz, parseHz, 150.f);
    addFloat (fxParamId (ids::fxDelPing, slot), "Delay Ping-Pong", { 0.f, 1.f, 0.01f }, 0.f, fmtPct, parsePct);

    // ---- transient shaper (uses the Auto Gain switch of the distortion: the same parameter, the same behaviour) ----
    addBool (fxParamId (ids::fxTsOn, slot), "Transient On", false);
    addFloat (fxParamId (ids::fxTsAttack, slot), "Transient Attack", { -1.f, 1.f, 0.01f }, 0.f, fmtPct, parsePct);
    addFloat (fxParamId (ids::fxTsSustain, slot), "Transient Sustain", { -1.f, 1.f, 0.01f }, 0.f, fmtPct, parsePct);
    addFloat (fxParamId (ids::fxTsSpeed, slot), "Transient Speed", { 0.f, 1.f, 0.01f }, 0.5f, fmtPct, parsePct);
    addFloat (fxParamId (ids::fxTsMix, slot), "Transient Mix", { 0.f, 1.f, 0.01f }, 1.f, fmtPct, parsePct);
    addFloat (fxParamId (ids::fxTsOut, slot), "Transient Output", { -12.f, 12.f, 0.1f }, 0.f, fmtDb, parseNum);

    // ---- parametric EQ: four bands (Low, Mid 1, Mid 2, High), every band has a type, a frequency, a gain and a Q ----
    // Types: Low Shelf, High Shelf, Low Pass, High Pass, Peak. Gain is not used by Low Pass and High Pass.
    {
        const StringArray eqTypes { "Low Shelf", "High Shelf", "Low Pass", "High Pass", "Peak" };
        addBool (fxParamId (ids::fxEqOn, slot), "EQ On", false);
        struct BandDef { const char* freqId; const char* gainId; const char* qId; const char* typeId; const char* name; float hz; float q; int type; };
        const BandDef defs[4] = {
            { ids::fxEqLowF,  ids::fxEqLowG,  ids::fxEqLowQ,  ids::fxEqLowT,  "Low",  120.f,  0.7071f, 0 },
            { ids::fxEqM1F,   ids::fxEqM1G,   ids::fxEqM1Q,   ids::fxEqM1T,   "Mid1", 500.f,  1.f,     4 },
            { ids::fxEqM2F,   ids::fxEqM2G,   ids::fxEqM2Q,   ids::fxEqM2T,   "Mid2", 3000.f, 1.f,     4 },
            { ids::fxEqHighF, ids::fxEqHighG, ids::fxEqHighQ, ids::fxEqHighT, "High", 8000.f, 0.7071f, 1 } };
        for (const auto& d : defs)
        {
            const String nm (d.name);
            layout.add (std::make_unique<AudioParameterChoice> (PID { fxParamId (d.typeId, slot), 1 }, fxName ((String ("EQ ") + nm + " Type").toRawUTF8()), eqTypes, d.type));
            addFloat (fxParamId (d.freqId, slot), (String ("EQ ") + nm + " Freq").toRawUTF8(), { 20.f, 20000.f, 1.f }, d.hz, fmtHz, parseHz, 632.f);
            addFloat (fxParamId (d.gainId, slot), (String ("EQ ") + nm + " Gain").toRawUTF8(), { -18.f, 18.f, 0.1f }, 0.f, fmtDb, parseNum);
            addFloat (fxParamId (d.qId, slot), (String ("EQ ") + nm + " Q").toRawUTF8(), { 0.1f, 10.f, 0.01f }, d.q, fmtQ, parseNum, 1.f);
        }
        addFloat (fxParamId (ids::fxEqOut, slot), "EQ Output", { -18.f, 18.f, 0.1f }, 0.f, fmtDb, parseNum);
    }

    // ---- ring modulator: the input is multiplied by a carrier (Bias moves the carrier up, towards plain amplitude modulation) ----
    addBool (fxParamId (ids::fxRmOn, slot), "Ring Mod On", false);
    addFloat (fxParamId (ids::fxRmFreq, slot), "Ring Mod Freq", { 0.5f, 10000.f, 0.01f }, 440.f,
              [] (float v, int) { return v >= 1000.f ? String (v / 1000.f, 2) + " kHz" : String (v, v < 10.f ? 2 : (v < 100.f ? 1 : 0)) + " Hz"; },
              parseHz, 300.f);
    layout.add (std::make_unique<AudioParameterChoice> (PID { fxParamId (ids::fxRmWave, slot), 1 }, fxName ("Ring Mod Wave"),
                                                        StringArray { "Sine", "Triangle", "Square", "Saw" }, 0));
    addFloat (fxParamId (ids::fxRmBias, slot), "Ring Mod Bias", { 0.f, 1.f, 0.01f }, 0.f, fmtPct, parsePct);
    addFloat (fxParamId (ids::fxRmSpread, slot), "Ring Mod Spread", { 0.f, 1.f, 0.01f }, 0.f, fmtPct, parsePct);
    addFloat (fxParamId (ids::fxRmMix, slot), "Ring Mod Mix", { 0.f, 1.f, 0.01f }, 1.f, fmtPct, parsePct);

    // ---- stereo imager: Mid / Side levels, width, bass mono, balance ----
    addBool (fxParamId (ids::fxSiOn, slot), "Imager On", false);
    addFloat (fxParamId (ids::fxSiWidth, slot), "Imager Width", { 0.f, 2.f, 0.01f }, 1.f, fmtPct, parsePct);
    addFloat (fxParamId (ids::fxSiMid, slot), "Imager Mid", { -18.f, 18.f, 0.1f }, 0.f, fmtDbMute, parseDbMute);
    addFloat (fxParamId (ids::fxSiSide, slot), "Imager Side", { -18.f, 18.f, 0.1f }, 0.f, fmtDbMute, parseDbMute);
    addFloat (fxParamId (ids::fxSiBass, slot), "Imager Bass Mono", { 0.f, 500.f, 1.f }, 0.f, fmtBass, parseNum);
    addFloat (fxParamId (ids::fxSiBal, slot), "Imager Balance", { -1.f, 1.f, 0.01f }, 0.f, fmtBal, parseBal);
    addFloat (fxParamId (ids::fxSiOut, slot), "Imager Output", { -18.f, 18.f, 0.1f }, 0.f, fmtDb, parseNum);
    addFloat (fxParamId (ids::fxSiMix, slot), "Imager Mix", { 0.f, 1.f, 0.01f }, 1.f, fmtPct, parsePct);

    // ---- compressor: three band compressor in the style of OTT (downward and upward compression at once) ----
    addBool (fxParamId (ids::fxCpOn, slot), "Comp On", false);
    addFloat (fxParamId (ids::fxCpDepth, slot), "Comp Depth", { 0.f, 1.f, 0.01f }, 1.f, fmtPct, parsePct);
    addFloat (fxParamId (ids::fxCpTime, slot), "Comp Time", { 0.f, 1.f, 0.01f }, 0.35f, fmtPct, parsePct);
    addFloat (fxParamId (ids::fxCpLow, slot), "Comp Low Gain", { -12.f, 12.f, 0.1f }, 0.f, fmtDb, parseNum);
    addFloat (fxParamId (ids::fxCpMid, slot), "Comp Mid Gain", { -12.f, 12.f, 0.1f }, 0.f, fmtDb, parseNum);
    addFloat (fxParamId (ids::fxCpHigh, slot), "Comp High Gain", { -12.f, 12.f, 0.1f }, 0.f, fmtDb, parseNum);
    addFloat (fxParamId (ids::fxCpX1, slot), "Comp Low/Mid", { 40.f, 1000.f, 1.f }, 88.f, fmtHz, parseHz, 200.f);
    addFloat (fxParamId (ids::fxCpX2, slot), "Comp Mid/High", { 1000.f, 12000.f, 1.f }, 2500.f, fmtHz, parseHz, 3500.f);
    addFloat (fxParamId (ids::fxCpIn, slot), "Comp Input", { -12.f, 12.f, 0.1f }, 0.f, fmtDb, parseNum);
    addFloat (fxParamId (ids::fxCpOut, slot), "Comp Output", { -12.f, 12.f, 0.1f }, 0.f, fmtDb, parseNum);
    addFloat (fxParamId (ids::fxCpMix, slot), "Comp Mix", { 0.f, 1.f, 0.01f }, 1.f, fmtPct, parsePct);
    layout.add (std::make_unique<AudioParameterChoice> (PID { fxParamId (ids::fxCpMode, slot), 1 }, fxName ("Comp Mode"), StringArray { "Multiband", "Single" }, 0));
    addFloat (fxParamId (ids::fxCpDnAll, slot), "Comp Down Thr", { -40.f, 0.f, 0.1f }, -14.f, fmtDb, parseNum);
    addFloat (fxParamId (ids::fxCpUpAll, slot), "Comp Up Thr", { -60.f, -10.f, 0.1f }, -30.f, fmtDb, parseNum);
    addFloat (fxParamId (ids::fxCpGainAll, slot), "Comp Single Gain", { -12.f, 12.f, 0.1f }, 0.f, fmtDb, parseNum);

    // ---- flanger ----
    addBool (fxParamId (ids::fxFlOn, slot), "Flanger On", false);
    addFloat (fxParamId (ids::fxFlRate, slot), "Flanger Rate", { 0.02f, 10.f, 0.01f }, 0.3f,
              [] (float v, int) { return String (v, 2) + " Hz"; }, parseNum, 0.8f);
    addFloat (fxParamId (ids::fxFlDepth, slot), "Flanger Depth", { 0.f, 1.f, 0.01f }, 0.7f, fmtPct, parsePct);
    addFloat (fxParamId (ids::fxFlDelay, slot), "Flanger Manual", { 0.1f, 10.f, 0.01f }, 2.f,
              [] (float v, int) { return String (v, 2) + " ms"; }, parseMs, 2.f);
    addFloat (fxParamId (ids::fxFlFeedback, slot), "Flanger Feedback", { -0.95f, 0.95f, 0.01f }, 0.5f, fmtPct, parsePct);
    addFloat (fxParamId (ids::fxFlSpread, slot), "Flanger Spread", { 0.f, 1.f, 0.01f }, 0.5f, fmtPct, parsePct);
    addFloat (fxParamId (ids::fxFlMix, slot), "Flanger Mix", { 0.f, 1.f, 0.01f }, 0.5f, fmtPct, parsePct);

    // ---- ducking: one amount, lowers the reverb / delay while the voice is playing (0 = off) ----
    addFloat (fxParamId (ids::fxDuckAmt, slot), "Ducking", { 0.f, 1.f, 0.01f }, 0.7f, fmtPct, parsePct);
    }
}
}

namespace oto
{
inline juce::String noteName (int n)
{
    static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    n = juce::jlimit (0, 127, n);
    return juce::String (names[n % 12]) + juce::String (n / 12 - 1);
}

inline int parseNoteName (const juce::String& t)
{
    auto s = t.trim();
    if (s.isEmpty()) return 60;
    const auto c = juce::CharacterFunctions::toUpperCase (s[0]);
    if (c >= 'A' && c <= 'G')
    {
        static const int base[] = { 9, 11, 0, 2, 4, 5, 7 };   // A B C D E F G
        int n = base[c - 'A'];
        int i = 1;
        if (s[i] == '#') { ++n; ++i; } else if (s[i] == 'b') { --n; ++i; }
        const int oct = s.substring (i).getIntValue();
        return juce::jlimit (0, 127, (oct + 1) * 12 + n);
    }
    return juce::jlimit (0, 127, s.getIntValue());
}

// editLenSec: length of the edited sample in seconds (written by the editor session); only used to show Start / End in seconds
inline juce::AudioProcessorValueTreeState::ParameterLayout createLayout (const std::atomic<double>& editLenSec)
{
    using namespace juce;
    using PID = ParameterID;
    AudioProcessorValueTreeState::ParameterLayout layout;

    using ToText = std::function<String (float, int)>;
    using FromText = std::function<float (const String&)>;

    int osc = 0;   // OSC being added (0..kMaxOsc-1), changed by the loop below
    auto oscName = [&] (const char* name) { return String ("OSC") + String (osc + 1) + " " + name; };

    auto addFloat = [&] (const char* id, const char* name, NormalisableRange<float> r, float def,
                         ToText toText, FromText fromText, float centre = -1.f)
    {
        if (centre > 0.f) r.setSkewForCentre (centre);
        layout.add (std::make_unique<AudioParameterFloat> (PID { oscParamId (id, osc), 1 }, oscName (name), r, def,
                    AudioParameterFloatAttributes().withStringFromValueFunction (toText).withValueFromStringFunction (fromText)));
    };
    auto addBool = [&] (const char* id, const char* name, bool def)
    {
        layout.add (std::make_unique<AudioParameterBool> (PID { oscParamId (id, osc), 1 }, oscName (name), def));
    };

    auto sign = [] (float v) { return v > 0.f ? String ("+") : String(); };
    auto fmtMs = [] (float ms) { return ms < 1000.f ? String (ms, ms < 10.f ? 1 : 0) + " ms" : String (ms / 1000.f, 2) + " s"; };
    auto parseMs = [] (const String& t)
    {
        auto s = t.trim().toLowerCase(); const float v = s.getFloatValue();
        if (s.endsWith ("ms")) return v;
        if (s.endsWith ("s")) return v * 1000.f;
        return v;
    };
    auto fmtPct = [] (float v, int) { return String (v * 100.f, 1) + " %"; };
    auto parsePct = [] (const String& t) { return t.getFloatValue() / 100.f; };
    auto fmtMsT = [=] (float v, int) { return fmtMs (v); };
    auto parseMsT = [=] (const String& t) { return parseMs (t); };

    for (osc = 0; osc < kMaxOsc; ++osc)
    {
        addBool (ids::oscOn, "On", true);
        layout.add (std::make_unique<AudioParameterChoice> (PID { oscParamId (ids::oscType, osc), 1 }, oscName ("Type"),
                                                            StringArray { "Sampler", "Slicer" }, 0));
        addFloat (ids::sliceSens, "Slice Sensitivity", { 0.f, 1.f, 0.01f }, 0.5f,
                  [] (float v, int) { return String (juce::roundToInt (v * 100.f)) + " %"; }, parsePct);

        // ---- sample ----
        addFloat (ids::volume, "Volume", { -60.f, 12.f, 0.1f }, 0.f,
                  [] (float v, int) { return v <= -59.9f ? String ("-inf dB") : String (v, 1) + " dB"; },
                  [] (const String& t) { return t.containsIgnoreCase ("inf") ? -60.f : t.getFloatValue(); });
        addFloat (ids::pitch, "Pitch", { -48.f, 48.f, 1.f }, 0.f,
                  [=] (float v, int) { return sign (v) + String (v, 0) + " st"; },
                  [] (const String& t) { return t.getFloatValue(); });
        addFloat (ids::fine, "Fine", { -100.f, 100.f, 0.1f }, 0.f,
                  [=] (float v, int) { return sign (v) + String (v, 1) + " ct"; },
                  [] (const String& t) { return t.getFloatValue(); });
        layout.add (std::make_unique<AudioParameterInt> (PID { oscParamId (ids::root, osc), 1 }, oscName ("Root Key"), 0, 127, 60,
                    AudioParameterIntAttributes().withStringFromValueFunction ([] (int v, int) { return noteName (v); })
                                                 .withValueFromStringFunction ([] (const String& t) { return parseNoteName (t); })));
        addBool (ids::normalize, "Normalize", false);
        addFloat (ids::start, "Start", { 0.f, 1.f, 0.f }, 0.f, fmtPct, parsePct);
        addFloat (ids::velocity, "Velocity", { 0.f, 1.f, 0.01f }, 0.5f,
                  [] (float v, int) { return String (juce::roundToInt (v * 100.f)) + " %"; }, parsePct);

        // ---- loop ----
        addBool (ids::loopOn, "Loop", false);
        addFloat (ids::loopStart, "Loop Start", { 0.f, 1.f, 0.f }, 0.35f, fmtPct, parsePct);
        addFloat (ids::loopEnd, "Loop End", { 0.f, 1.f, 0.f }, 0.65f, fmtPct, parsePct);
        addFloat (ids::loopXfade, "Loop Xfade", { 1.f, 1000.f, 0.1f }, 40.f, fmtMsT, parseMsT, 80.f);

        // ---- time / formant (default: formant OFF, speed hold ON) ----
        addBool (ids::formantHold, "Formant Hold", false);
        addBool (ids::speedHold, "Speed Hold", true);
        addBool (ids::flatten, "Pitch Flatten", false);
        addFloat (ids::formantShift, "Formant Shift", { -12.f, 12.f, 0.01f }, 0.f,
                  [=] (float v, int) { return sign (std::abs (v) < 0.05f ? 0.f : v) + String (std::abs (v) < 0.05f ? 0.f : v, 1) + " st"; },
                  [] (const String& t) { return t.getFloatValue(); });
        addFloat (ids::denoise, "Denoise", { 0.f, 1.f, 0.01f }, 0.f,
                  [] (float v, int) { return String (juce::roundToInt (v * 100.f)) + " %"; }, parsePct);

        // ---- amp envelope ----
        addFloat (ids::attack, "Attack", { 1.f, 5000.f, 0.1f }, 3.f, fmtMsT, parseMsT, 100.f);
        addFloat (ids::decay, "Decay", { 1.f, 10000.f, 0.1f }, 300.f, fmtMsT, parseMsT, 400.f);
        addFloat (ids::sustain, "Sustain", { 0.f, 1.f, 0.001f }, 1.f,
                  [] (float v, int) { return String (juce::roundToInt (v * 100.f)) + " %"; }, parsePct);
        addFloat (ids::release, "Release", { 5.f, 10000.f, 0.1f }, 120.f, fmtMsT, parseMsT, 400.f);

        // ---- vibrato ----
        addFloat (ids::vibRate, "Vib Rate", { 0.1f, 200.f, 0.01f }, 5.5f,
                  [] (float v, int) { return String (v, 2) + " Hz"; },
                  [] (const String& t) { return t.getFloatValue(); }, 8.f);
        addFloat (ids::vibDepth, "Vib Depth", { 0.f, 1200.f, 0.1f }, 0.f,
                  [] (float v, int) { return String (v, 1) + " ct"; },
                  [] (const String& t) { return t.getFloatValue(); }, 60.f);
        addFloat (ids::vibDelay, "Vib Delay", { 0.f, 3000.f, 1.f }, 0.f, fmtMsT, parseMsT, 400.f);

        // ---- glide / bend ----
        addFloat (ids::glide, "Glide", { 0.f, 2000.f, 1.f }, 0.f, fmtMsT, parseMsT, 250.f);
        addBool (ids::mono, "Mono", false);
        addFloat (ids::bendRange, "Bend Range", { 0.f, 24.f, 1.f }, 2.f,
                  [] (float v, int) { return String (v, 0) + " st"; },
                  [] (const String& t) { return t.getFloatValue(); });

        // ---- pre-filter ----
        addBool (ids::preOn, "Pre-filter", true);      // no switch in the UI any more: the filter is always active (HP 20 Hz / LP 20 kHz = no change)
        auto fmtHz = [] (float v, int) { return v >= 1000.f ? String (v / 1000.f, 2) + " kHz" : String (v, 0) + " Hz"; };
        auto parseHz = [] (const String& t) { auto s = t.trim().toLowerCase(); return s.contains ("k") ? s.getFloatValue() * 1000.f : s.getFloatValue(); };
        addFloat (ids::preHp, "Pre HP Cutoff", { 20.f, 20000.f, 1.f }, 20.f, fmtHz, parseHz, 600.f);
        addFloat (ids::preLp, "Pre LP Cutoff", { 20.f, 20000.f, 1.f }, 20000.f, fmtHz, parseHz, 3000.f);
        // slopes are edited on the Pre-filter graph (no knobs)
        auto fmtSlope = [] (float v, int) { return String (v, 0) + " dB/oct"; };
        auto parseSlope = [] (const String& t) { return t.getFloatValue(); };
        addFloat (ids::preHpSlope, "Pre HP Slope", { 6.f, 96.f, 6.f }, 96.f, fmtSlope, parseSlope);
        addFloat (ids::preLpSlope, "Pre LP Slope", { 6.f, 96.f, 6.f }, 96.f, fmtSlope, parseSlope);

        // ---- unison ----
        layout.add (std::make_unique<AudioParameterInt> (PID { oscParamId (ids::uniVoices, osc), 1 }, oscName ("Unison Voice"), 1, kMaxUnison, 1));
        addFloat (ids::uniDetune, "Unison Detune", { 0.f, kMaxUniDetuneCents, 0.1f }, 20.f,
                  [] (float v, int) { return String (v, 1) + " ct"; },
                  [] (const String& t) { return t.getFloatValue(); });

    }

    addFxParams (layout);

    // number of OSCs in use (not automatable, stored with the project)
    layout.add (std::make_unique<AudioParameterInt> (PID { ids::oscCount, 1 }, "OSC Count", 1, kMaxOsc, 1,
                AudioParameterIntAttributes().withAutomatable (false)));

    // ---- sample editor (Edit screen) ----
    for (const char* tid : { ids::editStart, ids::editEnd })
    {
        const bool isStart = std::string (tid) == ids::editStart;
        layout.add (std::make_unique<AudioParameterFloat> (PID { tid, 1 }, isStart ? "Edit Start" : "Edit End", NormalisableRange<float> (0.f, 1.f), isStart ? 0.f : 1.f,
                    AudioParameterFloatAttributes()
                        .withStringFromValueFunction ([&editLenSec] (float v, int) { return String ((double) v * editLenSec.load(), 2) + " s"; })
                        .withValueFromStringFunction ([&editLenSec] (const String& t)
                        {
                            const double len = editLenSec.load();
                            return len > 0.0 ? (float) juce::jlimit (0.0, 1.0, t.getDoubleValue() / len) : 0.f;
                        })));
    }

    // ---- modulators: LFOs, envelopes, macros ----
    auto modFloat = [&] (const String& id, const String& name, NormalisableRange<float> r, float def, ToText toText, float centre)
    {
        if (centre > 0.f) r.setSkewForCentre (centre);
        const bool percent = r.end <= 1.f;     // 0..1 parameters are shown in %, so a plain number is a percentage too
        layout.add (std::make_unique<AudioParameterFloat> (PID { id, 2 }, name, r, def,
                    AudioParameterFloatAttributes().withStringFromValueFunction (toText)
                        .withValueFromStringFunction ([percent] (const String& t)
                        {
                            const float v = t.getFloatValue();
                            const auto s = t.trim().toLowerCase();
                            if (percent || s.endsWith ("%")) return v / 100.f;
                            return s.endsWith ("s") && ! s.endsWith ("ms") ? v * 1000.f : v;
                        })));
    };
    ToText modMs = [] (float v, int) { return v < 1000.f ? String (juce::roundToInt (v)) + " ms" : String (v / 1000.f, 2) + " s"; };
    ToText modPct = [] (float v, int) { return String (juce::roundToInt (v * 100.f)) + " %"; };
    ToText modHz = [] (float v, int) { return String (v, v >= 100.f ? 0 : (v >= 10.f ? 1 : 2)) + " Hz"; };
    for (int i = 0; i < 4; ++i)
    {
        const String n (i), nm = "LFO" + String (i + 1) + " ";
        // no unit suffix parsing for Hz: the number is used as it is
        NormalisableRange<float> lfoHz (0.02f, 200.f, 0.01f);
        lfoHz.setSkewForCentre (4.f);
        layout.add (std::make_unique<AudioParameterFloat> (PID { "lfoRate" + n, 2 }, nm + "Rate",
                    lfoHz, 1.f,
                    AudioParameterFloatAttributes().withStringFromValueFunction (modHz)
                        .withValueFromStringFunction ([] (const String& t) { return t.getFloatValue(); })));
        modFloat ("lfoPhase" + n, nm + "Phase", { 0.f, 1.f, 0.01f }, 0.f, modPct, -1.f);
        modFloat ("lfoRise" + n, nm + "Rise", { 0.f, 5000.f, 1.f }, 0.f, modMs, 600.f);
        // Sync (default): the cycle is aligned to the host song position (restarts when the host starts or jumps).
        // Trigger: every note restarts the cycle. The rate is in Hz (0.02 .. 200) in both modes.
        layout.add (std::make_unique<AudioParameterChoice> (PID { "lfoMode" + n, 2 }, nm + "Mode", StringArray { "Sync", "Trigger" }, 0));
    }
    for (int i = 0; i < 4; ++i)
    {
        const String n (i), nm = "ENV" + String (i + 1) + " ";
        modFloat ("envA" + n, nm + "Attack", { 1.f, 10000.f, 0.1f }, 10.f, modMs, 500.f);
        modFloat ("envD" + n, nm + "Decay", { 1.f, 10000.f, 0.1f }, 500.f, modMs, 800.f);
        modFloat ("envS" + n, nm + "Sustain", { 0.f, 1.f, 0.001f }, 0.f, modPct, -1.f);
        modFloat ("envR" + n, nm + "Release", { 1.f, 10000.f, 0.1f }, 200.f, modMs, 800.f);
        // ADSR (default), or a free curve that is drawn with points and plays once over "Length" at every note
        layout.add (std::make_unique<AudioParameterChoice> (PID { "envMode" + n, 2 }, nm + "Mode", StringArray { "ADSR", "Curve" }, 0));
        modFloat ("envLen" + n, nm + "Length", { 10.f, 20000.f, 1.f }, 1000.f, modMs, 1500.f);
    }
    for (int i = 0; i < 16; ++i)
        modFloat ("macro" + String (i), "Macro " + String (i + 1), { 0.f, 1.f, 0.001f }, 0.f, modPct, -1.f);

    return layout;
}
}
