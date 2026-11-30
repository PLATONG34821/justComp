#include "PluginEditor.h"

#include <algorithm>
#include <cmath>

using namespace justcomp;
using namespace justcomp::ui;

namespace
{
constexpr int windowW = 900, windowH = 566, margin = 28, heroH = 220, rowH = 38;

juce::Font wordmarkLight() { return font (Weight::Light, 23.0f, 0.01f); }
juce::Font wordmarkBold() { return font (Weight::SemiBold, 23.0f, 0.01f); }
int wordmarkWidth()
{
    return (int) std::ceil (juce::GlyphArrangement::getStringWidth (wordmarkLight(), "just") +
                            juce::GlyphArrangement::getStringWidth (wordmarkBold(), "Comp"));
}

const juce::String& dot()
{
    static const auto s = juce::String::fromUTF8 ("  \xc2\xb7  ");
    return s;
}

juce::String ms (float v) { return juce::String (v, v < 1.0f ? 2 : v < 10.0f ? 1 : 0) + " ms"; }
juce::String db1 (float v) { return juce::String (v, 1) + " dB"; }
juce::String signedDb (float v) { return (v > 0.05f ? "+" : "") + juce::String (v, 1) + " dB"; }
juce::String hz (float v)
{
    return v >= 1000.0f ? juce::String (v / 1000.0f, 1) + " kHz" : juce::String (juce::roundToInt (v)) + " Hz";
}
juce::String pct (float v) { return juce::String (juce::roundToInt (v)) + " %"; }
} // namespace

