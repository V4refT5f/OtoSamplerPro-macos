// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "PluginProcessor.h"
#include "Settings.h"
#include "UI/Widgets.h"
#include "UI/OscBar.h"
#include "UI/OscMenu.h"
#include "UI/OscPage.h"
#include "UI/Panels.h"
#include "UI/FxPage.h"
#include "UI/WsEditor.h"
#include "UI/VirtualKeyboard.h"
#include "UI/ModPanel.h"
#include "UI/EditPage.h"

class OtoEditor : public juce::AudioProcessorEditor,
                  public juce::FileDragAndDropTarget,
                  public juce::DragAndDropContainer,
                  public oto::ui::ModHost,
                  private juce::Timer
{
public:
    explicit OtoEditor (OtoProcessor&);
    ~OtoEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;   // FX page: the wheel scrolls the rack from anywhere

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;

    // ---- modulation (ModHost) ----
    oto::ModMatrix& mods() override { return proc.mods; }
    void showModMenu (int source, const juce::String& paramId, juce::Component& from, juce::Point<int> pos) override;
    void showTextMenu (juce::TextEditor& box, juce::Point<int> pos) override;
    bool textMenuKey (const juce::KeyPress&) override;
    void hideTextMenu() override;
    void showEditMenu (juce::Component& from, juce::Point<int> pos, bool pitch, bool selection);   // curve menu of the sample editor
    void showModuleAddMenu (juce::Component& from, juce::Point<int> pos) override;
    void showModuleMenu (int code, juce::Component& from, juce::Point<int> pos) override;
    void showCurveMenu (int code, juce::Component& from, juce::Point<int> pos) override;
    void openCurveEditor (int code) override;
    void modsChanged() override;
    void removeModule (int code) override;
    void moduleActivated (int code) override { selectModule (code, true); }

    // modulator selection: kNoPanel = shortcuts act on the OSC / insert, kPanel = panel clicked, no card selected
    static constexpr int kNoPanel = -1, kPanel = -2;
    int selectedModule = kNoPanel;
    void selectModule (int code, bool scroll = false);
    void pasteModule();

private:
    static constexpr int kMainW = 1260, kBaseW = kMainW + oto::ui::ModPanel::kWidth, kWaveExtra = 308, kBaseH = 580 + oto::ui::kBarH + kWaveExtra;   // the base form has a tall waveform area; with the keyboard shown the height is 1048, which the default modulator panel (ENV x3, LFO x3, MACRO) needs
    static constexpr int kMinW = 900, kMaxW = 3840;
    static constexpr int kKbH = 108, kKbGap = 8;          // virtual keyboard height and the gap above it
    int baseH() const noexcept { return kBaseH + (kbVisible ? kKbH + kKbGap : 0); }

    // All widgets live on a canvas that is scaled to fit the window; extra height goes to the waveform,
    // extra width is shared by the cards.
    struct Canvas : public juce::Component
    {
        std::function<void (juce::Graphics&)> onPaint;
        void paint (juce::Graphics& g) override { if (onPaint) onPaint (g); }
    };
    struct GripLookAndFeel : public juce::LookAndFeel_V4
    {
        void drawCornerResizer (juce::Graphics& g, int w, int h, bool over, bool dragging) override
        {
            const auto& P = oto::ui::pal();
            g.setColour (P.onSurfaceVariant.withAlpha (dragging ? 0.95f : (over ? 0.8f : 0.5f)));
            for (int i = 0; i < 3; ++i)
            {
                const float o = 5.f + 5.f * (float) i;
                g.drawLine ((float) w - o, (float) h - 2.f, (float) w - 2.f, (float) h - o, 2.f);
            }
        }
    };

    void layoutCanvas (int W, int H);
    void paintCanvas (juce::Graphics&);
    void timerCallback() override;
    void selectOsc (int index);
    void doAdd();
    bool oscIsOn (int index) const;
    void toggleOscOn (int index);
    void showOscMenu (int index, juce::Point<int> posInBar);
    void showWsMenu (juce::Point<int> posInCanvas);
    void openWsEditor (int slot);
    void showFxAddMenu (juce::Point<int> posInCanvas);
    void showFxChipMenu (int index, juce::Point<int> posInCanvas);
    void showPlayheadMenu (int index, juce::Point<int> posInCanvas, float norm, int hit, bool canAdd, bool canDelete);
    void pollShortcuts();
    void copyCurrent();
    void pasteCurrent();
    void duplicateCurrent();
    void deleteCurrent();
    void flashStatus (const juce::String&);
    void finishFade();
    void stepFade();
    void toggleTheme();
    void toggleKeyboard();
    void togglePanel();
    void setMode (bool fx);   // false = Main (OSC pages), true = FX page
    void openEdit (int osc);  // full screen sample editor (Edit button of the waveform)
    void onEditClosed();
    void saveUi();
    juce::RangedAudioParameter& P (const char* id) { return *proc.apvts.getParameter (id); }

    OtoProcessor& proc;
    std::uint32_t lastModVersion = 0, lastModRevision = 0;
    int mainW = kMainW;                      // canvas width left of the modulator panel
    int ctxModSource = 0, ctxModule = 0, ctxCurve = 0;
    juce::String ctxModParam;
    Canvas canvas;
    GripLookAndFeel gripLnf;
    juce::ComponentBoundsConstrainer constrainer;

    std::array<std::unique_ptr<oto::ui::OscPage>, oto::kMaxOsc> pages;
    oto::ui::OscBar bar;
    oto::ui::OscMenu menu;
    juce::Component::SafePointer<juce::TextEditor> ctxText;   // value box of the text menu
    int ctxFx = 0;                               // effect insert of the chip menu
    int ctxOsc = 0, ctxHit = -1;                 // right-click on the waveform (Slicer): OSC, Playhead under the pointer
    float ctxNorm = 0.f;                         // ... and the position in the sample
    juce::uint32 menuShownMs = 0;                // when the menu was opened by a right-click on the waveform
    oto::ui::PillButton openBtn { "Open Sample" };
    oto::ui::ThemeButton themeBtn;
    oto::ui::ThemeButton optionsBtn { oto::ui::ThemeButton::Icon::Options };
    oto::ui::ThemeButton kbBtn { oto::ui::ThemeButton::Icon::Keyboard };
    oto::ui::VirtualKeyboard keyboard;
    oto::ui::FxPage fxPage;
    oto::ui::WsOverlay wsOverlay;                // big Wave Shaper editor (blurs everything behind it)
    oto::ui::ModeSwitch modeSwitch { juce::StringArray { "Main", "FX" } };
    oto::ui::OptionsPanel panel;
    oto::ui::ModPanel modPanel;
    oto::ui::CurveOverlay curveOverlay;
    oto::ui::EditPage editPage;                  // full screen sample editor, covers everything below the header

    int selected = 0, lastCount = -1;
    std::array<bool, oto::kMaxOsc> lastOn { true, true, true };   // OSC power states last shown
    int startW = kBaseW, startH = kBaseH;
    bool fxMode = false;      // the FX page is shown instead of the OSC pages
    bool kbVisible = true;    // the virtual keyboard is shown at start
    juce::String shownName;
    juce::String status;                    // short message shown on the right side of the OSC bar
    juce::uint32 statusUntil = 0;
    // Keyboard shortcuts are read from the real key state as well (hosts often do not deliver key events to a plugin window)
    struct KeyWatch { int key = 0; bool down = false, pending = false; juce::uint32 edgeAt = 0; };
    std::array<KeyWatch, 4> watch;
    juce::uint32 keyHandledAt = 0;
    bool undoDown = false, redoDown = false, undoPend = false, redoPend = false;   // Ctrl+Z / Ctrl+Y of the sample editor (see pollShortcuts)
    juce::uint32 undoEdge = 0, redoEdge = 0;
    int heldIdx = -1;                       // shortcut whose key is still held down (blocks key repeat)
    int fadeFrom = -1;                      // page that is fading out while another one fades in
    float fadeT = 1.f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OtoEditor)
};
