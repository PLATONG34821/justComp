#pragma once

#include "../PluginProcessor.h"
#include "Theme.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <memory>

namespace justcomp::ui
{
class Gauge final : public juce::Component
{
public:
    struct State
    {
        double fraction = 0.0;
        double peakFraction = -1.0;
        bool autoRideGlow = false;
        bool warnTint = false;
        juce::String caption = "GAIN REDUCTION";
        juce::String value = "0.0";
        juce::String unit = "dB";

        bool operator== (const State& o) const
        {
            return std::abs (fraction - o.fraction) < 0.002 && std::abs (peakFraction - o.peakFraction) < 0.003 &&
                   autoRideGlow == o.autoRideGlow && warnTint == o.warnTint && caption == o.caption &&
                   value == o.value && unit == o.unit;
        }
    };

    void set (State s)
    {
        if (s == state) return;
        state = std::move (s);
        setTitle ((state.caption + ": " + state.value + " " + state.unit).trim());
        repaint();
    }

    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::staticText);
    }
    void paint (juce::Graphics&) override;

    struct Lines
    {
        float caption, value, unit;
    };
    Lines lines() const;

private:
    struct Layout
    {
        float size;
        juce::Rectangle<float> outer, disc, caption, value, unit;
    };
    Layout layout() const;
    State state;
};

class TabButton final : public juce::Button
{
public:
    explicit TabButton (const juce::String& name, juce::Colour dot = juce::Colours::transparentBlack)
        : juce::Button (name), dotColour (dot)
    {
    }

    void setDotColour (juce::Colour c)
    {
        if (dotColour != c)
        {
            dotColour = c;
            repaint();
        }
    }
    void paintButton (juce::Graphics&, bool over, bool down) override;

private:
    juce::Colour dotColour;
};

class DynamicsVisualizer final : public juce::Component
{
public:
    enum class Mode
    {
        Scope,
        Curve,
        Spectrum
    };

    /** Spectrum mode: drag the HPF / LPF / Bell nodes.
        Also used by Scope (Threshold drag) & Curve (Threshold / Ratio drag / Knee wheel).
        phase 0 = gesture begin, 1 = drag, 2 = end. */
    std::function<void (const juce::String& paramId, float plainValue, int phase)> onNodeEdit;

    /** Called when the display is clicked outside interactive drag handles (the editor flips Scope / Curve). */
    std::function<void()> onClick;

    /** Zoomable GR scale in dB (6, 18, or 36). */
    void setGrScaleDb (float db)
    {
        if (std::abs (grScaleDb - db) > 0.1f)
        {
            grScaleDb = db;
            repaint();
        }
    }
    float getGrScaleDb() const { return grScaleDb; }

    /** Feed the latest detector-input history (oldest first) for the spectrum. */
    void pushSidechain (const float* samples, int numSamples);

    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    void setMode (Mode m)
    {
        if (mode != m)
        {
            mode = m;
            repaint();
        }
    }
    Mode getMode() const { return mode; }

    void update (const justCompProcessor::Telemetry& telemetry,
                 const std::array<justCompProcessor::ScopePoint, justCompProcessor::kScopePoints>& history,
                 bool autoRideEnabled);

    void paint (juce::Graphics&) override;

private:
    void paintScope (juce::Graphics&, juce::Rectangle<float> area) const;
    void paintCurve (juce::Graphics&, juce::Rectangle<float> area) const;
    void paintSpectrum (juce::Graphics&, juce::Rectangle<float> area) const;

    struct Node
    {
        const char* name;
        const char* freqId;
        const char* gainId;  // nullptr for HPF / LPF (frequency-only)
        const char* wheelId; // Q for bells, slope for HPF / LPF, nullptr for shelf
        float hz, db;
        bool active;
        float q;
        juce::String readout;
        float offHz; // frequency that switches HPF / LPF off
    };
    static constexpr int kNumNodes = 5;
    std::array<Node, kNumNodes> nodes() const; // HPF, LPF, Bell, Bell 2, Shelf
    int nodeAt (juce::Point<float> pos) const;
    int hoverNode = -1;
    juce::Rectangle<float> spectrumPlot() const;
    float xFromHz (float hz) const;
    float hzFromX (float x) const;
    float yFromEqDb (float db) const;
    float eqDbFromY (float y) const;

