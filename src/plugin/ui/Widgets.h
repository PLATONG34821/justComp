#pragma once

#include "../PluginProcessor.h"
#include "ParameterWidgets.h"
#include "Theme.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <vector>

namespace justcomp::ui
{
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

    ~DynamicsVisualizer() override { endDrag(); }

    void setMode (Mode m)
    {
        if (mode != m)
        {
            endDrag();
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
    juce::Rectangle<float> thresholdHandle() const;
    bool hitsThreshold (juce::Point<float>) const;
    float thresholdDragOffset = 0.0f;
    juce::Rectangle<float> curvePlot() const;
    bool hasCurveRatioHandle() const;
    float curveRatioHandleInDb() const;
    bool firstUpdate = true;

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
    WheelStepper slopeWheel;
    float grScaleDb = 18.0f;

    void endDrag();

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
    bool firstUpdate = true;
};

} // namespace justcomp::ui
