// SPDX-License-Identifier: AGPL-3.0-only
#include "PluginEditor.h"
#include "Media/VideoAudio.h"

using namespace oto;
using namespace oto::ui;

OtoEditor::OtoEditor (OtoProcessor& p)
    : AudioProcessorEditor (&p), proc (p), keyboard (p.keyboardState), fxPage (p), modPanel (p), curveOverlay (p.mods), editPage (p)
{
    {
        const auto ui = oto::loadUiSettings();
        oto::ui::isDark() = ui.dark;
        oto::ui::accentHue() = ui.hue;
        oto::ui::animationsEnabled() = ui.animations;
        oto::ui::spectrogramView() = ui.spectrogram;
        // The editor always starts in the same form: keyboard shown, modulator panel on the right.
        // Only the width is remembered, the height follows from the fixed aspect ratio.
        startW = juce::jlimit (kMinW, kMaxW, ui.width);
        startH = (int) std::lround ((double) startW * (double) baseH() / (double) kBaseW);
    }

    setWantsKeyboardFocus (true);
    addAndMakeVisible (canvas);
    canvas.onPaint = [this] (juce::Graphics& g) { paintCanvas (g); };

    for (int i = 0; i < kMaxOsc; ++i)
    {
        pages[(size_t) i] = std::make_unique<OscPage> (proc, i);
        canvas.addChildComponent (*pages[(size_t) i]);
        pages[(size_t) i]->onEdit = [this, i] { openEdit (i); };
        pages[(size_t) i]->onWaveContext = [this, i] (juce::Point<int> p, float norm, int hit, bool canAdd, bool canDelete)
        {
            showPlayheadMenu (i, canvas.getLocalPoint (pages[(size_t) i].get(), p), norm, hit, canAdd, canDelete);
        };
    }
    canvas.addChildComponent (fxPage);
    fxPage.onWsContext = [this] (juce::Point<int> p) { showWsMenu (canvas.getLocalPoint (&fxPage, p)); };
    fxPage.onWsEdit = [this] (int slot) { openWsEditor (slot); };
    wsOverlay.onContext = [this] (juce::Point<int> p) { showWsMenu (canvas.getLocalPoint (&wsOverlay, p)); };
    editPage.onClosed = [this] { onEditClosed(); };
    editPage.onCurveMenu = [this] (juce::Component& from, juce::Point<int> pos, bool pitch, bool selection) { showEditMenu (from, pos, pitch, selection); };
    wsOverlay.onClosed = [this] { grabKeyboardFocus(); };
    curveOverlay.onClosed = [this] { grabKeyboardFocus(); };
    fxPage.onAddMenu = [this] (juce::Point<int> p) { showFxAddMenu (canvas.getLocalPoint (&fxPage, p)); };
    fxPage.onChipMenu = [this] (int i, juce::Point<int> p) { showFxChipMenu (i, canvas.getLocalPoint (&fxPage, p)); };

    for (juce::Component* c : std::initializer_list<juce::Component*> {
             &bar, &openBtn, &optionsBtn, &themeBtn, &kbBtn, &keyboard, &modeSwitch })
        canvas.addAndMakeVisible (c);
    canvas.addAndMakeVisible (modPanel);
    canvas.addChildComponent (editPage);      // above the pages, the modulator panel and the keyboard; below the other overlays and the menus
    canvas.addChildComponent (curveOverlay);
    canvas.addChildComponent (wsOverlay);     // above the pages, below the options panel and the menus
    canvas.addChildComponent (panel);
    canvas.addChildComponent (menu);

    panel.onHue = [this] (float h) { oto::ui::accentHue() = h; saveUi(); repaint(); };
    panel.onDark = [this] (bool d) { oto::ui::isDark() = d; saveUi(); repaint(); };
    panel.onAnim = [this] (bool a) { oto::ui::animationsEnabled() = a; saveUi(); repaint(); };
    panel.sync();
    panel.onClose = [this] { panel.setVisible (false); };
    optionsBtn.onClick = [this] { togglePanel(); };
    juce::Desktop::getInstance().addGlobalMouseListener (this);

    bar.onSelect = [this] (int i) { menu.hide(); selectOsc (i); };
    bar.onContext = [this] (int i, juce::Point<int> p) { showOscMenu (i, p); };
    bar.onAdd = [this] { menu.hide(); doAdd(); };
    menu.onPick = [this] (int id)
    {
        enum { kCopy = 1, kPaste, kDuplicate, kDelete, kToggle, kAddPh = 10, kDelPh, kAutoPh, kResetPh, kWsBase = 20, kFxAddBase = 40, kFxLeft = 60, kFxRight, kFxRemove, kFxCopy, kFxPaste, kFxDuplicate };
        if (id >= 300 && id < 310)      // context menu of a value box
        {
            if (auto* box = dynamic_cast<oto::ui::ValueBox*> (ctxText.getComponent()))
            {
                box->newTransaction();
                switch (id - 300)
                {
                    case 0: box->cutToClipboard();      break;
                    case 1: box->copyToClipboard();     break;
                    case 2: box->pasteFromClipboard();  break;
                    case 3: box->insertTextAtCaret ({}); break;
                    case 4: box->selectAll();           break;
                    case 5: box->undo();                break;
                    default: box->redo();               break;
                }
            }
            return;
        }
        if (id >= 200 && id < 210)      // curve menu of the sample editor: Flatten / Smooth / Snap / Reset
        {
            editPage.runCurveOp (id - 200);
            grabKeyboardFocus();
            return;
        }
        if (id >= 100)
        {
            auto& m = proc.mods;
            if (id < 103)       { const int made = m.addModule (id - 100); if (made >= 0) selectModule (made, true); }
            else if (id == 110) { selectModule (ctxModule); duplicateCurrent(); }
            else if (id == 114) { selectModule (ctxModule); copyCurrent(); }
            else if (id == 115) { selectModule (ctxModule); pasteModule(); }
            else if (id == 111) m.moveModule (ctxModule, -1);
            else if (id == 112) m.moveModule (ctxModule, 1);
            else if (id == 113) removeModule (ctxModule);
            else if (id == 116) m.ungroupModule (ctxModule);
            else if (id == 120) m.toggleBipolar (ctxModSource, ctxModParam);
            else if (id == 121) m.setDepth (ctxModSource, ctxModParam, 0.3f);
            else if (id == 122) m.disconnect (ctxModSource, ctxModParam);
            else if (id > 130 && id <= 136) { auto c = m.getModuleCurve (ctxCurve); c.preset (id - 130); m.setModuleCurve (ctxCurve, c); }
            modsChanged();
            grabKeyboardFocus();
            return;
        }
        if (id > kFxAddBase && id < kFxAddBase + oto::fxkind::count) { fxPage.addFx (id - kFxAddBase); grabKeyboardFocus(); return; }
        if (id == kFxLeft)   { fxPage.moveFx (ctxFx, ctxFx - 1); grabKeyboardFocus(); return; }
        if (id == kFxRight)  { fxPage.moveFx (ctxFx, ctxFx + 1); grabKeyboardFocus(); return; }
        if (id == kFxRemove) { fxPage.removeFx (ctxFx); grabKeyboardFocus(); return; }
        if (id == kFxCopy)      { copyCurrent();      grabKeyboardFocus(); return; }
        if (id == kFxPaste)     { pasteCurrent();     grabKeyboardFocus(); return; }
        if (id == kFxDuplicate) { duplicateCurrent(); grabKeyboardFocus(); return; }
        if (id > kWsBase && id <= kWsBase + 6) { if (wsOverlay.isOpen()) wsOverlay.applyPreset (id - kWsBase); else fxPage.applyWsPreset (id - kWsBase); grabKeyboardFocus(); return; }
        switch (id)
        {
            case kAddPh:     pages[(size_t) ctxOsc]->addPlayheadAt (ctxNorm); break;
            case kDelPh:     pages[(size_t) ctxOsc]->deletePlayheadAt (ctxHit); break;
            case kAutoPh:    proc.autoSlice (ctxOsc); break;
            case kResetPh:   proc.setSlices (ctxOsc, {}); break;      // remove every Playhead
            case kToggle:    toggleOscOn (selected); break;
            case kCopy:      copyCurrent();      break;
            case kPaste:     pasteCurrent();     break;
            case kDuplicate: duplicateCurrent(); break;
            case kDelete:    deleteCurrent();    break;
            default: break;
        }
        grabKeyboardFocus();
    };
    watch[0].key = 'C'; watch[1].key = 'V'; watch[2].key = 'D'; watch[3].key = juce::KeyPress::deleteKey;

    modeSwitch.onChange = [this] (int i) { setMode (i == 1); };
    openBtn.onClick = [this] { pages[(size_t) selected]->openFileChooser(); };
    themeBtn.onClick = [this] { toggleTheme(); };
    kbBtn.onClick = [this] { toggleKeyboard(); };
    kbBtn.setActive (kbVisible);
    keyboard.setVisible (kbVisible);

    for (int i = 0; i < kMaxOsc; ++i) { lastOn[(size_t) i] = oscIsOn (i); bar.setOn (i, lastOn[(size_t) i]); }
    lastCount = proc.getOscCount();
    selectOsc (0);

    setLookAndFeel (&gripLnf);
    constrainer.setMinimumSize (kMinW, (int) std::lround ((double) kMinW * (double) baseH() / (double) kBaseW));
    constrainer.setMaximumSize (kMaxW, 4320);
    constrainer.setFixedAspectRatio ((double) kBaseW / (double) baseH());   // the layout keeps its form at every size
    setConstrainer (&constrainer);
    setResizable (true, true);             // drag the bottom-right corner to resize
    setSize (startW, startH);
    lastModVersion = proc.mods.getEditVersion();
    startTimerHz (60);
}

