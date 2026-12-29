#pragma once

#include "PluginProcessor.h"
#include "ui/Gauge.h"
#include "ui/ParameterWidgets.h"
#include "ui/Theme.h"
#include "ui/Widgets.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <memory>
#include <vector>

/** The plug-in window (900 x 566). Shared dark-glass visual language across the just suite (charcoal + glass sheen, ring gauge, caps labels,
    big light numbers, segmented bars, pill tabs) in a layout of its own:
      top bar   Preset name (menu) | "justComp" | Learn, Auto-Ride, Bypass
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
    static constexpr int kNumPages = 7;

    void changeListenerCallback (juce::ChangeBroadcaster*) override { refreshControls(); }
    void timerCallback() override;
    void refreshControls();
    juce::String learnButtonText() const;
    void showPage (Page);
    void setVisualizerMode (justcomp::ui::DynamicsVisualizer::Mode);
    float currentGrScaleDb() const;
    void toggleListenMode (justcomp::ListenMode targetMode);
    void showPresetMenu();
    void chooseReference();
    justcomp::ui::Knob& addKnob (const char* id, const char* label, std::function<juce::String (float)> fmt,
                                 bool bipolar, Page page);
    justcomp::ui::Knob* knob (const juce::String& paramId) const;
    justcomp::ui::ChoiceMenu& addMenu (std::unique_ptr<justcomp::ui::ChoiceMenu>&, const char* id, const char* caption);
    void setupToggle (juce::ToggleButton&, const char* paramId, const juce::String& tooltip,
                      std::unique_ptr<juce::ButtonParameterAttachment>&);
    void setupPill (justcomp::ui::PillButton&, const juce::String& name, const juce::String& tooltip,
                    juce::Colour onColour);

    justCompProcessor& proc;
    justcomp::ui::DashboardLookAndFeel lnf;

    Page page = Page::Main;
    juce::Rectangle<int> wordmarkArea, readoutArea, tabsBox, aiStatusArea;
    juce::Rectangle<int> cardArea; // the page's card: header (menus | switches), hairline, knobs
    int cardDividerY = 0;

    // Top bar
    justcomp::ui::PillButton presetButton;
    justcomp::ui::PillButton undoButton{ {}, justcomp::ui::icons::reset() };
    justcomp::ui::PillButton redoButton{ {}, justcomp::ui::icons::redo() };
    justcomp::ui::PillButton abButton{ "A" };
    justcomp::ui::PillButton copyAbButton{ "A>B" };
    justcomp::ui::PillButton learnButton{ "Learn", justcomp::ui::icons::sparkle() };
    justcomp::ui::PillButton autoRideButton{ "Auto-Ride", justcomp::ui::icons::pulse() };
    justcomp::ui::PillButton bypassButton{ {}, justcomp::ui::icons::power() };
    std::unique_ptr<juce::ButtonParameterAttachment> autoRideAttachment, bypassAttachment;
    std::unique_ptr<juce::FileChooser> presetChooser, referenceChooser;
    justcomp::ui::PillButton warningButton; // shows the current problem; click applies its fix
    justcomp::ui::PillButton updateButton;  // "justComp x.y is out" (when no warning is showing)
    justCompProcessor::Warning warning;

    // Hero
    justcomp::ui::Gauge gauge{ { .valueText = 0.21f, .valueWidth = 0.72f, .unitText = 0.052f, .ticks = true } };
    justcomp::ui::DynamicsVisualizer visualizer;
    justcomp::ui::StereoMeterStrip meterStrip;
    bool showCurveOnMain = false;
    int grScaleIndex = 1; // 0 = 6 dB, 1 = 18 dB, 2 = 36 dB
    std::array<float, justCompProcessor::kScHistory> scHistory{};

    // Top bar preset stepping + quick Delta listen
    justcomp::ui::PillButton prevPresetButton{ "<" };
    justcomp::ui::PillButton nextPresetButton{ ">" };
    justcomp::ui::PillButton deltaButton{ juce::String::fromUTF8 ("\xce\x94") };

    // View mode strip, zoomable GR scale & quick Sidechain listen
    juce::Rectangle<int> viewTabsBox;
    std::array<std::unique_ptr<justcomp::ui::TabButton>, 3> viewTabs;
    justcomp::ui::PillButton grScaleButton{ juce::String::fromUTF8 ("\xc2\xb1"
                                                                    "18 dB") };
    justcomp::ui::PillButton scListenButton{ "SC" };

    // Page tabs + controls (all direct children; each belongs to one page).
    // As in justStem, the pill strip is navigation only. Each page is one card:
    // choices as menus on the left of its header, switches on the right, knobs below.
    std::array<std::unique_ptr<justcomp::ui::TabButton>, kNumPages> pageTabs;
    juce::OwnedArray<justcomp::ui::Knob> knobs;
    std::vector<Page> knobPages;
    juce::StringArray knobIds;

    justcomp::ui::PillButton moreButton{ "More", justcomp::ui::icons::plus() };
    justcomp::ui::PillButton matchButton{ "Match Reference" };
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
    juce::String lastCheckedUpdateVersion;
    bool cachedUpdateDismissed = false;
    bool lastSpectralDuck = false;

    juce::TooltipWindow tooltips{ this, 650 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (justCompEditor)
};
