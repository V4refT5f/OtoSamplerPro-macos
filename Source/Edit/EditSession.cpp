// SPDX-License-Identifier: AGPL-3.0-only
#include "EditSession.h"
#include "../Media/VideoAudio.h"
#include "EditAnalysis.h"
#include "EditRender.h"

namespace oto
{
namespace
{
constexpr float kAttackMs = 1.5f, kReleaseMs = 30.f, kFastReleaseMs = 5.f;
constexpr int kMinSamples = 512;
constexpr double kMaxSourceSeconds = 120.0;
constexpr juce::uint32 kMaxEmbedBytes = 12u * 1024u * 1024u;   // same limit as the samples of the OSCs

void writeVec (juce::MemoryOutputStream& m, const std::vector<float>& v)
{
    m.writeInt ((int) v.size());
    for (float f : v) m.writeFloat (f);
}

bool readVec (juce::MemoryInputStream& m, std::vector<float>& v)
{
    const int n = m.readInt();
    if (n < 0 || n > 50000000) return false;
    v.resize ((size_t) n);
    for (auto& f : v) f = m.readFloat();
    return true;
}
}

// ======================= render thread =======================
class EditSession::RenderWorker : public juce::Thread
{
public:
    explicit RenderWorker (EditSession& o) : juce::Thread ("OtoEditRender"), owner (o) {}

    void run() override
    {
        while (! threadShouldExit())
        {
            wait (-1);
            if (threadShouldExit()) break;

            for (;;)
            {
                if (threadShouldExit()) return;

                cancel.store (false);
                const unsigned gen = generation.load();

                std::shared_ptr<const SourceData> src;
                EditState es;
                {
                    const juce::ScopedLock sl (owner.editLock);
                    src = owner.source;
                    es = owner.edit;
                }
                if (src == nullptr)
                {
                    owner.renderBusy.store (false);
                    break;
                }

                owner.renderBusy.store (true);
                auto res = renderEdit (*src, es, &cancel);

                if (gen != generation.load()) continue;
                if (res == nullptr)
                {
                    if (cancel.load()) continue;
                    owner.renderBusy.store (false);
                    break;
                }
                owner.publishRendered (res, src->sampleRate);
                owner.renderBusy.store (false);
                break;
            }
        }
    }

