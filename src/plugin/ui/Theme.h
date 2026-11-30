#pragma once

#include "../../core/AiEngine.h"

#include "ThemeCore.h"

/** justComp's colours, icons, buttons and LookAndFeel, on top of the shared just look (ThemeCore.h). */
namespace justcomp::ui
{
struct Palette : BasePalette
{
    static inline const juce::Colour rideGlow{ 0xff7cc4fa };

    /** Per-source colours, the same in every just plug-in (CONVENTIONS.md). */
    static juce::Colour forProfile (SourceProfile p);
};

namespace icons
{
const juce::Path& pulse(); // Live Auto-Ride
} // namespace icons

class PillButton final : public juce::TextButton
{
public:
    explicit PillButton (const juce::String& text = {}, juce::Path iconPath = {})
        : juce::TextButton (text), icon (std::move (iconPath))
    {
    }

    void setIcon (juce::Path p)
    {
        icon = std::move (p);
        repaint();
    }
    const juce::Path& getIcon() const { return icon; }
    int idealWidth (int height) const;
    float iconScale = 1.0f;

private:
    juce::Path icon;
};

class DashboardLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    DashboardLookAndFeel();
    juce::Typeface::Ptr getTypefaceForFont (const juce::Font&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    juce::Font getTextButtonFont (juce::TextButton&, int height) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool over, bool down) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool over, bool down) override;

    static int toggleWidth (const juce::ToggleButton&);
};
} // namespace justcomp::ui