OtoEditor::~OtoEditor()
{
    juce::Desktop::getInstance().removeGlobalMouseListener (this);
    stopTimer();
    saveUi();                              // remembers the window size
    setLookAndFeel (nullptr);
    setConstrainer (nullptr);
}

void OtoEditor::saveUi()
{
    oto::saveUiSettings ({ oto::ui::isDark(), oto::ui::accentHue(), oto::ui::animationsEnabled(), getWidth(), getHeight(), kbVisible, true, oto::ui::spectrogramView() });
}

void OtoEditor::togglePanel()
{
    if (panel.isVisible()) { panel.setVisible (false); return; }
    panel.setTopLeftPosition (canvas.getWidth() - 16 - panel.getWidth(), 60);
    panel.setVisible (true);
    panel.toFront (true);
}

void OtoEditor::mouseDown (const juce::MouseEvent& e)
{
    // clicking anywhere in the editor (except in a text box) gives it the keyboard focus, so the shortcuts work
    // A knob opens its value box in its own mouseDown, which runs before this listener: do not take the focus back from it
    auto* typing = dynamic_cast<juce::TextEditor*> (juce::Component::getCurrentlyFocusedComponent());
    const bool boxOfClicked = typing != nullptr && typing->getParentComponent() == e.eventComponent;

    const bool textMenuClick = e.eventComponent == &menu && menu.isForTextBox();   // the value box keeps the focus
    if (! boxOfClicked && ! textMenuClick && isParentOf (e.eventComponent) && dynamic_cast<juce::TextEditor*> (e.eventComponent) == nullptr)
        if (! hasKeyboardFocus (false)) grabKeyboardFocus();

    const bool openedByThisClick = e.mods.isPopupMenu() && juce::Time::getMillisecondCounter() - menuShownMs < 150;
    if (menu.isVisible() && ! openedByThisClick && e.eventComponent != &menu && ! menu.isParentOf (e.eventComponent) && e.eventComponent != &bar)
        menu.hide();

    // a click on a modulator card selects it; a click outside the panel hands the shortcuts back
    if (auto* ec = e.eventComponent; ! curveOverlay.isVisible() && ec != &menu && ! menu.isParentOf (ec) && isParentOf (ec))
    {
        auto* card = dynamic_cast<oto::ui::ModCard*> (ec);
        if (card == nullptr) card = ec->findParentComponentOfClass<oto::ui::ModCard>();
        if (card != nullptr)                                        selectModule (card->code);
        else if (ec == &modPanel || modPanel.isParentOf (ec))       selectModule (kPanel);
        else                                                        selectModule (kNoPanel);
    }

    if (! panel.isVisible()) return;
    auto* c = e.eventComponent;
    if (c == &panel || panel.isParentOf (c) || c == &optionsBtn) return;
    panel.setVisible (false);
}

// ======================= modulation =======================
static juce::String shortcutKey (const char* letter)
{
   #if JUCE_MAC
    return juce::String ("Cmd+") + letter;
   #else
    return juce::String ("Ctrl+") + letter;
   #endif
}

