// SPDX-License-Identifier: AGPL-3.0-only
#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace oto;

OtoProcessor::OtoProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "OtoSamplerState", createLayout (editLenSec))
{
    pOscCount = apvts.getRawParameterValue (ids::oscCount);
    for (int s = 0; s < kMaxFx; ++s)
    {
        auto g = [this, s] (const char* id) { return mods.param (fxParamId (id, s)); };
        pFxType[s] = apvts.getRawParameterValue (fxParamId (ids::fxType, s));
        fxp[(size_t) s] = { g (ids::fxDistOn), g (ids::fxDistType), g (ids::fxDistDrive), g (ids::fxDistBody), g (ids::fxDistWarm),
                            g (ids::fxDistTone), g (ids::fxDistMix),
                            g (ids::fxAgOn),
                            g (ids::fxPhOn), g (ids::fxPhRate), g (ids::fxPhDepth), g (ids::fxPhCenter), g (ids::fxPhFeedback),
                            g (ids::fxPhStages), g (ids::fxPhSpread), g (ids::fxPhMix),
                            g (ids::fxChoI), g (ids::fxChoII), g (ids::fxChoMix), g (ids::fxChoLevel), g (ids::fxChoWidth),
                            g (ids::fxRevOn), g (ids::fxRevLevel), g (ids::fxRevSize), g (ids::fxRevDecay), g (ids::fxRevPre),
                            g (ids::fxRevDamp), g (ids::fxRevLow), g (ids::fxRevHigh), g (ids::fxRevWidth),
                            g (ids::fxDelOn), g (ids::fxDelTime), g (ids::fxDelFb), g (ids::fxDelLevel), g (ids::fxDelDamp),
                            g (ids::fxDelLow), g (ids::fxDelPing),
                            g (ids::fxTsOn), g (ids::fxTsAttack), g (ids::fxTsSustain), g (ids::fxTsSpeed), g (ids::fxTsMix), g (ids::fxTsOut),
                            g (ids::fxEqOn), g (ids::fxEqLowF), g (ids::fxEqLowG), g (ids::fxEqM1F), g (ids::fxEqM1G), g (ids::fxEqM1Q),
                            g (ids::fxEqM2F), g (ids::fxEqM2G), g (ids::fxEqM2Q), g (ids::fxEqHighF), g (ids::fxEqHighG), g (ids::fxEqOut),
                            g (ids::fxFlOn), g (ids::fxFlRate), g (ids::fxFlDepth), g (ids::fxFlDelay), g (ids::fxFlFeedback),
                            g (ids::fxFlSpread), g (ids::fxFlMix),
                            g (ids::fxDuckAmt),
                            g (ids::fxEqLowT), g (ids::fxEqM1T), g (ids::fxEqM2T), g (ids::fxEqHighT), g (ids::fxEqLowQ), g (ids::fxEqHighQ),
                            g (ids::fxRmOn), g (ids::fxRmFreq), g (ids::fxRmWave), g (ids::fxRmBias), g (ids::fxRmSpread), g (ids::fxRmMix),
                            g (ids::fxCpOn), g (ids::fxCpDepth), g (ids::fxCpTime), g (ids::fxCpLow), g (ids::fxCpMid), g (ids::fxCpHigh),
                            g (ids::fxCpX1), g (ids::fxCpX2), g (ids::fxCpIn), g (ids::fxCpOut), g (ids::fxCpMix),
                            g (ids::fxCpMode), g (ids::fxCpDnAll), g (ids::fxCpUpAll), g (ids::fxCpGainAll),
                            g (ids::fxSiOn), g (ids::fxSiWidth), g (ids::fxSiMid), g (ids::fxSiSide), g (ids::fxSiBass), g (ids::fxSiBal),
                            g (ids::fxSiOut), g (ids::fxSiMix) };
    }
    for (int i = 0; i < kMaxOsc; ++i)
        units[(size_t) i] = std::make_unique<OscUnit> (apvts, mods, i, pool);
    fx.prepare (44100.0);
    startTimerHz (20);
}

OtoProcessor::~OtoProcessor()
{
    stopTimer();
    pool.removeAllJobs (true, 10000);
}