justCompEditor::justCompEditor (justCompProcessor& p) : AudioProcessorEditor (&p), proc (p)
{
    setLookAndFeel (&lnf);
    auto& apvts = proc.parameters();

    // ---- Top bar
    setupPill (presetButton, "Presets", "Factory presets, your presets, and Save Preset...", {});
    presetButton.onClick = [this] { showPresetMenu(); };
    setupPill (prevPresetButton, "Prev Preset", "Previous preset", {});
    prevPresetButton.onClick = [this]
    {
        proc.stepPreset (-1);
        refreshControls();
    };
    setupPill (nextPresetButton, "Next Preset", "Next preset", {});
    nextPresetButton.onClick = [this]
    {
        proc.stepPreset (1);
        refreshControls();
    };

    setupPill (undoButton, "Undo", "Undo last parameter or Smart Learn change", {});
    undoButton.onClick = [this]
    {
        proc.undo();
        refreshControls();
    };
    setupPill (redoButton, "Redo", "Redo parameter change", {});
    redoButton.onClick = [this]
    {
        proc.redo();
        refreshControls();
    };

    setupPill (abButton, "A/B", "Toggle between A and B comparison slots", Palette::accentTo);
    abButton.setClickingTogglesState (false);
    abButton.onClick = [this]
    {
        proc.toggleAbSlot();
        refreshControls();
    };

    setupPill (copyAbButton, "Copy A/B", "Copy the active slot into the other comparison slot", {});
    copyAbButton.onClick = [this]
    {
        proc.copyAbSlot();
        refreshControls();
    };

    learnButton.setName ("Learn");
    learnButton.setTitle ("AI Learn");
    learnButton.setTooltip (
        "Smart Learn: listens to 15 s of playing audio (pauses don't count) and sets up the compressor. "
        "After 3 s you can press Finish to use what it heard.");
    learnButton.onClick = [this]
    {
        if (!proc.isLearning())
            proc.startLearn();
        else if (proc.canFinishLearn())
            proc.finishLearn();
        else
            proc.cancelLearn();
    };
    addAndMakeVisible (learnButton);

    setupPill (autoRideButton, "Auto-Ride",
               "Live Auto-Ride: keeps adapting threshold, attack, release and HPF to the music", Palette::accentTo);
    autoRideAttachment = std::make_unique<juce::ButtonParameterAttachment> (*apvts.getParameter ("auto_ride"),
                                                                            autoRideButton, apvts.undoManager);
    setupPill (deltaButton, "Delta Listen", "Audition only the gain difference applied by the compressor",
               Palette::accentTo);
    deltaButton.setClickingTogglesState (false);
    deltaButton.onClick = [this] { toggleListenMode (ListenMode::Delta); };
    setupPill (bypassButton, "Bypass", "Bypass (click-free, phase-aligned)", Palette::warn);
    bypassAttachment = std::make_unique<juce::ButtonParameterAttachment> (*apvts.getParameter ("bypass"), bypassButton,
                                                                          apvts.undoManager);

    setupPill (warningButton, "Warning", "A problem worth fixing; click to apply the suggested fix", {});
    warningButton.setColour (juce::TextButton::buttonColourId, Palette::warn.withAlpha (0.22f));
    warningButton.setColour (juce::TextButton::textColourOffId, Palette::text);
    warningButton.setVisible (false);
    warningButton.onClick = [this]
    {
        proc.getUndoManager().beginNewTransaction ("Fix warning");
        proc.applyWarningFix (warning);
        warning = {};
        warningButton.setVisible (false);
    };

    setupPill (updateButton, "Update", "A newer justComp is out: opens the download page", {});
    updateButton.setVisible (false);
    updateButton.onClick = [this]
    {
        const auto v = updates->newerVersion();
        justcomp::UpdateCheck::dismiss (v);
        justcomp::UpdateCheck::releasePage().launchInDefaultBrowser();
        updateButton.setVisible (false);
        resized();
    };
    updates->start();

    // ---- Hero
    addAndMakeVisible (gauge);
    addAndMakeVisible (visualizer);
    addAndMakeVisible (meterStrip);
    visualizer.onNodeEdit = [this] (const juce::String& id, float plain, int phase)
    {
        auto* param = proc.parameters().getParameter (id);
        if (param == nullptr) return;
        if (phase == 0)
        {
            proc.getUndoManager().beginNewTransaction ("Visual Edit");
            param->beginChangeGesture();
        }
        else if (phase == 1)
        {
            param->setValueNotifyingHost (
                param->convertTo0to1 (param->getNormalisableRange().snapToLegalValue (plain)));
        }
        else if (phase == 2)
        {
            param->endChangeGesture();
        }
    };
    visualizer.onClick = [this]
    {
        showCurveOnMain = !showCurveOnMain;
        setVisualizerMode (showCurveOnMain ? DynamicsVisualizer::Mode::Curve : DynamicsVisualizer::Mode::Scope);
    };

    // ---- Page tabs (navigation, not settings)
    static const char* pageNames[kNumPages]{ "Main", "Dynamics", "Spectral", "Sidechain", "Color", "Output", "AI" };
    for (int i = 0; i < kNumPages; ++i)
    {
        auto t = std::make_unique<TabButton> (pageNames[i]);
        t->setName (juce::String ("page ") + pageNames[i]);
        t->onClick = [this, i] { showPage ((Page) i); };
        addAndMakeVisible (*t);
        pageTabs[(size_t) i] = std::move (t);
    }

    // ---- Display mode pill + GR scale + quick SC listen
    static const char* viewNames[3]{ "Scope", "Curve", "EQ" };
    for (int i = 0; i < 3; ++i)
    {
        auto v = std::make_unique<TabButton> (viewNames[i]);
        v->setName (juce::String ("view ") + viewNames[i]);
        v->onClick = [this, i] { setVisualizerMode ((DynamicsVisualizer::Mode) i); };
        addAndMakeVisible (*v);
        viewTabs[(size_t) i] = std::move (v);
    }
    setupPill (grScaleButton, "GR Scale", "Cycle gain-reduction meter range: +/-6, +/-18, +/-36 dB", {});
    grScaleButton.onClick = [this]
    {
        grScaleIndex = (grScaleIndex + 1) % 3;
        const float sc = currentGrScaleDb();
        grScaleButton.setButtonText (juce::String::fromUTF8 ("\xc2\xb1") + juce::String ((int) sc) + " dB");
        visualizer.setGrScaleDb (sc);
        meterStrip.setGrScaleDb (sc);
    };
    setupPill (scListenButton, "SC Listen", "Audition the filtered detector / sidechain signal", Palette::accentTo);
    scListenButton.setClickingTogglesState (false);
    scListenButton.onClick = [this] { toggleListenMode (ListenMode::Sidechain); };

    // ---- MAIN
    addKnob ("threshold", "Threshold", db1, false, Page::Main);
    addKnob (
        "ratio", "Ratio",
        [] (float v) { return v >= 99.5f ? juce::String::fromUTF8 ("\xe2\x88\x9e:1") : juce::String (v, 1) + ":1"; },
        false, Page::Main);
    addKnob ("attack", "Attack", ms, false, Page::Main);
    addKnob (
        "release", "Release", [] (float v) { return juce::String (juce::roundToInt (v)) + " ms"; }, false, Page::Main);
    addKnob ("knee", "Knee", db1, false, Page::Main);
    addKnob ("makeup", "Makeup", signedDb, true, Page::Main);
    addKnob ("mix", "Mix", pct, false, Page::Main);
    addMenu (styleMenu, "style", "Style")
        .setTooltip ("Clean, VCA (console), Opto (T4B LDR), FET (1176), Mastering (bit-pure crest release), "
                     "Punch (S-curve transient), Vari-Mu (ratio rises with level, slow tube bloom)");
    addMenu (releaseSyncMenu, "release_sync", "Rel Sync")
        .setTooltip ("Lock the release to the host tempo (a 1/8 note at 120 BPM = 250 ms)");
    setupToggle (autoReleaseToggle, "auto_release",
                 "Program-dependent dual Peak/RMS release: fast after transients, smooth after sustained notes",
                 autoReleaseAttachment);
    setupToggle (feedbackToggle, "feedback",
                 "True feedback detector: routes compressed output back into detector like classic hardware",
                 feedbackAttachment);
    setupToggle (autoMakeupToggle, "auto_makeup", "Keeps output loudness matched to the input (BS.1770)",
                 autoMakeupAttachment);

    // ---- DYNAMICS
    addKnob (
        "hold", "Hold",
        [] (float v) { return v < 0.5f ? juce::String ("Off") : juce::String (juce::roundToInt (v)) + " ms"; }, false,
        Page::Dynamics);
    addKnob (
        "range", "Range", [] (float v) { return v >= 47.95f ? juce::String::fromUTF8 ("\xe2\x88\x9e") : db1 (v); },
        false, Page::Dynamics);
    addKnob ("floor", "Floor", [] (float v) { return juce::String (v, 0) + " dB"; }, false, Page::Dynamics);
    addKnob (
        "rms_mix", "RMS Mix", [] (float v) { return v < 0.5f ? juce::String ("Peak") : pct (v); }, false,
        Page::Dynamics);
    addKnob ("rms_length", "RMS Length", ms, false, Page::Dynamics);
    auto autoMs = [] (float v)
    { return v < 0.5f ? juce::String ("Auto") : juce::String (juce::roundToInt (v)) + " ms"; };
    addKnob ("peak_release", "Peak Rel", autoMs, false, Page::Dynamics)
        .setTooltip ("Fast release used after transients (Mastering style and Auto Release). Auto = from Release");
    addKnob ("rms_release", "RMS Rel", autoMs, false, Page::Dynamics)
        .setTooltip ("Slow release used on sustained material (Mastering style and Auto Release). Auto = from Release");
    addKnob ("crest", "Crest", db1, false, Page::Dynamics)
        .setTooltip ("Crest factor above which the fast Peak release takes over from the slow RMS release");
    addMenu (modeMenu, "mode", "Mode")
        .setTooltip ("Compress, Expand (gate), Upward (lift quiet parts), Inflate (push peaks), Shape (both ways)");

    // ---- SPECTRAL
    addKnob (
        "spectral", "Spectral", [] (float v) { return v < 0.5f ? juce::String ("Off") : pct (v); }, false,
        Page::Spectral);
    addKnob (
        "spec_low", "Low", [] (float v) { return v <= 20.5f ? juce::String ("Full") : hz (v); }, false, Page::Spectral);
    addKnob (
        "spec_high", "High", [] (float v) { return v >= 19500.0f ? juce::String ("Full") : hz (v); }, false,
        Page::Spectral);
    addKnob (
        "spec_tilt", "Tilt", [] (float v) { return (v > 0.05f ? "+" : "") + juce::String (v, 1) + " dB/oct"; }, true,
        Page::Spectral)
        .setTooltip ("Bias the detector: + treats the highs harder, - the lows");
    addKnob ("spec_select", "Selectivity", pct, false, Page::Spectral)
        .setTooltip ("Low = broad, gentle taming; high = only narrow resonances, with narrow cuts");

    // ---- SIDECHAIN
    addKnob ("sc_gain", "SC Gain", signedDb, true, Page::Sidechain);
    addKnob (
        "sc_hpf", "HPF", [] (float v) { return v <= 20.5f ? juce::String ("Off") : hz (v); }, false, Page::Sidechain);
    addKnob (
        "sc_lpf", "LPF", [] (float v) { return v >= 19500.0f ? juce::String ("Off") : hz (v); }, false,
        Page::Sidechain);
    addKnob ("sc_bell_freq", "Bell", hz, false, Page::Sidechain);
    addKnob (
        "sc_bell_gain", "Bell Gain",
        [] (float v) { return std::fabs (v) < 0.05f ? juce::String ("Off") : signedDb (v); }, true, Page::Sidechain);
    addKnob (
        "stereo_link", "Link", [] (float v) { return juce::roundToInt (v) == 0 ? juce::String ("Dual") : pct (v); },
        false, Page::Sidechain);
    addMenu (stereoMenu, "stereo_mode", "Stereo")
        .setTooltip ("Left/Right, Mid/Side, Mid Only (sides untouched), or Side Only (mid untouched)");
    setupToggle (extScToggle, "ext_sc",
                 "Drive the detector from the DAW's sidechain input (enables spectral ducking when Spectral > 0%)",
                 extScAttachment);
    setupToggle (midiScToggle, "midi_sc", "Drive the detector from incoming MIDI Note On/Off triggers",
                 midiScAttachment);
    addMenu (syncMenu, "sync_rate", "Sync")
        .setTooltip ("Pump in time with the host: triggers the detector on every note division");
    addKnob ("sync_phase", "Sync Phase", pct, false, Page::Sidechain)
        .setTooltip ("Where in each division the tempo-sync trigger lands");

    // ---- COLOR
    addKnob (
        "drive", "Drive", [] (float v) { return v < 0.05f ? juce::String ("Off") : db1 (v); }, false, Page::Color)
        .setTooltip ("Saturation drive; quiet audio stays at unity, louder parts pick up harmonics");
    addKnob ("clip_ceiling", "Ceiling", db1, false, Page::Color);
    addMenu (characterMenu, "character", "Character")
        .setTooltip ("Tube (2nd harmonic), Diode (hard, rich), Tape (smooth odd), Transformer (lows only)");
    addMenu (drivePosMenu, "drive_pos", "Drive").setTooltip ("Post: color after the compressor; Pre: drive into it");
    setupToggle (tpCeilingToggle, "tp_ceiling",
                 "With Soft Clip: holds inter-sample (true) peaks at the ceiling too (adds 22 samples latency)",
                 tpCeilingAttachment);

    // ---- OUTPUT
    addKnob ("input_gain", "Input", signedDb, true, Page::Output);
    addKnob ("output_gain", "Output", signedDb, true, Page::Output);
    addKnob (
        "lookahead", "Lookahead", [] (float v)
        { return std::fabs (v) <= 0.05f ? juce::String ("Off") : (v > 0.0f ? "+" : "") + ms (v); }, true, Page::Output);
    addMenu (osMenu, "oversampling", "Oversampling")
        .setTooltip ("Higher = less aliasing from saturation and clipping, more CPU");
    addMenu (osPhaseMenu, "os_phase", "Phase")
        .setTooltip ("Linear (phase-pure for parallel Mix) or Minimum (0-sample latency, zero pre-ringing)");
    addMenu (listenMenu, "listen", "Listen")
        .setTooltip ("Output, Delta (only what the processor changes) or SC (the detector signal)");
    setupToggle (softClipToggle, "soft_clip", "Anti-aliased soft clipper with adjustable ceiling", softClipAttachment);

    // ---- AI
    addKnob ("intensity", "Intensity", pct, false, Page::Ai);
    addMenu (profileMenu, "profile", "Source")
        .setTooltip ("What Smart Learn should assume it is hearing (Auto detects it)");
    addMenu (goalMenu, "ai_goal", "Goal")
        .setTooltip ("Balanced, Transparent (Mastering), Punchy, Warm (Opto/FET), or Glue");
    setupPill (matchButton, "Match Reference",
               "Pick a song you like: after Learn, justComp sets the compression so your track "
               "gets the same loud-to-quiet spread",
               {});
    matchButton.setVisible (false);
    matchButton.onClick = [this] { chooseReference(); };

    setSize (windowW, windowH);
    proc.addChangeListener (this);
    showPage (Page::Main);
    refreshControls();
    timerCallback();
    startTimerHz (60);
}