void OtoEditor::modsChanged()
{
    std::function<void (juce::Component&)> walk = [&walk] (juce::Component& c)
    {
        if (auto* k = dynamic_cast<oto::ui::Knob*> (&c)) k->refreshMod();
        for (auto* child : c.getChildren()) walk (*child);
    };
    walk (canvas);
    modPanel.tick();
}

void OtoEditor::selectModule (int code, bool scroll)
{
    selectedModule = code;
    modPanel.select (code, scroll);
}

void OtoEditor::pasteModule()
{
    const int made = proc.mods.pasteModule (selectedModule);
    if (made == -1)      flashStatus ("Nothing to paste");
    else if (made == -2) flashStatus ("No free modulator of this type");
    else                 { selectModule (made, true); modsChanged(); }
}

void OtoEditor::removeModule (int code)
{
    // deferred: the card whose close button was clicked is deleted by this
    juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<OtoEditor> (this), code]
    {
        if (safe == nullptr) return;
        safe->curveOverlay.close();
        // after the removal the card above gets selected (the next one when the first card was removed, the panel when none is left)
        const auto before = safe->proc.mods.getModules();
        const auto it = std::find (before.begin(), before.end(), code);
        int next = kPanel;
        if (it != before.end())
        {
            if (it != before.begin())          next = *(it - 1);
            else if (before.size() > 1)        next = *(it + 1);
        }
        safe->proc.mods.removeModule (code);
        safe->modsChanged();
        safe->selectModule (next, true);
    });
}

void OtoEditor::showModMenu (int source, const juce::String& paramId, juce::Component& from, juce::Point<int> pos)
{
    ctxModSource = source; ctxModParam = paramId;
    menuShownMs = juce::Time::getMillisecondCounter();
    bool bipolar = false;
    oto::ModConnection con[4];
    const int n = proc.mods.connectionsFor (paramId, con, 4);
    for (int i = 0; i < n; ++i) if (con[i].source == source) bipolar = con[i].bipolar;
    using M = oto::ui::OscMenu;
    menu.show (canvas.getLocalBounds(), canvas.getLocalPoint (&from, pos),
               { M::heading (oto::mod::sourceName (source)),
                 M::entry (120, bipolar ? "Set Unipolar" : "Set Bipolar", "", true),
                 M::entry (121, "Reset Amount", "", true),
                 M::divider(),
                 M::entry (122, "Remove", "", true) });
}

// Right click in the value box of a knob: same menu UI as the OSC tabs
void OtoEditor::showTextMenu (juce::TextEditor& box, juce::Point<int> pos)
{
    ctxText = &box;
    menuShownMs = juce::Time::getMillisecondCounter();
    const bool selected = ! box.getHighlightedRegion().isEmpty();
    using M = oto::ui::OscMenu;
    menu.show (canvas.getLocalBounds(), canvas.getLocalPoint (&box, pos),
               { M::entry (300, "Cut", shortcutKey ("X"), selected),
                 M::entry (301, "Copy", shortcutKey ("C"), selected),
                 M::entry (302, "Paste", shortcutKey ("V"), juce::SystemClipboard::getTextFromClipboard().isNotEmpty()),
                 M::entry (303, "Delete", "Del", selected),
                 M::divider(),
                 M::entry (304, "Select All", shortcutKey ("A"), box.getTotalNumChars() > 0),
                 M::divider(),
                 M::entry (305, "Undo", shortcutKey ("Z"), true),
                 M::entry (306, "Redo", shortcutKey ("Y"), true) },
               false);
}

// Up / Down / Return / Escape drive the menu; any other key closes it and is typed as usual
bool OtoEditor::textMenuKey (const juce::KeyPress& k)
{
    if (! menu.isOpen() || ! menu.isForTextBox()) return false;
    if (k == juce::KeyPress::escapeKey || k == juce::KeyPress::upKey || k == juce::KeyPress::downKey
        || k == juce::KeyPress::returnKey)
        return menu.keyPressed (k);
    menu.hide();
    return false;
}

void OtoEditor::hideTextMenu()
{
    if (menu.isForTextBox()) menu.hide();
    ctxText = nullptr;
}

void OtoEditor::showEditMenu (juce::Component& from, juce::Point<int> pos, bool pitch, bool selection)
{
    menuShownMs = juce::Time::getMillisecondCounter();
    using M = oto::ui::OscMenu;
    std::vector<M::Item> list;
    list.push_back (M::heading (selection ? "Selected part" : "Whole curve"));
    list.push_back (M::entry (200, "Flatten", "", true));
    list.push_back (M::entry (201, "Smooth", "", true));
    if (pitch) list.push_back (M::entry (202, "Snap", "", true));
    list.push_back (M::entry (203, "Reset", "", true));
    list.push_back (M::divider());
    list.push_back (M::heading ("Sample"));
    list.push_back (M::entry (204, "Range View", "", true));
    list.push_back (M::entry (205, "Reset Time", "", true));
    menu.show (canvas.getLocalBounds(), canvas.getLocalPoint (&from, pos), std::move (list));
}

void OtoEditor::showModuleAddMenu (juce::Component& from, juce::Point<int> pos)
{
    menuShownMs = juce::Time::getMillisecondCounter();
    const auto list = proc.mods.getModules();
    auto room = [&] (int type)
    {
        int n = 0;
        for (int code : list) if (oto::mod::typeOf (code) == type) ++n;
        return n < oto::mod::maxModules (type);
    };
    using M = oto::ui::OscMenu;
    menu.show (canvas.getLocalBounds(), canvas.getLocalPoint (&from, pos),
               { M::heading ("Modulators"),
                 M::entry (100 + oto::mod::lfo, "LFO", "", room (oto::mod::lfo)),
                 M::entry (100 + oto::mod::env, "Envelope", "", room (oto::mod::env)),
                 M::entry (100 + oto::mod::macro, "Macro", "", room (oto::mod::macro)),
                 M::divider(),
                 M::entry (115, "Paste", shortcutKey ("V"), proc.mods.canPaste()) });
    ctxModule = kPanel;
}