bool OtoProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    if (! l.getMainInputChannelSet().isDisabled())
        return false;

    return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo()
        || l.getMainOutputChannelSet() == juce::AudioChannelSet::mono();
}

void OtoProcessor::prepareToPlay (double sr, int)
{
    for (auto& u : units) u->prepare (sr);
    editSession.prepare (sr);
    fx.prepare (sr);
    mods.prepare (sr);
}

double OtoProcessor::getTailLengthSeconds() const
{
    double t = 0.0;
    for (int s = 0; s < kMaxFx; ++s)
        if (getFxKind (s) == fxkind::reverb && fxp[(size_t) s].revOn->load() > 0.5f)
            t = std::max (t, (double) fxp[(size_t) s].revDecay->load() + (double) fxp[(size_t) s].revPre->load() * 0.001 + 0.5);
        else if (getFxKind (s) == fxkind::delay && fxp[(size_t) s].delOn->load() > 0.5f)
        {
            // the echoes die away (-60 dB) after ln(0.001) / ln(feedback) repeats
            const double fb = std::min (0.95, std::max (0.0, (double) fxp[(size_t) s].delFb->load()));
            const double repeats = fb < 0.01 ? 1.0 : std::min (60.0, std::log (0.001) / std::log (fb));
            t = std::max (t, std::min (30.0, (double) fxp[(size_t) s].delTime->load() * 0.001 * (repeats + 1.0)) + 0.2);
        }
    return t;
}

