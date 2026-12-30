// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "Theme.h"
#include "../Mod/ModMatrix.h"
#include <algorithm>
#include <functional>
#include <vector>

namespace oto::ui
{
inline constexpr const char* kDragPrefix = "mod:";     // drag description: "mod:<source index>"
inline constexpr const char* kGroupPrefix = "grp:";    // drag description of a card dragged onto another card of the same type: "grp:<module code>"

inline juce::Colour sourceColour (int source)
{
    if (source < oto::mod::kEnvSrc)   return pal().primary;
    if (source < oto::mod::kMacroSrc) return pal().tertiary;
    return isDark() ? juce::Colour (0xffe8c46a) : juce::Colour (0xff9a6b00);
}

// Implemented by the editor: gives knobs and modulator cards access to the matrix and the popup menus
struct ModHost
{
    virtual ~ModHost() = default;
    virtual oto::ModMatrix& mods() = 0;
    virtual void showModMenu (int source, const juce::String& paramId, juce::Component& from, juce::Point<int>) = 0;
    // context menu of a value box (the box keeps the keyboard focus while the menu is open)
    virtual void showTextMenu (juce::TextEditor& box, juce::Point<int>) = 0;
    virtual bool textMenuKey (const juce::KeyPress&) = 0;
    virtual void hideTextMenu() = 0;
    virtual void showModuleAddMenu (juce::Component& from, juce::Point<int>) = 0;
    virtual void showModuleMenu (int code, juce::Component& from, juce::Point<int>) = 0;
    virtual void showCurveMenu (int code, juce::Component& from, juce::Point<int>) = 0;
    virtual void openCurveEditor (int code) = 0;
    virtual void modsChanged() = 0;
    virtual void removeModule (int code) = 0;
    virtual void moduleActivated (int code) = 0;     // a tab was clicked or a card was grouped: the module becomes the selected one
};

// Drop-in replacement of juce::ParameterAttachment for the graphs of the effects. While the parameter is modulated, the callback
// receives the modulated value (what the DSP uses) instead of the knob position, so the graph moves with the LFO / envelope.
// LiveAtt::pollAll() is called by the editor timer.
class LiveAtt : public juce::ParameterAttachment
{
public:
    LiveAtt (juce::RangedAudioParameter& p, std::function<void (float)> cb, juce::UndoManager* um = nullptr)
        : juce::ParameterAttachment (p, [this] (float raw) { onRaw (raw); }, um),
          callback (std::move (cb)), param (p), mp (oto::findModParam (&p))
    {
        all().push_back (this);
    }
    ~LiveAtt()
    {
        auto& a = all();
        a.erase (std::remove (a.begin(), a.end(), this), a.end());
    }
    LiveAtt (const LiveAtt&) = delete;
    LiveAtt& operator= (const LiveAtt&) = delete;

    // while the user edits the parameter the graph follows the knob, not the modulation
    void beginGesture() { dragging = true; juce::ParameterAttachment::beginGesture(); }
    void endGesture() { juce::ParameterAttachment::endGesture(); dragging = false; }

    static void pollAll()
    {
        auto& a = all();
        for (size_t i = 0; i < a.size(); ++i) a[i]->poll();
    }

private:
    static std::vector<LiveAtt*>& all() { static std::vector<LiveAtt*> v; return v; }

    void onRaw (float raw)
    {
        if (mp != nullptr && ! dragging && mp->modulated.load (std::memory_order_acquire)) callback (mp->load());
        else                                                                               callback (raw);
    }
    void poll()
    {
        if (mp == nullptr || dragging) return;
        if (mp->modulated.load (std::memory_order_acquire))
        {
            const float v = mp->value.load (std::memory_order_relaxed);
            if (v != last || ! wasMod) { last = v; wasMod = true; callback (v); }
        }
        else if (wasMod)
        {
            wasMod = false;
            callback (param.convertFrom0to1 (param.getValue()));
        }
    }

    std::function<void (float)> callback;
    juce::RangedAudioParameter& param;
    const oto::ModParam* mp;
    float last = 0.f;
    bool wasMod = false, dragging = false;
};

// Starts a drag of a whole card that can be dropped on another card of the same type (they become one group with tabs)
inline void startGroupDrag (juce::Component& from, int code)
{
    auto* dc = juce::DragAndDropContainer::findParentDragContainerFor (&from);
    if (dc == nullptr || dc->isDragAndDropActive()) return;
    const bool isEnv = oto::mod::typeOf (code) == oto::mod::env;
    const auto label = juce::String (isEnv ? "ENV " : "LFO ") + juce::String (oto::mod::indexOf (code) + 1);
    juce::Image img (juce::Image::ARGB, 72, 26, true);
    {
        juce::Graphics g (img);
        g.setColour (sourceColour (isEnv ? oto::mod::kEnvSrc : oto::mod::kLfoSrc));
        g.fillRoundedRectangle (img.getBounds().toFloat(), 13.f);
        g.setColour (pal().bg);
        g.setFont (font (12.5f, true));
        g.drawText (label, img.getBounds(), juce::Justification::centred);
    }
    dc->startDragging (juce::String (kGroupPrefix) + juce::String (code), &from, juce::ScaledImage (img), true);
}

// Starts a drag that can be dropped on a knob
inline void startSourceDrag (juce::Component& from, int source)
{
    auto* dc = juce::DragAndDropContainer::findParentDragContainerFor (&from);
    if (dc == nullptr || dc->isDragAndDropActive()) return;
    juce::Image img (juce::Image::ARGB, 48, 24, true);
    {
        juce::Graphics g (img);
        g.setColour (sourceColour (source));
        g.fillRoundedRectangle (img.getBounds().toFloat(), 12.f);
        g.setColour (pal().bg);
        g.setFont (font (12.f, true));
        g.drawText (oto::mod::sourceName (source), img.getBounds(), juce::Justification::centred);
    }
    dc->startDragging (juce::String (kDragPrefix) + juce::String (source), &from, juce::ScaledImage (img), true);
}
}
