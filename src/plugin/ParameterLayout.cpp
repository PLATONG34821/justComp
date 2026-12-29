#include "PluginProcessor.h"

juce::AudioProcessorValueTreeState::ParameterLayout justCompProcessor::createParameterLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID{ "threshold", 1 }, "Threshold", juce::NormalisableRange<float> (-60.0f, 0.0f, 0.1f), -18.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    {
        juce::NormalisableRange<float> r (1.0f, 100.0f, 0.05f);
        r.setSkewForCentre (4.0f);
        params.push_back (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID{ "ratio", 1 }, "Ratio", r, 4.0f, juce::AudioParameterFloatAttributes().withLabel (":1")));
    }
    {
        juce::NormalisableRange<float> r (0.01f, 250.0f, 0.01f);
        r.setSkewForCentre (12.0f);
        params.push_back (
            std::make_unique<juce::AudioParameterFloat> (juce::ParameterID{ "attack", 1 }, "Attack", r, 10.0f,
                                                         juce::AudioParameterFloatAttributes().withLabel ("ms")));
    }
    {
        juce::NormalisableRange<float> r (5.0f, 2500.0f, 1.0f);
        r.setSkewForCentre (140.0f);
        params.push_back (
            std::make_unique<juce::AudioParameterFloat> (juce::ParameterID{ "release", 1 }, "Release", r, 120.0f,
                                                         juce::AudioParameterFloatAttributes().withLabel ("ms")));
    }

    {
        juce::NormalisableRange<float> r (0.0f, 60.0f, 0.1f);
        r.setSkewForCentre (10.0f);
        params.push_back (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID{ "knee", 1 }, "Knee", r, 6.0f, juce::AudioParameterFloatAttributes().withLabel ("dB")));
    }

    {
        juce::NormalisableRange<float> r (20.0f, 400.0f, 1.0f);
        r.setSkewForCentre (90.0f);
        params.push_back (
            std::make_unique<juce::AudioParameterFloat> (juce::ParameterID{ "sc_hpf", 1 }, "Sidechain HPF", r, 60.0f,
                                                         juce::AudioParameterFloatAttributes().withLabel ("Hz")));
    }

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID{ "input_gain", 1 }, "Input Gain", juce::NormalisableRange<float> (-24.0f, 24.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID{ "makeup", 1 }, "Makeup", juce::NormalisableRange<float> (-12.0f, 24.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID{ "output_gain", 1 }, "Output Gain", juce::NormalisableRange<float> (-24.0f, 24.0f, 0.1f),
        0.0f, juce::AudioParameterFloatAttributes().withLabel ("dB")));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID{ "mix", 1 }, "Mix", juce::NormalisableRange<float> (0.0f, 100.0f, 0.5f), 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    params.push_back (std::make_unique<juce::AudioParameterBool> (juce::ParameterID{ "bypass", 1 }, "Bypass", false));

    params.push_back (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID{ "profile", 1 }, "AI Profile",
        juce::StringArray{ "Auto", "Vocal", "Drums", "Bass", "Bus", "Guitar", "Keys", "Synth", "Strings", "Horns",
                           "Organ", "Pad", "Woodwinds" },
        0));

    params.push_back (
        std::make_unique<juce::AudioParameterBool> (juce::ParameterID{ "auto_ride", 1 }, "AI Auto-Ride", false));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID{ "intensity", 1 }, "AI Intensity", juce::NormalisableRange<float> (50.0f, 150.0f, 1.0f),
        100.0f, juce::AudioParameterFloatAttributes().withLabel ("%")));

    params.push_back (
        std::make_unique<juce::AudioParameterBool> (juce::ParameterID{ "auto_makeup", 1 }, "Auto Makeup", true));

    // v0.2 Pro DSP parameters
    params.push_back (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID{ "style", 1 }, "Style",
        juce::StringArray{ "Clean", "VCA", "Opto", "FET", "Mastering", "Punch", "Vari-Mu" }, 1));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID{ "lookahead", 1 }, "Lookahead", juce::NormalisableRange<float> (-20.0f, 20.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID{ "stereo_link", 1 }, "Stereo Link", juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f),
        100.0f, juce::AudioParameterFloatAttributes().withLabel ("%")));

    params.push_back (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID{ "oversampling", 1 }, "Oversampling", juce::StringArray{ "1x", "2x", "4x", "8x", "16x" }, 0));

    params.push_back (
        std::make_unique<juce::AudioParameterBool> (juce::ParameterID{ "soft_clip", 1 }, "Soft Clip", false));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID{ "clip_ceiling", 1 }, "Clip Ceiling", juce::NormalisableRange<float> (-12.0f, 0.0f, 0.1f),
        -0.1f, juce::AudioParameterFloatAttributes().withLabel ("dB")));

    params.push_back (
        std::make_unique<juce::AudioParameterBool> (juce::ParameterID{ "ext_sc", 1 }, "External Sidechain", false));

    params.push_back (
        std::make_unique<juce::AudioParameterBool> (juce::ParameterID{ "midi_sc", 1 }, "MIDI Trigger", false));

    params.push_back (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID{ "ai_goal", 1 }, "AI Goal",
        juce::StringArray{ "Balanced", "Transparent", "Punchy", "Warm", "Glue" }, 0));

    // v0.3 detector & monitoring parameters
    params.push_back (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID{ "mode", 1 }, "Mode", juce::StringArray{ "Compress", "Expand", "Upward", "Inflate", "Shape" },
        0));
    {
        juce::NormalisableRange<float> r (0.0f, 500.0f, 1.0f);
        r.setSkewForCentre (60.0f);
        params.push_back (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID{ "hold", 1 }, "Hold", r, 0.0f, juce::AudioParameterFloatAttributes().withLabel ("ms")));
    }
    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID{ "range", 1 }, "Range", juce::NormalisableRange<float> (0.0f, 48.0f, 0.1f), 48.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));
    {
        juce::NormalisableRange<float> r (1000.0f, 20000.0f, 10.0f);
        r.setSkewForCentre (6000.0f);
        params.push_back (
            std::make_unique<juce::AudioParameterFloat> (juce::ParameterID{ "sc_lpf", 1 }, "Sidechain LPF", r, 20000.0f,
                                                         juce::AudioParameterFloatAttributes().withLabel ("Hz")));
    }
    {
        juce::NormalisableRange<float> r (100.0f, 12000.0f, 1.0f);
        r.setSkewForCentre (2000.0f);
        params.push_back (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID{ "sc_bell_freq", 1 }, "Sidechain Bell Freq", r, 3000.0f,
            juce::AudioParameterFloatAttributes().withLabel ("Hz")));
    }
    params.push_back (
        std::make_unique<juce::AudioParameterFloat> (juce::ParameterID{ "sc_bell_gain", 1 }, "Sidechain Bell Gain",
                                                     juce::NormalisableRange<float> (-18.0f, 18.0f, 0.1f), 0.0f,
                                                     juce::AudioParameterFloatAttributes().withLabel ("dB")));
    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID{ "floor", 1 }, "Floor", juce::NormalisableRange<float> (-96.0f, -30.0f, 0.5f), -72.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));
    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID{ "rms_mix", 1 }, "RMS Mix", juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));
    {
        juce::NormalisableRange<float> r (1.0f, 300.0f, 0.1f);
        r.setSkewForCentre (30.0f);
        params.push_back (
            std::make_unique<juce::AudioParameterFloat> (juce::ParameterID{ "rms_length", 1 }, "RMS Length", r, 30.0f,
                                                         juce::AudioParameterFloatAttributes().withLabel ("ms")));
    }
    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID{ "sc_gain", 1 }, "Sidechain Gain", juce::NormalisableRange<float> (-24.0f, 24.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));
    // Extra sidechain EQ bands (edited from the SC EQ view)
    {
        const juce::StringArray slopes{ "12 dB/oct", "24 dB/oct", "48 dB/oct" };
        params.push_back (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID{ "sc_hpf_slope", 1 },
                                                                        "Sidechain HPF Slope", slopes, 0));
        params.push_back (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID{ "sc_lpf_slope", 1 },
                                                                        "Sidechain LPF Slope", slopes, 0));

        auto qRange = []
        {
            juce::NormalisableRange<float> r (0.3f, 8.0f, 0.01f);
            r.setSkewForCentre (1.2f);
            return r;
        };
        auto gainParam = [&params] (const char* id, const char* name)
        {
            params.push_back (std::make_unique<juce::AudioParameterFloat> (
                juce::ParameterID{ id, 1 }, name, juce::NormalisableRange<float> (-18.0f, 18.0f, 0.1f), 0.0f,
                juce::AudioParameterFloatAttributes().withLabel ("dB")));
        };
        params.push_back (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID{ "sc_bell_q", 1 },
                                                                       "Sidechain Bell Q", qRange(), 1.2f));

        juce::NormalisableRange<float> b2 (40.0f, 16000.0f, 1.0f);
        b2.setSkewForCentre (1000.0f);
        params.push_back (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID{ "sc_bell2_freq", 1 }, "Sidechain Bell 2 Freq", b2, 1000.0f,
            juce::AudioParameterFloatAttributes().withLabel ("Hz")));
        gainParam ("sc_bell2_gain", "Sidechain Bell 2 Gain");
        params.push_back (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID{ "sc_bell2_q", 1 },
                                                                       "Sidechain Bell 2 Q", qRange(), 1.2f));

        juce::NormalisableRange<float> sh (1000.0f, 16000.0f, 1.0f);
        sh.setSkewForCentre (5000.0f);
        params.push_back (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID{ "sc_shelf_freq", 1 }, "Sidechain Shelf Freq", sh, 8000.0f,
            juce::AudioParameterFloatAttributes().withLabel ("Hz")));
        gainParam ("sc_shelf_gain", "Sidechain Shelf Gain");
    }

    params.push_back (
        std::make_unique<juce::AudioParameterChoice> (juce::ParameterID{ "stereo_mode", 1 }, "Stereo Mode",
                                                      juce::StringArray{ "L/R", "M/S", "Mid Only", "Side Only" }, 0));
    params.push_back (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID{ "listen", 1 }, "Listen", juce::StringArray{ "Output", "Delta", "Sidechain" }, 0));
    params.push_back (
        std::make_unique<juce::AudioParameterBool> (juce::ParameterID{ "auto_release", 1 }, "Auto Release", false));
    params.push_back (
        std::make_unique<juce::AudioParameterBool> (juce::ParameterID{ "feedback", 1 }, "Feedback", false));
    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID{ "spectral", 1 }, "Spectral", juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));
    params.push_back (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID{ "os_phase", 1 }, "Oversampling Phase", juce::StringArray{ "Linear", "Minimum" }, 0));

    // Character drive stage + true-peak ceiling
    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID{ "drive", 1 }, "Drive", juce::NormalisableRange<float> (0.0f, 24.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));
    params.push_back (
        std::make_unique<juce::AudioParameterChoice> (juce::ParameterID{ "character", 1 }, "Character",
                                                      juce::StringArray{ "Tube", "Diode", "Tape", "Transformer" }, 0));
    params.push_back (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID{ "drive_pos", 1 }, "Drive Position", juce::StringArray{ "Post", "Pre" }, 0));
    params.push_back (
        std::make_unique<juce::AudioParameterBool> (juce::ParameterID{ "tp_ceiling", 1 }, "True Peak Ceiling", false));

    // Spectral engine controls
    {
        juce::NormalisableRange<float> lo (20.0f, 2000.0f, 1.0f);
        lo.setSkewForCentre (200.0f);
        params.push_back (
            std::make_unique<juce::AudioParameterFloat> (juce::ParameterID{ "spec_low", 1 }, "Spectral Low", lo, 20.0f,
                                                         juce::AudioParameterFloatAttributes().withLabel ("Hz")));
        juce::NormalisableRange<float> hi (1000.0f, 20000.0f, 10.0f);
        hi.setSkewForCentre (5000.0f);
        params.push_back (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID{ "spec_high", 1 }, "Spectral High", hi, 20000.0f,
            juce::AudioParameterFloatAttributes().withLabel ("Hz")));
    }
    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID{ "spec_tilt", 1 }, "Spectral Tilt", juce::NormalisableRange<float> (-3.0f, 3.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB/oct")));
    params.push_back (
        std::make_unique<juce::AudioParameterFloat> (juce::ParameterID{ "spec_select", 1 }, "Spectral Selectivity",
                                                     juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 50.0f,
                                                     juce::AudioParameterFloatAttributes().withLabel ("%")));

    // Host tempo-synced trigger
    params.push_back (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID{ "sync_rate", 1 }, "Tempo Sync",
        juce::StringArray{ "Off", "1/1", "1/2", "1/4", "1/8", "1/16", "1/4T", "1/8T" }, 0));
    params.push_back (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID{ "release_sync", 1 }, "Release Sync",
        juce::StringArray{ "Off", "1/4", "1/8", "1/16", "1/32", "1/4T", "1/8T", "1/16T", "1/4D", "1/8D" }, 0));
    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID{ "sync_phase", 1 }, "Sync Phase", juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    // Mastering / Auto-Release ballistics (0 ms = derived from Release)
    {
        juce::NormalisableRange<float> pr (0.0f, 1000.0f, 1.0f);
        pr.setSkewForCentre (80.0f);
        params.push_back (
            std::make_unique<juce::AudioParameterFloat> (juce::ParameterID{ "peak_release", 1 }, "Peak Release", pr,
                                                         0.0f, juce::AudioParameterFloatAttributes().withLabel ("ms")));
        juce::NormalisableRange<float> rr (0.0f, 5000.0f, 1.0f);
        rr.setSkewForCentre (600.0f);
        params.push_back (
            std::make_unique<juce::AudioParameterFloat> (juce::ParameterID{ "rms_release", 1 }, "RMS Release", rr, 0.0f,
                                                         juce::AudioParameterFloatAttributes().withLabel ("ms")));
    }
    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID{ "crest", 1 }, "Crest", juce::NormalisableRange<float> (2.0f, 20.0f, 0.1f), 7.2f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    return { params.begin(), params.end() };
}