oto::FxParams OtoProcessor::readFxParams (int slot) const
{
    const auto& q = fxp[(size_t) slot];
    const int kind = getFxKind (slot);
    oto::FxParams p;
    // only the stage of the kind of this insert can be on
    p.distOn = kind == fxkind::dist && q.distOn->load() > 0.5f;
    p.distType = (int) std::lround (q.distType->load());
    p.distDriveDb = q.distDrive->load();
    p.distBody = q.distBody->load();
    p.distWarm = q.distWarm->load();
    p.distToneHz = q.distTone->load();
    {
        const juce::SpinLock::ScopedTryLockType lock (wsLock);   // never wait on the audio thread
        if (lock.isLocked()) wsAudio[(size_t) slot] = wsCurve[(size_t) slot];
    }
    p.wsCurve = wsAudio[(size_t) slot];
    p.distMix = q.distMix->load();
    p.agOn = q.agOn->load() > 0.5f;
    p.phOn = kind == fxkind::phaser && q.phOn->load() > 0.5f;
    {
        static const int kStages[4] = { 4, 6, 8, 12 };
        p.phStages = kStages[juce::jlimit (0, 3, (int) std::lround (q.phStages->load()))];
    }
    p.phRateHz = q.phRate->load();
    p.phDepth = q.phDepth->load();
    p.phCenterHz = q.phCenter->load();
    p.phFeedback = q.phFeedback->load();
    p.phSpread = q.phSpread->load();
    p.phMix = q.phMix->load();
    p.choI = kind == fxkind::chorus && q.choI->load() > 0.5f;
    p.choII = kind == fxkind::chorus && q.choII->load() > 0.5f;
    p.choMix = q.choMix->load();
    p.choLevelDb = q.choLevel->load();
    p.choWidth = q.choWidth->load();
    p.revOn = kind == fxkind::reverb && q.revOn->load() > 0.5f;
    p.revLevel = q.revLevel->load();
    p.revSize = q.revSize->load();
    p.revDecay = q.revDecay->load();
    p.revPreMs = q.revPre->load();
    p.revDampHz = q.revDamp->load();
    p.revLowHz = q.revLow->load();
    p.revHighHz = q.revHigh->load();
    p.revWidth = q.revWidth->load();
    p.delOn = kind == fxkind::delay && q.delOn->load() > 0.5f;
    p.delTimeMs = q.delTime->load();
    p.delFeedback = q.delFb->load();
    p.delLevel = q.delLevel->load();
    p.delDampHz = q.delDamp->load();
    p.delLowHz = q.delLow->load();
    p.delPingPong = q.delPing->load();
    p.tsOn = kind == fxkind::transient && q.tsOn->load() > 0.5f;
    p.tsAttack = q.tsAttack->load();
    p.tsSustain = q.tsSustain->load();
    p.tsSpeed = q.tsSpeed->load();
    p.tsMix = q.tsMix->load();
    p.tsOutDb = q.tsOut->load();
    p.eqOn = kind == fxkind::eq && q.eqOn->load() > 0.5f;
    auto readEqBand = [] (EqBand& b, const ModParam* t, const ModParam* f, const ModParam* gn, const ModParam* qq)
    {
        b.type = juce::jlimit (0, 4, (int) std::lround (t->load()));
        b.hz = f->load();
        b.db = gn->load();
        b.q = qq->load();
    };
    readEqBand (p.eq.band[0], q.eqLowT, q.eqLowF, q.eqLowG, q.eqLowQ);
    readEqBand (p.eq.band[1], q.eqM1T, q.eqM1F, q.eqM1G, q.eqM1Q);
    readEqBand (p.eq.band[2], q.eqM2T, q.eqM2F, q.eqM2G, q.eqM2Q);
    readEqBand (p.eq.band[3], q.eqHighT, q.eqHighF, q.eqHighG, q.eqHighQ);
    p.eq.outDb = q.eqOut->load();
    p.rmOn = kind == fxkind::ringmod && q.rmOn->load() > 0.5f;
    p.rmHz = q.rmFreq->load();
    p.rmWave = juce::jlimit (0, 3, (int) std::lround (q.rmWave->load()));
    p.rmBias = q.rmBias->load();
    p.rmSpread = q.rmSpread->load();
    p.rmMix = q.rmMix->load();
    p.cpOn = kind == fxkind::compressor && q.cpOn->load() > 0.5f;
    p.cpDepth = q.cpDepth->load();
    p.cpTime = q.cpTime->load();
    p.cpLowDb = q.cpLow->load();
    p.cpMidDb = q.cpMid->load();
    p.cpHighDb = q.cpHigh->load();
    p.cpX1 = q.cpX1->load();
    p.cpX2 = q.cpX2->load();
    p.cpInDb = q.cpIn->load();
    p.cpOutDb = q.cpOut->load();
    p.cpMix = q.cpMix->load();
    p.cpSingle = q.cpMode->load() > 0.5f;
    p.cpDnDb = q.cpDnAll->load();       // the thresholds are shared by every band, the gain is set per band
    p.cpUpDb = q.cpUpAll->load();
    p.cpGainDb = q.cpGainAll->load();
    p.siOn = kind == fxkind::stereo && q.siOn->load() > 0.5f;
    p.siWidth = q.siWidth->load();
    p.siMidDb = q.siMid->load();
    p.siSideDb = q.siSide->load();
    p.siBassHz = q.siBass->load();
    p.siBalance = q.siBal->load();
    p.siOutDb = q.siOut->load();
    p.siMix = q.siMix->load();
    p.flOn = kind == fxkind::flanger && q.flOn->load() > 0.5f;
    p.flRateHz = q.flRate->load();
    p.flDepth = q.flDepth->load();
    p.flDelayMs = q.flDelay->load();
    p.flFeedback = q.flFeedback->load();
    p.flSpread = q.flSpread->load();
    p.flMix = q.flMix->load();
    p.duckAmt = q.duckAmt->load();   // threshold / attack / release / auto gain speed and range keep the FxParams defaults
    return p;
}

oto::WsCurve OtoProcessor::getWsCurve (int slot) const
{
    const juce::SpinLock::ScopedLockType lock (wsLock);
    return wsCurve[(size_t) juce::jlimit (0, kMaxFx - 1, slot)];
}

void OtoProcessor::setWsCurve (int slot, const oto::WsCurve& c, bool notifyHost)
{
    slot = juce::jlimit (0, kMaxFx - 1, slot);
    auto n = c;
    wsSanitize (n);
    bool changed;
    {
        const juce::SpinLock::ScopedLockType lock (wsLock);
        changed = n != wsCurve[(size_t) slot];
        wsCurve[(size_t) slot] = n;
    }
    // the curve is not a parameter: tell the host that the project state changed
    if (changed && notifyHost) updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
}

