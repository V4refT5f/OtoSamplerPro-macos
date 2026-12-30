// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// Modulation: LFOs, envelopes and macros that can be assigned to any knob.
// The DSP reads every parameter through ModParam: it returns the modulated value while a modulation is assigned,
// otherwise the plain parameter value. The parameters themselves (host automation, knob positions) are never changed.
#include "../Common.h"
#include <bitset>
#include <cmath>
#include <unordered_map>

namespace oto
{
namespace mod
{
inline constexpr int kLfos = 4, kEnvs = 4, kBanks = 2, kMacrosPerBank = 8;
inline constexpr int kLfoSrc = 0, kEnvSrc = kLfoSrc + kLfos, kMacroSrc = kEnvSrc + kEnvs;
inline constexpr int kSources = kMacroSrc + kBanks * kMacrosPerBank;
inline constexpr int kMaxConnections = 64;
inline constexpr int kMaxPoints = 64;
inline constexpr int kChunk = 64;     // control rate while at least one modulation is assigned (samples)

enum Type { lfo = 0, env = 1, macro = 2 };
inline int moduleCode (int type, int index) noexcept { return type * 16 + index; }
inline int typeOf (int code) noexcept { return code / 16; }
inline int indexOf (int code) noexcept { return code % 16; }
inline int maxModules (int type) noexcept { return type == lfo ? kLfos : (type == env ? kEnvs : kBanks); }

inline juce::String sourceName (int s)
{
    if (s < kEnvSrc)   return "L" + juce::String (s - kLfoSrc + 1);
    if (s < kMacroSrc) return "E" + juce::String (s - kEnvSrc + 1);
    return "M" + juce::String (s - kMacroSrc + 1);
}

inline int moduleOfSource (int s) noexcept
{
    if (s < kEnvSrc)   return moduleCode (lfo, s - kLfoSrc);
    if (s < kMacroSrc) return moduleCode (env, s - kEnvSrc);
    return moduleCode (macro, (s - kMacroSrc) / kMacrosPerBank);
}
}

// ---------------- one parameter as the DSP sees it ----------------
struct ModParam
{
    juce::RangedAudioParameter* param = nullptr;
    std::atomic<float>* raw = nullptr;
    std::atomic<float> value { 0.f };
    std::atomic<bool> modulated { false };
    juce::String id;

    float load (std::memory_order order = std::memory_order_seq_cst) const noexcept
    {
        return modulated.load (std::memory_order_acquire) ? value.load (std::memory_order_relaxed) : raw->load (order);
    }
};

// Finds the ModParam that belongs to a parameter (the editor shows modulated values in its graphs). Keyed by the parameter
// object, so several plugin instances never mix.
namespace detail
{
inline juce::SpinLock& modRegistryLock() { static juce::SpinLock l; return l; }
inline std::unordered_map<const juce::RangedAudioParameter*, const ModParam*>& modRegistry()
{
    static std::unordered_map<const juce::RangedAudioParameter*, const ModParam*> m;
    return m;
}
}
inline const ModParam* findModParam (const juce::RangedAudioParameter* p)
{
    const juce::SpinLock::ScopedLockType l (detail::modRegistryLock());
    const auto it = detail::modRegistry().find (p);
    return it == detail::modRegistry().end() ? nullptr : it->second;
}

// ---------------- LFO shape ----------------
// Control points from x = 0 to x = 1. c[i] bends the segment that starts at point i (-1 .. +1, 0 = straight).
struct LfoCurve
{
    int n = 3;
    std::array<float, mod::kMaxPoints> x { 0.f, 0.5f, 1.f }, y { 0.f, 1.f, 0.f }, c {};

    float eval (float p) const noexcept
    {
        int i = 0;
        while (i < n - 2 && p >= x[(size_t) i + 1]) ++i;
        const float x0 = x[(size_t) i], x1 = x[(size_t) i + 1];
        float t = x1 > x0 ? juce::jlimit (0.f, 1.f, (p - x0) / (x1 - x0)) : 1.f;
        const float bend = c[(size_t) i];
        if (std::abs (bend) > 0.001f)
        {
            const float k = bend * 8.f;
            t = (std::exp (k * t) - 1.f) / (std::exp (k) - 1.f);
        }
        return y[(size_t) i] + (y[(size_t) i + 1] - y[(size_t) i]) * t;
    }

    void set (std::initializer_list<std::pair<float, float>> pts) noexcept
    {
        n = 0; c.fill (0.f);
        for (const auto& pt : pts) { x[(size_t) n] = pt.first; y[(size_t) n] = pt.second; ++n; }
    }

    // 1 triangle, 2 sine, 3 saw up, 4 saw down, 5 square, 6 flat
    void preset (int id) noexcept
    {
        switch (id)
        {
            case 2:
                n = 33; c.fill (0.f);
                for (int i = 0; i < n; ++i)
                {
                    x[(size_t) i] = (float) i / 32.f;
                    y[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * x[(size_t) i]);
                }
                break;
            case 3: set ({ { 0.f, 0.f }, { 1.f, 1.f } }); break;
            case 4: set ({ { 0.f, 1.f }, { 1.f, 0.f } }); break;
            case 5: set ({ { 0.f, 1.f }, { 0.5f, 1.f }, { 0.5f, 0.f }, { 1.f, 0.f } }); break;
            case 6: set ({ { 0.f, 0.5f }, { 1.f, 0.5f } }); break;
            default: set ({ { 0.f, 0.f }, { 0.5f, 1.f }, { 1.f, 0.f } }); break;
        }
    }

