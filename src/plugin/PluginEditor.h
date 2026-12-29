#pragma once

#include "PluginProcessor.h"
#include "ui/EditorHeader.h"
#include "ui/EditorLayout.h"
#include "ui/Gauge.h"
#include "ui/LearnPanel.h"
#include "ui/ParameterWidgets.h"
#include "ui/Theme.h"
#include "ui/Widgets.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <memory>
#include <vector>

/** The plug-in window (900 x 566). Shared dark-glass visual language across the just suite (charcoal + glass sheen, ring gauge, caps labels,
    big light numbers, segmented bars, pill tabs) in a layout of its own:
      top bar   Presets, Undo/Redo, A/B, A>B | "justComp" | Learn, Auto-Ride, Delta, Bypass
      hero      Gain-reduction ring (left) | IN / OUT readout + display that follows the page (right)
      pages     MAIN       the big controls + Style + Auto Makeup
                DYNAMICS   mode, hold, range, floor, RMS, peak/RMS release, crest   (display: transfer curve)
                SPECTRAL   amount, low/high bounds, tilt, selectivity    (display: spectrum + live band cuts)
                SIDECHAIN  ext SC, MIDI, tempo sync, L/R | M/S, gain, filters, link (display: SC EQ spectrum)
                COLOR      drive, character, pre/post, soft clip, true-peak ceiling
                OUTPUT     oversampling, listen, input / output trims, lookahead
                AI         source profile, intensity, last Smart Learn result */
class justCompEditor final : public juce::AudioProcessorEditor, private juce::ChangeListener, private juce::Timer
{
public:
    explicit justCompEditor (justCompProcessor&);
    ~justCompEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    enum class Page
    {
        Main,
        Dynamics,
        Spectral,
        Sidechain,
        Color,
        Output,
        Ai
    };

    void changeListenerCallback (juce::ChangeBroadcaster*) override { refreshControls(); }
    void timerCallback() override;
    void refreshControls();
    void showPage (Page);
    void setVisualizerMode (justcomp::ui::DynamicsVisualizer::Mode);
    float currentGrScaleDb() const;
    void toggleListenMode (justcomp::ListenMode targetMode);
    void showPresetMenu();
    justcomp::ui::Knob& addKnob (const char* id, const char* label, std::function<juce::String (float)> fmt,
                                 bool bipolar, Page page);
    justcomp::ui::Knob* knob (const juce::String& paramId) const;
    justcomp::ui::ChoiceMenu& addMenu (std::unique_ptr<justcomp::ui::ChoiceMenu>&, const char* id, const char* caption);

    justCompProcessor& proc;
    justcomp::ui::DashboardLookAndFeel lnf;

    Page page = Page::Main;
    juce::Rectangle<int> readoutArea;
    justcomp::ui::EditorHeader topBar{ proc };
    justcomp::ui::AlertBar alerts{ proc };
    justcomp::ui::ControlPanel panel{ 44, 20 };
    justcomp::ui::LearnPanel learnPanel;
    justcomp::ui::PillButton autoRideButton{ "Auto-Ride", justcomp::ui::icons::pulse() };
    std::unique_ptr<juce::ButtonParameterAttachment> autoRideAttachment;
    std::unique_ptr<juce::FileChooser> presetChooser;

    // Hero
    justcomp::ui::Gauge gauge{ { .valueText = 0.21f, .valueWidth = 0.72f, .unitText = 0.052f, .ticks = true } };
    justcomp::ui::DynamicsVisualizer visualizer;
    justcomp::ui::StereoMeterStrip meterStrip;
    bool showCurveOnMain = false;
    int grScaleIndex = 1; // 0 = 6 dB, 1 = 18 dB, 2 = 36 dB
    std::array<float, justCompProcessor::kScHistory> scHistory{};

    // Top bar quick Delta listen
    justcomp::ui::PillButton deltaButton{ juce::String::fromUTF8 ("\xce\x94") };

    // View mode strip, zoomable GR scale & quick Sidechain listen
    justcomp::ui::TabStrip<justcomp::ui::DynamicsVisualizer::Mode> viewTabs;
    justcomp::ui::PillButton grScaleButton{ juce::String::fromUTF8 ("\xc2\xb1"
                                                                    "18 dB") };
    justcomp::ui::PillButton scListenButton{ "SC" };

    // Page tabs + controls (all direct children; each belongs to one page).
    // As in justStem, the pill strip is navigation only. Each page is one card:
    // choices as menus on the left of its header, switches on the right, knobs below.
    justcomp::ui::TabStrip<Page> pageTabs;
    juce::OwnedArray<justcomp::ui::Knob> knobs;
    std::vector<Page> knobPages;
    juce::StringArray knobIds;

    justcomp::ui::PillButton moreButton{ "More", justcomp::ui::icons::plus() };
    std::unique_ptr<justcomp::ui::ChoiceMenu> styleMenu, modeMenu, stereoMenu, osMenu, osPhaseMenu, listenMenu,
        profileMenu, goalMenu, characterMenu, drivePosMenu, syncMenu, releaseSyncMenu;
    juce::ToggleButton autoMakeupToggle{ "Auto Makeup" }, feedbackToggle{ "Feedback" },
        autoReleaseToggle{ "Auto Release" }, extScToggle{ "Ext SC" }, midiScToggle{ "MIDI" },
        softClipToggle{ "Soft Clip" }, tpCeilingToggle{ "True Peak" };
    std::unique_ptr<juce::ButtonParameterAttachment> autoMakeupAttachment, feedbackAttachment, autoReleaseAttachment,
        extScAttachment, midiScAttachment, softClipAttachment, tpCeilingAttachment;

    justCompProcessor::Telemetry lastTel{};
    float peakHoldGrDb = 0.0f;
    int peakHoldFrames = 0;
    int visualDragDepth = 0;
    juce::String lastReadoutKey, lastAiKey;
    bool lastSpectralDuck = false;

    juce::TooltipWindow tooltips{ this, 650 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (justCompEditor)
};