// ======================= effect inserts =======================
int OtoProcessor::getFxKind (int slot) const noexcept
{
    if (slot < 0 || slot >= kMaxFx) return fxkind::none;
    return juce::jlimit (0, (int) fxkind::count - 1, (int) std::lround (pFxType[slot]->load()));
}

int OtoProcessor::getFxCount() const noexcept
{
    int n = 0;
    while (n < kMaxFx && getFxKind (n) != fxkind::none) ++n;
    return n;
}

static void setNormalised (juce::RangedAudioParameter* p, float v)
{
    if (p == nullptr || std::abs (p->getValue() - v) < 1.0e-6f) return;
    p->beginChangeGesture();
    p->setValueNotifyingHost (v);
    p->endChangeGesture();
}

void OtoProcessor::copyFxSlot (int from, int to)
{
    for (const char* id : kFxSlotParamIds)
        if (auto* src = apvts.getParameter (fxParamId (id, from)))
            setNormalised (apvts.getParameter (fxParamId (id, to)), src->getValue());
    setWsCurve (to, getWsCurve (from), false);
}

void OtoProcessor::resetFxSlot (int slot)
{
    for (const char* id : kFxSlotParamIds)
        if (auto* p = apvts.getParameter (fxParamId (id, slot))) setNormalised (p, p->getDefaultValue());
    setWsCurve (slot, WsCurve(), false);
}

void OtoProcessor::swapFxSlots (int a, int b)
{
    if (a == b) return;
    std::array<float, kFxSlotParamIds.size()> va {}, vb {};
    for (size_t i = 0; i < kFxSlotParamIds.size(); ++i)
    {
        va[i] = apvts.getParameter (fxParamId (kFxSlotParamIds[i], a))->getValue();
        vb[i] = apvts.getParameter (fxParamId (kFxSlotParamIds[i], b))->getValue();
    }
    for (size_t i = 0; i < kFxSlotParamIds.size(); ++i)
    {
        setNormalised (apvts.getParameter (fxParamId (kFxSlotParamIds[i], a)), vb[i]);
        setNormalised (apvts.getParameter (fxParamId (kFxSlotParamIds[i], b)), va[i]);
    }
    const auto ca = getWsCurve (a), cb = getWsCurve (b);
    setWsCurve (a, cb, false);
    setWsCurve (b, ca, false);
}

int OtoProcessor::addFx (int kind)
{
    const int slot = getFxCount();
    if (kind <= fxkind::none || kind >= fxkind::count || slot >= kMaxFx) return -1;
    resetFxSlot (slot);
    auto setBool = [&] (const char* id, bool v) { setNormalised (apvts.getParameter (fxParamId (id, slot)), v ? 1.f : 0.f); };
    switch (kind)
    {
        case fxkind::dist:    setBool (ids::fxDistOn, true); break;
        case fxkind::phaser:  setBool (ids::fxPhOn, true); break;
        case fxkind::chorus:  setBool (ids::fxChoI, true); break;
        case fxkind::reverb:  setBool (ids::fxRevOn, true); break;
        case fxkind::delay:   setBool (ids::fxDelOn, true); break;
        case fxkind::transient: setBool (ids::fxTsOn, true); break;
        case fxkind::eq:      setBool (ids::fxEqOn, true); break;
        case fxkind::flanger: setBool (ids::fxFlOn, true); break;
        case fxkind::ringmod: setBool (ids::fxRmOn, true); break;
        case fxkind::compressor: setBool (ids::fxCpOn, true); break;
        case fxkind::stereo:  setBool (ids::fxSiOn, true); break;
        default: break;
    }
    if (auto* t = apvts.getParameter (fxParamId (ids::fxType, slot)))
        setNormalised (t, t->convertTo0to1 ((float) kind));
    updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
    return slot;
}

OtoProcessor::FxClip OtoProcessor::makeFxClip (int slot) const
{
    FxClip c;
    c.valid = true;
    c.norm.reserve (kFxSlotParamIds.size());
    for (const char* id : kFxSlotParamIds)
        c.norm.push_back (apvts.getParameter (fxParamId (id, slot))->getValue());
    c.ws = getWsCurve (slot);
    return c;
}