    juce::String toString() const
    {
        juce::StringArray s;
        for (int i = 0; i < n; ++i)
        {
            s.add (juce::String (x[(size_t) i], 4)); s.add (juce::String (y[(size_t) i], 4)); s.add (juce::String (c[(size_t) i], 3));
        }
        return s.joinIntoString (" ");
    }

    void fromString (const juce::String& text)
    {
        const auto s = juce::StringArray::fromTokens (text, " ", "");
        const int count = s.size() / 3;
        if (count < 2 || count > mod::kMaxPoints) return;
        n = count; c.fill (0.f);
        float last = 0.f;
        for (int i = 0; i < n; ++i)
        {
            last = juce::jlimit (last, 1.f, s[3 * i].getFloatValue());
            x[(size_t) i] = last;
            y[(size_t) i] = juce::jlimit (0.f, 1.f, s[3 * i + 1].getFloatValue());
            c[(size_t) i] = juce::jlimit (-1.f, 1.f, s[3 * i + 2].getFloatValue());
        }
        x[0] = 0.f; x[(size_t) n - 1] = 1.f;
    }
};

// Start shape of the free envelope curve: a quick rise and a long fall
inline LfoCurve defaultEnvCurve()
{
    LfoCurve c;
    c.set ({ { 0.f, 0.f }, { 0.1f, 1.f }, { 1.f, 0.f } });
    return c;
}

struct ModConnection
{
    int source = 0, dest = 0;
    float depth = 0.3f;       // -1 .. +1 of the knob range
    bool bipolar = false;
};

class ModMatrix
{
public:
    explicit ModMatrix (juce::AudioProcessorValueTreeState& s) : apvts (s)
    {
        for (auto* p : apvts.processor.getParameters())
            if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p))
            {
                auto m = std::make_unique<ModParam>();
                m->param = r;
                m->id = r->paramID;
                m->raw = apvts.getRawParameterValue (r->paramID);
                index[r->paramID] = (int) params.size();
                {
                    const juce::SpinLock::ScopedLockType l (detail::modRegistryLock());
                    detail::modRegistry()[r] = m.get();
                }
                params.push_back (std::move (m));
            }