    std::atomic<unsigned> generation { 0 };
    std::atomic<bool> cancel { false };

private:
    EditSession& owner;
};

// ======================= construction =======================
EditSession::EditSession (juce::AudioProcessorValueTreeState& state, std::atomic<double>& lenSec)
    : apvts (state), lenSecOut (lenSec)
{
    formatManager.registerBasicFormats();
    startParam = apvts.getRawParameterValue (ids::editStart);
    endParam = apvts.getRawParameterValue (ids::editEnd);

    worker = std::make_unique<RenderWorker> (*this);
    worker->startThread();

    // remove old exported files
    auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("OtoSamplerProEdit");
    if (dir.isDirectory())
    {
        const auto limit = juce::Time::getCurrentTime() - juce::RelativeTime::days (1.0);
        for (const auto& f : dir.findChildFiles (juce::File::findFiles, false, "*.wav"))
            if (f.getLastModificationTime() < limit) f.deleteFile();
    }
}

EditSession::~EditSession()
{
    worker->cancel.store (true);
    worker->stopThread (5000);
}

// ======================= audio thread =======================
void EditSession::prepare (double sr)
{
    hostRate = sr > 0.0 ? sr : 44100.0;
    for (auto& v : voices)
    {
        v = PreviewVoice();
        v.env.setSampleRate (hostRate);
    }
    playing.store (false);
}

void EditSession::startVoice (double startPos)
{
    if (audioBuf == nullptr) return;

    // Retrigger: whatever is sounding fades out quickly so that repeated clicks never pile up or click.
    for (auto& x : voices)
        if (x.active && ! x.ending)
        {
            x.ending = true;
            x.env.setParams (kAttackMs, 1.f, 1.f, kFastReleaseMs);
            x.env.noteOff();
        }

    PreviewVoice* v = nullptr;
    for (auto& x : voices)
        if (! x.active) { v = &x; break; }
    if (v == nullptr)
    {
        v = &voices[0];
        for (auto& x : voices)
            if (x.serial < v->serial) v = &x;
    }

    const double maxPos = (double) juce::jmax (0, audioBuf->getNumSamples() - 2);
    v->active = true;
    v->ending = false;
    v->pos = juce::jlimit (0.0, maxPos, startPos);
    v->inc = audioRate / hostRate;
    v->env.setSampleRate (hostRate);
    v->env.setParams (kAttackMs, 1.f, 1.f, kReleaseMs);
    v->env.kill();
    v->env.noteOn();
    v->serial = ++serialCounter;
}

void EditSession::stopVoices()
{
    for (auto& x : voices)
        if (x.active && ! x.ending)
        {
            x.ending = true;
            x.env.setParams (kAttackMs, 1.f, 1.f, kReleaseMs);
            x.env.noteOff();
        }
}

void EditSession::render (juce::AudioBuffer<float>& buffer, int start, int num)
{
    if (num <= 0) return;

    {
        const juce::SpinLock::ScopedTryLockType tl (renderLock);
        if (tl.isLocked() && renderVersion.load() != audioVersion)
        {
            audioBuf = rendered;
            audioRate = renderedRate;
            audioVersion = renderVersion.load();
        }
    }

    const int cmd = previewCmd.exchange (0);
    if (cmd == 1)      startVoice (cmdPos.load());
    else if (cmd == 2) stopVoices();

    if (audioBuf != nullptr)
    {
        const int srcCh = audioBuf->getNumChannels();
        const int len = audioBuf->getNumSamples();
        const int outCh = juce::jmin (2, buffer.getNumChannels());
        const double endLimit = (double) len * (double) endParam->load();

        float* out[2] = { nullptr, nullptr };
        const float* in[2] = { nullptr, nullptr };
        for (int ch = 0; ch < outCh; ++ch)
        {
            out[ch] = buffer.getWritePointer (ch);
            in[ch] = audioBuf->getReadPointer (juce::jmin (ch, srcCh - 1));
        }

        for (auto& v : voices)
        {
            if (! v.active) continue;
            for (int i = start; i < start + num; ++i)
            {
                if (v.pos >= (double) (len - 1)) { v.active = false; break; }
                // the preview stops (with a short fade) when it reaches End
                if (! v.ending && v.pos >= endLimit)
                {
                    v.ending = true;
                    v.env.setParams (kAttackMs, 1.f, 1.f, kFastReleaseMs);
                    v.env.noteOff();
                }
                const float e = v.env.next();
                if (! v.env.isActive()) { v.active = false; break; }
                const float g = e;
                for (int ch = 0; ch < outCh; ++ch)
                    out[ch][i] += g * readSample (in[ch], len, v.pos);
                v.pos += v.inc;
            }
        }
    }

    // publish the playhead of the newest sounding voice for the editor
    bool any = false;
    double pos = 0.0;
    unsigned best = 0;
    for (const auto& v : voices)
        if (v.active && ! v.ending && v.serial >= best)
        {
            any = true;
            pos = v.pos;
            best = v.serial;
        }
    playing.store (any);
    if (any) playheadPos.store (pos);
}

// ======================= source =======================
std::shared_ptr<const SourceData> EditSession::getSource() const
{
    const juce::ScopedLock sl (editLock);
    return source;
}

bool EditSession::loadFromFile (const juce::File& f)
{
    if (! f.existsAsFile()) return false;
    auto mb = std::make_shared<juce::MemoryBlock>();
    if (! loadSampleFileData (f, *mb)) return false;
    return loadFromMemory (mb, f.getFileName(), f.getFullPathName());
}

bool EditSession::loadFromMemory (std::shared_ptr<juce::MemoryBlock> mb, const juce::String& name, const juce::String& path)
{
    if (mb == nullptr || mb->getSize() == 0) return false;

    std::unique_ptr<juce::AudioFormatReader> reader (
        formatManager.createReaderFor (std::make_unique<juce::MemoryInputStream> (mb->getData(), mb->getSize(), false)));
    if (reader == nullptr) return false;

    const juce::int64 len = reader->lengthInSamples;
    if (len < kMinSamples || len > (juce::int64) (reader->sampleRate * kMaxSourceSeconds)) return false;

    auto sd = std::make_shared<SourceData>();
    const int nch = reader->numChannels >= 2 ? 2 : 1;
    sd->audio.setSize (nch, (int) len);
    reader->read (&sd->audio, 0, (int) len, 0, true, nch > 1);
    sd->sampleRate = reader->sampleRate;
    sd->name = name;
    sd->path = path;
    analyze (*sd);

    EditState es = makeDefaultEdit (*sd);
    stopPreview();
    {
        const juce::ScopedLock sl (editLock);
        source = sd;
        edit = std::move (es);
        raw = mb;
    }

    cropOffset = 0;
    cropLength = 0;
    clearHistory();
    dirty = false;
    followLength (-1.0);
    loadVersion.fetch_add (1);
    requestRender();
    return true;
}

// ======================= edit =======================
void EditSession::followLength (double oldLen)
{
    const double newLen = getOutLength();
    const auto src = getSource();
    lenSecOut.store (src != nullptr && src->sampleRate > 0.0 ? newLen / src->sampleRate : 0.0);

    if (suppressFollow || oldLen <= 0.0 || newLen <= 0.0 || std::abs (newLen - oldLen) < 0.5) return;

    // keeps Start / End at the same time position (End stays at the very end when it was there)
    const double k = oldLen / newLen;
    const float s = startParam->load();
    const float e = endParam->load();
    setParamNorm (ids::editStart, (float) juce::jlimit (0.0, 1.0, (double) s * k));
    setParamNorm (ids::editEnd, e >= 0.9999f ? 1.0f : (float) juce::jlimit (0.0, 1.0, (double) e * k));
}

void EditSession::recordUndoPoint()
{
    const auto now = juce::Time::getMillisecondCounter();
    const bool newStep = gesturePending || now - lastModifyMs > 600 || undoStack.empty();
    lastModifyMs = now;
    gesturePending = false;
    if (! newStep) return;

    undoStack.push_back (edit);
    if (undoStack.size() > kMaxUndo) undoStack.erase (undoStack.begin());
    redoStack.clear();
}

void EditSession::swapHistory (std::vector<EditState>& from, std::vector<EditState>& to)
{
    const double oldLen = getOutLength();
    EditState target = std::move (from.back());
    from.pop_back();
    to.push_back (edit);
    {
        const juce::ScopedLock sl (editLock);
        edit = std::move (target);
    }
    dirty = true;
    gesturePending = false;
    lastModifyMs = 0;
    followLength (oldLen);
    requestRender();
}

bool EditSession::undo()
{
    if (undoStack.empty() || getSource() == nullptr) return false;
    swapHistory (undoStack, redoStack);
    return true;
}

bool EditSession::redo()
{
    if (redoStack.empty() || getSource() == nullptr) return false;
    swapHistory (redoStack, undoStack);
    return true;
}

void EditSession::setParamNorm (const char* id, float norm)
{
    if (auto* p = apvts.getParameter (id))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, norm));
        p->endChangeGesture();
    }
}