justCompEditor::~justCompEditor()
{
    proc.removeChangeListener (this);
    setLookAndFeel (nullptr);
}

// ------------------------------------------------------------------------------------------- helpers
void justCompEditor::chooseReference()
{
    juce::Component::SafePointer<justCompEditor> safe (this);
    referenceChooser = std::make_unique<juce::FileChooser> ("Choose a reference song", juce::File(),
                                                            "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.ogg");
    referenceChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                   [safe] (const juce::FileChooser& fc)
                                   {
                                       if (safe == nullptr || !fc.getResult().existsAsFile()) return;
                                       safe->proc.getUndoManager().beginNewTransaction ("Match reference");
                                       const auto msg = safe->proc.matchReference (fc.getResult());
                                       safe->refreshControls();
                                       if (!msg.startsWith ("Matched "))
                                           juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon,
                                                                                   "Match Reference", msg);
                                   });
}

void justCompEditor::setupPill (PillButton& b, const juce::String& name, const juce::String& tooltip,
                                juce::Colour onColour)
{
    b.setName (name);
    b.setTitle (name);
    b.setTooltip (tooltip);
    if (onColour != juce::Colour())
    {
        b.setClickingTogglesState (true);
        b.setColour (juce::TextButton::buttonOnColourId, onColour);
        b.setColour (juce::TextButton::textColourOnId, Palette::bgBottom);
    }
    addAndMakeVisible (b);
}