        for (int i = 0; i < mod::kLfos; ++i)
        {
            const auto n = juce::String (i);
            lfoRate[i] = param ("lfoRate" + n); lfoPhase[i] = param ("lfoPhase" + n);
            lfoRise[i] = param ("lfoRise" + n);
            lfoMode[i] = param ("lfoMode" + n);
        }
        for (int i = 0; i < mod::kEnvs; ++i)
        {
            const auto n = juce::String (i);
            envA[i] = param ("envA" + n); envD[i] = param ("envD" + n); envS[i] = param ("envS" + n); envR[i] = param ("envR" + n);
            envMode[i] = param ("envMode" + n); envLen[i] = param ("envLen" + n);
        }
        for (int i = 0; i < mod::kBanks * mod::kMacrosPerBank; ++i)
            macros[i] = param ("macro" + juce::String (i));
        clearAll();
    }

    ~ModMatrix()
    {
        const juce::SpinLock::ScopedLockType l (detail::modRegistryLock());
        for (auto& m : params) detail::modRegistry().erase (m->param);
    }

    const ModParam* param (const juce::String& id) const
    {
        const auto it = index.find (id);
        jassert (it != index.end());
        return params[(size_t) it->second].get();
    }

    // Parameters that are read by the audio thread and can follow a modulation
    bool canModulate (const juce::String& id) const
    {
        if (index.find (id) == index.end()) return false;
        const auto base = id.upToFirstOccurrenceOf ("_", false, false);
        for (const char* no : { "root", "preHp", "preLp", "preHpSlope", "preLpSlope", "sliceSens", "oscCount", "loopStart", "loopEnd", "lfoMode", "envMode", "editStart", "editEnd" })
            if (base == no) return false;
        return true;
    }

    // ======================= message thread =======================
    std::uint32_t getRevision() const noexcept { return revision.load(); }

    std::uint32_t getEditVersion() const noexcept { return version.load(); }
    std::vector<int> getModules() const { const juce::SpinLock::ScopedLockType l (lock); return modules; }

    int addModule (int type)        // returns the module code or -1 when all of this type are in use
    {
        for (int i = 0; i < mod::maxModules (type); ++i)
        {
            const int code = mod::moduleCode (type, i);
            const juce::SpinLock::ScopedLockType l (lock);
            if (std::find (modules.begin(), modules.end(), code) != modules.end()) continue;
            modules.push_back (code);
            state.off &= ~(1ull << code);
            changed();
            return code;
        }
        return -1;
    }

    void removeModule (int code)
    {
        resetModuleParams (code);
        const juce::SpinLock::ScopedLockType l (lock);
        modules.erase (std::remove (modules.begin(), modules.end(), code), modules.end());
        leaveGroup (code);
        eraseIf ([code] (const ModConnection& c) { return mod::moduleOfSource (c.source) == code; });
        if (mod::typeOf (code) == mod::lfo) state.curves[(size_t) mod::indexOf (code)] = LfoCurve();
        if (mod::typeOf (code) == mod::env) state.envCurves[(size_t) mod::indexOf (code)] = defaultEnvCurve();
        changed();
    }

    // ---- copy / paste / duplicate: the settings (and the LFO shape), not the knob assignments ----
    void copyModule (int code)
    {
        clipType = mod::typeOf (code);
        clipValues.clear();
        for (const auto& id : moduleParamIds (code))
            clipValues.push_back (params[(size_t) index.at (id)]->param->getValue());
        if (clipType == mod::lfo) clipCurve = getCurve (mod::indexOf (code));
        if (clipType == mod::env) clipCurve = getEnvCurve (mod::indexOf (code));
    }

    // Pastes the copied settings as a NEW module of the copied type, placed behind "after" (a module code, or a negative value
    // for the end of the list). The module that is selected is never overwritten, so Paste works while a card is selected.
    // Returns the module that was written, -1 = nothing copied, -2 = no free module of this type
    int pasteModule (int after)
    {
        if (clipType < 0) return -1;
        const int code = addModule (clipType);
        if (code < 0) return -2;
        placeAfter (code, after);
        writeClip (code);
        return code;
    }

    int duplicateModule (int code)      // returns the new module or -2
    {
        const auto keptType = clipType; const auto keptValues = clipValues; const auto keptCurve = clipCurve;
        copyModule (code);
        const int made = addModule (mod::typeOf (code));
        if (made >= 0) { placeAfter (made, code); writeClip (made); }
        clipType = keptType; clipValues = keptValues; clipCurve = keptCurve;    // the clipboard stays as it was
        return made >= 0 ? made : -2;
    }

    bool canPaste() const noexcept { return clipType >= 0; }

    // Moves the card of a module (or the whole group it belongs to) one place up / down
    void moveModule (int code, int delta)
    {
        const juce::SpinLock::ScopedLockType l (lock);
        const int i = indexOfModule (code);
        if (i < 0) return;
        int b = 0, n = 1;
        blockAt (i, b, n);
        if (delta < 0)
        {
            if (b == 0) return;
            int pb = 0, pn = 1;
            blockAt (b - 1, pb, pn);
            std::rotate (modules.begin() + pb, modules.begin() + b, modules.begin() + b + n);
        }
        else
        {
            if (b + n >= (int) modules.size()) return;
            int nb = 0, nn = 1;
            blockAt (b + n, nb, nn);
            std::rotate (modules.begin() + b, modules.begin() + b + n, modules.begin() + b + n + nn);
        }
        changed();
    }

    // ---- groups: modules of the same type (LFO / envelope) that are shown as one card with tabs ----
    std::vector<int> groupMembers (int code) const
    {
        const juce::SpinLock::ScopedLockType l (lock);
        const int g = findGroup (code);
        return g >= 0 ? groups[(size_t) g].members : std::vector<int> { code };
    }
    bool isGrouped (int code) const { const juce::SpinLock::ScopedLockType l (lock); return findGroup (code) >= 0; }
    int shownOf (int code) const        // the module whose card is shown for the group of "code"
    {
        const juce::SpinLock::ScopedLockType l (lock);
        const int g = findGroup (code);
        return g >= 0 ? groups[(size_t) g].active : code;
    }
    void setActiveTab (int code)
    {
        const juce::SpinLock::ScopedLockType l (lock);
        const int g = findGroup (code);
        if (g < 0 || groups[(size_t) g].active == code) return;
        groups[(size_t) g].active = code;
        ++revision;
    }
    // Puts "code" into the group of "onto" (a group is made when "onto" has none); they must be of the same type.
    // Only "code" moves: when it was in another group it leaves that one.
    bool groupModules (int code, int onto)
    {
        const juce::SpinLock::ScopedLockType l (lock);
        if (code == onto || mod::typeOf (code) != mod::typeOf (onto) || mod::typeOf (code) == mod::macro) return false;
        if (indexOfModule (code) < 0 || indexOfModule (onto) < 0) return false;
        const int gs = findGroup (code);
        if (gs >= 0 && gs == findGroup (onto)) return false;
        leaveGroup (code);
        const int gt = findGroup (onto);
        const std::vector<int> target = gt >= 0 ? groups[(size_t) gt].members : std::vector<int> { onto };
        modules.erase (std::remove (modules.begin(), modules.end(), code), modules.end());
        int at = 0;
        for (int k = 0; k < (int) modules.size(); ++k)
            if (std::find (target.begin(), target.end(), modules[(size_t) k]) != target.end()) at = k + 1;
        modules.insert (modules.begin() + at, code);
        if (gt >= 0)
        {
            groups[(size_t) gt].members.push_back (code);
            groups[(size_t) gt].active = code;
        }
        else
        {
            Group ng;
            ng.members = { onto, code };
            ng.active = code;
            groups.push_back (ng);
        }
        changed();
        return true;
    }
    // Takes a module out of its group; it gets its own card behind the group
    void ungroupModule (int code)
    {
        const juce::SpinLock::ScopedLockType l (lock);
        const int g = findGroup (code);
        if (g < 0) return;
        const auto rest = groups[(size_t) g].members;
        modules.erase (std::remove (modules.begin(), modules.end(), code), modules.end());
        int at = 0;
        for (int k = 0; k < (int) modules.size(); ++k)
            if (modules[(size_t) k] != code && std::find (rest.begin(), rest.end(), modules[(size_t) k]) != rest.end()) at = k + 1;
        modules.insert (modules.begin() + at, code);
        leaveGroup (code);
        changed();
    }

    bool isModuleOn (int code) const { const juce::SpinLock::ScopedLockType l (lock); return (state.off & (1ull << code)) == 0; }
    void setModuleOn (int code, bool on)
    {
        const juce::SpinLock::ScopedLockType l (lock);
        if (on) state.off &= ~(1ull << code); else state.off |= (1ull << code);
        changed();
    }

    LfoCurve getCurve (int i) const { const juce::SpinLock::ScopedLockType l (lock); return state.curves[(size_t) i]; }
    void setCurve (int i, const LfoCurve& c) { const juce::SpinLock::ScopedLockType l (lock); state.curves[(size_t) i] = c; publish(); }
    LfoCurve getEnvCurve (int i) const { const juce::SpinLock::ScopedLockType l (lock); return state.envCurves[(size_t) i]; }
    void setEnvCurve (int i, const LfoCurve& c) { const juce::SpinLock::ScopedLockType l (lock); state.envCurves[(size_t) i] = c; publish(); }
    // the curve of a module code (LFO shape or free envelope curve)
    LfoCurve getModuleCurve (int code) const { return mod::typeOf (code) == mod::env ? getEnvCurve (mod::indexOf (code)) : getCurve (mod::indexOf (code)); }
    void setModuleCurve (int code, const LfoCurve& c) { if (mod::typeOf (code) == mod::env) setEnvCurve (mod::indexOf (code), c); else setCurve (mod::indexOf (code), c); }

    // connections of one parameter, written into "out" (up to max). Returns the number found
    int connectionsFor (const juce::String& id, ModConnection* out, int max) const
    {
        const auto it = index.find (id);
        if (it == index.end()) return 0;
        const juce::SpinLock::ScopedLockType l (lock);
        int n = 0;
        for (int i = 0; i < state.n && n < max; ++i)
            if (state.con[(size_t) i].dest == it->second) out[n++] = state.con[(size_t) i];
        return n;
    }

    bool connect (int source, const juce::String& id)
    {
        if (! canModulate (id)) return false;
        const int dest = index.at (id);
        const juce::SpinLock::ScopedLockType l (lock);
        if (find (source, dest) >= 0) return true;
        if (state.n >= mod::kMaxConnections) return false;
        state.con[(size_t) state.n++] = { source, dest, 0.3f, false };
        changed();
        return true;
    }

    void disconnect (int source, const juce::String& id)
    {
        const int dest = index.at (id);
        const juce::SpinLock::ScopedLockType l (lock);
        eraseIf ([=] (const ModConnection& c) { return c.source == source && c.dest == dest; });
        changed();
    }

    void setDepth (int source, const juce::String& id, float depth)
    {
        const juce::SpinLock::ScopedLockType l (lock);
        const int i = find (source, index.at (id));
        if (i < 0) return;
        state.con[(size_t) i].depth = juce::jlimit (-1.f, 1.f, depth);
        publish();
    }

    void toggleBipolar (int source, const juce::String& id)
    {
        const juce::SpinLock::ScopedLockType l (lock);
        const int i = find (source, index.at (id));
        if (i < 0) return;
        state.con[(size_t) i].bipolar = ! state.con[(size_t) i].bipolar;
        publish();
    }

    // ---- follow FX inserts / OSCs that are moved, removed or duplicated ----
    // "ids": the base ids of one slot. newSlot (old) returns the new slot, or -1 to drop the connection.
    template <typename List>
    void remapSlots (const List& ids, const std::function<int (int)>& newSlot)
    {
        const juce::SpinLock::ScopedLockType l (lock);
        int w = 0;
        for (int i = 0; i < state.n; ++i)
        {
            auto c = state.con[(size_t) i];
            juce::String base;
            int slot = 0;
            split (params[(size_t) c.dest]->id, base, slot);
            if (contains (ids, base))
            {
                const int to = newSlot (slot);
                if (to < 0) continue;
                const auto it = index.find (withSlot (base, to));
                if (it == index.end()) continue;
                c.dest = it->second;
            }
            state.con[(size_t) w++] = c;
        }
        state.n = w;
        changed();
    }

    template <typename List>
    void copySlot (const List& ids, int from, int to)
    {
        const juce::SpinLock::ScopedLockType l (lock);
        const int count = state.n;
        for (int i = 0; i < count && state.n < mod::kMaxConnections; ++i)
        {
            auto c = state.con[(size_t) i];
            juce::String base;
            int slot = 0;
            split (params[(size_t) c.dest]->id, base, slot);
            if (slot != from || ! contains (ids, base)) continue;
            const auto it = index.find (withSlot (base, to));
            if (it == index.end()) continue;
            c.dest = it->second;
            state.con[(size_t) state.n++] = c;
        }
        changed();
    }

    // ---- project state ----
    void save (juce::ValueTree& tree) const
    {
        const juce::SpinLock::ScopedLockType l (lock);
        juce::StringArray m, c;
        for (int code : modules) m.add (juce::String (code));
        for (int i = 0; i < state.n; ++i)
        {
            const auto& k = state.con[(size_t) i];
            c.add (juce::String (k.source) + "," + params[(size_t) k.dest]->id + "," + juce::String (k.depth, 4) + "," + (k.bipolar ? "1" : "0"));
        }
        juce::StringArray gr;
        for (const auto& g : groups)
        {
            juce::StringArray t;
            for (int code : g.members) t.add ((code == g.active ? "*" : "") + juce::String (code));
            gr.add (t.joinIntoString (","));
        }
        tree.setProperty ("modGroups", gr.joinIntoString (" "), nullptr);
        tree.setProperty ("modModules", m.joinIntoString (" "), nullptr);
        tree.setProperty ("modConnections", c.joinIntoString (" "), nullptr);
        tree.setProperty ("modOff", juce::String ((juce::int64) state.off), nullptr);
        for (int i = 0; i < mod::kLfos; ++i)
            tree.setProperty (juce::Identifier ("modCurve" + juce::String (i)), state.curves[(size_t) i].toString(), nullptr);
        for (int i = 0; i < mod::kEnvs; ++i)
            tree.setProperty (juce::Identifier ("modEnvCurve" + juce::String (i)), state.envCurves[(size_t) i].toString(), nullptr);
    }

    void load (juce::ValueTree& tree)
    {
        clearAll();
        const juce::SpinLock::ScopedLockType l (lock);
        if (tree.hasProperty ("modModules"))
        {
            modules.clear();
            for (const auto& t : juce::StringArray::fromTokens (tree.getProperty ("modModules").toString(), " ", ""))
            {
                const int code = t.getIntValue();
                if (code >= 0 && mod::typeOf (code) <= mod::macro && mod::indexOf (code) < mod::maxModules (mod::typeOf (code)))
                    modules.push_back (code);
            }
        }
        for (const auto& t : juce::StringArray::fromTokens (tree.getProperty ("modConnections").toString(), " ", ""))
        {
            const auto f = juce::StringArray::fromTokens (t, ",", "");
            if (f.size() != 4 || state.n >= mod::kMaxConnections) continue;
            const int src = f[0].getIntValue();
            if (src < 0 || src >= mod::kSources || ! canModulate (f[1])) continue;
            state.con[(size_t) state.n++] = { src, index.at (f[1]), juce::jlimit (-1.f, 1.f, f[2].getFloatValue()), f[3] == "1" };
        }
        state.off = (std::uint64_t) tree.getProperty ("modOff").toString().getLargeIntValue();
        for (int i = 0; i < mod::kLfos; ++i)
        {
            const juce::Identifier key ("modCurve" + juce::String (i));
            state.curves[(size_t) i].fromString (tree.getProperty (key).toString());
            tree.removeProperty (key, nullptr);
        }
        for (int i = 0; i < mod::kEnvs; ++i)
        {
            const juce::Identifier key ("modEnvCurve" + juce::String (i));
            state.envCurves[(size_t) i].fromString (tree.getProperty (key).toString());
            tree.removeProperty (key, nullptr);
        }
        for (const auto& tok : juce::StringArray::fromTokens (tree.getProperty ("modGroups").toString(), " ", ""))
        {
            Group g;
            bool ok = true;
            for (const auto& part : juce::StringArray::fromTokens (tok, ",", ""))
            {
                const bool star = part.startsWithChar ('*');
                const int code = part.trimCharactersAtStart ("*").getIntValue();
                const int at = indexOfModule (code);
                if (at < 0 || findGroup (code) >= 0 || mod::typeOf (code) == mod::macro) { ok = false; break; }
                if (! g.members.empty() && (mod::typeOf (code) != mod::typeOf (g.members.front())
                                            || at != indexOfModule (g.members.back()) + 1)) { ok = false; break; }
                g.members.push_back (code);
                if (star) g.active = code;
            }
            if (! ok || g.members.size() < 2) continue;
            if (g.active < 0) g.active = g.members.front();
            groups.push_back (g);
        }
        for (const char* key : { "modGroups", "modModules", "modConnections", "modOff" }) tree.removeProperty (key, nullptr);
        changed();
    }

    // values shown by the editor
    float lfoPosition (int i) const noexcept { return uiLfoPos[(size_t) i].load (std::memory_order_relaxed); }
    float envPosition (int i) const noexcept { return uiEnvPos[(size_t) i].load (std::memory_order_relaxed); }     // 0..1 while a curve runs, -1 otherwise
    float sourceValue (int s) const noexcept { return uiValue[(size_t) s].load (std::memory_order_relaxed); }

    // ======================= audio thread =======================
    void prepare (double sampleRate) noexcept
    {
        sr = sampleRate;
        held.reset();
        for (auto& e : envs) e = {};
        lfoPos.fill (0.0);
        sinceNote.fill (100.0);
        syncTime = 0.0; wasPlaying = false; resyncLfo = false;
        for (auto& v : uiEnvPos) v.store (-1.f);
    }

    // Called once per block before the first advance(): while the host plays, "seconds" is its song position.
    // Sync LFOs jump to that position when the host starts or jumps, then run on at their own Hz rate.
    // Without a playing host they simply keep running.
    void setTransport (bool playing, double seconds) noexcept
    {
        if (playing && (! wasPlaying || std::abs (seconds - syncTime) > 0.05)) resyncLfo = true;
        if (playing) syncTime = seconds;
        wasPlaying = playing;
    }

    // Takes over changes made on the message thread. Returns true when something is modulated.
    bool beginBlock() noexcept
    {
        if (version.load (std::memory_order_acquire) != seen)
        {
            const juce::SpinLock::ScopedTryLockType l (lock);
            if (l.isLocked())
            {
                seen = version.load();
                for (int i = 0; i < audio.n; ++i) params[(size_t) audio.con[(size_t) i].dest]->modulated.store (false);
                audio = state;
            }
        }
        return audio.n > 0;
    }

    void handleMidi (const juce::MidiMessage& m) noexcept
    {
        if (m.isNoteOn())
        {
            held.set ((size_t) m.getNoteNumber());
            for (int i = 0; i < mod::kEnvs; ++i)
            {
                auto& e = envs[(size_t) i];
                if (envMode[i]->load() > 0.5f) { e.stage = Stage::curve; e.t = 0.f; }      // free curve: plays from its start
                else                           e.stage = Stage::attack;
            }
            for (int i = 0; i < mod::kLfos; ++i)
            {
                sinceNote[(size_t) i] = 0.0;
                if (lfoMode[i]->load() > 0.5f) lfoPos[(size_t) i] = 0.0;                    // Trigger: every note starts the cycle
            }
            return;
        }
        if (m.isNoteOff()) held.reset ((size_t) m.getNoteNumber());
        else if (m.isAllNotesOff() || m.isAllSoundOff()) held.reset();
        else return;
        if (held.none())
            for (auto& e : envs)
                if (e.stage != Stage::idle && e.stage != Stage::curve) { e.stage = Stage::release; e.releaseFrom = e.level; }
    }

    // Moves the LFOs and envelopes "num" samples on and writes the modulated parameter values
    void advance (int num) noexcept
    {
        const double dt = (double) num / sr;
        std::array<float, mod::kSources> uni {}, bi {};

        for (int i = 0; i < mod::kLfos; ++i)
        {
            auto& pos = lfoPos[(size_t) i];
            const bool sync = lfoMode[i]->load() < 0.5f;
            const double hz = (double) lfoRate[i]->load();
            if (sync && resyncLfo) { pos = syncTime * hz; pos -= std::floor (pos); }
            double p = pos + (double) lfoPhase[i]->load();
            p -= std::floor (p);
            const float v = audio.curves[(size_t) i].eval ((float) p);
            const float rise = lfoRise[i]->load();
            const float fade = rise > 1.f ? (float) juce::jmin (1.0, sinceNote[(size_t) i] * 1000.0 / rise) : 1.f;
            uni[(size_t) (mod::kLfoSrc + i)] = v * fade;
            bi[(size_t) (mod::kLfoSrc + i)] = (v * 2.f - 1.f) * fade;
            uiLfoPos[(size_t) i].store ((float) p, std::memory_order_relaxed);
            pos += dt * hz;
            pos -= std::floor (pos);
            sinceNote[(size_t) i] += dt;
        }
        resyncLfo = false;
        syncTime += dt;

        for (int i = 0; i < mod::kEnvs; ++i)
        {
            auto& e = envs[(size_t) i];
            const bool curveMode = envMode[i]->load() > 0.5f;
            uiEnvPos[(size_t) i].store (-1.f, std::memory_order_relaxed);
            if (curveMode)
            {
                if (e.stage == Stage::curve)
                {
                    e.t += (float) (dt * 1000.0) / juce::jmax (1.f, envLen[i]->load());
                    const auto& cv = audio.envCurves[(size_t) i];
                    if (e.t >= 1.f) { e.t = 1.f; e.level = juce::jlimit (0.f, 1.f, cv.eval (1.f)); e.stage = Stage::idle; }     // the last value is held
                    else            { e.level = juce::jlimit (0.f, 1.f, cv.eval (e.t)); uiEnvPos[(size_t) i].store (e.t, std::memory_order_relaxed); }
                }
                else if (e.stage != Stage::idle) { e.stage = Stage::idle; e.level = 0.f; }      // the mode was changed while the old shape ran
                uni[(size_t) (mod::kEnvSrc + i)] = e.level;
                bi[(size_t) (mod::kEnvSrc + i)] = e.level * 2.f - 1.f;
                continue;
            }
            if (e.stage == Stage::curve) { e.stage = Stage::idle; e.level = 0.f; }
            const float a = juce::jmax (1.f, envA[i]->load()), d = juce::jmax (1.f, envD[i]->load()),
                        s = envS[i]->load(), r = juce::jmax (1.f, envR[i]->load());
            const float ms = (float) (dt * 1000.0);
            switch (e.stage)
            {
                case Stage::attack:
                    e.level += ms / a;
                    if (e.level >= 1.f) { e.level = 1.f; e.stage = Stage::decay; e.t = 0.f; }
                    break;
                case Stage::decay:
                {
                    e.t = juce::jmin (1.f, e.t + ms / d);
                    const float k = 1.f - e.t;
                    e.level = s + (1.f - s) * k * k;
                    break;
                }
                case Stage::release:
                    e.level -= e.releaseFrom * ms / r;
                    if (e.level <= 0.f) { e.level = 0.f; e.stage = Stage::idle; }
                    break;
                case Stage::idle: e.level = 0.f; break;
                case Stage::curve: break;
            }
            uni[(size_t) (mod::kEnvSrc + i)] = e.level;
            bi[(size_t) (mod::kEnvSrc + i)] = e.level * 2.f - 1.f;
        }

        for (int i = 0; i < mod::kBanks * mod::kMacrosPerBank; ++i)
        {
            const float v = macros[i]->load();
            uni[(size_t) (mod::kMacroSrc + i)] = v;
            bi[(size_t) (mod::kMacroSrc + i)] = v * 2.f - 1.f;
        }

        for (int s = 0; s < mod::kSources; ++s)
        {
            if ((audio.off & (1ull << mod::moduleOfSource (s))) != 0) uni[(size_t) s] = bi[(size_t) s] = 0.f;
            uiValue[(size_t) s].store (uni[(size_t) s], std::memory_order_relaxed);
        }

        for (int i = 0; i < audio.n; ++i)
        {
            const auto& c = audio.con[(size_t) i];
            bool done = false;
            for (int j = 0; j < i && ! done; ++j) done = audio.con[(size_t) j].dest == c.dest;
            if (done) continue;
            auto& p = *params[(size_t) c.dest];
            float norm = p.param->convertTo0to1 (p.raw->load());
            for (int j = i; j < audio.n; ++j)
            {
                const auto& k = audio.con[(size_t) j];
                if (k.dest != c.dest) continue;
                norm += k.depth * (k.bipolar ? 0.5f * bi[(size_t) k.source] : uni[(size_t) k.source]);
            }
            p.value.store (p.param->convertFrom0to1 (juce::jlimit (0.f, 1.f, norm)), std::memory_order_relaxed);
            p.modulated.store (true, std::memory_order_release);
        }
    }

