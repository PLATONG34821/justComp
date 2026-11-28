#pragma once

#include "PluginProcessor.h"
#include "ui/Theme.h"
#include "ui/Widgets.h"
#include "../io/UpdateCheck.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <memory>
#include <vector>

/** The plug-in window (900 x 566). justStem's look (charcoal + glass sheen, ring gauge, caps labels,
    big light numbers, segmented bars, pill tabs) in a layout of its own:
      top bar   Preset name (menu) | "justComp" | Learn, Auto-Ride, Bypass
      hero      Gain-reduction ring (left) | IN / OUT readout + display that follows the page (right)
      pages     MAIN       six big controls + Style + Auto Makeup
                DYNAMICS   mode, knee, hold, range, floor, RMS          (display: transfer curve)
                SIDECHAIN  ext SC, L/R | M/S, gain, filters, link       (display: SC EQ spectrum)
                OUTPUT     oversampling, soft clip, listen, lookahead
                AI         source profile, intensity, last Smart Learn result */
class justCompEditor final : public juce::AudioProcessorEditor,
                             private juce::ChangeListener,
                             private juce::Timer
{
public:
    explicit justCompEditor (justCompProcessor&);
    ~justCompEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    enum class Page { Main, Dynamics, Sidechain, Output, Ai };

    void changeListenerCallback (juce::ChangeBroadcaster*) override { refreshControls(); }
    void timerCallback() override;
    void refreshControls();
    juce::String learnButtonText() const;
    void showPage (Page);
    void showPresetMenu();
    void chooseReference();
    justcomp::ui::Knob& addKnob (const char* id, const char* label, std::function<juce::String (float)> fmt, bool bipolar, Page page);
    justcomp::ui::Knob* knob (const juce::String& paramId) const;
    justcomp::ui::ChoiceMenu& addMenu (std::unique_ptr<justcomp::ui::ChoiceMenu>&, const char* id, const char* caption);
    void setupToggle (juce::ToggleButton&, const char* paramId, const juce::String& tooltip, std::unique_ptr<juce::ButtonParameterAttachment>&);
    void setupPill (justcomp::ui::PillButton&, const juce::String& name, const juce::String& tooltip, juce::Colour onColour);

    justCompProcessor& proc;
    justcomp::ui::DashboardLookAndFeel lnf;

    Page page = Page::Main;
    juce::Rectangle<int> topRow, wordmarkArea, readoutArea, tabsBox, aiStatusArea;
    juce::Rectangle<int> cardArea; // the page's card: header (menus | switches), hairline, knobs
    int cardDividerY = 0;

    // Top bar
    justcomp::ui::PillButton presetButton;
    justcomp::ui::PillButton undoButton { {}, justcomp::ui::icons::reset() };
    justcomp::ui::PillButton redoButton { {}, justcomp::ui::icons::redo() };
    justcomp::ui::PillButton abButton { "A" };
    justcomp::ui::PillButton copyAbButton { "A>B" };
    justcomp::ui::PillButton learnButton { "Learn", justcomp::ui::icons::sparkle() };
    justcomp::ui::PillButton autoRideButton { "Auto-Ride", justcomp::ui::icons::pulse() };
    justcomp::ui::PillButton bypassButton { {}, justcomp::ui::icons::power() };
    std::unique_ptr<juce::ButtonParameterAttachment> autoRideAttachment, bypassAttachment;
    std::unique_ptr<juce::FileChooser> presetChooser, referenceChooser;
    justcomp::ui::PillButton warningButton;  // shows the current problem; click applies its fix
    justcomp::ui::PillButton updateButton;   // "justComp x.y is out" (when no warning is showing)
    juce::SharedResourcePointer<justcomp::UpdateCheck> updates;
    justCompProcessor::Warning warning;

    // Hero
    justcomp::ui::Gauge gauge;
    justcomp::ui::DynamicsVisualizer visualizer;
    bool showCurveOnMain = false;
    std::array<float, justCompProcessor::kScHistory> scHistory {};

    // Page tabs + controls (all direct children; each belongs to one page).
    // As in justStem, the pill strip is navigation only. Each page is one card:
    // choices as menus on the left of its header, switches on the right, knobs below.
    std::array<std::unique_ptr<justcomp::ui::TabButton>, 5> pageTabs;
    juce::OwnedArray<justcomp::ui::Knob> knobs;
    std::vector<Page> knobPages;
    juce::StringArray knobIds;

    justcomp::ui::PillButton matchButton { "Match Reference" };
    std::unique_ptr<justcomp::ui::ChoiceMenu> styleMenu, modeMenu, stereoMenu, osMenu, osPhaseMenu, listenMenu, profileMenu;
    juce::ToggleButton autoMakeupToggle { "Auto Makeup" }, feedbackToggle { "Feedback" },
                       autoReleaseToggle { "Auto Release" }, extScToggle { "Ext SC" }, softClipToggle { "Soft Clip" };
    std::unique_ptr<juce::ButtonParameterAttachment> autoMakeupAttachment, feedbackAttachment,
                                                     autoReleaseAttachment, extScAttachment, softClipAttachment;

    justCompProcessor::Telemetry lastTel {};
    float peakHoldGrDb = 0.0f;
    int peakHoldFrames = 0;

    juce::TooltipWindow tooltips { this, 650 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (justCompEditor)
};