int OtoProcessor::appendFxClip (const FxClip& c)
{
    const int slot = getFxCount();
    if (! c.valid || c.norm.size() != kFxSlotParamIds.size() || slot >= kMaxFx) return -1;
    for (size_t i = 0; i < kFxSlotParamIds.size(); ++i)
        setNormalised (apvts.getParameter (fxParamId (kFxSlotParamIds[i], slot)), c.norm[i]);
    setWsCurve (slot, c.ws, false);
    updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
    return slot;
}

void OtoProcessor::copyFx (int slot)
{
    if (slot >= 0 && slot < getFxCount()) fxClip = makeFxClip (slot);
}

int OtoProcessor::pasteFx()
{
    return appendFxClip (fxClip);
}

int OtoProcessor::duplicateFx (int slot)
{
    if (slot < 0 || slot >= getFxCount()) return -1;
    const int made = appendFxClip (makeFxClip (slot));
    if (made >= 0) mods.copySlot (kFxSlotParamIds, slot, made);
    return made;
}

void OtoProcessor::removeFx (int slot)
{
    const int n = getFxCount();
    if (slot < 0 || slot >= n) return;
    for (int i = slot; i + 1 < n; ++i) copyFxSlot (i + 1, i);
    resetFxSlot (n - 1);
    mods.remapSlots (kFxSlotParamIds, [slot] (int s) { return s == slot ? -1 : (s > slot ? s - 1 : s); });
    updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
}

void OtoProcessor::moveFx (int from, int to)
{
    const int n = getFxCount();
    if (from < 0 || from >= n || to < 0 || to >= n || from == to) return;
    const int dir = to > from ? 1 : -1;
    for (int i = from; i != to; i += dir) swapFxSlots (i, i + dir);
    mods.remapSlots (kFxSlotParamIds, [from, to, dir] (int s)
    {
        if (s == from) return to;
        return (s - from) * dir > 0 && (to - s) * dir >= 0 ? s - dir : s;
    });
    updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
}

void OtoProcessor::setSlices (int index, std::vector<float> v)
{
    osc (index).setSlices (std::move (v));
    updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));   // the Playheads are not parameters
}

void OtoProcessor::timerCallback()
{
    for (auto& u : units) u->timerTick();
    editSession.collectGarbage();
}

// ======================= OSC management =======================
void OtoProcessor::setOscCount (int n)
{
    n = juce::jlimit (1, kMaxOsc, n);
    auto* p = apvts.getParameter (ids::oscCount);
    p->beginChangeGesture();
    p->setValueNotifyingHost (p->convertTo0to1 ((float) n));
    p->endChangeGesture();
}

OtoProcessor::OscClip OtoProcessor::makeClip (int index) const
{
    OscClip c;
    c.valid = true;
    c.norm.reserve (kOscParamIds.size());
    for (auto* id : kOscParamIds)
        c.norm.push_back (apvts.getParameter (oscParamId (id, index))->getValue());
    c.sample = units[(size_t) index]->getSampleRef();
    return c;
}

void OtoProcessor::applyClip (int index, const OscClip& c)
{
    if (! c.valid || c.norm.size() != kOscParamIds.size()) return;
    for (size_t k = 0; k < kOscParamIds.size(); ++k)
    {
        auto* p = apvts.getParameter (oscParamId (kOscParamIds[k], index));
        p->beginChangeGesture();
        p->setValueNotifyingHost (c.norm[k]);
        p->endChangeGesture();
    }
    if (c.sample.source != nullptr) units[(size_t) index]->loadSampleShared (c.sample);
    else                            units[(size_t) index]->clearSample();
    units[(size_t) index]->markFilterDirty();
}

void OtoProcessor::resetOsc (int index)
{
    for (auto* id : kOscParamIds)
    {
        auto* p = apvts.getParameter (oscParamId (id, index));
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->getDefaultValue());
        p->endChangeGesture();
    }
    units[(size_t) index]->clearSample();
}

