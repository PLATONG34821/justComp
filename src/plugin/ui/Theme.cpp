#include "Theme.h"

#include <BinaryData.h>

#include <algorithm>
#include <cmath>

namespace justcomp::ui
{
juce::Colour Palette::forProfile (SourceProfile p) { return juce::Colour (profileColour (p)); }

namespace icons
{
// Phosphor Icons (MIT, 256x256 Light weight)
const juce::Path& pulse()
{
    // pulse / activity waveform (light)
    static const auto p = phosphor ("M238,128a6,6,0,0,1-6,6H203.49l-38.15,70.85a6,6,0,0,1-10.76-.41L95.79,57.46,61.34,"
                                    "130.55A6,6,0,0,1,55.91,134H24a6,6,0,0,1,0-12H52.09L90.58,40.45a6,6,0,0,1,11,."
                                    "29l59.13,147.82,33.95-63.05A6,6,0,0,1,200,122h32A6,6,0,0,1,238,128Z");
    return p;
}
} // namespace icons

static constexpr float pillScale = 0.40f, pillIconGap = 7.0f;
static juce::Font pillFont (int height) { return capsFont (std::min (11.5f, (float) height * pillScale)); }
static float pillIconSize (int height) { return std::min (14.0f, std::round ((float) height * pillScale)); }

int PillButton::idealWidth (int height) const
{
    if (getButtonText().isEmpty()) return height;
    const auto f = pillFont (height);
    const float textW = juce::GlyphArrangement::getStringWidth (f, getButtonText().toUpperCase());
    const float iconW = icon.isEmpty() ? 0.0f : pillIconSize (height) * iconScale + pillIconGap;
    return (int) std::ceil (textW + iconW) + 2 * juce::jmax (13, height / 2 - 2);
}

DashboardLookAndFeel::DashboardLookAndFeel()
{
    setColour (juce::ResizableWindow::backgroundColourId, Palette::bgBottom);
    setColour (juce::TextButton::buttonColourId, juce::Colours::transparentBlack);
    setColour (juce::TextButton::buttonOnColourId, Palette::accentTo);
    setColour (juce::TextButton::textColourOffId, Palette::text);
    setColour (juce::TextButton::textColourOnId, Palette::bgBottom);
    setColour (juce::Label::textColourId, Palette::text);
    setColour (juce::ToggleButton::textColourId, Palette::dim);
    setColour (juce::TooltipWindow::backgroundColourId, Palette::bgTop);
    setColour (juce::TooltipWindow::textColourId, Palette::text);
}

juce::Typeface::Ptr DashboardLookAndFeel::getTypefaceForFont (const juce::Font& f)
{
    if (f.getTypefaceName() == juce::Font::getDefaultSansSerifFontName())
        return font (f.isBold() ? Weight::SemiBold : Weight::Regular, f.getHeight()).getTypefacePtr();
    return LookAndFeel_V4::getTypefaceForFont (f);
}

void DashboardLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& base,
                                                 bool over, bool down)
{
    const auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    const float radius = r.getHeight() * 0.5f;
    auto fill = b.getToggleState() ? b.findColour (juce::TextButton::buttonOnColourId) : base;
    if (!b.isEnabled()) fill = fill.withMultipliedAlpha (0.4f);
    g.setColour (fill);
    g.fillRoundedRectangle (r, radius);

    if (!b.getToggleState() && base.getAlpha() < 40)
    {
        g.setColour (Palette::panelBorder.withMultipliedAlpha (over ? 2.5f : 1.6f));
        g.drawRoundedRectangle (r, radius, 1.0f);
    }
    if (down)
    {
        g.setColour (juce::Colours::white.withAlpha (0.07f));
        g.fillRoundedRectangle (r, radius);
    }
}

juce::Font DashboardLookAndFeel::getTextButtonFont (juce::TextButton&, int height) { return pillFont (height); }

void DashboardLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    const auto f = getTextButtonFont (b, b.getHeight());
    g.setFont (f);
    auto c = b.findColour (b.getToggleState() ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId);
    if (!b.isEnabled()) c = c.withMultipliedAlpha (0.4f);
    g.setColour (c);
    const auto text = b.getButtonText().toUpperCase();

    auto* pill = dynamic_cast<PillButton*> (&b);
    if (pill == nullptr || pill->getIcon().isEmpty())
    {
        g.drawText (text, b.getLocalBounds(), juce::Justification::centred, false);
        return;
    }

    const float h = (float) b.getHeight();
    const float iconS = std::round (pillIconSize (b.getHeight()) * pill->iconScale);
    const float textW = text.isEmpty() ? 0.0f : juce::GlyphArrangement::getStringWidth (f, text);
    const float gap = text.isEmpty() ? 0.0f : pillIconGap;
    const float x = std::round (((float) b.getWidth() - (iconS + gap + textW)) * 0.5f);
    drawIcon (g, pill->getIcon(), { x, std::round ((h - iconS) * 0.5f), iconS, iconS }, c);
    if (textW > 0)
    {
        g.setColour (c);
        g.drawText (text, juce::Rectangle<float> (x + iconS + gap, 0.0f, textW + 6.0f, h),
                    juce::Justification::centredLeft, false);
    }
}

static juce::Font toggleFont() { return capsFont (10.5f); }

void DashboardLookAndFeel::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool, bool)
{
    auto r = b.getLocalBounds().toFloat();
    auto sw = r.removeFromLeft (30.0f).withSizeKeepingCentre (28.0f, 16.0f);
    const bool on = b.getToggleState();
    const float alphaMul = b.isEnabled() ? 1.0f : 0.35f;
    g.setColour ((on ? Palette::accentTo.withAlpha (0.85f) : juce::Colours::white.withAlpha (0.10f))
                     .withMultipliedAlpha (alphaMul));
    g.fillRoundedRectangle (sw, 8.0f);
    g.setColour ((on ? Palette::bgBottom : Palette::dim).withMultipliedAlpha (alphaMul));
    g.fillEllipse (on ? sw.getRight() - 14.0f : sw.getX() + 2.0f, sw.getY() + 2.0f, 12.0f, 12.0f);
    g.setColour ((on ? Palette::text : Palette::dim).withMultipliedAlpha (alphaMul));
    const auto f = toggleFont();
    g.setFont (f);
    g.drawText (b.getButtonText().toUpperCase(), r.withTrimmedLeft (6.0f), juce::Justification::centredLeft, false);
}

int DashboardLookAndFeel::toggleWidth (const juce::ToggleButton& b)
{
    return 40 +
           (int) std::ceil (juce::GlyphArrangement::getStringWidth (toggleFont(), b.getButtonText().toUpperCase()));
}
} // namespace justcomp::ui