void OtoEditor::showModuleMenu (int code, juce::Component& from, juce::Point<int> pos)
{
    ctxModule = code;
    menuShownMs = juce::Time::getMillisecondCounter();
    const auto list = proc.mods.getModules();
    const int i = (int) (std::find (list.begin(), list.end(), code) - list.begin());
    using M = oto::ui::OscMenu;
    menu.show (canvas.getLocalBounds(), canvas.getLocalPoint (&from, pos),
               { M::entry (114, "Copy", shortcutKey ("C"), true),
                 M::entry (115, "Paste", shortcutKey ("V"), proc.mods.canPaste()),
                 M::entry (110, "Duplicate", shortcutKey ("D"), true),
                 M::entry (116, "Ungroup", "", proc.mods.isGrouped (code)),
                 M::divider(),
                 M::entry (111, "Move Up", "", i > 0),
                 M::entry (112, "Move Down", "", i + 1 < (int) list.size()),
                 M::divider(),
                 M::entry (113, "Remove", "Del", true) });
}

void OtoEditor::showCurveMenu (int code, juce::Component& from, juce::Point<int> pos)
{
    ctxCurve = code;
    menuShownMs = juce::Time::getMillisecondCounter();
    using M = oto::ui::OscMenu;
    menu.show (canvas.getLocalBounds(), canvas.getLocalPoint (&from, pos),
               { M::entry (131, "Triangle", "", true), M::entry (132, "Sine", "", true), M::entry (133, "Saw Up", "", true),
                 M::entry (134, "Saw Down", "", true), M::entry (135, "Square", "", true), M::entry (136, "Flat", "", true) });
}

void OtoEditor::openCurveEditor (int code)
{
    menu.hide();
    panel.setVisible (false);
    if (curveOverlay.isVisible()) return;
    // the canvas is grabbed first (a small picture that is blurred), so everything behind the editor is blurred
    const auto snapshot = canvas.createComponentSnapshot (canvas.getLocalBounds(), true, 0.1f);
    curveOverlay.open (code, snapshot);
    curveOverlay.grabKeyboardFocus();
}

// ======================= OSC tabs and actions =======================
void OtoEditor::finishFade()
{
    if (fadeFrom < 0) return;
    pages[(size_t) fadeFrom]->setVisible (false);
    for (auto& pg : pages) pg->setAlpha (1.f);
    fadeFrom = -1;
    fadeT = 1.f;
}

// Cross-fade between two OSC pages (driven by the editor timer)
void OtoEditor::stepFade()
{
    if (fadeFrom < 0) return;
    fadeT += (1.f / 60.f) / 0.16f;
    if (fadeT >= 1.f) { finishFade(); return; }
    const float e = fadeT * fadeT * (3.f - 2.f * fadeT);   // smoothstep
    pages[(size_t) fadeFrom]->setAlpha (1.f - e);
    pages[(size_t) selected]->setAlpha (e);
}

void OtoEditor::openEdit (int osc)
{
    if (fxMode) return;
    menu.hide();
    panel.setVisible (false);
    bar.setVisible (false);              // the tabs belong to the page that is covered
    selectModule (kNoPanel);
    editPage.open (osc);
    canvas.repaint();
    grabKeyboardFocus();
}

void OtoEditor::onEditClosed()
{
    bar.setVisible (! fxMode);
    canvas.repaint();
    grabKeyboardFocus();
}

void OtoEditor::setMode (bool fx)
{
    if (fx == fxMode) return;
    if (editPage.isOpen()) editPage.close();
    fxMode = fx;
    menu.hide();
    bar.setVisible (! fx);
    openBtn.setVisible (! fx);
    fxPage.setVisible (fx);
    selectOsc (selected);      // shows or hides the OSC pages
    canvas.repaint();
    grabKeyboardFocus();
}

void OtoEditor::selectOsc (int index)
{
    const int count = proc.getOscCount();
    finishFade();
    const int prev = selected;
    selected = juce::jlimit (0, count - 1, index);

    const bool fade = ! fxMode && prev != selected && prev < count && oto::ui::animationsEnabled()
                      && pages[(size_t) prev]->isVisible() && isShowing();
    if (fade)
    {
        fadeFrom = prev;
        fadeT = 0.f;
        pages[(size_t) prev]->setAlpha (1.f);
        pages[(size_t) selected]->setAlpha (0.f);
        pages[(size_t) selected]->setVisible (true);
    }
    else
    {
        for (int i = 0; i < kMaxOsc; ++i)
            pages[(size_t) i]->setVisible (! fxMode && i == selected);
    }
    pages[(size_t) selected]->tick();
    shownName = proc.osc (selected).getSampleName();
    bar.setState (count, selected);
    canvas.repaint();
}

bool OtoEditor::oscIsOn (int index) const
{
    auto* v = proc.apvts.getRawParameterValue (oto::oscParamId (oto::ids::oscOn, juce::jlimit (0, kMaxOsc - 1, index)));
    return v == nullptr || v->load() > 0.5f;
}

// Power button of an OSC tab (also used by the tab menu)
void OtoEditor::toggleOscOn (int index)
{
    if (index < 0 || index >= proc.getOscCount()) return;
    const bool now = ! oscIsOn (index);
    auto& rp = *proc.apvts.getParameter (oto::oscParamId (oto::ids::oscOn, index));
    rp.beginChangeGesture();
    rp.setValueNotifyingHost (now ? 1.f : 0.f);
    rp.endChangeGesture();
    lastOn[(size_t) index] = now;
    bar.setOn (index, now);
    flashStatus ("OSC " + juce::String (index + 1) + (now ? " on" : " off"));
    canvas.repaint (0, 0, canvas.getWidth(), 64);
}

void OtoEditor::doAdd()
{
    const int n = proc.addOsc();
    if (n < 0) return;
    lastCount = proc.getOscCount();
    selectOsc (n);
}

void OtoEditor::flashStatus (const juce::String& text)
{
    status = text;
    statusUntil = juce::Time::getMillisecondCounter() + 1800;
    canvas.repaint (0, 0, canvas.getWidth(), 108);
    juce::Component::SafePointer<OtoEditor> safe (this);
    juce::Timer::callAfterDelay (1900, [safe]
    {
        if (safe != nullptr) safe->canvas.repaint (0, 0, safe->canvas.getWidth(), 108);
    });
}

// ---- actions on the shown OSC (menu and keyboard shortcuts) ----
void OtoEditor::copyCurrent()
{
    if (selectedModule != kNoPanel)
    {
        if (selectedModule >= 0) { proc.mods.copyModule (selectedModule); flashStatus ("Modulator copied"); }
        return;
    }
    if (fxMode)
    {
        const int i = fxPage.getSelected();
        if (fxPage.copyFx (i)) flashStatus ("Copied insert " + juce::String (i + 1));
        else                   flashStatus ("No insert to copy");
        return;
    }
    proc.copyOsc (selected);
    flashStatus ("Copied OSC " + juce::String (selected + 1));
}