int OtoProcessor::addOsc (int copyFrom)
{
    const int n = getOscCount();
    if (n >= kMaxOsc) return -1;
    if (copyFrom >= 0 && copyFrom < n) { applyClip (n, makeClip (copyFrom)); mods.copySlot (kOscParamIds, copyFrom, n); }
    else                               resetOsc (n);
    setOscCount (n + 1);
    return n;
}

bool OtoProcessor::removeOsc (int index)
{
    const int n = getOscCount();
    if (n <= 1 || index < 0 || index >= n) return false;
    for (int i = index; i < n - 1; ++i)
        applyClip (i, makeClip (i + 1));
    setOscCount (n - 1);
    resetOsc (n - 1);
    mods.remapSlots (kOscParamIds, [index] (int s) { return s == index ? -1 : (s > index ? s - 1 : s); });
    return true;
}

void OtoProcessor::copyOsc (int index)
{
    if (index >= 0 && index < kMaxOsc) clip = makeClip (index);
}

bool OtoProcessor::pasteOsc (int index)
{
    if (! clip.valid || index < 0 || index >= getOscCount()) return false;
    applyClip (index, clip);
    return true;
}

// ======================= audio =======================
void OtoProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();
    const int numSamples = buffer.getNumSamples();

    const int count = getOscCount();
    for (int o = 0; o < kMaxOsc; ++o) units[(size_t) o]->setEnabled (o < count);

    keyboardState.processNextMidiBuffer (midi, 0, numSamples, true);   // on-screen keyboard -> MIDI

    const bool modulating = mods.beginBlock();
    {   // song position for the Sync LFOs
        bool playing = false;
        double seconds = 0.0;
        if (auto* head = getPlayHead())
            if (const auto pos = head->getPosition())
            {
                if (const auto s = pos->getTimeInSeconds()) { seconds = *s; playing = pos->getIsPlaying(); }
                else if (const auto q = pos->getPpqPosition(); q && pos->getBpm() && *pos->getBpm() > 1.0)
                {
                    seconds = *q * 60.0 / *pos->getBpm();
                    playing = pos->getIsPlaying();
                }
            }
        mods.setTransport (playing, seconds);
    }
    const bool hasFx = buffer.getNumChannels() >= 1;
    auto processFx = [&] (int start, int num)
    {
        if (! hasFx || num <= 0) return;
        std::array<FxParams, kMaxFx> fp;
        for (int s = 0; s < kMaxFx; ++s) fp[(size_t) s] = readFxParams (s);
        fx.process (buffer.getWritePointer (0) + start,
                    buffer.getNumChannels() > 1 ? buffer.getWritePointer (1) + start : nullptr, num, fp);
    };

    // The block is cut at every MIDI event and, while something is modulated, every kChunk samples
    auto it = midi.begin();
    const auto end = midi.end();
    int pos = 0;
    do
    {
        const auto first = it;
        while (it != end && juce::jlimit (0, numSamples, (*it).samplePosition) <= pos)
        {
            mods.handleMidi ((*it).getMessage());
            ++it;
        }
        int next = modulating ? juce::jmin (numSamples, pos + mod::kChunk) : numSamples;
        if (it != end) next = juce::jmin (next, juce::jlimit (0, numSamples, (*it).samplePosition));
        const int num = next - pos;

        mods.advance (num);
        for (int o = 0; o < count; ++o) units[(size_t) o]->beginBlock();
        for (auto e = first; e != it; ++e)
        {
            const auto msg = (*e).getMessage();
            for (int o = 0; o < count; ++o) units[(size_t) o]->handleMidi (msg);
        }
        for (int o = 0; o < count; ++o) units[(size_t) o]->render (buffer, pos, num);
        editSession.render (buffer, pos, num);       // preview of the sample editor (the same output path as the OSCs, before the global effects)
        if (modulating) processFx (pos, num);
        pos = next;
    }
    while (pos < numSamples);

    // events at the very end of the block
    for (; it != end; ++it)
    {
        const auto msg = (*it).getMessage();
        mods.handleMidi (msg);
        for (int o = 0; o < count; ++o) units[(size_t) o]->handleMidi (msg);
    }

    for (int o = 0; o < count; ++o) units[(size_t) o]->endBlock();

    // global effects on the summed output
    if (! modulating) processFx (0, numSamples);
}