private:
    struct State
    {
        std::array<ModConnection, mod::kMaxConnections> con {};
        int n = 0;
        std::array<LfoCurve, mod::kLfos> curves;
        std::array<LfoCurve, mod::kEnvs> envCurves;
        std::uint64_t off = 0;
        State() { for (auto& c : envCurves) c = defaultEnvCurve(); }
    };
    enum class Stage { idle, attack, decay, release, curve };
    struct Env { Stage stage = Stage::idle; float level = 0.f, t = 0.f, releaseFrom = 0.f; };

    void publish() noexcept { version.fetch_add (1, std::memory_order_release); }
    void changed() noexcept { publish(); ++revision; }

    void clearAll()
    {
        const juce::SpinLock::ScopedLockType l (lock);
        state = State();
        groups.clear();
        // initial panel: ENV 1-3 (one card with tabs), LFO 1-3 (one card with tabs), MACRO 1
        modules = { mod::moduleCode (mod::env, 0), mod::moduleCode (mod::env, 1), mod::moduleCode (mod::env, 2),
                    mod::moduleCode (mod::lfo, 0), mod::moduleCode (mod::lfo, 1), mod::moduleCode (mod::lfo, 2),
                    mod::moduleCode (mod::macro, 0) };
        for (int type : { (int) mod::env, (int) mod::lfo })
        {
            Group g;
            g.members = { mod::moduleCode (type, 0), mod::moduleCode (type, 1), mod::moduleCode (type, 2) };
            g.active = g.members.front();
            groups.push_back (g);
        }
        changed();
    }

    int find (int source, int dest) const noexcept
    {
        for (int i = 0; i < state.n; ++i)
            if (state.con[(size_t) i].source == source && state.con[(size_t) i].dest == dest) return i;
        return -1;
    }

    template <typename Pred>
    void eraseIf (Pred pred)
    {
        int w = 0;
        for (int i = 0; i < state.n; ++i)
            if (! pred (state.con[(size_t) i])) state.con[(size_t) w++] = state.con[(size_t) i];
        state.n = w;
    }

    static void split (const juce::String& id, juce::String& base, int& slot)
    {
        const int u = id.lastIndexOfChar ('_');
        base = u < 0 ? id : id.substring (0, u);
        slot = u < 0 ? 0 : id.substring (u + 1).getIntValue() - 1;
    }
    static juce::String withSlot (const juce::String& base, int slot) { return slot <= 0 ? base : base + "_" + juce::String (slot + 1); }
    template <typename List>
    static bool contains (const List& ids, const juce::String& base)
    {
        for (const char* s : ids) if (base == s) return true;
        return false;
    }

    juce::StringArray moduleParamIds (int code) const
    {
        const auto i = juce::String (mod::indexOf (code));
        if (mod::typeOf (code) == mod::lfo) return { "lfoRate" + i, "lfoPhase" + i, "lfoRise" + i, "lfoMode" + i };
        if (mod::typeOf (code) == mod::env) return { "envA" + i, "envD" + i, "envS" + i, "envR" + i, "envMode" + i, "envLen" + i };
        juce::StringArray s;
        for (int k = 0; k < mod::kMacrosPerBank; ++k) s.add ("macro" + juce::String (mod::indexOf (code) * mod::kMacrosPerBank + k));
        return s;
    }

    void setNorm (const juce::String& id, float v)
    {
        auto* p = params[(size_t) index.at (id)]->param;
        p->beginChangeGesture();
        p->setValueNotifyingHost (v);
        p->endChangeGesture();
    }

    // ---- group helpers (lock held) ----
    int findGroup (int code) const
    {
        for (int g = 0; g < (int) groups.size(); ++g)
            if (std::find (groups[(size_t) g].members.begin(), groups[(size_t) g].members.end(), code) != groups[(size_t) g].members.end()) return g;
        return -1;
    }
    int indexOfModule (int code) const
    {
        const auto it = std::find (modules.begin(), modules.end(), code);
        return it == modules.end() ? -1 : (int) (it - modules.begin());
    }
    // first place and length of the card block (a group, or one module) that holds modules[i]
    void blockAt (int i, int& begin, int& count) const
    {
        begin = i; count = 1;
        const int g = findGroup (modules[(size_t) i]);
        if (g < 0) return;
        const auto& m = groups[(size_t) g].members;
        count = (int) m.size();
        for (int k = 0; k < (int) modules.size(); ++k)
            if (std::find (m.begin(), m.end(), modules[(size_t) k]) != m.end()) { begin = k; break; }
    }
    void leaveGroup (int code)
    {
        const int g = findGroup (code);
        if (g < 0) return;
        auto& m = groups[(size_t) g].members;
        m.erase (std::remove (m.begin(), m.end(), code), m.end());
        if (m.size() < 2) { groups.erase (groups.begin() + g); return; }
        if (groups[(size_t) g].active == code) groups[(size_t) g].active = m.front();
    }

    void resetModuleParams (int code)
    {
        for (const auto& id : moduleParamIds (code))
            setNorm (id, params[(size_t) index.at (id)]->param->getDefaultValue());
    }

    void placeAfter (int code, int other)
    {
        const juce::SpinLock::ScopedLockType l (lock);
        const auto a = std::find (modules.begin(), modules.end(), code);
        if (a == modules.end()) return;
        modules.erase (a);
        const int oi = indexOfModule (other);
        if (oi < 0) modules.push_back (code);
        else
        {
            int bb = 0, bn = 1;
            blockAt (oi, bb, bn);
            modules.insert (modules.begin() + bb + bn, code);     // behind the whole group of "other"
        }
        changed();
    }

    // writes the clipboard (settings and LFO shape) into an existing module of the copied type
    void writeClip (int code)
    {
        const auto ids = moduleParamIds (code);
        for (int i = 0; i < ids.size() && i < (int) clipValues.size(); ++i) setNorm (ids[i], clipValues[(size_t) i]);
        if (clipType == mod::lfo) setCurve (mod::indexOf (code), clipCurve);
        if (clipType == mod::env) setEnvCurve (mod::indexOf (code), clipCurve);
        const juce::SpinLock::ScopedLockType l (lock);
        changed();
    }

    // clipboard (message thread)
    int clipType = -1;
    std::vector<float> clipValues;
    LfoCurve clipCurve;

    juce::AudioProcessorValueTreeState& apvts;
    std::vector<std::unique_ptr<ModParam>> params;
    std::unordered_map<juce::String, int> index;

    mutable juce::SpinLock lock;
    State state;                          // guarded by lock
    std::vector<int> modules;             // guarded by lock
    struct Group { std::vector<int> members; int active = -1; };
    std::vector<Group> groups;            // guarded by lock. The members of a group are neighbours in "modules"
    std::atomic<std::uint32_t> version { 1 }, revision { 1 };

    // audio thread
    State audio;
    std::uint32_t seen = 0;
    double sr = 44100.0;
    std::bitset<128> held;
    std::array<Env, mod::kEnvs> envs;
    std::array<double, mod::kLfos> lfoPos {}, sinceNote {};
    std::array<std::atomic<float>, mod::kLfos> uiLfoPos {};
    std::array<std::atomic<float>, mod::kEnvs> uiEnvPos {};
    double syncTime = 0.0;                // song position in seconds (the host's while it plays)
    bool wasPlaying = false, resyncLfo = false;
    std::array<std::atomic<float>, mod::kSources> uiValue {};

    const ModParam* lfoRate[mod::kLfos] {}, *lfoPhase[mod::kLfos] {}, *lfoRise[mod::kLfos] {}, *lfoMode[mod::kLfos] {};
    const ModParam* envA[mod::kEnvs] {}, *envD[mod::kEnvs] {}, *envS[mod::kEnvs] {}, *envR[mod::kEnvs] {}, *envMode[mod::kEnvs] {}, *envLen[mod::kEnvs] {};
    const ModParam* macros[mod::kBanks * mod::kMacrosPerBank] {};
};
}