void OtoEditor::pasteCurrent()
{
    if (selectedModule != kNoPanel) { pasteModule(); return; }
    if (fxMode)
    {
        if (! fxPage.hasClipboard()) { flashStatus ("Nothing copied yet"); return; }
        const int n = fxPage.pasteFx();
        if (n < 0) flashStatus ("All inserts are in use");
        else       flashStatus ("Pasted as insert " + juce::String (n + 1));
        return;
    }
    if (! proc.hasClipboard()) { flashStatus ("Nothing copied yet"); return; }
    if (proc.pasteOsc (selected)) flashStatus ("Pasted into OSC " + juce::String (selected + 1));
}

void OtoEditor::duplicateCurrent()
{
    if (selectedModule != kNoPanel)
    {
        if (selectedModule < 0) return;
        const int made = proc.mods.duplicateModule (selectedModule);
        if (made < 0) flashStatus ("No free modulator of this type");
        else          selectModule (made, true);
        modsChanged();
        return;
    }
    if (fxMode)
    {
        const int from = fxPage.getSelected();
        if (fxPage.getCount() == 0) { flashStatus ("No insert to duplicate"); return; }
        const int n = fxPage.duplicateFx (from);
        if (n < 0) flashStatus ("All inserts are in use");
        else       flashStatus ("Insert " + juce::String (from + 1) + " duplicated to insert " + juce::String (n + 1));
        return;
    }
    const int from = selected;
    const int n = proc.addOsc (from);
    if (n < 0) { flashStatus ("All 3 OSCs are in use"); return; }
    lastCount = proc.getOscCount();
    selectOsc (n);
    flashStatus ("OSC " + juce::String (from + 1) + " duplicated to OSC " + juce::String (n + 1));
}

void OtoEditor::deleteCurrent()
{
    if (selectedModule != kNoPanel)
    {
        if (selectedModule >= 0) removeModule (selectedModule);
        return;
    }
    if (fxMode)
    {
        const int i = fxPage.getSelected();
        if (fxPage.getCount() == 0) { flashStatus ("No insert to delete"); return; }
        fxPage.removeFx (i);
        flashStatus ("Insert " + juce::String (i + 1) + " deleted");
        return;
    }
    const int idx = selected;
    if (! proc.removeOsc (idx)) { flashStatus ("The last OSC cannot be deleted"); return; }
    lastCount = proc.getOscCount();
    selectOsc (idx);
    flashStatus ("OSC " + juce::String (idx + 1) + " deleted");
}

// Ctrl+C copy, Ctrl+V paste, Ctrl+D duplicate, Delete key deletes (the OSC that is shown)
void OtoEditor::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (wsOverlay.isVisible() || curveOverlay.isVisible() || editPage.isOpen()) return;      // a big editor is open: the page behind does not scroll
    if (e.originalComponent == &modPanel || modPanel.isParentOf (e.originalComponent)) return;   // the panel scrolls itself
    if (fxMode)
    {
        // This editor listens to every mouse event (global listener). When the pointer is over the FX page, the page (the insert
        // list or the stack) has already handled the wheel itself: doing it here again would scroll the other side as well.
        if (e.originalComponent == &fxPage || fxPage.isParentOf (e.originalComponent)) return;
        fxPage.wheelAt (e.getEventRelativeTo (&fxPage).getPosition(), w.deltaY);
        return;
    }
    juce::AudioProcessorEditor::mouseWheelMove (e, w);
}

bool OtoEditor::keyPressed (const juce::KeyPress& k)
{
    if (wsOverlay.isVisible())      // the big Wave Shaper editor is open: Esc closes it, nothing else reacts
    {
        if (k == juce::KeyPress::escapeKey) { wsOverlay.close(); return true; }
        return false;
    }
    if (curveOverlay.isVisible())   // the big LFO editor is open: Esc closes it, nothing else reacts
    {
        if (k == juce::KeyPress::escapeKey) { curveOverlay.close(); return true; }
        return false;
    }
    if (editPage.isOpen())          // the sample editor is open: Esc closes it, Space plays / stops, the OSC shortcuts do nothing
    {
        if (k == juce::KeyPress::escapeKey) { editPage.close(); return true; }
        if (k == juce::KeyPress::spaceKey)  { editPage.togglePlay(); return true; }

        const auto em = k.getModifiers();
        const int ec = k.getKeyCode();
        const int et = (int) k.getTextCharacter();
        const bool isZ = ec == 'Z' || ec == 'z' || et == 26;
        const bool isY = ec == 'Y' || ec == 'y' || et == 25;
        if (em.isCommandDown() && ! em.isAltDown())
        {
            if (isZ && ! em.isShiftDown()) { keyHandledAt = juce::Time::getMillisecondCounter(); editPage.undo(); return true; }
            if (isY || (isZ && em.isShiftDown())) { keyHandledAt = juce::Time::getMillisecondCounter(); editPage.redo(); return true; }
        }
        return false;
    }
    const auto mods = k.getModifiers();
    const int code = k.getKeyCode();
    const juce::juce_wchar ch = k.getTextCharacter();
    auto is = [&] (char letter, int control)
    {
        return mods.isCommandDown() && ! mods.isShiftDown() && ! mods.isAltDown()
               && (code == (int) juce::CharacterFunctions::toUpperCase ((juce::juce_wchar) letter)
                   || code == (int) letter || (int) ch == control);
    };

    int idx = -1;
    if (is ('c', 3))       idx = 0;
    else if (is ('v', 22)) idx = 1;
    else if (is ('d', 4))  idx = 2;
#if JUCE_MAC
    else if (! mods.isCommandDown() && (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey)) idx = 3;
#else
    else if (! mods.isCommandDown() && k == juce::KeyPress::deleteKey) idx = 3;
#endif
    if (idx < 0) return false;

    keyHandledAt = juce::Time::getMillisecondCounter();
    if (idx == heldIdx) return true;     // key repeat while the key is held: do it only once (Delete in particular)
    heldIdx = idx;
    switch (idx)
    {
        case 0: copyCurrent();      break;
        case 1: pasteCurrent();     break;
        case 2: duplicateCurrent(); break;
        default: deleteCurrent();   break;
    }
    return true;
}