Knob& justCompEditor::addKnob (const char* id, const char* label, std::function<juce::String (float)> fmt, bool bipolar,
                               Page pg)
{
    auto* k = knobs.add (new Knob (proc.parameters(), id, label, std::move (fmt), bipolar));
    k->setTooltip ("Drag up/down (Shift = fine), double-click to reset, double-click the value to type");
    knobPages.push_back (pg);
    knobIds.add (id);
    addChildComponent (k);
    return *k;
}

Knob* justCompEditor::knob (const juce::String& paramId) const
{
    const int i = knobIds.indexOf (paramId);
    return i >= 0 ? knobs[i] : nullptr;
}

ChoiceMenu& justCompEditor::addMenu (std::unique_ptr<ChoiceMenu>& menu, const char* id, const char* caption)
{
    menu = std::make_unique<ChoiceMenu> (proc.parameters(), id, caption);
    addChildComponent (*menu);
    return *menu;
}

void justCompEditor::setupToggle (juce::ToggleButton& t, const char* paramId, const juce::String& tooltip,
                                  std::unique_ptr<juce::ButtonParameterAttachment>& attachment)
{
    t.setName (t.getButtonText());
    t.setTooltip (tooltip);
    addChildComponent (t);
    attachment = std::make_unique<juce::ButtonParameterAttachment> (*proc.parameters().getParameter (paramId), t,
                                                                    proc.parameters().undoManager);
}

juce::String justCompEditor::learnButtonText() const
{
    return !proc.isLearning() ? "Learn" : proc.canFinishLearn() ? "Finish" : "Cancel";
}

float justCompEditor::currentGrScaleDb() const
{
    static constexpr float scales[3]{ 6.0f, 18.0f, 36.0f };
    return scales[grScaleIndex % 3];
}

void justCompEditor::toggleListenMode (ListenMode targetMode)
{
    if (auto* p = proc.parameters().getParameter ("listen"))
    {
        const int cur = juce::roundToInt (proc.parameters().getRawParameterValue ("listen")->load());
        const int next = (cur == (int) targetMode) ? (int) ListenMode::Output : (int) targetMode;
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 ((float) next));
        p->endChangeGesture();
        refreshControls();
    }
}

void justCompEditor::setVisualizerMode (DynamicsVisualizer::Mode m)
{
    visualizer.setMode (m);
    for (int i = 0; i < 3; ++i)
        viewTabs[(size_t) i]->setToggleState ((int) m == i, juce::dontSendNotification);
}

// ------------------------------------------------------------------------------------------- pages
void justCompEditor::showPage (Page pg)
{
    page = pg;
    for (int i = 0; i < kNumPages; ++i)
        pageTabs[(size_t) i]->setToggleState ((int) pg == i, juce::dontSendNotification);

    for (int i = 0; i < knobs.size(); ++i)
        knobs[i]->setVisible (knobPages[(size_t) i] == pg);

    styleMenu->setVisible (pg == Page::Main);
    releaseSyncMenu->setVisible (pg == Page::Main);
    autoReleaseToggle.setVisible (pg == Page::Main);
    feedbackToggle.setVisible (pg == Page::Main);
    autoMakeupToggle.setVisible (pg == Page::Main);
    modeMenu->setVisible (pg == Page::Dynamics);
    stereoMenu->setVisible (pg == Page::Sidechain);
    extScToggle.setVisible (pg == Page::Sidechain);
    midiScToggle.setVisible (pg == Page::Sidechain);
    syncMenu->setVisible (pg == Page::Sidechain);
    osMenu->setVisible (pg == Page::Output);
    osPhaseMenu->setVisible (pg == Page::Output);
    listenMenu->setVisible (pg == Page::Output);
    characterMenu->setVisible (pg == Page::Color);
    drivePosMenu->setVisible (pg == Page::Color);
    softClipToggle.setVisible (pg == Page::Color);
    tpCeilingToggle.setVisible (pg == Page::Color);
    profileMenu->setVisible (pg == Page::Ai);
    goalMenu->setVisible (pg == Page::Ai);
    matchButton.setVisible (pg == Page::Ai);

    // The display follows the page; users can also override via the top-right Scope/Curve/EQ selector.
    using M = DynamicsVisualizer::Mode;
    setVisualizerMode (pg == Page::Dynamics                              ? M::Curve
                       : (pg == Page::Sidechain || pg == Page::Spectral) ? M::Spectrum
                                                                         : (showCurveOnMain ? M::Curve : M::Scope));
    resized();
    repaint();
}