// ======================= state =======================
void OtoProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto state = apvts.copyState();
    mods.save (state);
    for (int s = 0; s < kMaxFx; ++s)
    {
        // "x0 y0 x1 y1 ..."
        const auto cv = getWsCurve (s);
        juce::StringArray sa;
        for (int i = 0; i < cv.n; ++i) { sa.add (juce::String (cv.x[(size_t) i], 4)); sa.add (juce::String (cv.y[(size_t) i], 4)); }
        state.setProperty (juce::Identifier (fxParamId ("fxWsCurve", s)), sa.joinIntoString (" "), nullptr);
    }
    for (int o = 0; o < kMaxOsc; ++o)
    {
        const auto ref = units[(size_t) o]->getSampleRef();
        state.setProperty (juce::Identifier (oscParamId ("samplePath", o)), ref.path, nullptr);
        state.setProperty (juce::Identifier (oscParamId ("sampleName", o)), ref.name, nullptr);
        {
            juce::StringArray sa;
            for (float s : ref.slices) sa.add (juce::String (s, 6));
            state.setProperty (juce::Identifier (oscParamId ("slices", o)), sa.joinIntoString (" "), nullptr);
        }
        if (ref.raw != nullptr && ref.raw->getSize() <= 12u * 1024u * 1024u)   // embed the file so projects are portable
            state.setProperty (juce::Identifier (oscParamId ("sampleData", o)), ref.raw->toBase64Encoding(), nullptr);
    }
    editSession.save (state);
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, dest);
}

