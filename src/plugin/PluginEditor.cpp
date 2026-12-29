#include "ui/PresetMenu.h"
#include "PluginEditor.h"

#include <algorithm>
#include <cmath>

using namespace justcomp;
using namespace justcomp::ui;

namespace
{
constexpr int windowW = 900, windowH = 566, margin = 28, heroH = 220;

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

    topBar.attach (
        *this,
        { .undoTip = "Undo last parameter or Smart Learn change",
          .learnTip = "Smart Learn: listens to 15 s of playing audio (pauses don't count) and sets up the compressor. "
                      "After 3 s you can press Finish to use what it heard.",
          .bypassTip = "Bypass (click-free, phase-aligned)",
          .openPresets = [this] { showPresetMenu(); },
          .refresh = [this] { refreshControls(); },
          .stepPreset = [this] (int step) { proc.stepPreset (step); } });
    setupPill (*this, autoRideButton, "Auto-Ride",
               "Live Auto-Ride: keeps adapting threshold, attack, release and HPF to the music", Palette::accentTo);
    autoRideAttachment = std::make_unique<juce::ButtonParameterAttachment> (*apvts.getParameter ("auto_ride"),
                                                                            autoRideButton, apvts.undoManager);
    setupPill (*this, deltaButton, "Delta Listen", "Audition only the gain difference applied by the compressor",
               Palette::accentTo);
    deltaButton.setClickingTogglesState (false);
    deltaButton.onClick = [this] { toggleListenMode (ListenMode::Delta); };
    alerts.attach (*this,
                   [this] (const justCompProcessor::Warning& warning)
                   {
                       proc.getUndoManager().beginNewTransaction ("Fix warning");
                       proc.applyWarningFix (warning);
                   });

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
            if (visualDragDepth++ == 0) proc.getUndoManager().beginNewTransaction ("Visual Edit");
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
            visualDragDepth = std::max (0, visualDragDepth - 1);
        }
    };
    visualizer.onClick = [this]
    {
        showCurveOnMain = !showCurveOnMain;
        setVisualizerMode (showCurveOnMain ? DynamicsVisualizer::Mode::Curve : DynamicsVisualizer::Mode::Scope);
    };

    pageTabs.attach (*this, "page ",
                     { { Page::Main, "Main" },
                       { Page::Dynamics, "Dynamics" },
                       { Page::Spectral, "Spectral" },
                       { Page::Sidechain, "Sidechain" },
                       { Page::Color, "Color" },
                       { Page::Output, "Output" },
                       { Page::Ai, "AI" } },
                     [this] (Page pg) { showPage (pg); });
    using View = DynamicsVisualizer::Mode;
    viewTabs.attach (*this, "view ", { { View::Scope, "Scope" }, { View::Curve, "Curve" }, { View::Spectrum, "EQ" } },
                     [this] (View mode) { setVisualizerMode (mode); });
    setupPill (*this, grScaleButton, "GR Scale", "Cycle gain-reduction meter range: +/-6, +/-18, +/-36 dB", {});
    grScaleButton.onClick = [this]
    {
        grScaleIndex = (grScaleIndex + 1) % 3;
        const float sc = currentGrScaleDb();
        grScaleButton.setButtonText (juce::String::fromUTF8 ("\xc2\xb1") + juce::String ((int) sc) + " dB");
        visualizer.setGrScaleDb (sc);
        meterStrip.setGrScaleDb (sc);
    };
    setupPill (*this, scListenButton, "SC Listen", "Audition the filtered detector / sidechain signal",
               Palette::accentTo);
    scListenButton.setClickingTogglesState (false);
    scListenButton.onClick = [this] { toggleListenMode (ListenMode::Sidechain); };

    // ---- MAIN
    setupPill (*this, moreButton, "More controls", "Show Knee, Makeup, Release Sync and Feedback", Palette::accentTo);
    moreButton.onClick = [this]
    {
        const bool full = moreButton.getToggleState();
        moreButton.setButtonText (full ? "Less" : "More");
        moreButton.setIcon (full ? icons::minus() : icons::plus());
        moreButton.setTooltip (full ? "Show only the five main knobs" : "Show Knee, Makeup, Release Sync and Feedback");
        const auto view = visualizer.getMode();
        showPage (Page::Main);
        setVisualizerMode (view);
    };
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
    setupToggle (*this, apvts, autoReleaseToggle, "auto_release",
                 "Program-dependent dual Peak/RMS release: fast after transients, smooth after sustained notes",
                 autoReleaseAttachment);
    setupToggle (*this, apvts, feedbackToggle, "feedback",
                 "True feedback detector: routes compressed output back into detector like classic hardware",
                 feedbackAttachment);
    setupToggle (*this, apvts, autoMakeupToggle, "auto_makeup", "Keeps output loudness matched to the input (BS.1770)",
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
        "spec_low", "Low", [] (float v) { return v <= 20.5f ? juce::String ("Full") : hz (v); }, false,
        Page::Spectral);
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
    setupToggle (*this, apvts, extScToggle, "ext_sc",
                 "Drive the detector from the DAW's sidechain input (enables spectral ducking when Spectral > 0%)",
                 extScAttachment);
    setupToggle (*this, apvts, midiScToggle, "midi_sc", "Drive the detector from incoming MIDI Note On/Off triggers",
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
    setupToggle (*this, apvts, tpCeilingToggle, "tp_ceiling",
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
    setupToggle (*this, apvts, softClipToggle, "soft_clip", "Anti-aliased soft clipper with adjustable ceiling",
                 softClipAttachment);

    // ---- AI
    addKnob ("intensity", "Intensity", pct, false, Page::Ai);
    addMenu (profileMenu, "profile", "Source")
        .setTooltip ("What Smart Learn should assume it is hearing (Auto detects it)");
    addMenu (goalMenu, "ai_goal", "Goal")
        .setTooltip ("Balanced, Transparent (Mastering), Punchy, Warm (Opto/FET), or Glue");
    learnPanel.attach (*this, proc,
                       "Pick a song you like: after Learn, justComp sets the compression so your track "
                       "gets the same loud-to-quiet spread",
                       "Choose a reference song", [this] { refreshControls(); });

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
Knob& justCompEditor::addKnob (const char* id, const char* label, std::function<juce::String (float)> fmt, bool bipolar,
                               Page pg)
{
    auto* k = knobs.add (new Knob (proc.parameters(), id, label, std::move (fmt), bipolar));
    k->setTooltip ("Drag up/down (Shift = fine), double-click to reset, click the value to type");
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
    if (m == DynamicsVisualizer::Mode::Scope || m == DynamicsVisualizer::Mode::Curve)
        showCurveOnMain = (m == DynamicsVisualizer::Mode::Curve);
    visualizer.setMode (m);
    viewTabs.setSelected (m);
}

// ------------------------------------------------------------------------------------------- pages
void justCompEditor::showPage (Page pg)
{
    page = pg;
    pageTabs.setSelected (pg);

    const bool fullMain = pg == Page::Main && moreButton.getToggleState();
    moreButton.setVisible (pg == Page::Main);
    for (int i = 0; i < knobs.size(); ++i)
    {
        const bool extra = knobIds[i] == "knee" || knobIds[i] == "makeup";
        knobs[i]->setVisible (knobPages[(size_t) i] == pg && (!extra || fullMain));
    }

    styleMenu->setVisible (pg == Page::Main);
    releaseSyncMenu->setVisible (fullMain);
    autoReleaseToggle.setVisible (pg == Page::Main);
    feedbackToggle.setVisible (fullMain);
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
    learnPanel.matchButton.setVisible (pg == Page::Ai);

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

    justcomp::ui::showPresetMenu (std::move (menu), *this, topBar.presetAnchor(), proc, presetChooser, "jcpreset",
                                  "My Preset.jcpreset", [this] { refreshControls(); });
}

// ------------------------------------------------------------------------------------------- layout
void justCompEditor::resized()
{
    auto r = getLocalBounds().reduced (margin, 0).withTrimmedTop (12).withTrimmedBottom (16);

    topBar.layout (r.removeFromTop (40), autoRideButton, &deltaButton);

    // Hero: ring gauge | readout strip + display (center) | always-visible stereo meter strip (right)
    r.removeFromTop (16);
    auto hero = r.removeFromTop (heroH);
    gauge.setBounds (hero.removeFromLeft (208).withSizeKeepingCentre (208, 208));
    hero.removeFromLeft (18);
    meterStrip.setBounds (hero.removeFromRight (84));
    hero.removeFromRight (12);
    readoutArea = alerts.layout (hero.removeFromTop (22));
    hero.removeFromTop (8);
    visualizer.setBounds (hero);

    // Page tabs (left) | Display view selector + GR scale + quick SC listen (right)
    r.removeFromTop (18);
    auto tabRow = r.removeFromTop (30);
    pageTabs.layout (tabRow.removeFromLeft (532));
    scListenButton.setBounds (tabRow.removeFromRight (34).withSizeKeepingCentre (34, 28));
    tabRow.removeFromRight (4);
    grScaleButton.setBounds (tabRow.removeFromRight (58).withSizeKeepingCentre (58, 28));
    tabRow.removeFromRight (6);
    viewTabs.layout (tabRow.removeFromRight (std::max (150, tabRow.getWidth() - 8)));
    r.removeFromTop (14);

    // Page card: header (choices left, switches right), hairline, then a row of knobs
    panel.layout (r);
    auto& header = panel.header;
    const auto card = panel.body;
    switch (page)
    {
    case Page::Main:
        panel.menu (*styleMenu);
        moreButton.setBounds (header.removeFromRight (88));
        header.removeFromRight (18);
        panel.toggle (autoMakeupToggle);
        panel.toggle (autoReleaseToggle);
        if (moreButton.getToggleState())
        {
            panel.toggle (feedbackToggle);
            panel.menu (*releaseSyncMenu);
        }
        break;
    case Page::Dynamics:
        panel.menu (*modeMenu);
        break;
    case Page::Spectral:
        break;
    case Page::Sidechain:
        panel.menu (*stereoMenu);
        panel.menu (*syncMenu);
        panel.toggle (extScToggle);
        panel.toggle (midiScToggle);
        break;
    case Page::Color:
        panel.menu (*characterMenu);
        panel.menu (*drivePosMenu);
        panel.toggle (tpCeilingToggle);
        panel.toggle (softClipToggle);
        break;
    case Page::Output:
        panel.menu (*osMenu);
        panel.menu (*osPhaseMenu);
        panel.menu (*listenMenu);
        break;
    case Page::Ai:
        panel.menu (*profileMenu);
        panel.menu (*goalMenu);
        learnPanel.matchButton.setBounds (header.removeFromRight (learnPanel.matchButton.idealWidth (30)));
        break;
    }

    const bool simple = page == Page::Main && !moreButton.getToggleState();
    auto knobRow = card.withTrimmedTop (simple ? 8 : 12).withTrimmedBottom (simple ? 26 : 12);
    int pageKnobCount = 0;
    for (int i = 0; i < knobs.size(); ++i)
        if (knobs[i]->isVisible()) ++pageKnobCount;
    const int cols = std::max (simple ? 5 : 6, pageKnobCount);
    const int gap = cols > 6 ? 10 : 16;
    const int knobW = (knobRow.getWidth() - gap * (cols - 1)) / cols;
    for (int i = 0; i < knobs.size(); ++i)
        if (knobs[i]->isVisible())
        {
            knobs[i]->setBounds (knobRow.removeFromLeft (knobW));
            knobRow.removeFromLeft (gap);
        }
    learnPanel.resultArea = knobRow.withTrimmedLeft (12);
}

// ------------------------------------------------------------------------------------------- state
void justCompEditor::refreshControls()
{
    topBar.refresh();

    const int listenIdx = juce::roundToInt (proc.parameters().getRawParameterValue ("listen")->load());
    deltaButton.setToggleState (listenIdx == (int) ListenMode::Delta, juce::dontSendNotification);
    scListenButton.setToggleState (listenIdx == (int) ListenMode::Sidechain, juce::dontSendNotification);

    resized();
    repaint();
}

void justCompEditor::timerCallback()
{
    const bool wasSynced = lastTel.releaseSynced;
    lastTel = proc.getTelemetry();
    if (wasSynced != lastTel.releaseSynced && page == Page::Main) repaint (panel.bounds);
    const int listenIdx = (int) lastTel.baseParams.listen;
    deltaButton.setToggleState (listenIdx == (int) ListenMode::Delta, juce::dontSendNotification);
    scListenButton.setToggleState (listenIdx == (int) ListenMode::Sidechain, juce::dontSendNotification);
    if (topBar.pollForChanges()) refreshControls();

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
        gs.fraction = lastTel.gainReductionDb / grMax;
        gs.peakFraction = peakHoldGrDb > 0.25f ? peakHoldGrDb / grMax : 0.0;
        gs.glow = rideOn && lastTel.ride.active;
        gs.warn = lastTel.gainReductionDb > grMax * 0.65f;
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

    alerts.update (lastTel);
    knob ("makeup")->setEffectiveValue (eff.makeupDb + lastTel.autoLufsTrimDb,
                                        (rideOn || autoMakeupActive) && !lastTel.baseParams.bypass);

    const bool hasSignal = lastTel.inputLufs > -68.0f || lastTel.outputLufs > -68.0f;
    const juce::String inCaption = lastTel.tempoSync                       ? "SYNC"
                                   : lastTel.effectiveParams.midiSidechain ? "MIDI"
                                   : lastTel.effectiveParams.extSidechain  ? "SC"
                                                                           : "IN";
    const juce::String rKey =
        inCaption + "|" + (hasSignal ? "1" : "0") + "|" +
        (lastTel.inputLufs > -68.0f ? juce::String (lastTel.inputLufs, 1) : "--") + "|" +
        (lastTel.outputLufs > -68.0f ? juce::String (lastTel.outputLufs, 1) : "--") + "|" +
        (lastTel.effectiveParams.autoLufsMatch && hasSignal ? juce::String (lastTel.autoLufsTrimDb, 1) : "") + "|" +
        juce::String (lastTel.latencySamples) + "|" + (alerts.visible() ? "1" : "0");
    if (rKey != lastReadoutKey)
    {
        lastReadoutKey = rKey;
        repaint (readoutArea);
    }
    if (page == Page::Spectral)
    {
        const bool spectralDuck = lastTel.effectiveParams.extSidechain && lastTel.sidechainBusConnected &&
                                  !lastTel.effectiveParams.midiSidechain && lastTel.effectiveParams.spectral > 0.01f;
        if (spectralDuck != lastSpectralDuck)
        {
            lastSpectralDuck = spectralDuck;
            repaint (panel.bounds.withHeight (panel.headerHeight));
        }
    }
    if (page == Page::Ai)
    {
        const juce::String aKey = proc.statusLine() + "|" + proc.explanation() + "|" +
                                  juce::String ((int) lastTel.detectedProfile) + "|" +
                                  juce::String (lastTel.detectedConfidence > 0.35f ? lastTel.crestDb : -1.0f, 1);
        if (aKey != lastAiKey)
        {
            lastAiKey = aKey;
            repaint (learnPanel.resultArea);
        }
    }
}

// ------------------------------------------------------------------------------------------- paint
void justCompEditor::paint (juce::Graphics& g)
{
    paintBackground (g, getLocalBounds());

    topBar.paint (g);
    pageTabs.paint (g);
    viewTabs.paint (g);
    panel.paint (g);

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
        if (!alerts.visible())
            g.drawText ("LAT " + juce::String (lastTel.latencySamples), readoutArea, juce::Justification::centredRight,
                        false);
    }

    if (page == Page::Main && !moreButton.getToggleState())
    {
        g.setFont (font (Weight::Regular, 12.0f));
        g.setColour (Palette::dim);
        const auto hint = [&] (const char* id, const char* text)
        {
            const auto bounds = knob (id)->getBounds();
            g.drawText (text, bounds.withY (bounds.getBottom()).withHeight (17), juce::Justification::centred, false);
        };
        hint ("threshold", "Trigger level");
        hint ("ratio", "Strength");
        hint ("attack", "How fast it starts");
        hint ("release", lastTel.releaseSynced ? "Tempo sync: see More" : "How fast it recovers");
        hint ("mix", "Dry to wet");
    }

    if (page == Page::Spectral)
    {
        auto h = panel.bounds.reduced (28, 0).removeFromTop (panel.headerHeight);
        g.setFont (capsFont (10.0f));
        g.setColour (Palette::dim);
        g.drawText ("16-band dynamic EQ" + dot() + "0 samples latency", h, juce::Justification::centredLeft, false);
        if (lastTel.effectiveParams.extSidechain && lastTel.sidechainBusConnected &&
            !lastTel.effectiveParams.midiSidechain && lastTel.effectiveParams.spectral > 0.01f)
        {
            g.setColour (Palette::accentTo);
            g.drawText ("SPECTRAL DUCK ACTIVE", h, juce::Justification::centredRight, false);
        }
    }

    if (page == Page::Ai)
        learnPanel.paint (g, proc, lastTel,
                          { .hint = "Play audio and press Learn.",
                            .titleSize = 10.5f,
                            .detailSize = 12.5f,
                            .titleHeight = 38,
                            .detailHeight = 48,
                            .hearingHeight = 38,
                            .hearingSize = 14.0f,
                            .lowercaseProfile = true });
}