void justCompEditor::showPresetMenu()
{
    juce::PopupMenu menu;
    juce::PopupMenu factorySub;
    juce::String lastCat;
    for (int i = 0; i < proc.getNumPrograms(); ++i)
    {
        const auto cat = justCompProcessor::presetCategory (i);
        if (cat != lastCat)
        {
            if (lastCat.isNotEmpty()) factorySub.addSeparator();
            factorySub.addSectionHeader (cat);
            lastCat = cat;
        }
        factorySub.addItem (1 + i, proc.getProgramName (i), true, proc.getProgramName (i) == proc.presetName());
    }
    menu.addSubMenu ("Factory Presets", factorySub);

    menu.addSeparator();
    menu.addSectionHeader ("Quick Load");
    for (int i = 0; i < proc.getNumPrograms(); ++i)
        menu.addItem (1 + i, proc.getProgramName (i), true, proc.getProgramName (i) == proc.presetName());

    const auto folder = justCompProcessor::userPresetFolder();
    auto userFiles = folder.findChildFiles (juce::File::findFiles, false, "*.jcpreset");
    userFiles.sort();
    menu.addSeparator();
    menu.addSectionHeader ("Yours");
    for (int i = 0; i < userFiles.size(); ++i)
        menu.addItem (1000 + i, userFiles[i].getFileNameWithoutExtension(), true,
                      userFiles[i].getFileNameWithoutExtension() == proc.presetName());
    menu.addItem (900, "Save Preset...");
    menu.addItem (901, "Show Preset Folder", folder.isDirectory());

    juce::Component::SafePointer<justCompEditor> safe (this);
    menu.showMenuAsync (
        juce::PopupMenu::Options().withTargetComponent (&presetButton),
        [safe, userFiles, folder] (int result)
        {
            if (safe == nullptr) return;
            if (result >= 1 && result <= safe->proc.getNumPrograms())
            {
                safe->proc.selectFactoryPreset (result - 1);
            }
            else if (result >= 1000 && result - 1000 < userFiles.size())
            {
                if (!safe->proc.loadUserPreset (userFiles[result - 1000]))
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "justComp",
                                                            "Could not load that preset file.");
            }
            else if (result == 900)
            {
                folder.createDirectory();
                safe->presetChooser = std::make_unique<juce::FileChooser> (
                    "Save justComp preset", folder.getChildFile ("My Preset.jcpreset"), "*.jcpreset");
                safe->presetChooser->launchAsync (
                    juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                    [safe] (const juce::FileChooser& fc)
                    {
                        if (safe == nullptr) return;
                        const auto file = fc.getResult();
                        if (file != juce::File() && !safe->proc.saveUserPreset (file.withFileExtension ("jcpreset")))
                            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "justComp",
                                                                    "Could not save the preset file.");
                        safe->refreshControls();
                    });
            }
            else if (result == 901)
            {
                folder.revealToUser();
            }
            safe->refreshControls();
        });
}