void OtoProcessor::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType())) return;
    auto vt = juce::ValueTree::fromXml (*xml);
    mods.load (vt);   // also removes its properties from the tree

    juce::ValueTree editSaved ("OtoEditSaved");
    EditSession::extract (vt, editSaved);     // the sample editor state does not belong into the parameter tree

    struct Saved { juce::String b64, path, name; std::vector<float> slices; bool hasSlices = false; };
    std::array<Saved, kMaxOsc> saved;
    for (int o = 0; o < kMaxOsc; ++o)
    {
        const juce::Identifier kData (oscParamId ("sampleData", o)), kPath (oscParamId ("samplePath", o)),
                               kName (oscParamId ("sampleName", o));
        saved[(size_t) o] = { vt.getProperty (kData).toString(), vt.getProperty (kPath).toString(), vt.getProperty (kName).toString(), {}, false };
        {
            const juce::Identifier kSlices (oscParamId ("slices", o));
            const auto sa = juce::StringArray::fromTokens (vt.getProperty (kSlices).toString(), " ", "");
            for (auto& t : sa) saved[(size_t) o].slices.push_back (t.getFloatValue());
            saved[(size_t) o].hasSlices = vt.hasProperty (kSlices);   // an empty list (after Reset) is kept as it is
            vt.removeProperty (kSlices, nullptr);
        }
        vt.removeProperty (kData, nullptr);
        vt.removeProperty (kPath, nullptr);
        vt.removeProperty (kName, nullptr);
    }
    // Projects of older versions have one fixed chain (Distortion, Phaser, Chorus, Reverb): their parameters are the ones of slot 1.
    // Every effect that was switched on becomes an insert, in the old order.
    bool oldProject = true;
    std::array<bool, 4> oldOn { false, false, false, false };
    for (auto child : vt)
    {
        const auto id = child.getProperty ("id").toString();
        const bool on = (float) child.getProperty ("value") > 0.5f;
        if (id.startsWith (ids::fxType)) oldProject = false;
        else if (id == ids::fxDistOn) oldOn[0] = on;
        else if (id == ids::fxPhOn)   oldOn[1] = on;
        else if (id == ids::fxChoI || id == ids::fxChoII) oldOn[2] = oldOn[2] || on;
        else if (id == ids::fxRevOn)  oldOn[3] = on;
    }
    std::array<WsCurve, kMaxFx> curves;
    for (int s = 0; s < kMaxFx; ++s)
    {
        // Wave Shaper curve (projects without it get the default straight line)
        const auto sa = juce::StringArray::fromTokens (vt.getProperty (juce::Identifier (fxParamId ("fxWsCurve", s))).toString(), " ", "");
        WsCurve cv;
        if (sa.size() >= 4 && sa.size() % 2 == 0 && sa.size() <= 2 * kWsMaxPoints)
        {
            cv.n = sa.size() / 2;
            for (int i = 0; i < cv.n; ++i) { cv.x[(size_t) i] = sa[2 * i].getFloatValue(); cv.y[(size_t) i] = sa[2 * i + 1].getFloatValue(); }
        }
        else if (s == 0 && sa.size() == 33)   // test builds saved 33 evenly spaced y values
        {
            cv.n = 33;
            for (int i = 0; i < 33; ++i) { cv.x[(size_t) i] = -1.f + 2.f * (float) i / 32.f; cv.y[(size_t) i] = sa[i].getFloatValue(); }
        }
        curves[(size_t) s] = cv;
    }
    apvts.replaceState (vt);
    for (int s = 0; s < kMaxFx; ++s) setWsCurve (s, curves[(size_t) s], false);
    editSession.restore (editSaved);

    if (oldProject)
    {
        // slot 1 holds the values of all four old effects: copy each effect that was on into its own insert
        static const int kinds[4] = { fxkind::dist, fxkind::phaser, fxkind::chorus, fxkind::reverb };
        static const std::vector<std::vector<const char*>> ids4 = {
            { ids::fxDistOn, ids::fxDistType, ids::fxDistDrive, ids::fxDistBody, ids::fxDistWarm, ids::fxDistTone, ids::fxDistMix, ids::fxAgOn },
            { ids::fxPhOn, ids::fxPhRate, ids::fxPhDepth, ids::fxPhCenter, ids::fxPhFeedback, ids::fxPhStages, ids::fxPhSpread, ids::fxPhMix },
            { ids::fxChoI, ids::fxChoII, ids::fxChoMix, ids::fxChoLevel, ids::fxChoWidth },
            { ids::fxRevOn, ids::fxRevLevel, ids::fxRevSize, ids::fxRevDecay, ids::fxRevPre, ids::fxRevDamp, ids::fxRevLow, ids::fxRevHigh,
              ids::fxRevWidth, ids::fxDuckAmt } };
        std::array<std::array<float, 32>, 4> snap {};
        for (int e = 0; e < 4; ++e)
            for (size_t i = 0; i < ids4[(size_t) e].size(); ++i)
                snap[(size_t) e][i] = apvts.getParameter (ids4[(size_t) e][i])->getValue();
        const auto curve0 = curves[0];
        int slot = 0;
        for (int e = 0; e < 4; ++e)
        {
            if (! oldOn[(size_t) e]) continue;
            for (size_t i = 0; i < ids4[(size_t) e].size(); ++i)
                if (auto* p = apvts.getParameter (fxParamId (ids4[(size_t) e][i], slot))) p->setValueNotifyingHost (snap[(size_t) e][i]);
            if (e == 0) setWsCurve (slot, curve0, false);
            if (auto* t = apvts.getParameter (fxParamId (ids::fxType, slot))) t->setValueNotifyingHost (t->convertTo0to1 ((float) kinds[e]));
            ++slot;
        }
        for (; slot < kMaxFx; ++slot)
            if (auto* t = apvts.getParameter (fxParamId (ids::fxType, slot))) t->setValueNotifyingHost (0.f);
    }

    for (int o = 0; o < kMaxOsc; ++o)
    {
        auto& u = *units[(size_t) o];
        const auto& s = saved[(size_t) o];
        juce::MemoryBlock mb;
        if (s.b64.isNotEmpty() && mb.fromBase64Encoding (s.b64))
            u.loadSampleFromMemory (std::make_shared<juce::MemoryBlock> (std::move (mb)), s.path, s.name, s.hasSlices ? &s.slices : nullptr);
        else if (s.path.isNotEmpty() && juce::File (s.path).existsAsFile())
            u.loadSampleFromFile (juce::File (s.path), s.hasSlices ? &s.slices : nullptr);
        else
            u.clearSample();
        u.markFilterDirty();
    }
}

juce::AudioProcessorEditor* OtoProcessor::createEditor() { return new OtoEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new OtoProcessor(); }