// Reads the key state directly while the pointer is over the focused editor. Used when the host does not pass key
// events on. An action already done by keyPressed() is not repeated (keyHandledAt).
void OtoEditor::pollShortcuts()
{
    const auto now = juce::Time::getMillisecondCounter();
    auto* peer = getPeer();
    const bool active = peer != nullptr && peer->isFocused() && isMouseOver (true)
                        && ! menu.isVisible() && ! wsOverlay.isVisible() && ! curveOverlay.isVisible() && ! editPage.isOpen() && juce::Component::getCurrentlyModalComponent() == nullptr
                        && dynamic_cast<juce::TextEditor*> (juce::Component::getCurrentlyFocusedComponent()) == nullptr;
    const auto mods = juce::ModifierKeys::getCurrentModifiersRealtime();

    auto isWatchKeyDown = [&] (int i)
    {
        if (juce::KeyPress::isKeyCurrentlyDown (watch[(size_t) i].key))
            return true;
#if JUCE_MAC
        if (i == 3 && juce::KeyPress::isKeyCurrentlyDown (juce::KeyPress::backspaceKey))
            return true;
#endif
        return false;
    };

    if (heldIdx >= 0 && ! isWatchKeyDown (heldIdx))
        heldIdx = -1;                    // the key was released: the next press counts again

    if (editPage.isOpen())        // undo / redo in the sample editor, also when the host keeps the key events
    {
        const bool eActive = peer != nullptr && peer->isFocused() && isMouseOver (true) && juce::Component::getCurrentlyModalComponent() == nullptr
                             && dynamic_cast<juce::TextEditor*> (juce::Component::getCurrentlyFocusedComponent()) == nullptr;
        const bool cmd = mods.isCommandDown() && ! mods.isAltDown();
        const bool zNow = eActive && cmd && juce::KeyPress::isKeyCurrentlyDown ('Z');
        const bool yNow = eActive && cmd && juce::KeyPress::isKeyCurrentlyDown ('Y');
        const bool redoByShift = zNow && mods.isShiftDown();
        if (zNow && ! undoDown) { undoPend = true; undoEdge = now; }
        if (yNow && ! redoDown) { redoPend = true; redoEdge = now; }
        undoDown = zNow;
        redoDown = yNow;
        if (undoPend && now - undoEdge >= 60)
        {
            undoPend = false;
            if (! (keyHandledAt != 0 && (int) (keyHandledAt - undoEdge) >= -40))
            {
                if (redoByShift) editPage.redo(); else editPage.undo();
            }
        }
        if (redoPend && now - redoEdge >= 60)
        {
            redoPend = false;
            if (! (keyHandledAt != 0 && (int) (keyHandledAt - redoEdge) >= -40)) editPage.redo();
        }
    }

    for (size_t i = 0; i < watch.size(); ++i)
    {
        auto& w = watch[i];
        const bool isDelete = i == 3;
        const bool combo = isDelete ? ! mods.isCommandDown()
                                    : (mods.isCommandDown() && ! mods.isShiftDown() && ! mods.isAltDown());
        const bool down = active && combo && isWatchKeyDown ((int) i);
        if (down && ! w.down) { w.pending = true; w.edgeAt = now; }
        w.down = down;

        if (w.pending && now - w.edgeAt >= 60)       // wait a moment: a normal key event may arrive first
        {
            w.pending = false;
            if (keyHandledAt != 0 && (int) (keyHandledAt - w.edgeAt) >= -40) continue;
            switch (i)
            {
                case 0: copyCurrent();      break;
                case 1: pasteCurrent();     break;
                case 2: duplicateCurrent(); break;
                default: deleteCurrent();   break;
            }
        }
    }
}

// Right click on an OSC tab
void OtoEditor::showOscMenu (int index, juce::Point<int> posInBar)
{
    if (index < 0 || index >= proc.getOscCount()) return;
    selectOsc (index);

    const int count = proc.getOscCount();
    enum { kCopy = 1, kPaste, kDuplicate, kDelete, kToggle };
#if JUCE_MAC
    const juce::String mod = "Cmd+";
#else
    const juce::String mod = "Ctrl+";
#endif
    using M = oto::ui::OscMenu;
    menu.show (canvas.getLocalBounds(), canvas.getLocalPoint (&bar, posInBar),
               { M::entry (kToggle, oscIsOn (index) ? "Turn Off" : "Turn On", "", true),
                 M::divider(),
                 M::entry (kCopy, "Copy", mod + "C", true),
                 M::entry (kPaste, "Paste", mod + "V", proc.hasClipboard()),
                 M::divider(),
                 M::entry (kDuplicate, "Duplicate", mod + "D", count < kMaxOsc),
                 M::divider(),
                 M::entry (kDelete, "Delete", "Del", count > 1) });
}

// Add pill of the FX bar: choose the effect to insert (same menu UI as the OSC tabs)
void OtoEditor::showFxAddMenu (juce::Point<int> posInCanvas)
{
    constexpr int kFxAddBase = 40;
    menuShownMs = juce::Time::getMillisecondCounter();
    const bool room = fxPage.getCount() < oto::kMaxFx;
    using M = oto::ui::OscMenu;
    menu.show (canvas.getLocalBounds(), posInCanvas,
               { M::heading ("Dynamics / EQ"),
                 M::entry (kFxAddBase + oto::fxkind::eq, "Parametric EQ", "", room),
                 M::entry (kFxAddBase + oto::fxkind::compressor, "Compressor", "", room),
                 M::entry (kFxAddBase + oto::fxkind::transient, "Transient Shaper", "", room),
                 M::heading ("Distortion"),
                 M::entry (kFxAddBase + oto::fxkind::dist, "Distortion", "", room),
                 M::heading ("Modulation"),
                 M::entry (kFxAddBase + oto::fxkind::chorus, "Vintage Chorus", "", room),
                 M::entry (kFxAddBase + oto::fxkind::flanger, "Flanger", "", room),
                 M::entry (kFxAddBase + oto::fxkind::phaser, "Phaser", "", room),
                 M::entry (kFxAddBase + oto::fxkind::ringmod, "Ring Modulator", "", room),
                 M::heading ("Space / Stereo"),
                 M::entry (kFxAddBase + oto::fxkind::reverb, "Reverb", "", room),
                 M::entry (kFxAddBase + oto::fxkind::delay, "Delay", "", room),
                 M::entry (kFxAddBase + oto::fxkind::stereo, "Stereo Imager", "", room) });
}