// ------------------------------------------------------------------------------------------- layout
void justCompEditor::resized()
{
    auto r = getLocalBounds().reduced (margin, 0).withTrimmedTop (12).withTrimmedBottom (16);

    // Top bar: < [Presets] > Undo Redo A/B A>B  |  wordmark (centre)  |  Learn, Auto-Ride, Delta, Bypass
    auto top = r.removeFromTop (40);
    topRow = top;
    wordmarkArea =
        juce::Rectangle<int> (wordmarkWidth() + 4, top.getHeight()).withCentre ({ getWidth() / 2, top.getCentreY() });
    bypassButton.setBounds (top.removeFromRight (40).withSizeKeepingCentre (40, 40));
    top.removeFromRight (6);
    deltaButton.setBounds (top.removeFromRight (34).withSizeKeepingCentre (34, 34));
    top.removeFromRight (6);
    const int rideW = autoRideButton.idealWidth (38);
    autoRideButton.setBounds (top.removeFromRight (rideW).withSizeKeepingCentre (rideW, 40));
    top.removeFromRight (6);
    const int learnW = std::max (94, learnButton.idealWidth (38));
    learnButton.setBounds (top.removeFromRight (learnW).withSizeKeepingCentre (learnW, 40));

    const int leftAvail = wordmarkArea.getX() - top.getX() - 10;
    constexpr int utilH = 32, stepW = 24;
    const int utilsTotal = stepW * 2 + 4 + utilH * 2 + 4 + 36 + 4 + 46 + 10;
    const int presetW = juce::jlimit (84, std::max (84, leftAvail - utilsTotal), presetButton.idealWidth (36));
    prevPresetButton.setBounds (top.removeFromLeft (stepW).withSizeKeepingCentre (stepW, utilH));
    top.removeFromLeft (2);
    presetButton.setBounds (top.removeFromLeft (presetW).withSizeKeepingCentre (presetW, 38));
    top.removeFromLeft (2);
    nextPresetButton.setBounds (top.removeFromLeft (stepW).withSizeKeepingCentre (stepW, utilH));
    top.removeFromLeft (6);
    undoButton.setBounds (top.removeFromLeft (utilH).withSizeKeepingCentre (utilH, utilH));
    top.removeFromLeft (3);
    redoButton.setBounds (top.removeFromLeft (utilH).withSizeKeepingCentre (utilH, utilH));
    top.removeFromLeft (5);
    abButton.setBounds (top.removeFromLeft (36).withSizeKeepingCentre (36, utilH));
    top.removeFromLeft (3);
    copyAbButton.setBounds (top.removeFromLeft (46).withSizeKeepingCentre (46, utilH));

    // Hero: ring gauge | readout strip + display (center) | always-visible stereo meter strip (right)
    r.removeFromTop (16);
    auto hero = r.removeFromTop (heroH);
    gauge.setBounds (hero.removeFromLeft (208).withSizeKeepingCentre (208, 208));
    hero.removeFromLeft (18);
    meterStrip.setBounds (hero.removeFromRight (84));
    hero.removeFromRight (12);
    readoutArea = hero.removeFromTop (22);
    if (warningButton.isVisible())
        warningButton.setBounds (
            readoutArea.removeFromRight (std::min (readoutArea.getWidth() / 2 + 60, warningButton.idealWidth (22))));
    else if (updateButton.isVisible())
        updateButton.setBounds (
            readoutArea.removeFromRight (std::min (readoutArea.getWidth() / 2, updateButton.idealWidth (22))));
    hero.removeFromTop (8);
    visualizer.setBounds (hero);

    // Page tabs (left) | Display view selector + GR scale + quick SC listen (right)
    r.removeFromTop (18);
    auto tabRow = r.removeFromTop (30);
    tabsBox = tabRow.removeFromLeft (532);
    {
        auto t = tabsBox;
        const int w = t.getWidth() / kNumPages;
        for (int i = 0; i < kNumPages; ++i)
            pageTabs[(size_t) i]->setBounds (i == kNumPages - 1 ? t : t.removeFromLeft (w));
    }
    scListenButton.setBounds (tabRow.removeFromRight (34).withSizeKeepingCentre (34, 28));
    tabRow.removeFromRight (4);
    grScaleButton.setBounds (tabRow.removeFromRight (58).withSizeKeepingCentre (58, 28));
    tabRow.removeFromRight (6);
    viewTabsBox = tabRow.removeFromRight (std::max (150, tabRow.getWidth() - 8));
    {
        auto v = viewTabsBox;
        const int w = v.getWidth() / 3;
        for (int i = 0; i < 3; ++i)
            viewTabs[(size_t) i]->setBounds (i == 2 ? v : v.removeFromLeft (w));
    }
    r.removeFromTop (14);

    // Page card: header (choices left, switches right), hairline, then a row of knobs
    cardArea = r;
    auto card = r.reduced (18, 0);
    auto header = card.removeFromTop (44).withSizeKeepingCentre (card.getWidth(), 30);
    cardDividerY = cardArea.getY() + 44;

    auto left = [&header] (juce::Component& c, int w)
    {
        c.setBounds (header.removeFromLeft (w));
        header.removeFromLeft (8);
    };
    auto right = [&header] (juce::ToggleButton& t)
    {
        t.setBounds (header.removeFromRight (DashboardLookAndFeel::toggleWidth (t)));
        header.removeFromRight (20);
    };
    switch (page)
    {
    case Page::Main:
        left (*styleMenu, styleMenu->idealWidth());
        left (*releaseSyncMenu, releaseSyncMenu->idealWidth());
        right (autoMakeupToggle);
        right (autoReleaseToggle);
        right (feedbackToggle);
        break;
    case Page::Dynamics:
        left (*modeMenu, modeMenu->idealWidth());
        break;
    case Page::Spectral:
        break;
    case Page::Sidechain:
        left (*stereoMenu, stereoMenu->idealWidth());
        left (*syncMenu, syncMenu->idealWidth());
        right (extScToggle);
        right (midiScToggle);
        break;
    case Page::Color:
        left (*characterMenu, characterMenu->idealWidth());
        left (*drivePosMenu, drivePosMenu->idealWidth());
        right (tpCeilingToggle);
        right (softClipToggle);
        break;
    case Page::Output:
        left (*osMenu, osMenu->idealWidth());
        left (*osPhaseMenu, osPhaseMenu->idealWidth());
        left (*listenMenu, listenMenu->idealWidth());
        break;
    case Page::Ai:
        left (*profileMenu, profileMenu->idealWidth());
        left (*goalMenu, goalMenu->idealWidth());
        matchButton.setBounds (header.removeFromRight (matchButton.idealWidth (30)));
        break;
    }

    auto knobRow = card.withTrimmedTop (12).withTrimmedBottom (12);
    int pageKnobCount = 0;
    for (int i = 0; i < knobs.size(); ++i)
        if (knobPages[(size_t) i] == page) ++pageKnobCount;
    const int cols = std::max (6, pageKnobCount);
    const int gap = cols > 6 ? 10 : 16;
    const int knobW = (knobRow.getWidth() - gap * (cols - 1)) / cols;
    for (int i = 0; i < knobs.size(); ++i)
        if (knobPages[(size_t) i] == page)
        {
            knobs[i]->setBounds (knobRow.removeFromLeft (knobW));
            knobRow.removeFromLeft (gap);
        }
    aiStatusArea = knobRow.withTrimmedLeft (12);
}

// ------------------------------------------------------------------------------------------- state
void justCompEditor::refreshControls()
{
    const bool learning = proc.isLearning();
    learnButton.setButtonText (learnButtonText());
    learnButton.setIcon (learning && !proc.canFinishLearn() ? icons::close() : icons::sparkle());
    learnButton.setColour (juce::TextButton::buttonColourId,
                           learning ? juce::Colours::white.withAlpha (0.14f) : Palette::text);
    learnButton.setColour (juce::TextButton::textColourOffId, learning ? Palette::text : Palette::bgBottom);

    presetButton.setButtonText (proc.presetName());
    undoButton.setEnabled (proc.canUndo());
    redoButton.setEnabled (proc.canRedo());
    const bool slotB = proc.getActiveAbSlot() == 1;
    abButton.setButtonText (slotB ? "B" : "A");
    abButton.setToggleState (slotB, juce::dontSendNotification);
    copyAbButton.setButtonText (slotB ? "B>A" : "A>B");

    const int listenIdx = juce::roundToInt (proc.parameters().getRawParameterValue ("listen")->load());
    deltaButton.setToggleState (listenIdx == (int) ListenMode::Delta, juce::dontSendNotification);
    scListenButton.setToggleState (listenIdx == (int) ListenMode::Sidechain, juce::dontSendNotification);

    resized();
    repaint();
}