void EditSession::requestRender()
{
    worker->generation.fetch_add (1);
    worker->cancel.store (true);
    worker->notify();
}

void EditSession::publishRendered (std::shared_ptr<juce::AudioBuffer<float>> buf, double sampleRate)
{
    {
        const juce::SpinLock::ScopedLockType sl (renderLock);
        if (rendered != nullptr) retired.push_back (rendered);
        rendered = buf;
        renderedRate = sampleRate;
    }
    renderVersion.fetch_add (1);
}

void EditSession::collectGarbage()
{
    std::vector<BufferPtr> keep, drop;
    {
        const juce::SpinLock::ScopedLockType sl (renderLock);
        for (auto& p : retired)
            (p.use_count() == 1 ? drop : keep).push_back (std::move (p));
        retired = std::move (keep);
    }
    drop.clear();
}

// ======================= preview =======================
void EditSession::trigger (double outSample)
{
    cmdPos.store (juce::jmax (0.0, outSample));
    previewCmd.store (1);
}

void EditSession::playFrom (double outSample)
{
    setStartFromOut (outSample);
    trigger (outSample);
}

void EditSession::setStartFromOut (double outSample)
{
    const double len = getOutLength();
    if (len <= 0.0) return;
    const float n = (float) juce::jlimit (0.0, 1.0, outSample / len);
    setParamNorm (ids::editStart, n);
    if (n >= endParam->load()) setParamNorm (ids::editEnd, 1.0f);   // starting beyond End: reopen the range to the end of the sample
}

