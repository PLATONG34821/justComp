// Shared by the just plug-ins: edit justAudio/shared/src/plugin/ui/LearnPanel.h, then run python3 shared/sync.py.
#pragma once

#include "../PluginProcessor.h"
#include "ThemeButtons.h"

namespace justcomp::ui
{
/** The reference chooser and result readout. Product-specific Source/Goal/Unmask controls stay in the editor. */
class LearnPanel
{
public:
    struct Style
    {
        const char* hint;
        float titleSize, detailSize;
        int titleHeight, detailHeight, hearingHeight;
        float hearingSize;
        bool lowercaseProfile;
    };

    void attach (juce::Component&, justCompProcessor&, const juce::String& tooltip, const juce::String& dialogTitle,
                 std::function<void()> refresh);
    void paint (juce::Graphics&, const justCompProcessor&, const justCompProcessor::Telemetry&, Style) const;

    PillButton matchButton{ "Match Reference" };
    juce::Rectangle<int> resultArea;

private:
    std::unique_ptr<juce::FileChooser> chooser;
};
} // namespace justcomp::ui