void justCompEditor::timerCallback()
{
    lastTel = proc.getTelemetry();
    undoButton.setEnabled (proc.canUndo());
    redoButton.setEnabled (proc.canRedo());
    const int listenIdx = (int) lastTel.baseParams.listen;
    deltaButton.setToggleState (listenIdx == (int) ListenMode::Delta, juce::dontSendNotification);
    scListenButton.setToggleState (listenIdx == (int) ListenMode::Sidechain, juce::dontSendNotification);
    if (learnButton.getButtonText() != learnButtonText() || presetButton.getButtonText() != proc.presetName())
        refreshControls();

    // Gauge: learn progress, bypass, or gain change with a short peak hold (60 Hz)
    if (lastTel.gainReductionDb >= peakHoldGrDb)
    {
        peakHoldGrDb = lastTel.gainReductionDb;
        peakHoldFrames = 70;
    }
    else if (peakHoldFrames > 0)
        --peakHoldFrames;
    else
        peakHoldGrDb = std::max (0.0f, peakHoldGrDb * 0.96f - 0.025f);

    const float grMax = currentGrScaleDb();
    const bool rideOn =
        proc.parameters().getRawParameterValue ("auto_ride")->load() > 0.5f && !lastTel.baseParams.bypass;
    const auto& eff = lastTel.effectiveParams;
    Gauge::State gs;
    if (lastTel.learning)
    {
        const float heardSec = lastTel.learnProgress * (float) justCompProcessor::kLearnFramesNeeded * 0.01f;
        gs.caption = lastTel.waitingForAudio ? "PLAY AUDIO" : "LISTENING";
        gs.fraction = lastTel.learnProgress;
        gs.value = juce::String (heardSec, 1) + " s";
        gs.unit = lastTel.waitingForAudio ? "paused, waiting for audio"
                  : proc.canFinishLearn() ? "of 15 s" + dot() + "Finish when ready"
                                          : "of 15 s";
    }
    else if (lastTel.baseParams.bypass)
    {
        gs.caption = "BYPASSED";
        gs.value = "OFF";
        gs.unit = "pass-through";
    }
    else
    {
        const bool boost = lastTel.gainIsBoost && lastTel.gainReductionDb > 0.05f;
        gs.caption = eff.listen == ListenMode::Delta       ? "LISTEN" + dot() + "DELTA"
                     : eff.listen == ListenMode::Sidechain ? "LISTEN" + dot() + "SC"
                     : eff.mode == CompMode::Compress
                         ? juce::String ("GAIN REDUCTION")
                         : juce::String (modeName (eff.mode)).toUpperCase() + (boost ? " LIFT" : " CUT");
        gs.fraction = juce::jlimit (0.0, 1.0, (double) lastTel.gainReductionDb / (double) grMax);
        gs.peakFraction = peakHoldGrDb > 0.25f ? juce::jlimit (0.0, 1.0, (double) peakHoldGrDb / (double) grMax) : -1.0;
        gs.autoRideGlow = rideOn && lastTel.ride.active;
        gs.warnTint = lastTel.gainReductionDb > grMax * 0.65f;
        gs.value =
            lastTel.gainReductionDb > 0.05f ? (boost ? "+" : "-") + juce::String (lastTel.gainReductionDb, 1) : "0.0";
        const juce::String ratioTxt =
            eff.ratio >= 99.5f ? juce::String::fromUTF8 ("\xe2\x88\x9e:1") : juce::String (eff.ratio, 1) + ":1";
        gs.unit = ratioTxt + dot() + styleName (eff.style);
    }
    gauge.set (gs);

    std::array<justCompProcessor::ScopePoint, justCompProcessor::kScopePoints> hist{};
    proc.copyScopeHistory (hist);
    visualizer.update (lastTel, hist, rideOn);
    meterStrip.update (lastTel);
    if (visualizer.getMode() == DynamicsVisualizer::Mode::Spectrum)
    {
        proc.copySidechainHistory (scHistory);
        visualizer.pushSidechain (scHistory.data(), (int) scHistory.size());
    }

    const bool autoMakeupActive = eff.autoLufsMatch && std::fabs (lastTel.autoLufsTrimDb) > 0.05f;
    knob ("threshold")->setEffectiveValue (eff.thresholdDb, rideOn);
    knob ("attack")->setEffectiveValue (eff.attackMs, rideOn);
    knob ("release")->setEffectiveValue (eff.releaseMs, rideOn || lastTel.releaseSynced);
    knob ("ratio")->setEffectiveValue (eff.ratio, rideOn);
    if (auto* hp = knob ("sc_hpf")) hp->setEffectiveValue (eff.scHpfHz, rideOn);

    const auto w = proc.currentWarning (lastTel);
    if (w.text != warning.text)
    {
        warning = w;
        warningButton.setButtonText (w.text);
        warningButton.setVisible (w.text.isNotEmpty());
        resized();
        repaint (readoutArea);
    }

    const auto newer = updates->newerVersion();
    const bool showUpdate =
        warning.text.isEmpty() && newer.isNotEmpty() && !justcomp::UpdateCheck::wasDismissed (newer);
    if (showUpdate != updateButton.isVisible())
    {
        updateButton.setButtonText ("justComp " + newer + " is out");
        updateButton.setVisible (showUpdate);
        resized();
    }
    knob ("makeup")->setEffectiveValue (eff.makeupDb + lastTel.autoLufsTrimDb,
                                        (rideOn || autoMakeupActive) && !lastTel.baseParams.bypass);

    repaint (readoutArea);
    if (page == Page::Ai) repaint (aiStatusArea);
}

