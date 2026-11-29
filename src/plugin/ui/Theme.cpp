#include "Theme.h"

#include <BinaryData.h>

#include <algorithm>
#include <cmath>

namespace justcomp::ui
{
juce::Colour Palette::forProfile (SourceProfile p)
{
    switch (p)
    {
        case SourceProfile::Auto:  return accentTo;
        case SourceProfile::Vocal: return juce::Colour (0xffd98aa8); // rose (matches justStem Vocals)
        case SourceProfile::Drums: return juce::Colour (0xffd9a07a); // copper (matches justStem Drums)
        case SourceProfile::Bass:  return juce::Colour (0xffd8c47c); // warm gold (matches justStem Bass)
        case SourceProfile::Bus:   return juce::Colour (0xff86b6d9); // sky blue (matches justStem Mix)
        case SourceProfile::Guitar:  return juce::Colour (0xffa6c98a); // sage
        case SourceProfile::Keys:    return juce::Colour (0xffb59ad9); // lavender
        case SourceProfile::Synth:   return juce::Colour (0xff7fd1c6); // teal
        case SourceProfile::Strings: return juce::Colour (0xffd9b38a); // tan
        case SourceProfile::Horns:   return juce::Colour (0xffe0c070); // brass
        case SourceProfile::Organ:     return juce::Colour (0xffc98ab5); // plum
        case SourceProfile::Pad:       return juce::Colour (0xff8aa6d9); // periwinkle
        case SourceProfile::Woodwinds: return juce::Colour (0xffc9c98a); // reed
    }
    return dim;
}

static juce::Typeface::Ptr typeface (Weight w)
{
    static const juce::Typeface::Ptr faces[] {
        juce::Typeface::createSystemTypefaceFor (BinaryData::InterExtraLight_ttf, BinaryData::InterExtraLight_ttfSize),
        juce::Typeface::createSystemTypefaceFor (BinaryData::InterLight_ttf,      BinaryData::InterLight_ttfSize),
        juce::Typeface::createSystemTypefaceFor (BinaryData::InterRegular_ttf,    BinaryData::InterRegular_ttfSize),
        juce::Typeface::createSystemTypefaceFor (BinaryData::InterSemiBold_ttf,   BinaryData::InterSemiBold_ttfSize),
    };
    return faces[(int) w];
}

juce::Font font (Weight w, float size, float tracking)
{
    return juce::Font (juce::FontOptions (typeface (w)).withHeight (size).withKerningFactor (tracking));
}

void paintBackground (juce::Graphics& g, juce::Rectangle<int> area)
{
    const auto r = area.toFloat();
    g.setGradientFill (juce::ColourGradient (Palette::bgTop, r.getX(), r.getY(),
                                             Palette::bgBottom, r.getX(), r.getBottom(), false));
    g.fillRect (r);

    // Soft diagonal reflection band across the dark glass surface.
    juce::Path sheen;
    sheen.startNewSubPath (r.getX() + r.getWidth() * 0.58f, r.getY());
    sheen.lineTo (r.getX() + r.getWidth() * 0.84f, r.getY());
    sheen.lineTo (r.getX() + r.getWidth() * 0.52f, r.getBottom());
    sheen.lineTo (r.getX() + r.getWidth() * 0.26f, r.getBottom());
    sheen.closeSubPath();
    g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.045f), r.getX() + r.getWidth() * 0.7f, r.getY(),
                                             juce::Colours::white.withAlpha (0.0f),   r.getX() + r.getWidth() * 0.4f, r.getBottom(), false));
    g.fillPath (sheen);
}

namespace icons
{
    static juce::Path phosphor (const char* svgPathData)
    {
        auto p = juce::Drawable::parseSVGPath (svgPathData);
        p.applyTransform (juce::AffineTransform::translation (-16.0f, -16.0f).scaled (1.0f / 224.0f));
        return p;
    }

    // Phosphor Icons (MIT, 256x256 Light weight)
    const juce::Path& sparkle()
    {
        // sparkle (light)
        static const auto p = phosphor (
            "M202.82,114.34l-51.6-19-19-51.6a13.95,13.95,0,0,0-26.22,0l-19,51.6-51.6,19a13.95,13.95,0,0,0,0,26.22l51.6,19,19,51.6a13.95,13.95,0,0,0,26.22,0l19-51.6,51.6-19a13.95,13.95,0,0,0,0-26.22Zm-57.46,16.18a6,6,0,0,0-3.56,3.56L121.09,190.3a2,2,0,0,1-3.76,0L96.62,134.08a6,6,0,0,0-3.56-3.56L36.84,111.81a2,2,0,0,1,0-3.76l56.22-20.71a6,6,0,0,0,3.56-3.56L117.33,27.56a2,2,0,0,1,3.76,0l20.71,56.22a6,6,0,0,0,3.56,3.56l56.22,20.71a2,2,0,0,1,0,3.76ZM146,40a6,6,0,0,1,6-6h18V16a6,6,0,0,1,12,0V34h18a6,6,0,0,1,0,12H182V64a6,6,0,0,1-12,0V46H152A6,6,0,0,1,146,40ZM242,88a6,6,0,0,1-6,6H226v10a6,6,0,0,1-12,0V94H204a6,6,0,0,1,0-12h10V72a6,6,0,0,1,12,0V82h10A6,6,0,0,1,242,88Z");
        return p;
    }