// Right click on an effect chip
void OtoEditor::showFxChipMenu (int index, juce::Point<int> posInCanvas)
{
    enum { kFxLeft = 60, kFxRight, kFxRemove, kFxCopy, kFxPaste, kFxDuplicate };
    ctxFx = index;
    menuShownMs = juce::Time::getMillisecondCounter();
#if JUCE_MAC
    const juce::String mod = "Cmd+";
#else
    const juce::String mod = "Ctrl+";
#endif
    const bool room = fxPage.getCount() < oto::kMaxFx;
    using M = oto::ui::OscMenu;
    menu.show (canvas.getLocalBounds(), posInCanvas,
               { M::entry (kFxCopy, "Copy", mod + "C", true),
                 M::entry (kFxPaste, "Paste", mod + "V", fxPage.hasClipboard() && room),
                 M::entry (kFxDuplicate, "Duplicate", mod + "D", room),
                 M::divider(),
                 M::entry (kFxLeft, "Move Up", "", index > 0),
                 M::entry (kFxRight, "Move Down", "", index + 1 < fxPage.getCount()),
                 M::divider(),
                 M::entry (kFxRemove, "Remove", "Del", true) });
}

// Click on the small Wave Shaper graph: shows the big editor. The canvas is grabbed first (a small picture that is blurred),
// so everything behind the editor is blurred.
void OtoEditor::openWsEditor (int slot)
{
    if (wsOverlay.isVisible()) return;
    menu.hide();
    panel.setVisible (false);
    const auto snapshot = canvas.createComponentSnapshot (canvas.getLocalBounds(), true, 0.1f);
    wsOverlay.open (proc, slot, snapshot);
    wsOverlay.grabKeyboardFocus();
}

// Right click on the Wave Shaper curve: same menu UI as the OSC tabs
void OtoEditor::showWsMenu (juce::Point<int> posInCanvas)
{
    constexpr int kWsBase = 20;
    menuShownMs = juce::Time::getMillisecondCounter();
    using M = oto::ui::OscMenu;
    menu.show (canvas.getLocalBounds(), posInCanvas,
               { M::entry (kWsBase + 1, "Line (default)", "", true),
                 M::entry (kWsBase + 2, "Soft", "", true),
                 M::entry (kWsBase + 3, "Hard Clip", "", true),
                 M::entry (kWsBase + 4, "Wave Fold", "", true),
                 M::entry (kWsBase + 5, "Half-Wave", "", true),
                 M::divider(),
                 M::entry (kWsBase + 6, "Invert", "", true) });
}

// Right click on the waveform of a Slicer OSC: same menu UI as the OSC tabs
void OtoEditor::showPlayheadMenu (int index, juce::Point<int> posInCanvas, float norm, int hit, bool canAdd, bool canDelete)
{
    enum { kAddPh = 10, kDelPh, kAutoPh, kResetPh };
    ctxOsc = index; ctxNorm = norm; ctxHit = hit;
    menuShownMs = juce::Time::getMillisecondCounter();
    using M = oto::ui::OscMenu;
    menu.show (canvas.getLocalBounds(), posInCanvas,
               { M::entry (kAddPh, "Add Playhead", "", canAdd),
                 M::entry (kDelPh, "Delete Playhead", "", canDelete),
                 M::entry (kResetPh, "Reset Playheads", "", ! proc.getSlices (index).empty()),
                 M::divider(),
                 M::entry (kAutoPh, "Auto Slice", "", true) });
}

void OtoEditor::timerCallback()
{
    oto::ui::LiveAtt::pollAll();        // the graphs of the effects follow the modulation
    const int count = proc.getOscCount();
    if (count != lastCount)
    {
        lastCount = count;
        selectOsc (selected);       // also handles a selection beyond the new count
    }

    // OSC power states (they can change by automation or by a preset as well)
    {
        bool changed = false;
        for (int i = 0; i < kMaxOsc; ++i)
        {
            const bool v = oscIsOn (i);
            bar.setOn (i, v);
            if (v != lastOn[(size_t) i]) { lastOn[(size_t) i] = v; changed = true; }
        }
        if (changed) canvas.repaint (0, 0, canvas.getWidth(), 64);
    }

    stepFade();
    pollShortcuts();
    modPanel.tick();
    if (const auto r = proc.mods.getRevision(); r != lastModRevision)      // inserts moved, project loaded, ...
    {
        lastModRevision = r;
        modsChanged();
    }
    if (const auto v = proc.mods.getEditVersion(); v != lastModVersion)    // tell the host that the project changed
    {
        lastModVersion = v;
        proc.updateHostDisplay (juce::AudioProcessor::ChangeDetails().withNonParameterStateChanged (true));
    }
    if (curveOverlay.isVisible())
    {
        curveOverlay.tick();
        const auto list = proc.mods.getModules();
        if (std::find (list.begin(), list.end(), curveOverlay.getCode()) == list.end())
            curveOverlay.close();       // the modulator was removed
    }
    if (fxMode) fxPage.tick();
    else        pages[(size_t) selected]->tick();
    if (editPage.isOpen()) editPage.tick();
    if (wsOverlay.isOpen())
    {
        wsOverlay.tick();
        if (wsOverlay.getSlot() >= proc.getFxCount() || proc.getFxKind (wsOverlay.getSlot()) != oto::fxkind::dist)
            wsOverlay.close();      // the effect was removed or replaced
    }

    keyboard.setRoot (pages[(size_t) selected]->getRootNote());
    {   // Slicer: the keys that play a Playhead are tinted
        auto& u = proc.osc (selected);
        const int first = pages[(size_t) selected]->getRootNote();
        keyboard.setMapped (u.isSlicer() ? first : -1, u.isSlicer() ? first + (int) u.getSlices().size() - 1 : -1);
    }

    const auto name = proc.osc (selected).getSampleName();
    if (name != shownName)
    {
        shownName = name;
        canvas.repaint (0, 0, canvas.getWidth(), 64);
    }
}

void OtoEditor::toggleKeyboard()
{
    kbVisible = ! kbVisible;
    kbBtn.setActive (kbVisible);
    keyboard.setVisible (kbVisible);
    saveUi();
    // keep the width and the scale of the cards: the height follows the new base height, and the aspect ratio is updated
    const double aspect = (double) kBaseW / (double) baseH();
    constrainer.setFixedAspectRatio (aspect);
    constrainer.setMinimumSize (kMinW, (int) std::lround ((double) kMinW / aspect));
    const int newH = (int) std::lround ((double) getWidth() / aspect);
    if (newH != getHeight()) setSize (getWidth(), newH);
    else resized();
}