void EditSession::setEndFromOut (double outSample)
{
    const double len = getOutLength();
    if (len <= 0.0) return;
    const float n = (float) juce::jlimit (0.0, 1.0, outSample / len);
    setParamNorm (ids::editEnd, n);
    if (n <= startParam->load()) setParamNorm (ids::editStart, 0.0f);
}

void EditSession::resetRange()
{
    setParamNorm (ids::editStart, 0.0f);
    setParamNorm (ids::editEnd, 1.0f);
}

// ======================= Range View =======================
std::shared_ptr<SourceData> EditSession::makeCropped (const SourceData& src, int sa, int n)
{
    auto sd = std::make_shared<SourceData>();
    sd->audio.setSize (src.audio.getNumChannels(), n);
    for (int ch = 0; ch < src.audio.getNumChannels(); ++ch)
        sd->audio.copyFrom (ch, 0, src.audio, ch, sa, n);
    sd->sampleRate = src.sampleRate;
    sd->name = src.name;
    sd->path = src.path;
    analyze (*sd);
    return sd;
}

bool EditSession::cropToRange()
{
    auto src = getSource();
    if (src == nullptr) return false;

    EditState e;
    {
        const juce::ScopedLock sl (editLock);
        e = edit;
    }
    if (e.anchors.size() < 2) return false;

    const double len = e.anchors.back().out;
    const double a = getCue();
    const double b = getEndPos();
    if (len < 1.0 || b - a < 64.0 || (a <= 0.5 && b >= len - 0.5)) return false;

    const int L = src->length();
    const int sa = juce::jlimit (0, L, (int) std::llround (outToSrc (e.anchors, a)));
    const int sb = juce::jlimit (0, L, (int) std::llround (outToSrc (e.anchors, b)));
    const int n = sb - sa;
    if (n < kMinSamples) return false;

    const double oa = srcToOut (e.anchors, (double) sa);
    const double ob = srcToOut (e.anchors, (double) sb);
    if (ob - oa < 64.0 || ob - oa > (double) maxOutLength (src->sampleRate, n)) return false;

    auto sd = makeCropped (*src, sa, n);

    // the curves follow the cut-out part (resampled to the frames of the new analysis)
    EditState es;
    const int nf = sd->an.numFrames;
    auto cut = [&] (const std::vector<float>& v)
    {
        std::vector<float> r ((size_t) nf);
        for (int k = 0; k < nf; ++k)
            r[(size_t) k] = valueAtFrame (v, ((double) sa + (double) k * (double) kHop) / (double) kHop);
        return r;
    };
    es.pitch = cut (e.pitch);
    es.dyn = cut (e.dyn);
    es.formant = cut (e.formant);
    es.anchors.push_back ({ 0.0, 0.0 });
    for (const auto& an : e.anchors)
        if (an.src > (double) sa + 0.5 && an.src < (double) sb - 0.5 && an.out > oa + 0.5 && an.out < ob - 0.5)
            es.anchors.push_back ({ an.src - (double) sa, an.out - oa });
    es.anchors.push_back ({ (double) n, ob - oa });

    stopPreview();
    {
        const juce::ScopedLock sl (editLock);
        source = sd;
        edit = std::move (es);
    }
    cropOffset += sa;     // position of the kept part inside the original file (stored in the project)
    cropLength = n;
    clearHistory();       // the cut cannot be undone, so the steps before it do not fit any more
    dirty = true;

    followLength (-1.0);
    setParamNorm (ids::editStart, 0.0f);
    setParamNorm (ids::editEnd, 1.0f);
    loadVersion.fetch_add (1);
    requestRender();
    return true;
}

