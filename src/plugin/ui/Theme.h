#pragma once

#include "../../core/AiEngine.h"

#include <juce_gui_basics/juce_gui_basics.h>

/** Dark automotive-dashboard visual system shared with sibling plug-in justStem:
    charcoal gradient with diagonal glass sheen, translucent hairline cards, embedded Inter
    typography, Phosphor thin line icons, and muted per-source accents. */
namespace justcomp::ui
{
struct Palette
{
    static inline const juce::Colour
        bgTop { 0xff2c2d30 }, bgBottom { 0xff141517 },
        panelFill { 0x0bffffff }, panelBorder { 0x1affffff }, hairline { 0x14ffffff },
        text { 0xffeeeeef }, dim { 0xff9a9ca1 }, faint { 0xff5f6268 },
        accentFrom { 0xff2c5a99 }, accentTo { 0xffa8cbf2 },
        rideGlow { 0xff7cc4fa },
        highlight { 0xffffd23f },
        warn { 0xffe9a23b }, bad { 0xffe5534b };

    /** Signature stem/profile colours matching justStem (Auto, Vocal, Drums, Bass, Bus). */
    static juce::Colour forProfile (SourceProfile p);
};

enum class Weight { ExtraLight, Light, Regular, SemiBold };

juce::Font font (Weight, float size, float tracking = 0.0f);

constexpr float capsTracking = 0.14f;
inline juce::Font capsFont (float size = 11.5f) { return font (Weight::Regular, size, capsTracking); }

inline float baselineOffset (const juce::Font& f) { return (f.getAscent() - f.getDescent()) * 0.5f; }
inline int baselineFor (const juce::Font& f, juce::Rectangle<int> row)
{
    return juce::roundToInt ((float) row.getCentreY() + baselineOffset (f));
}

void paintBackground (juce::Graphics&, juce::Rectangle<int> area);

namespace icons
{
    const juce::Path& sparkle(); // AI Learn
    const juce::Path& pulse();   // Live Auto-Ride
    const juce::Path& power();   // Bypass
    const juce::Path& close();   // Cancel
    const juce::Path& plus();    // Intensity +
    const juce::Path& minus();   // Intensity -
    const juce::Path& reset();   // Undo / Reset defaults
    const juce::Path& redo();    // Redo
} // namespace icons

void drawIcon (juce::Graphics&, const juce::Path& icon, juce::Rectangle<float> area, juce::Colour);

class PillButton final : public juce::TextButton
{
public:
    explicit PillButton (const juce::String& text = {}, juce::Path iconPath = {})
        : juce::TextButton (text), icon (std::move (iconPath)) {}

    void setIcon (juce::Path p) { icon = std::move (p); repaint(); }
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
