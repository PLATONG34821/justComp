#include "Widgets.h"

#include <algorithm>
#include <cmath>

namespace justcomp::ui
{
namespace
{
constexpr float pi = juce::MathConstants<float>::pi;
constexpr float gaugeStart = -0.75f * pi, gaugeEnd = 0.75f * pi;

juce::ColourGradient accentGradient (juce::Rectangle<float> r, bool warnTint)
{
    const auto to = warnTint ? Palette::warn : Palette::accentTo;
    const auto from = warnTint ? Palette::accentTo.interpolatedWith (Palette::warn, 0.45f) : Palette::accentFrom;
    return juce::ColourGradient (from, r.getX(), r.getBottom(), to, r.getRight(), r.getY(), false);
}

float transferOutputDb (float inDb, const CompParams& p, float extraAutoLufsDb)
{
    const float gr = Compressor::computeGainChangeDb (inDb, p);
    const float dryLin = std::pow (10.0f, inDb * 0.05f);
    float wetLin = std::pow (10.0f, (inDb - gr + p.makeupDb + extraAutoLufsDb) * 0.05f);
    if (p.softClip)
        wetLin = Compressor::softClipSample (wetLin);
    const float outLin = (1.0f - p.mix) * dryLin + p.mix * wetLin;
    return 20.0f * std::log10 (std::max (outLin, 1.0e-5f));
}
} // namespace

// ============================================================================ Gauge
Gauge::Layout Gauge::layout() const
{
    const auto bounds = getLocalBounds().toFloat();
    Layout l;
    l.size = std::min (bounds.getWidth(), bounds.getHeight());
    l.outer = bounds.withSizeKeepingCentre (l.size, l.size).reduced (4.0f);
    l.disc = l.outer.reduced (l.size * 0.14f);
    const auto& d = l.disc;
    l.caption = { d.getX(), d.getY() + d.getHeight() * 0.18f, d.getWidth(), l.size * 0.06f };
    l.value = d.withSizeKeepingCentre (d.getWidth() * 0.72f, l.size * 0.25f);
    l.unit = { d.getX(), l.outer.getCentreY() + l.size * 0.13f, d.getWidth(), l.size * 0.07f };
    return l;
}

Gauge::Lines Gauge::lines() const
{
    const auto l = layout();
    return { l.caption.getCentreY(), l.value.getCentreY(), l.unit.getCentreY() };
}

void Gauge::paint (juce::Graphics& g)
{
    const auto l = layout();
    const float size = l.size;
    const auto& outer = l.outer;
    const auto& disc = l.disc;
    const auto c = outer.getCentre();

    if (state.autoRideGlow)
    {
        g.setColour (Palette::rideGlow.withAlpha (0.10f));
        g.drawEllipse (outer.expanded (1.5f), 3.0f);
    }

    g.setColour (state.autoRideGlow ? Palette::accentTo.withAlpha (0.35f) : Palette::hairline);
    g.drawEllipse (outer, 1.0f);
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1d1e21), c.x, c.y - disc.getHeight() * 0.5f,
                                             juce::Colour (0xff121315), c.x, c.y + disc.getHeight() * 0.5f, false));
    g.fillEllipse (disc);
    g.setColour (juce::Colours::white.withAlpha (0.07f));
    g.drawEllipse (disc, 1.0f);

    const float arcR = (outer.getWidth() * 0.5f) - size * 0.07f;
    const float thickness = size * 0.045f;

    juce::Path track;
    track.addCentredArc (c.x, c.y, arcR, arcR, 0.0f, gaugeStart, gaugeEnd, true);
    g.setColour (juce::Colours::white.withAlpha (0.06f));
    g.strokePath (track, juce::PathStrokeType (thickness, juce::PathStrokeType::curved, juce::PathStrokeType::butt));

    g.setColour (juce::Colours::white.withAlpha (0.14f));
    for (int t = 0; t <= 6; ++t)
    {
        const float ang = gaugeStart + (gaugeEnd - gaugeStart) * ((float) t / 6.0f);
        const float r0 = arcR + thickness * 0.65f, r1 = r0 + 2.5f;
        g.drawLine (c.x + r0 * std::sin (ang), c.y - r0 * std::cos (ang),
                    c.x + r1 * std::sin (ang), c.y - r1 * std::cos (ang), 1.0f);
    }

    if (state.fraction > 0.002)
    {
        const float end = gaugeStart + (gaugeEnd - gaugeStart) * (float) juce::jlimit (0.0, 1.0, state.fraction);
        juce::Path arc;
        arc.addCentredArc (c.x, c.y, arcR, arcR, 0.0f, gaugeStart, std::max (end, gaugeStart + 0.015f), true);
        if (state.autoRideGlow)
        {
            g.setColour (Palette::accentTo.withAlpha (0.14f));
            g.strokePath (arc, juce::PathStrokeType (thickness * 1.9f, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
        }
        g.setGradientFill (accentGradient (outer, state.warnTint));
        g.strokePath (arc, juce::PathStrokeType (thickness, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
    }

    if (state.peakFraction > 0.01)
    {
        const float ang = gaugeStart + (gaugeEnd - gaugeStart) * (float) juce::jlimit (0.0, 1.0, state.peakFraction);
        const float r0 = arcR - thickness * 0.55f, r1 = arcR + thickness * 0.55f;
        g.setColour (Palette::text.withAlpha (0.65f));
        g.drawLine (c.x + r0 * std::sin (ang), c.y - r0 * std::cos (ang),
                    c.x + r1 * std::sin (ang), c.y - r1 * std::cos (ang), 1.5f);
    }

    g.setColour (Palette::dim);
    {
        const auto caption = state.caption.toUpperCase();
        auto f = capsFont (size * 0.04f);
        const float maxW = disc.getWidth() * 0.80f;
        const float w = juce::GlyphArrangement::getStringWidth (f, caption);
        if (w > maxW) f = capsFont (size * 0.04f * std::max (0.7f, maxW / w));
        g.setFont (f);
        g.drawText (caption, l.caption, juce::Justification::centred, true);
    }
    g.setColour (Palette::text);
    g.setFont (font (Weight::ExtraLight, size * 0.21f));
    g.drawFittedText (state.value, l.value.toNearestInt(), juce::Justification::centred, 1, 0.65f);
    g.setColour (Palette::dim);
    g.setFont (font (Weight::Light, size * 0.052f));
    g.drawText (state.unit, l.unit, juce::Justification::centred, false);
}

// ============================================================================ TabButton
void TabButton::paintButton (juce::Graphics& g, bool over, bool)
{
    const bool on = getToggleState();

    const auto r = getLocalBounds().toFloat().reduced (2.5f);
    if (on)
    {
        g.setColour (juce::Colours::white.withAlpha (0.14f));
        g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
    }
    else if (over)
    {
        g.setColour (juce::Colours::white.withAlpha (0.04f));
        g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
    }

    const auto f = capsFont (10.3f);
    g.setFont (f);
    const auto text = getButtonText().toUpperCase();
    const auto textCol = on ? Palette::text : over ? Palette::dim.brighter (0.3f) : Palette::dim;

    if (dotColour.getAlpha() > 0)
    {
        const float tw = juce::GlyphArrangement::getStringWidth (f, text);
        const float dotS = 5.5f, gap = 5.0f;
        const float totalW = dotS + gap + tw;
        const float x0 = ((float) getWidth() - totalW) * 0.5f;
        const float cy = (float) getHeight() * 0.5f;
        g.setColour (dotColour.withAlpha (on ? 1.0f : 0.65f));
        g.fillEllipse (x0, cy - dotS * 0.5f, dotS, dotS);
        g.setColour (textCol);
        g.drawText (text, juce::Rectangle<float> (x0 + dotS + gap, 0.0f, tw + 6.0f, (float) getHeight()),
                    juce::Justification::centredLeft, false);
    }
    else
    {
        g.setColour (textCol);
        g.drawText (text, getLocalBounds(), juce::Justification::centred, false);
    }
}

// ============================================================================ DynamicsVisualizer
void DynamicsVisualizer::update (const justCompProcessor::Telemetry& telemetry,
                                 const std::array<justCompProcessor::ScopePoint, justCompProcessor::kScopePoints>& history,
                                 bool autoRideEnabled)
{
    tel = telemetry;
    scope = history;
    rideEnabled = autoRideEnabled;
    repaint();
}

void DynamicsVisualizer::paint (juce::Graphics& g)
{
    const auto outer = getLocalBounds().toFloat();
    g.setColour (Palette::panelFill);
    g.fillRoundedRectangle (outer, 12.0f);
    g.setColour (Palette::panelBorder);
    g.drawRoundedRectangle (outer.reduced (0.5f), 12.0f, 1.0f);

    const auto inner = outer.reduced (14.0f, 9.0f);
    if (mode == Mode::Scope)
        paintScope (g, inner);
    else if (mode == Mode::Curve)
        paintCurve (g, inner);
    else
        paintSpectrum (g, inner);
}

// ---------------------------------------------------------------------------- Sidechain EQ spectrum
namespace
{
constexpr float specMinHz = 20.0f, specMaxHz = 20000.0f, specFloorDb = -96.0f, eqSpanDb = 24.0f;
}

void DynamicsVisualizer::pushSidechain (const float* samples, int numSamples)
{
    const int n = std::min (numSamples, kFftSize);
    std::fill (fftData.begin(), fftData.end(), 0.0f);
    std::copy_n (samples + (numSamples - n), n, fftData.begin());
    window.multiplyWithWindowingTable (fftData.data(), (size_t) kFftSize);
    fft.performFrequencyOnlyForwardTransform (fftData.data(), true);

    // Hann-windowed full-scale sine peaks at N/4; fall back ~30 dB/s for a calm display at 30 fps.
    const float norm = 4.0f / (float) kFftSize;
    for (size_t i = 0; i < specDb.size(); ++i)
    {
        const float db = juce::Decibels::gainToDecibels (fftData[i] * norm, specFloorDb);
        specDb[i] = std::max (db, specDb[i] - 1.0f);
    }
    if (mode == Mode::Spectrum)
        repaint();
}

juce::Rectangle<float> DynamicsVisualizer::spectrumPlot() const
{
    return getLocalBounds().toFloat().reduced (14.0f, 9.0f).withTrimmedRight (40.0f).withTrimmedBottom (12.0f);
}

float DynamicsVisualizer::xFromHz (float hz) const
{
    const auto p = spectrumPlot();
    return p.getX() + p.getWidth() * std::log (juce::jlimit (specMinHz, specMaxHz, hz) / specMinHz) / std::log (specMaxHz / specMinHz);
}

float DynamicsVisualizer::hzFromX (float x) const
{
    const auto p = spectrumPlot();
    return specMinHz * std::pow (specMaxHz / specMinHz, juce::jlimit (0.0f, 1.0f, (x - p.getX()) / p.getWidth()));
}

float DynamicsVisualizer::yFromEqDb (float db) const
{
    const auto p = spectrumPlot();
    return p.getCentreY() - juce::jlimit (-eqSpanDb, eqSpanDb, db) / eqSpanDb * p.getHeight() * 0.5f;
}

float DynamicsVisualizer::eqDbFromY (float y) const
{
    const auto p = spectrumPlot();
    return (p.getCentreY() - y) / (p.getHeight() * 0.5f) * eqSpanDb;
}

std::array<DynamicsVisualizer::Node, DynamicsVisualizer::kNumNodes> DynamicsVisualizer::nodes() const
{
    const auto& b = tel.baseParams;
    static const char* slopes[3] { "12 dB/oct", "24 dB/oct", "48 dB/oct" };
    auto hz = [] (float v) { return v >= 1000.0f ? juce::String (v / 1000.0f, 2) + " kHz" : juce::String (juce::roundToInt (v)) + " Hz"; };
    auto db = [] (float v) { return (v > 0.0f ? "+" : "") + juce::String (v, 1) + " dB"; };
    auto q = [] (float v) { return "Q " + juce::String (v, 2); };
    return { {
        { "HPF",    "sc_hpf",        nullptr,         "sc_hpf_slope", b.scHpfHz,   0.0f,        b.scHpfHz > 20.5f,              0.0f,
          hz (b.scHpfHz) + "  " + slopes[b.scHpfSlope], 20.0f },
        { "LPF",    "sc_lpf",        nullptr,         "sc_lpf_slope", b.scLpfHz,   0.0f,        b.scLpfHz < 19500.0f,           0.0f,
          hz (b.scLpfHz) + "  " + slopes[b.scLpfSlope], 20000.0f },
        { "BELL",   "sc_bell_freq",  "sc_bell_gain",  "sc_bell_q",    b.scBellHz,  b.scBellDb,  std::fabs (b.scBellDb) > 0.05f, b.scBellQ,
          hz (b.scBellHz) + "  " + db (b.scBellDb) + "  " + q (b.scBellQ), 0.0f },
        { "BELL 2", "sc_bell2_freq", "sc_bell2_gain", "sc_bell2_q",   b.scBell2Hz, b.scBell2Db, std::fabs (b.scBell2Db) > 0.05f, b.scBell2Q,
          hz (b.scBell2Hz) + "  " + db (b.scBell2Db) + "  " + q (b.scBell2Q), 0.0f },
        { "SHELF",  "sc_shelf_freq", "sc_shelf_gain", nullptr,        b.scShelfHz, b.scShelfDb, std::fabs (b.scShelfDb) > 0.05f, 0.0f,
          hz (b.scShelfHz) + "  " + db (b.scShelfDb), 0.0f },
    } };
}

int DynamicsVisualizer::nodeAt (juce::Point<float> pos) const
{
    const auto ns = nodes();
    int hit = -1;
    float best = 14.0f;
    for (int i = 0; i < kNumNodes; ++i)
    {
        const float d = pos.getDistanceFrom ({ xFromHz (ns[(size_t) i].hz), yFromEqDb (ns[(size_t) i].db) });
        if (d < best) { best = d; hit = i; }
    }
    return hit;
}

void DynamicsVisualizer::paintSpectrum (juce::Graphics& g, juce::Rectangle<float> area) const
{
    const auto plot = spectrumPlot();
    const double sr = std::max (8000.0, tel.sampleRate);
    const float binHz = (float) (sr / kFftSize);

    g.setFont (font (Weight::Regular, 10.0f));
    for (float hz : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
    {
        const float x = xFromHz (hz);
        g.setColour (juce::Colours::white.withAlpha (0.05f));
        g.drawVerticalLine (juce::roundToInt (x), plot.getY(), plot.getBottom());
        g.setColour (Palette::faint);
        g.drawText (hz >= 1000.0f ? juce::String ((int) (hz / 1000.0f)) + "k" : juce::String ((int) hz),
                    juce::Rectangle<float> (x - 16.0f, plot.getBottom() + 1.0f, 32.0f, 11.0f), juce::Justification::centred, false);
    }
    for (float db : { -12.0f, 0.0f, 12.0f })
    {
        const float y = yFromEqDb (db);
        g.setColour (juce::Colours::white.withAlpha (db == 0.0f ? 0.10f : 0.045f));
        g.drawHorizontalLine (juce::roundToInt (y), plot.getX(), plot.getRight());
        g.setColour (Palette::faint);
        g.drawText ((db > 0 ? "+" : "") + juce::String ((int) db), juce::Rectangle<float> (plot.getRight() + 4.0f, y - 6.0f, 34.0f, 12.0f),
                    juce::Justification::centredRight, false);
    }

    // Pre-EQ spectrum (filled) and post-EQ spectrum (what the detector hears, stroked).
    juce::Path pre, post;
    const int points = std::max (32, (int) plot.getWidth() / 3);
    auto specY = [&plot] (float db) {
        return plot.getBottom() - juce::jlimit (0.0f, 1.0f, (db - specFloorDb) / -specFloorDb) * plot.getHeight();
    };
    for (int i = 0; i <= points; ++i)
    {
        const float x = plot.getX() + plot.getWidth() * (float) i / (float) points;
        const float f0 = hzFromX (x - plot.getWidth() / (float) points * 0.5f), f1 = hzFromX (x + plot.getWidth() / (float) points * 0.5f);
        const int b0 = juce::jlimit (1, (int) specDb.size() - 1, (int) (f0 / binHz));
        const int b1 = juce::jlimit (b0, (int) specDb.size() - 1, (int) (f1 / binHz));
        float db = specFloorDb;
        for (int b = b0; b <= b1; ++b)
            db = std::max (db, specDb[(size_t) b]);
        const float hz = hzFromX (x);
        const float postDb = db + Compressor::sidechainResponseDb (tel.effectiveParams, hz, sr);
        if (i == 0) { pre.startNewSubPath (x, plot.getBottom()); post.startNewSubPath (x, specY (postDb)); }
        pre.lineTo (x, specY (db));
        post.lineTo (x, specY (postDb));
    }
    pre.lineTo (plot.getRight(), plot.getBottom());
    pre.closeSubPath();
    g.setColour (juce::Colours::white.withAlpha (0.07f));
    g.fillPath (pre);
    g.setColour (Palette::text.withAlpha (0.42f));
    g.strokePath (post, juce::PathStrokeType (1.1f));

    // Sidechain EQ response curve
    juce::Path eq;
    for (int i = 0; i <= points; ++i)
    {
        const float x = plot.getX() + plot.getWidth() * (float) i / (float) points;
        const float y = yFromEqDb (Compressor::sidechainResponseDb (tel.effectiveParams, hzFromX (x), sr));
        if (i == 0) eq.startNewSubPath (x, y); else eq.lineTo (x, y);
    }
    g.setColour (Palette::accentTo);
    g.strokePath (eq, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const auto ns = nodes();
    for (int i = 0; i < kNumNodes; ++i)
    {
        const auto& n = ns[(size_t) i];
        const float x = xFromHz (n.hz), y = yFromEqDb (n.db);
        const bool hot = dragNode == i || hoverNode == i;
        g.setColour ((n.active ? Palette::accentTo : Palette::dim).withAlpha (hot ? 0.45f : 0.22f));
        g.fillEllipse (x - 9.0f, y - 9.0f, 18.0f, 18.0f);
        g.setColour (n.active ? Palette::text : Palette::dim);
        g.fillEllipse (x - 4.0f, y - 4.0f, 8.0f, 8.0f);
        g.setFont (capsFont (8.5f));
        const float labelY = y - plot.getY() < 26.0f ? y + 11.0f : y - 22.0f; // flip below near the top edge
        g.drawText (n.name, juce::Rectangle<float> (x - 24.0f, labelY, 48.0f, 11.0f), juce::Justification::centred, false);
    }

    g.setFont (capsFont (9.5f));
    g.setColour (Palette::dim);
    g.drawText (tel.effectiveParams.listen == ListenMode::Sidechain ? juce::String::fromUTF8 ("SIDECHAIN EQ  \xc2\xb7  LISTENING")
                                                                     : juce::String ("SIDECHAIN EQ"),
                area.withHeight (12.0f), juce::Justification::topLeft, false);

    // Readout for the hovered / dragged band, or a hint.
    const int shown = dragNode >= 0 ? dragNode : hoverNode;
    g.setFont (font (Weight::Regular, 11.0f));
    g.setColour (shown >= 0 ? Palette::text : Palette::faint);
    g.drawText (shown >= 0 ? juce::String (ns[(size_t) shown].name) + "   " + ns[(size_t) shown].readout
                           : juce::String::fromUTF8 ("drag a node  \xc2\xb7  wheel = Q / slope  \xc2\xb7  double-click = off"),
                area.withHeight (12.0f).withTrimmedLeft (120.0f).withWidth (420.0f), juce::Justification::topLeft, false);
}

void DynamicsVisualizer::mouseDown (const juce::MouseEvent& e)
{
    dragNode = -1;
    if (mode != Mode::Spectrum)
    {
        if (onClick) onClick();
        return;
    }
    if (! onNodeEdit)
        return;
    dragNode = nodeAt (e.position);
    if (dragNode < 0)
        return;
    const auto n = nodes()[(size_t) dragNode];
    onNodeEdit (n.freqId, n.hz, 0);
    if (n.gainId != nullptr)
        onNodeEdit (n.gainId, n.db, 0);
}

void DynamicsVisualizer::mouseDrag (const juce::MouseEvent& e)
{
    if (dragNode < 0)
        return;
    const auto n = nodes()[(size_t) dragNode];
    onNodeEdit (n.freqId, hzFromX (e.position.x), 1);
    if (n.gainId != nullptr)
        onNodeEdit (n.gainId, juce::jlimit (-18.0f, 18.0f, eqDbFromY (e.position.y)), 1);
}

void DynamicsVisualizer::mouseUp (const juce::MouseEvent&)
{
    if (dragNode < 0)
        return;
    const auto n = nodes()[(size_t) dragNode];
    onNodeEdit (n.freqId, n.hz, 2);
    if (n.gainId != nullptr)
        onNodeEdit (n.gainId, n.db, 2);
    dragNode = -1;
    repaint();
}

void DynamicsVisualizer::mouseMove (const juce::MouseEvent& e)
{
    const int h = mode == Mode::Spectrum ? nodeAt (e.position) : -1;
    if (h != hoverNode) { hoverNode = h; repaint(); }
}

void DynamicsVisualizer::mouseExit (const juce::MouseEvent&)
{
    if (hoverNode >= 0) { hoverNode = -1; repaint(); }
}

void DynamicsVisualizer::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    // Wheel over a bell = Q, over HPF / LPF = slope.
    const int i = mode == Mode::Spectrum && onNodeEdit ? nodeAt (e.position) : -1;
    if (i < 0 || std::fabs (wheel.deltaY) < 1.0e-4f)
        return;
    const auto n = nodes()[(size_t) i];
    if (n.wheelId == nullptr)
        return;
    const bool up = wheel.deltaY > 0.0f;
    float v;
    if (n.gainId == nullptr) // pass filter: step slope
    {
        const int cur = i == 0 ? tel.baseParams.scHpfSlope : tel.baseParams.scLpfSlope;
        v = (float) juce::jlimit (0, 2, cur + (up ? 1 : -1));
    }
    else
    {
        v = juce::jlimit (0.3f, 8.0f, n.q * (up ? 1.12f : 1.0f / 1.12f));
    }
    onNodeEdit (n.wheelId, v, 0);
    onNodeEdit (n.wheelId, v, 1);
    onNodeEdit (n.wheelId, v, 2);
}

void DynamicsVisualizer::mouseDoubleClick (const juce::MouseEvent& e)
{
    // Double-click a node to switch that band off.
    if (mode != Mode::Spectrum || ! onNodeEdit)
        return;
    if (dragNode >= 0)
    {
        const auto d = nodes()[(size_t) dragNode];
        onNodeEdit (d.freqId, d.hz, 2);
        if (d.gainId != nullptr)
            onNodeEdit (d.gainId, d.db, 2);
        dragNode = -1;
    }
    const int i = nodeAt (e.position);
    if (i < 0)
        return;
    const auto n = nodes()[(size_t) i];
    const char* id = n.gainId != nullptr ? n.gainId : n.freqId;
    const float off = n.gainId != nullptr ? 0.0f : n.offHz;
    onNodeEdit (id, off, 0);
    onNodeEdit (id, off, 1);
    onNodeEdit (id, off, 2);
}

void DynamicsVisualizer::paintScope (juce::Graphics& g, juce::Rectangle<float> area) const
{
    const auto labelArea = area.removeFromRight (38.0f);
    area.removeFromRight (6.0f);

    auto dbToY = [&area] (float db) {
        const float norm = juce::jlimit (0.0f, 1.0f, (db + 48.0f) / 48.0f);
        return area.getBottom() - norm * area.getHeight();
    };
    auto grToY = [&area] (float grDb) {
        const float norm = juce::jlimit (0.0f, 1.0f, grDb / 20.0f);
        return area.getY() + norm * area.getHeight() * 0.82f;
    };

    g.setFont (font (Weight::Regular, 10.0f));
    for (float db : { 0.0f, -12.0f, -24.0f, -36.0f })
    {
        const float y = dbToY (db);
        g.setColour (juce::Colours::white.withAlpha (db == 0.0f ? 0.09f : 0.045f));
        g.drawHorizontalLine (juce::roundToInt (y), area.getX(), area.getRight());
        g.setColour (Palette::faint);
        g.drawText (juce::String ((int) db), juce::Rectangle<float> (labelArea.getX(), y - 7.0f, labelArea.getWidth(), 14.0f),
                    juce::Justification::centredRight, false);
    }

    const int n = justCompProcessor::kScopePoints;
    const float dx = area.getWidth() / (float) (n - 1);

    juce::Path inFill, outFill, outStroke, grFill, grStroke;
    inFill.startNewSubPath (area.getX(), area.getBottom());
    outFill.startNewSubPath (area.getX(), area.getBottom());
    grFill.startNewSubPath (area.getX(), area.getY());

    for (int i = 0; i < n; ++i)
    {
        const float x = area.getX() + (float) i * dx;
        const float yIn  = dbToY (scope[(std::size_t) i].inputDb);
        const float yOut = dbToY (scope[(std::size_t) i].outputDb);
        const float yGr  = grToY (scope[(std::size_t) i].grDb);

        inFill.lineTo (x, yIn);
        outFill.lineTo (x, yOut);
        if (i == 0) outStroke.startNewSubPath (x, yOut); else outStroke.lineTo (x, yOut);

        grFill.lineTo (x, yGr);
        if (i == 0) grStroke.startNewSubPath (x, yGr); else grStroke.lineTo (x, yGr);
    }

    inFill.lineTo (area.getRight(), area.getBottom());
    inFill.closeSubPath();
    outFill.lineTo (area.getRight(), area.getBottom());
    outFill.closeSubPath();
    grFill.lineTo (area.getRight(), area.getY());
    grFill.closeSubPath();

    g.setColour (juce::Colours::white.withAlpha (0.05f));
    g.fillPath (inFill);

    g.setGradientFill (juce::ColourGradient (Palette::text.withAlpha (0.15f), area.getX(), area.getY(),
                                             Palette::text.withAlpha (0.02f), area.getX(), area.getBottom(), false));
    g.fillPath (outFill);
    g.setColour (Palette::text.withAlpha (0.38f));
    g.strokePath (outStroke, juce::PathStrokeType (1.2f));

    g.setGradientFill (juce::ColourGradient (Palette::accentTo.withAlpha (0.28f), area.getX(), area.getY(),
                                             Palette::accentFrom.withAlpha (0.03f), area.getX(), area.getBottom(), false));
    g.fillPath (grFill);
    g.setColour (Palette::accentTo.withAlpha (0.92f));
    g.strokePath (grStroke, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const float yBaseThresh = dbToY (tel.baseParams.thresholdDb);
    {
        const float dashes[] { 4.0f, 4.0f };
        g.setColour (Palette::dim.withAlpha (0.45f));
        g.drawDashedLine ({ area.getX(), yBaseThresh, area.getRight(), yBaseThresh }, dashes, 2, 1.0f);
    }
    if (rideEnabled && std::fabs (tel.effectiveParams.thresholdDb - tel.baseParams.thresholdDb) > 0.15f)
    {
        const float yRideThresh = dbToY (tel.effectiveParams.thresholdDb);
        g.setColour (Palette::rideGlow.withAlpha (0.75f));
        g.drawLine (area.getX(), yRideThresh, area.getRight(), yRideThresh, 1.2f);
    }
}

void DynamicsVisualizer::paintCurve (juce::Graphics& g, juce::Rectangle<float> area) const
{
    auto metersArea = area.removeFromRight (108.0f);
    area.removeFromRight (18.0f);
    const auto infoArea = area;
    const auto plot = area.withTrimmedTop (16.0f);

    auto xFromDb = [&plot] (float db) {
        return plot.getX() + juce::jlimit (0.0f, 1.0f, (db + 48.0f) / 48.0f) * plot.getWidth();
    };
    auto yFromDb = [&plot] (float db) {
        return plot.getBottom() - juce::jlimit (0.0f, 1.0f, (db + 48.0f) / 48.0f) * plot.getHeight();
    };

    g.setColour (juce::Colours::white.withAlpha (0.05f));
    for (float db : { -36.0f, -24.0f, -12.0f })
    {
        g.drawVerticalLine (juce::roundToInt (xFromDb (db)), plot.getY(), plot.getBottom());
        g.drawHorizontalLine (juce::roundToInt (yFromDb (db)), plot.getX(), plot.getRight());
    }
    g.setColour (juce::Colours::white.withAlpha (0.10f));
    g.drawLine (plot.getX(), plot.getBottom(), plot.getRight(), plot.getY(), 1.0f);

    auto buildCurve = [&] (const CompParams& p, float autoTrim) {
        juce::Path path;
        constexpr int steps = 72;
        for (int i = 0; i <= steps; ++i)
        {
            const float inDb = -48.0f + 48.0f * ((float) i / (float) steps);
            const float outDb = transferOutputDb (inDb, p, autoTrim);
            const float x = xFromDb (inDb), y = yFromDb (outDb);
            if (i == 0) path.startNewSubPath (x, y); else path.lineTo (x, y);
        }
        return path;
    };

    if (rideEnabled)
    {
        g.setColour (Palette::dim.withAlpha (0.38f));
        g.strokePath (buildCurve (tel.baseParams, tel.autoLufsTrimDb), juce::PathStrokeType (1.2f));
    }

    const auto activeCurve = buildCurve (tel.effectiveParams, tel.autoLufsTrimDb);
    g.setColour (tel.baseParams.bypass ? Palette::faint : Palette::accentTo);
    g.strokePath (activeCurve, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    if (! tel.baseParams.bypass && tel.detectorDb > -47.5f)
    {
        const float inDb = juce::jlimit (-48.0f, 0.0f, tel.detectorDb);
        const float outDb = transferOutputDb (inDb, tel.effectiveParams, tel.autoLufsTrimDb);
        const float bx = xFromDb (inDb), by = yFromDb (outDb);
        g.setColour (Palette::accentTo.withAlpha (0.25f));
        g.fillEllipse (bx - 7.0f, by - 7.0f, 14.0f, 14.0f);
        g.setColour (Palette::text);
        g.fillEllipse (bx - 3.5f, by - 3.5f, 7.0f, 7.0f);
    }

    g.setFont (capsFont (9.5f));
    g.setColour (Palette::dim);
    const juce::String heading = juce::String (styleName (tel.effectiveParams.style)).toUpperCase() + " "
                               + juce::String (modeName (tel.effectiveParams.mode)).toUpperCase()
                               + (tel.effectiveParams.feedback ? " FB" : "")
                               + (tel.effectiveParams.stereoMode != StereoMode::LR
                                      ? juce::String (" ") + stereoModeName (tel.effectiveParams.stereoMode)
                                      : juce::String())
                               + (rideEnabled ? "  +  AUTO-RIDE" : "");
    g.drawText (heading, infoArea.withHeight (12.0f), juce::Justification::topLeft, false);

    const char* names[3] { "IN", "GR", "OUT" };
    const float colW = metersArea.getWidth() / 3.0f;
    for (int m = 0; m < 3; ++m)
    {
        auto col = juce::Rectangle<float> (metersArea.getX() + (float) m * colW, metersArea.getY(), colW, metersArea.getHeight());
        const auto cap = col.removeFromBottom (14.0f);
        g.setFont (capsFont (9.5f));
        g.setColour (Palette::dim);
        g.drawText (names[m], cap, juce::Justification::centred, false);

        auto bar = col.withSizeKeepingCentre (10.0f, col.getHeight() - 4.0f);
        g.setColour (juce::Colours::white.withAlpha (0.07f));
        g.fillRoundedRectangle (bar, 3.0f);

        if (m == 1)
        {
            const float f = juce::jlimit (0.0f, 1.0f, tel.gainReductionDb / 18.0f);
            g.setColour (Palette::accentTo);
            g.fillRoundedRectangle (bar.withHeight (bar.getHeight() * f), 3.0f);
        }
        else
        {
            const float db = m == 0 ? tel.inputPeakDb : tel.outputPeakDb;
            const float f = juce::jlimit (0.0f, 1.0f, (db + 48.0f) / 48.0f);
            g.setColour (db > -0.3f ? Palette::warn : Palette::text.withAlpha (0.80f));
            g.fillRoundedRectangle (bar.withTop (bar.getBottom() - bar.getHeight() * f), 3.0f);
        }
    }
}

// ============================================================================ Knob
namespace
{
constexpr float knobStart = -0.75f * pi, knobEnd = 0.75f * pi;
}

Knob::Knob (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramId, juce::String labelText,
            std::function<juce::String (float)> formatter, bool bipolarFromZero)
    : param (*apvts.getParameter (paramId)),
      attachment (param, [this] (float v) {
          currentPlain = v;
          valueLabel.setText (formatValue (v), juce::dontSendNotification);
          repaint();
      }, apvts.undoManager),
      label (std::move (labelText)),
      formatValue (std::move (formatter)),
      bipolar (bipolarFromZero)
{
    setName (paramId);
    setTitle (label);
    setRepaintsOnMouseActivity (true);

    valueLabel.setJustificationType (juce::Justification::centred);
    valueLabel.setFont (font (Weight::Regular, 14.0f));
    valueLabel.setColour (juce::Label::textColourId, Palette::text);
    valueLabel.setColour (juce::Label::backgroundWhenEditingColourId, juce::Colours::black.withAlpha (0.35f));
    valueLabel.setColour (juce::Label::textWhenEditingColourId, Palette::text);
    valueLabel.setColour (juce::Label::outlineWhenEditingColourId, Palette::accentTo.withAlpha (0.6f));
    valueLabel.setEditable (false, true, false);
    valueLabel.setTooltip ("Double-click to type a value");
    valueLabel.onEditorShow = [this] {
        if (auto* ed = valueLabel.getCurrentTextEditor())
            ed->setJustification (juce::Justification::centred);
    };
    valueLabel.onTextChange = [this] {
        const float v = parseText (valueLabel.getText());
        attachment.setValueAsCompleteGesture (param.getNormalisableRange().snapToLegalValue (v));
        valueLabel.setText (formatValue (currentPlain), juce::dontSendNotification);
    };
    addAndMakeVisible (valueLabel);

    attachment.sendInitialUpdate();
    effectivePlain = currentPlain;
}

float Knob::parseText (const juce::String& text) const
{
    const auto t = text.trim().toLowerCase();
    if (t.startsWith ("off") || t.startsWith ("peak"))
        return param.convertFrom0to1 (param.getDefaultValue()); // these labels only appear at the "off" end
    float v = t.retainCharacters ("0123456789.-+").getFloatValue();
    if (t.containsChar ('k'))
        v *= 1000.0f;
    return v;
}

void Knob::setEffectiveValue (float eff, bool show)
{
    if (std::fabs (effectivePlain - eff) < 0.02f && effectiveVisible == show)
        return;
    effectivePlain = eff;
    effectiveVisible = show;
    repaint();
}

juce::Rectangle<float> Knob::ringBounds() const
{
    const auto r = getLocalBounds().toFloat().withTrimmedTop (20.0f).withTrimmedBottom (24.0f);
    const float d = std::min (r.getWidth(), r.getHeight());
    return r.withSizeKeepingCentre (d, d);
}

void Knob::resized()
{
    valueLabel.setBounds (getLocalBounds().removeFromBottom (22).withSizeKeepingCentre (std::min (getWidth(), 110), 22));
}

void Knob::paint (juce::Graphics& g)
{
    const bool hot = isMouseOverOrDragging();
    g.setFont (capsFont (10.0f));
    g.setColour (hot ? Palette::text : Palette::dim);
    g.drawText (label.toUpperCase(), getLocalBounds().removeFromTop (16), juce::Justification::centred, false);

    const auto ring = ringBounds();
    const float radius = ring.getWidth() * 0.5f - 3.0f;
    const auto c = ring.getCentre();
    auto arc = [&] (float a0, float a1) {
        juce::Path p;
        p.addCentredArc (c.x, c.y, radius, radius, 0.0f, a0, a1, true);
        return p;
    };
    const juce::PathStrokeType stroke (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

    // Faint disc + track, a small echo of the gain-reduction gauge
    g.setColour (juce::Colours::black.withAlpha (0.16f));
    g.fillEllipse (ring.reduced (9.0f));
    g.setColour (Palette::hairline);
    g.drawEllipse (ring.reduced (9.0f), 1.0f);
    g.setColour (juce::Colours::white.withAlpha (hot ? 0.12f : 0.08f));
    g.strokePath (arc (knobStart, knobEnd), stroke);

    const float norm = juce::jlimit (0.0f, 1.0f, param.convertTo0to1 (currentPlain));
    const float zero = bipolar ? juce::jlimit (0.0f, 1.0f, param.convertTo0to1 (0.0f)) : 0.0f;
    auto angleOf = [] (float n) { return knobStart + n * (knobEnd - knobStart); };
    if (std::fabs (norm - zero) > 0.002f)
    {
        g.setGradientFill (juce::ColourGradient (Palette::accentFrom, ring.getX(), ring.getBottom(),
                                                 Palette::accentTo, ring.getRight(), ring.getY(), false));
        g.strokePath (arc (angleOf (std::min (zero, norm)), angleOf (std::max (zero, norm))), stroke);
    }

    // Pointer on the disc edge
    const float a = angleOf (norm);
    const auto dir = juce::Point<float> (std::sin (a), -std::cos (a));
    g.setColour (Palette::text);
    g.drawLine ({ c + dir * (radius - 15.0f), c + dir * (radius - 9.0f) }, 1.6f);

    if (effectiveVisible)
    {
        const float ae = angleOf (juce::jlimit (0.0f, 1.0f, param.convertTo0to1 (effectivePlain)));
        const auto pe = c + juce::Point<float> (std::sin (ae), -std::cos (ae)) * radius;
        g.setColour (Palette::rideGlow);
        g.fillEllipse (pe.x - 3.5f, pe.y - 3.5f, 7.0f, 7.0f);
    }
}

void Knob::setNormalised (float norm, bool asGesture)
{
    const float plain = param.convertFrom0to1 (juce::jlimit (0.0f, 1.0f, norm));
    if (asGesture) attachment.setValueAsPartOfGesture (plain);
    else attachment.setValueAsCompleteGesture (plain);
}

void Knob::mouseDown (const juce::MouseEvent& e)
{
    dragging = true;
    dragStartNorm = param.convertTo0to1 (currentPlain);
    dragStartY = e.position.y;
    attachment.beginGesture();
    repaint();
}

void Knob::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging) return;
    const float pixelsForFullRange = e.mods.isShiftDown() ? 900.0f : 180.0f;
    setNormalised (dragStartNorm + (dragStartY - e.position.y) / pixelsForFullRange, true);
}

void Knob::mouseUp (const juce::MouseEvent&)
{
    if (! dragging) return;
    dragging = false;
    attachment.endGesture();
    repaint();
}

void Knob::mouseDoubleClick (const juce::MouseEvent&)
{
    attachment.setValueAsCompleteGesture (param.convertFrom0to1 (param.getDefaultValue()));
}

void Knob::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (std::fabs (wheel.deltaY) < 1.0e-4f) return;
    const float step = e.mods.isShiftDown() ? 0.01f : 0.05f;
    setNormalised (param.convertTo0to1 (currentPlain) + (wheel.deltaY > 0.0f ? step : -step), false);
}

// ============================================================================ ChoiceMenu
ChoiceMenu::ChoiceMenu (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramId, juce::String captionText)
    : param (dynamic_cast<juce::AudioParameterChoice&> (*apvts.getParameter (paramId))),
      attachment (param, [this] (float v) { index = juce::roundToInt (v); repaint(); }, apvts.undoManager),
      caption (std::move (captionText))
{
    setName (paramId);
    setTitle (caption);
    setRepaintsOnMouseActivity (true);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    attachment.sendInitialUpdate();
}

void ChoiceMenu::select (int i)
{
    attachment.setValueAsCompleteGesture ((float) juce::jlimit (0, param.choices.size() - 1, i));
}

int ChoiceMenu::idealWidth() const
{
    float widest = 0.0f;
    for (const auto& c : param.choices)
        widest = std::max (widest, juce::GlyphArrangement::getStringWidth (font (Weight::Regular, 13.0f), c));
    return (int) std::ceil (juce::GlyphArrangement::getStringWidth (capsFont (10.0f), caption.toUpperCase()) + widest) + 46;
}

void ChoiceMenu::paint (juce::Graphics& g)
{
    // Flat: it sits in a card header, so only hover gets a soft fill.
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    const bool over = isMouseOver();
    if (over)
    {
        g.setColour (juce::Colours::white.withAlpha (0.05f));
        g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
    }

    auto t = getLocalBounds().reduced (10, 0);
    g.setFont (capsFont (10.0f));
    g.setColour (Palette::dim);
    const int cw = (int) std::ceil (juce::GlyphArrangement::getStringWidth (capsFont (10.0f), caption.toUpperCase())) + 10;
    g.drawText (caption.toUpperCase(), t.removeFromLeft (cw), juce::Justification::centredLeft, false);

    // Chevron
    auto chev = t.removeFromRight (10).toFloat().withSizeKeepingCentre (8.0f, 5.0f);
    juce::Path p;
    p.startNewSubPath (chev.getX(), chev.getY());
    p.lineTo (chev.getCentreX(), chev.getBottom());
    p.lineTo (chev.getRight(), chev.getY());
    g.setColour (over ? Palette::text : Palette::dim);
    g.strokePath (p, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    g.setFont (font (Weight::Regular, 13.0f));
    g.setColour (Palette::text);
    g.drawText (param.choices[index], t, juce::Justification::centredLeft, false);
}

void ChoiceMenu::mouseDown (const juce::MouseEvent&)
{
    juce::PopupMenu menu;
    for (int i = 0; i < param.choices.size(); ++i)
        menu.addItem (i + 1, param.choices[i], true, i == index);
    juce::Component::SafePointer<ChoiceMenu> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMinimumWidth (getWidth()),
                        [safe] (int result) { if (safe != nullptr && result > 0) safe->select (result - 1); });
}
} // namespace justcomp::ui
