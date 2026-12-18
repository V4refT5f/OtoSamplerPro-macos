// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "Common.h"

namespace oto
{
// UI preferences shared by every instance and every project.
// Stored in the user's application data folder (Windows: %APPDATA%\\OtoSamplerPro\\OtoSamplerPro.settings, macOS: ~/Library/Application Support/OtoSamplerPro/OtoSamplerPro.settings).
struct UiSettings
{
    bool  dark = false;
    float hue = -1.f;          // -1 = default accent, otherwise 0..1
    bool  animations = true;
    int   width = 1260, height = 809;   // editor size (the height follows from the fixed aspect ratio)
    bool  keyboard = false;             // height was saved with the keyboard shown (written by older versions only)
    bool  keyboardKnown = false;        // true when the settings file has the keyboard entry
    bool  spectrogram = false;          // the sample view shows the Spectrogram instead of the Waveform
};

inline juce::PropertiesFile::Options uiSettingsOptions()
{
    juce::PropertiesFile::Options o;
    o.applicationName = "OtoSamplerPro";
    o.filenameSuffix = ".settings";
    o.folderName = "OtoSamplerPro";
    o.osxLibrarySubFolder = "Application Support";
    o.commonToAllUsers = false;
    o.storageFormat = juce::PropertiesFile::storeAsXML;
    return o;
}

inline UiSettings loadUiSettings()
{
    UiSettings s;
    s.dark = juce::Desktop::getInstance().isDarkModeActive();   // first launch: follow the system
    juce::PropertiesFile pf (uiSettingsOptions());
    if (pf.containsKey ("dark"))       s.dark = pf.getBoolValue ("dark", s.dark);
    if (pf.containsKey ("accentHue"))  s.hue = (float) pf.getDoubleValue ("accentHue", -1.0);
    if (pf.containsKey ("animations")) s.animations = pf.getBoolValue ("animations", true);
    s.width  = juce::jlimit (720, 3840, pf.getIntValue ("editorWidthV2", s.width));
    s.height = juce::jlimit (360, 4320, pf.getIntValue ("editorHeightV2", s.height));
    s.keyboardKnown = pf.containsKey ("keyboard");
    if (s.keyboardKnown) s.keyboard = pf.getBoolValue ("keyboard", false);
    s.spectrogram = pf.getBoolValue ("spectrogram", false);
    return s;
}

// Only the sample view (Waveform / Spectrogram): written at once when the switch is used
inline void saveSpectrogramSetting (bool on)
{
    juce::PropertiesFile pf (uiSettingsOptions());
    pf.setValue ("spectrogram", on);
    pf.saveIfNeeded();
}

inline void saveUiSettings (const UiSettings& s)
{
    juce::PropertiesFile pf (uiSettingsOptions());
    pf.setValue ("dark", s.dark);
    pf.setValue ("accentHue", (double) s.hue);
    pf.setValue ("animations", s.animations);
    pf.setValue ("editorWidthV2", s.width);
    pf.setValue ("editorHeightV2", s.height);
    pf.setValue ("keyboard", s.keyboard);
    pf.setValue ("spectrogram", s.spectrogram);
    pf.saveIfNeeded();
}
}