// ======================= export =======================
// Renders the edit and writes the Start..End part as a 24-bit WAV.
bool EditSession::exportRangeToFile (const juce::File& file, bool fullRange)
{
    auto src = getSource();
    if (src == nullptr) return false;

    EditState es;
    {
        const juce::ScopedLock sl (editLock);
        es = edit;
    }
    auto buf = renderEdit (*src, es, nullptr);
    if (buf == nullptr) return false;

    // only the part between Start and End is exported
    const int total = buf->getNumSamples();
    const int s0 = fullRange ? 0 : juce::jlimit (0, total, (int) std::floor ((double) startParam->load() * total));
    const int s1 = fullRange ? total : juce::jlimit (0, total, (int) std::ceil ((double) endParam->load() * total));
    if (s1 - s0 < 16) return false;

    if (file.existsAsFile() && ! file.deleteFile()) return false;   // an output stream would append to an existing file

    juce::WavAudioFormat wav;
    std::unique_ptr<juce::FileOutputStream> os (file.createOutputStream());
    if (os == nullptr) return false;
    std::unique_ptr<juce::AudioFormatWriter> writer (
        wav.createWriterFor (os.get(), src->sampleRate, (unsigned int) buf->getNumChannels(), 24, {}, 0));
    if (writer == nullptr) return false;
    os.release();   // owned by the writer now

    const bool ok = writer->writeFromAudioSampleBuffer (*buf, s0, s1 - s0);
    writer.reset();
    return ok;
}

juce::File EditSession::exportToTempWav (bool fullRange)
{
    auto src = getSource();
    if (src == nullptr) return {};

    auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("OtoSamplerProEdit");
    dir.createDirectory();
    const auto stem = juce::File::createLegalFileName (juce::File (src->name).getFileNameWithoutExtension());
    auto file = dir.getNonexistentChildFile (stem + "_edit", ".wav", false);
    if (! exportRangeToFile (file, fullRange))
    {
        file.deleteFile();
        return {};
    }
    return file;
}

// ======================= project state =======================
void EditSession::save (juce::ValueTree& state) const
{
    const auto src = getSource();
    if (src == nullptr || raw == nullptr) return;

    state.setProperty ("editPath", src->path, nullptr);
    state.setProperty ("editName", src->name, nullptr);
    state.setProperty ("editCropStart", cropOffset, nullptr);
    state.setProperty ("editCropLength", cropLength, nullptr);
    if (raw->getSize() <= kMaxEmbedBytes)   // embed the file so projects are portable
        state.setProperty ("editRaw", raw->toBase64Encoding(), nullptr);

    juce::MemoryOutputStream mos;
    {
        const juce::ScopedLock sl (editLock);
        writeVec (mos, edit.pitch);
        writeVec (mos, edit.dyn);
        writeVec (mos, edit.formant);
        mos.writeInt ((int) edit.anchors.size());
        for (const auto& a : edit.anchors)
        {
            mos.writeDouble (a.src);
            mos.writeDouble (a.out);
        }
    }
    state.setProperty ("editData", mos.getMemoryBlock().toBase64Encoding(), nullptr);
}

void EditSession::extract (juce::ValueTree& state, juce::ValueTree& saved)
{
    for (const char* k : { "editPath", "editName", "editCropStart", "editCropLength", "editRaw", "editData" })
    {
        const juce::Identifier id (k);
        if (state.hasProperty (id)) saved.setProperty (id, state.getProperty (id), nullptr);
        state.removeProperty (id, nullptr);
    }
}