    juce::Rectangle<float> scopePlot() const;
    juce::Rectangle<float> curvePlot() const;
    float curveRatioHandleInDb() const;

    static constexpr int kFftOrder = 12, kFftSize = 1 << kFftOrder;
    juce::dsp::FFT fft{ kFftOrder };
    juce::dsp::WindowingFunction<float> window{ (size_t) kFftSize, juce::dsp::WindowingFunction<float>::hann };
    std::vector<float> fftData = std::vector<float> ((size_t) kFftSize * 2, 0.0f);
    std::vector<float> specDb = std::vector<float> ((size_t) kFftSize / 2, -120.0f);
    int dragNode = -1;
    enum class DragTarget
    {
        None,
        ScopeThreshold,
        CurveThreshold,
        CurveRatio
    };
    DragTarget dragTarget = DragTarget::None;
    DragTarget hoverTarget = DragTarget::None;
    float grScaleDb = 18.0f;

    Mode mode = Mode::Scope;
    justCompProcessor::Telemetry tel{};
    std::array<justCompProcessor::ScopePoint, justCompProcessor::kScopePoints> scope{};
    bool rideEnabled = false;
};

/** Always-visible stereo IN / GR / OUT bar meter strip with peak-hold pips and clickable True-Peak clip latch. */
class StereoMeterStrip final : public juce::Component, public juce::SettableTooltipClient
{
public:
    StereoMeterStrip();
    void update (const justCompProcessor::Telemetry& telemetry);
    void setGrScaleDb (float db)
    {
        if (std::abs (grScaleDb - db) > 0.1f)
        {
            grScaleDb = db;
            repaint();
        }
    }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    justCompProcessor::Telemetry tel{};
    float grScaleDb = 18.0f;
    float inHoldL = -100.0f, inHoldR = -100.0f, outHoldL = -100.0f, outHoldR = -100.0f;
    float grHoldL = 0.0f, grHoldR = 0.0f;
    int inHoldCntL = 0, inHoldCntR = 0, outHoldCntL = 0, outHoldCntR = 0, grHoldCntL = 0, grHoldCntR = 0;
    float peakTpDb = -100.0f;
    bool tpClipped = false;
};

/** A continuous parameter as a small ring in the style of the gain-reduction gauge.
    Drag up/down (Shift = fine), wheel to nudge, double-click the ring to reset,
    double-click the value to type one. Bipolar values fill from 12 o'clock. */
class Knob final : public juce::Component, public juce::SettableTooltipClient
{
public:
    Knob (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramId, juce::String labelText,
          std::function<juce::String (float)> formatter, bool bipolarFromZero = false);

    /** Blue dot on the ring where Auto-Ride / auto makeup has actually moved the value. */
    void setEffectiveValue (float effectivePlain, bool show);

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    juce::Rectangle<float> ringBounds() const;
    void setNormalised (float norm, bool asGesture);
    float parseText (const juce::String&) const;

    juce::RangedAudioParameter& param;
    juce::ParameterAttachment attachment;
    juce::String label;
    std::function<juce::String (float)> formatValue;
    bool bipolar = false;
    juce::Label valueLabel;

    float currentPlain = 0.0f, effectivePlain = 0.0f;
    bool effectiveVisible = false, dragging = false;
    float dragStartNorm = 0.0f, dragStartY = 0.0f;
};

/** A choice parameter as one button showing "CAPTION  Value" that opens a menu of the options. */
class ChoiceMenu final : public juce::Component, public juce::SettableTooltipClient
{
public:
    ChoiceMenu (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramId, juce::String captionText);

    /** Selects option `index` as one undoable host gesture (what picking from the menu does). */
    void select (int index);
    int getSelectedIndex() const { return index; }
    int idealWidth() const;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    juce::AudioParameterChoice& param;
    juce::ParameterAttachment attachment;
    juce::String caption;
    int index = 0;
};
} // namespace justcomp::ui