// ------------------------------------------------------------------------------------------- paint
void justCompEditor::paint (juce::Graphics& g)
{
    paintBackground (g, getLocalBounds());

    // Wordmark
    const int baseline = baselineFor (wordmarkBold(), topRow);
    const int x = wordmarkArea.getX() + 2;
    g.setColour (Palette::text.withAlpha (0.88f));
    g.setFont (wordmarkLight());
    g.drawSingleLineText ("just", x, baseline);
    g.setFont (wordmarkBold());
    g.drawSingleLineText (
        "Comp", x + juce::roundToInt (juce::GlyphArrangement::getStringWidth (wordmarkLight(), "just")), baseline);

    // Pill outlines behind segmented controls that are showing
    auto pillBox = [&g] (juce::Rectangle<int> box)
    {
        const auto pill = box.toFloat().reduced (0.5f);
        g.setColour (juce::Colours::black.withAlpha (0.24f));
        g.fillRoundedRectangle (pill, pill.getHeight() * 0.5f);
        g.setColour (Palette::panelBorder.withMultipliedAlpha (1.6f));
        g.drawRoundedRectangle (pill, pill.getHeight() * 0.5f, 1.0f);
    };
    pillBox (tabsBox);
    pillBox (viewTabsBox);

    // The page card (same translucent card + hairline as the display)
    {
        const auto card = cardArea.toFloat();
        g.setColour (Palette::panelFill);
        g.fillRoundedRectangle (card, 12.0f);
        g.setColour (Palette::panelBorder);
        g.drawRoundedRectangle (card.reduced (0.5f), 12.0f, 1.0f);
        g.setColour (Palette::hairline);
        g.drawHorizontalLine (cardDividerY, card.getX() + 1.0f, card.getRight() - 1.0f);
    }

    // Readout strip: INPUT / OUTPUT LUFS, True Peak, latency
    {
        auto a = readoutArea;
        const bool hasSignal = lastTel.inputLufs > -68.0f || lastTel.outputLufs > -68.0f;
        auto item = [&] (const juce::String& caption, const juce::String& value)
        {
            g.setFont (capsFont (9.5f));
            g.setColour (Palette::dim);
            const int cw = (int) std::ceil (juce::GlyphArrangement::getStringWidth (capsFont (9.5f), caption)) + 7;
            g.drawText (caption, a.removeFromLeft (cw), juce::Justification::centredLeft, false);
            g.setFont (font (Weight::Regular, 13.0f));
            g.setColour (hasSignal ? Palette::text : Palette::faint);
            const int vw =
                (int) std::ceil (juce::GlyphArrangement::getStringWidth (font (Weight::Regular, 13.0f), value)) + 16;
            g.drawText (value, a.removeFromLeft (vw), juce::Justification::centredLeft, false);
        };
        const juce::String inCaption = lastTel.tempoSync                       ? "SYNC"
                                       : lastTel.effectiveParams.midiSidechain ? "MIDI"
                                       : lastTel.effectiveParams.extSidechain  ? "SC"
                                                                               : "IN";
        item (inCaption, lastTel.inputLufs > -68.0f ? juce::String (lastTel.inputLufs, 1) + " LUFS" : "--");
        item ("OUT", lastTel.outputLufs > -68.0f ? juce::String (lastTel.outputLufs, 1) + " LUFS" : "--");
        if (lastTel.effectiveParams.autoLufsMatch && hasSignal) item ("AUTO", signedDb (lastTel.autoLufsTrimDb));
        g.setFont (capsFont (9.5f));
        g.setColour (Palette::faint);
        if (!warningButton.isVisible() && !updateButton.isVisible())
            g.drawText ("LAT " + juce::String (lastTel.latencySamples), readoutArea, juce::Justification::centredRight,
                        false);
    }

    // AI page: what Smart Learn found (+ Dynamics Spectral Ducking indicator)
    if (page == Page::Spectral)
    {
        auto h = cardArea.reduced (28, 0).removeFromTop (44);
        g.setFont (capsFont (10.0f));
        g.setColour (Palette::dim);
        g.drawText ("16-band dynamic EQ" + dot() + "0 samples latency", h, juce::Justification::centredLeft, false);
        if (lastTel.effectiveParams.extSidechain && !lastTel.effectiveParams.midiSidechain &&
            lastTel.effectiveParams.spectral > 0.01f)
        {
            g.setColour (Palette::accentTo);
            g.drawText ("SPECTRAL DUCK ACTIVE", h, juce::Justification::centredRight, false);
        }
    }

    if (page == Page::Ai)
    {
        auto a = aiStatusArea;
        g.setFont (capsFont (10.5f));
        g.setColour (Palette::dim);
        g.drawText ("LAST SMART LEARN", a.removeFromTop (rowH), juce::Justification::centredLeft, false);
        const auto summary = proc.statusLine();
        g.setFont (font (Weight::Regular, 14.0f));
        g.setColour (summary.isNotEmpty() ? Palette::text : Palette::faint);
        g.drawFittedText (summary.isNotEmpty() ? summary : "Play audio and press Learn.", a.removeFromTop (22),
                          juce::Justification::centredLeft, 1);
        const auto why = proc.explanation();
        if (why.isNotEmpty())
        {
            g.setFont (font (Weight::Regular, 12.5f));
            g.setColour (Palette::dim);
            g.drawFittedText (why, a.removeFromTop (48), juce::Justification::topLeft, 3, 1.0f);
        }
        else if (lastTel.detectedConfidence > 0.35f)
        {
            g.setColour (Palette::dim);
            g.drawText ("Hearing: " + juce::String (profileName (lastTel.detectedProfile)).toLowerCase() + dot() +
                            "crest " + juce::String (lastTel.crestDb, 1) + " dB",
                        a.removeFromTop (rowH), juce::Justification::centredLeft, false);
        }
    }
}