void OtoEditor::toggleTheme()
{
    oto::ui::isDark() = ! oto::ui::isDark();
    saveUi();
    panel.sync();
    repaint();
}

bool OtoEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    if (fxMode && ! editPage.isOpen()) return false;
    for (auto& f : files)
        if (isSampleFile (juce::File (f))) return true;
    return false;
}

// a dropped file goes into the OSC that is shown; with the sample editor open it is the OSC the editor works on, and the
// editor then switches to the new sample (the running edit is dropped, see EditPage::tick)
void OtoEditor::filesDropped (const juce::StringArray& files, int, int)
{
    for (auto& f : files)
        if (isSampleFile (juce::File (f))) { pages[(size_t) selected]->loadFile (juce::File (f)); break; }
}

void OtoEditor::resized()
{
    const float W = (float) getWidth(), H = (float) getHeight();
    const float sc = juce::jmax (0.1f, juce::jmin (W / (float) kBaseW, H / (float) baseH()));
    const int vw = (int) std::ceil (W / sc), vh = (int) std::ceil (H / sc);
    canvas.setTransform (juce::AffineTransform::scale (sc));
    canvas.setBounds (0, 0, vw, vh);
    layoutCanvas (vw, vh);
}

void OtoEditor::layoutCanvas (int fullW, int H)
{
    const int M = 16;
    mainW = fullW - oto::ui::ModPanel::kWidth;
    const int W = mainW;
    modPanel.setBounds (W, 64, oto::ui::ModPanel::kWidth - M, H - 64 - 12);   // below the header buttons
    const int extra = juce::jmax (0, H - baseH() + kWaveExtra);   // height above the compact layout goes to the waveform
    themeBtn.setBounds (fullW - M - 44, 12, 44, 44);
    optionsBtn.setBounds (fullW - M - 44 - 44, 12, 44, 44);
    kbBtn.setBounds (fullW - M - 44 * 3, 12, 44, 44);
    openBtn.setBounds (fullW - M - 44 * 3 - 8 - 132, 12, 132, 44);
    modeSwitch.setBounds (246, 16, 176, 36);

    // OSC bar: tabs on the left, hint / status text on the right (see paintCanvas)
    {
        const int m = oto::ui::OscBar::kMargin;
        bar.setBounds (M - m, 62 - 4 - m + 4, 400 + 2 * m, 40 + 2 * m);   // the margin is empty space for the springs
    }

    for (auto& pg : pages)
    {
        pg->setBounds (0, 0, W, H);
        pg->layoutContent (W, extra);
    }

    fxPage.setBounds (0, 0, W, H);
    wsOverlay.setBounds (0, 0, fullW, H);
    curveOverlay.setBounds (0, 0, fullW, H);
    fxPage.layoutContent (W, extra);
    editPage.setBounds (0, 64, fullW, juce::jmax (100, H - 64));      // everything below the header

    const int rowB = 408 + kBarH + extra, rowH = 152;
    keyboard.setBounds (M, rowB + rowH + kKbGap, W - 2 * M, kKbH);
}

void OtoEditor::paint (juce::Graphics& g)
{
    g.fillAll (oto::ui::pal().bg);
}

void OtoEditor::paintCanvas (juce::Graphics& g)
{
    const auto& Pl = oto::ui::pal();
    g.fillAll (Pl.bg);

    // header: badge + title + sample name of the shown OSC
    const auto badge = juce::Rectangle<float> (18.f, 14.f, 40.f, 40.f);
    g.setColour (Pl.primaryContainer);
    g.fillEllipse (badge);
    g.setColour (Pl.onPrimaryContainer);
    {
        const float hs[5] = { 8.f, 16.f, 22.f, 13.f, 6.f };
        for (int i = 0; i < 5; ++i)
            g.fillRoundedRectangle (badge.getX() + 8.f + 5.5f * (float) i, badge.getCentreY() - hs[i] * 0.5f, 3.2f, hs[i], 1.6f);
    }

    g.setColour (Pl.onSurface);
    g.setFont (font (25.f, true));
    g.drawText ("Oto Sampler Pro", juce::Rectangle<int> (68, 10, 220, 48), juce::Justification::centredLeft);

    const int nameX = 440, nameR = openBtn.getX() - 12;
    g.setColour (Pl.onSurfaceVariant);
    g.setFont (font (13.5f));
    if (fxMode)
    {
        const bool showFxStatus = status.isNotEmpty() && juce::Time::getMillisecondCounter() < statusUntil;
        if (showFxStatus) { g.setColour (Pl.primary); g.setFont (font (13.5f, true)); }
        g.drawText (showFxStatus ? status : juce::String ("Global effects: inserted from top to bottom, applied to the sum of all OSCs"),
                    juce::Rectangle<int> (nameX, 10, juce::jmax (10, nameR - nameX), 48), juce::Justification::centredRight, true);
        return;
    }
    g.drawText ((shownName.isEmpty() ? juce::String ("OSC " + juce::String (selected + 1) + ": no sample loaded")
                                     : "OSC " + juce::String (selected + 1) + ": " + shownName)
                    + (oscIsOn (selected) ? juce::String() : juce::String ("   (off)")),
                juce::Rectangle<int> (nameX, 10, juce::jmax (10, nameR - nameX), 48), juce::Justification::centredRight, true);

    // right side of the OSC bar: short status after a menu action, otherwise a hint
    {
        const bool showStatus = status.isNotEmpty() && juce::Time::getMillisecondCounter() < statusUntil;
        const auto r = juce::Rectangle<int> (440, 62, juce::jmax (10, pages[(size_t) selected]->powerLeft() - 14 - 440), 40);
        g.setFont (font (12.5f, showStatus));
        g.setColour (showStatus ? Pl.primary : Pl.outline);
#if JUCE_MAC
        const juce::String hint ("Right-click an OSC tab, or Cmd+C  Cmd+V  Cmd+D  Del");
#else
        const juce::String hint ("Right-click an OSC tab, or Ctrl+C  Ctrl+V  Ctrl+D  Del");
#endif
        g.drawText (showStatus ? status : hint,
                    r, juce::Justification::centredRight, true);
    }
}