void EditSession::restore (const juce::ValueTree& s)
{
    const auto b64 = s.getProperty ("editRaw").toString();
    const auto path = s.getProperty ("editPath").toString();
    const auto name = s.getProperty ("editName").toString();
    const auto dataStr = s.getProperty ("editData").toString();
    const int cropStartLoaded = (int) s.getProperty ("editCropStart", 0);
    const int cropLenLoaded = (int) s.getProperty ("editCropLength", 0);

    auto clearAll = [this]
    {
        stopPreview();
        {
            const juce::ScopedLock sl (editLock);
            source.reset();
            edit = EditState();
            raw.reset();
        }
        {
            const juce::SpinLock::ScopedLockType sl (renderLock);
            if (rendered != nullptr) retired.push_back (rendered);
            rendered.reset();
        }
        renderVersion.fetch_add (1);
        cropOffset = cropLength = 0;
        lenSecOut.store (0.0);
        loadVersion.fetch_add (1);
        requestRender();
    };

    std::shared_ptr<juce::MemoryBlock> mb;
    if (b64.isNotEmpty())
    {
        auto m = std::make_shared<juce::MemoryBlock>();
        if (m->fromBase64Encoding (b64)) mb = m;
    }
    if (mb == nullptr && path.isNotEmpty() && juce::File (path).existsAsFile())
    {
        auto m = std::make_shared<juce::MemoryBlock>();
        if (loadSampleFileData (juce::File (path), *m)) mb = m;
    }
    if (mb == nullptr || dataStr.isEmpty() || ! loadFromMemory (mb, name, path))
    {
        clearAll();
        return;
    }

    // the project was saved after Range View: cut the same part out of the file again
    if (cropLenLoaded >= kMinSamples)
    {
        auto full = getSource();
        if (full != nullptr && cropStartLoaded >= 0 && cropStartLoaded + cropLenLoaded <= full->length())
        {
            auto sd = makeCropped (*full, cropStartLoaded, cropLenLoaded);
            EditState es0 = makeDefaultEdit (*sd);
            {
                const juce::ScopedLock sl (editLock);
                source = sd;
                edit = std::move (es0);
            }
            cropOffset = cropStartLoaded;
            cropLength = cropLenLoaded;
            followLength (-1.0);
            loadVersion.fetch_add (1);
            requestRender();
        }
    }

    juce::MemoryBlock data;
    if (! data.fromBase64Encoding (dataStr)) return;

    juce::MemoryInputStream mis (data, false);
    EditState es;
    if (! readVec (mis, es.pitch) || ! readVec (mis, es.dyn) || ! readVec (mis, es.formant)) return;
    const int na = mis.readInt();
    if (na < 2 || na > 4096) return;
    for (int i = 0; i < na; ++i)
    {
        Anchor a;
        a.src = mis.readDouble();
        a.out = mis.readDouble();
        es.anchors.push_back (a);
    }

    auto src = getSource();
    if (src == nullptr) return;
    const size_t nf = (size_t) src->an.numFrames;
    if (es.pitch.size() != nf || es.dyn.size() != nf || es.formant.size() != nf) return;
    if (std::abs (es.anchors.front().src) > 0.5 || std::abs (es.anchors.front().out) > 0.5
        || std::abs (es.anchors.back().src - (double) src->length()) > 1.5)
        return;
    if (es.anchors.back().out > (double) maxOutLength (src->sampleRate, src->length())) return;
    for (size_t i = 1; i < es.anchors.size(); ++i)
        if (es.anchors[i].src <= es.anchors[i - 1].src || es.anchors[i].out <= es.anchors[i - 1].out) return;

    suppressFollow = true;
    modifyEdit ([&] (EditState& e) { e = es; });
    suppressFollow = false;
    clearHistory();
    dirty = false;
    loadVersion.fetch_add (1);
}
}