    const juce::Path& pulse()
    {
        // pulse / activity waveform (light)
        static const auto p = phosphor (
            "M238,128a6,6,0,0,1-6,6H203.49l-38.15,70.85a6,6,0,0,1-10.76-.41L95.79,57.46,61.34,130.55A6,6,0,0,1,55.91,134H24a6,6,0,0,1,0-12H52.09L90.58,40.45a6,6,0,0,1,11,.29l59.13,147.82,33.95-63.05A6,6,0,0,1,200,122h32A6,6,0,0,1,238,128Z");
        return p;
    }

    const juce::Path& power()
    {
        // power (light)
        static const auto p = phosphor (
            "M122,120V48a6,6,0,0,1,12,0v72a6,6,0,0,1-12,0Zm60.7-69.18a6,6,0,0,0-6.52,10.08C194.93,73,206,93.75,206,116a78,78,0,0,1-156,0c0-22.25,11.07-43,29.82-55.1a6,6,0,0,0-6.52-10.08C51.23,65.1,38,89.47,38,116a90,90,0,0,0,180,0C218,89.47,204.77,65.1,182.7,50.82Z");
        return p;
    }

    const juce::Path& close()
    {
        static const auto p = phosphor (
            "M204.24,195.76a6,6,0,1,1-8.48,8.48L128,136.49,60.24,204.24a6,6,0,0,1-8.48-8.48L119.51,128,51.76,60.24a6,6,0,0,1,8.48-8.48L128,119.51l67.76-67.75a6,6,0,0,1,8.48,8.48L136.49,128Z");
        return p;
    }

    const juce::Path& plus()
    {
        static const auto p = phosphor (
            "M222,128a6,6,0,0,1-6,6H134v82a6,6,0,0,1-12,0V134H40a6,6,0,0,1,0-12h82V40a6,6,0,0,1,12,0v82h82A6,6,0,0,1,222,128Z");
        return p;
    }

    const juce::Path& minus()
    {
        static const auto p = phosphor (
            "M222,128a6,6,0,0,1-6,6H40a6,6,0,0,1,0-12H216A6,6,0,0,1,222,128Z");
        return p;
    }

    const juce::Path& reset()
    {
        // arrow-counter-clockwise (light)
        static const auto p = phosphor (
            "M222,128a94,94,0,0,1-160.47,66.47,6,6,0,0,1,8.49-8.49,82,82,0,1,0,0-115.96L42.49,97.55H88a6,6,0,0,1,0,12H28a6,6,0,0,1-6-6V43.55a6,6,0,0,1,12,0V89.06L61.53,61.53A94,94,0,0,1,222,128Z");
        return p;
    }

    const juce::Path& redo()
    {
        static const auto p = [] {
            auto r = reset();
            r.applyTransform (juce::AffineTransform::scale (-1.0f, 1.0f).translated (1.0f, 0.0f));
            return r;
        }();
        return p;
    }
} // namespace icons

void drawIcon (juce::Graphics& g, const juce::Path& icon, juce::Rectangle<float> area, juce::Colour colour)
{
    g.setColour (colour);
    g.fillPath (icon, juce::AffineTransform::scale (area.getWidth(), area.getHeight()).translated (area.getX(), area.getY()));
}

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

void DashboardLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& base, bool over, bool down)
{
    const auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    const float radius = r.getHeight() * 0.5f;
    auto fill = b.getToggleState() ? b.findColour (juce::TextButton::buttonOnColourId) : base;
    if (! b.isEnabled()) fill = fill.withMultipliedAlpha (0.4f);
    g.setColour (fill);
    g.fillRoundedRectangle (r, radius);

    if (! b.getToggleState() && base.getAlpha() < 40)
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

juce::Font DashboardLookAndFeel::getTextButtonFont (juce::TextButton&, int height)
{
    return pillFont (height);
}

void DashboardLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    const auto f = getTextButtonFont (b, b.getHeight());
    g.setFont (f);
    auto c = b.findColour (b.getToggleState() ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId);
    if (! b.isEnabled()) c = c.withMultipliedAlpha (0.4f);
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
        g.drawText (text, juce::Rectangle<float> (x + iconS + gap, 0.0f, textW + 6.0f, h), juce::Justification::centredLeft, false);
    }
}

static juce::Font toggleFont() { return capsFont (10.5f); }

void DashboardLookAndFeel::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool, bool)
{
    auto r = b.getLocalBounds().toFloat();
    auto sw = r.removeFromLeft (30.0f).withSizeKeepingCentre (28.0f, 16.0f);
    const bool on = b.getToggleState();
    g.setColour (on ? Palette::accentTo.withAlpha (0.85f) : juce::Colours::white.withAlpha (0.10f));
    g.fillRoundedRectangle (sw, 8.0f);
    g.setColour (on ? Palette::bgBottom : Palette::dim);
    g.fillEllipse (on ? sw.getRight() - 14.0f : sw.getX() + 2.0f, sw.getY() + 2.0f, 12.0f, 12.0f);
    g.setColour (on ? Palette::text : Palette::dim);
    const auto f = toggleFont();
    g.setFont (f);
    g.drawText (b.getButtonText().toUpperCase(), r.withTrimmedLeft (6.0f), juce::Justification::centredLeft, false);
}

int DashboardLookAndFeel::toggleWidth (const juce::ToggleButton& b)
{
    return 40 + (int) std::ceil (juce::GlyphArrangement::getStringWidth (toggleFont(), b.getButtonText().toUpperCase()));
}
} // namespace justcomp::ui
