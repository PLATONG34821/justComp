#include "StateParameters.h"
#include "PluginProcessor.h"
#include "../io/SupportPaths.h"

#include "PluginEditor.h"
#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <optional>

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

justCompProcessor::justCompProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                          .withInput ("Sidechain", juce::AudioChannelSet::stereo(), false)),
      juce::Thread ("justComp-AI"), apvts (*this, &undoManager, "justCompState", createParameterLayout()),
      fifoL ((std::size_t) kFifoCapacity, 0.0f), fifoR ((std::size_t) kFifoCapacity, 0.0f)
{
    pThreshold = apvts.getRawParameterValue ("threshold");
    pRatio = apvts.getRawParameterValue ("ratio");
    pAttack = apvts.getRawParameterValue ("attack");
    pRelease = apvts.getRawParameterValue ("release");
    pKnee = apvts.getRawParameterValue ("knee");
    pScHpf = apvts.getRawParameterValue ("sc_hpf");
    pInputGain = apvts.getRawParameterValue ("input_gain");
    pMakeup = apvts.getRawParameterValue ("makeup");
    pOutputGain = apvts.getRawParameterValue ("output_gain");
    pMix = apvts.getRawParameterValue ("mix");
    pBypass = apvts.getRawParameterValue ("bypass");
    pProfile = apvts.getRawParameterValue ("profile");
    pAutoRide = apvts.getRawParameterValue ("auto_ride");
    pIntensity = apvts.getRawParameterValue ("intensity");
    pAutoMakeup = apvts.getRawParameterValue ("auto_makeup");
    pStyle = apvts.getRawParameterValue ("style");
    pLookahead = apvts.getRawParameterValue ("lookahead");
    pStereoLink = apvts.getRawParameterValue ("stereo_link");
    pOversampling = apvts.getRawParameterValue ("oversampling");
    pSoftClip = apvts.getRawParameterValue ("soft_clip");
    pClipCeiling = apvts.getRawParameterValue ("clip_ceiling");
    pExtSc = apvts.getRawParameterValue ("ext_sc");
    pMidiSc = apvts.getRawParameterValue ("midi_sc");
    pAiGoal = apvts.getRawParameterValue ("ai_goal");
    pMode = apvts.getRawParameterValue ("mode");
    pHold = apvts.getRawParameterValue ("hold");
    pRange = apvts.getRawParameterValue ("range");
    pFloor = apvts.getRawParameterValue ("floor");
    pRmsMix = apvts.getRawParameterValue ("rms_mix");
    pRmsLength = apvts.getRawParameterValue ("rms_length");
    pScGain = apvts.getRawParameterValue ("sc_gain");
    pScHpfSlope = apvts.getRawParameterValue ("sc_hpf_slope");
    pScLpfSlope = apvts.getRawParameterValue ("sc_lpf_slope");
    pScBellQ = apvts.getRawParameterValue ("sc_bell_q");
    pScBell2Hz = apvts.getRawParameterValue ("sc_bell2_freq");
    pScBell2Db = apvts.getRawParameterValue ("sc_bell2_gain");
    pScBell2Q = apvts.getRawParameterValue ("sc_bell2_q");
    pScShelfHz = apvts.getRawParameterValue ("sc_shelf_freq");
    pScShelfDb = apvts.getRawParameterValue ("sc_shelf_gain");
    pScLpf = apvts.getRawParameterValue ("sc_lpf");
    pScBellHz = apvts.getRawParameterValue ("sc_bell_freq");
    pScBellDb = apvts.getRawParameterValue ("sc_bell_gain");
    pStereoMode = apvts.getRawParameterValue ("stereo_mode");
    pListen = apvts.getRawParameterValue ("listen");
    pAutoRelease = apvts.getRawParameterValue ("auto_release");
    pFeedback = apvts.getRawParameterValue ("feedback");
    pSpectral = apvts.getRawParameterValue ("spectral");
    pOsPhase = apvts.getRawParameterValue ("os_phase");
    pDrive = apvts.getRawParameterValue ("drive");
    pCharacter = apvts.getRawParameterValue ("character");
    pDrivePos = apvts.getRawParameterValue ("drive_pos");
    pTpCeiling = apvts.getRawParameterValue ("tp_ceiling");
    pSpecLow = apvts.getRawParameterValue ("spec_low");
    pSpecHigh = apvts.getRawParameterValue ("spec_high");
    pSpecTilt = apvts.getRawParameterValue ("spec_tilt");
    pSpecSelect = apvts.getRawParameterValue ("spec_select");
    pSyncRate = apvts.getRawParameterValue ("sync_rate");
    pSyncPhase = apvts.getRawParameterValue ("sync_phase");
    pReleaseSync = apvts.getRawParameterValue ("release_sync");
    pPeakRelease = apvts.getRawParameterValue ("peak_release");
    pRmsRelease = apvts.getRawParameterValue ("rms_release");
    pCrest = apvts.getRawParameterValue ("crest");

    apvts.addParameterListener ("intensity", this);
    apvts.addParameterListener ("ai_goal", this);
    apvts.addParameterListener ("auto_ride", this);
    apvts.addParameterListener ("lookahead", this);
    apvts.addParameterListener ("oversampling", this);
    apvts.addParameterListener ("os_phase", this);
    apvts.addParameterListener ("soft_clip", this);
    apvts.addParameterListener ("tp_ceiling", this);

    compressor.prepare (48000.0, justcomp::Compressor::kMaxSurroundCh);
    compressor.setParams (readBaseParams(), true);
    setLatencySamples (compressor.latencySamples());
    reportedLatency.store (compressor.latencySamples(), std::memory_order_relaxed);
    midiTrigBuf.assign (4096, 0.0f);
    analyzer.prepare (48000.0);
    undoManager.clearUndoHistory();
    startThread (juce::Thread::Priority::normal);
    messageBridge.startTicking ([this] { handleDispatchTick(); });
}

justCompProcessor::~justCompProcessor()
{
    messageBridge.stop();
    for (const char* id :
         { "intensity", "ai_goal", "auto_ride", "lookahead", "oversampling", "os_phase", "soft_clip", "tp_ceiling" })
        apvts.removeParameterListener (id, this);
    invalidateLearn();
    refMatchCancel.store (true, std::memory_order_release);
    signalThreadShouldExit();
    notify();
    stopThread (5000);
    if (refMatchThread.joinable()) refMatchThread.join();
}

bool justCompProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    if (in != out) return false;
    const bool validMain =
        (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo() ||
         in == juce::AudioChannelSet::createLCR() || in == juce::AudioChannelSet::quadraphonic() ||
         in == juce::AudioChannelSet::create5point0() || in == juce::AudioChannelSet::create5point1() ||
         in == juce::AudioChannelSet::create7point0() || in == juce::AudioChannelSet::create7point1() ||
         in == juce::AudioChannelSet::create7point1point2());
    if (!validMain) return false;

    if (layouts.inputBuses.size() > 1)
    {
        const auto sc = layouts.getChannelSet (true, 1);
        if (!sc.isDisabled() && sc != juce::AudioChannelSet::mono() && sc != juce::AudioChannelSet::stereo() &&
            sc != in)
            return false;
    }
    return true;
}

void justCompProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    const double safeSr = std::isfinite (sampleRate) ? std::clamp (sampleRate, 8000.0, 768000.0) : 48000.0;
    currentSampleRate.store (safeSr, std::memory_order_relaxed);
    analyzerNeedsPrepare.store (true, std::memory_order_release);
    compressor.prepare (safeSr, std::max (2, getMainBusNumInputChannels()));
    compressor.setParams (readBaseParams(), true);
    const auto layout = getBus (false, 0)->getCurrentLayout();
    lfeChannel = layout.getChannelIndexForType (juce::AudioChannelSet::LFE);
    surroundMixL.fill (0.0f);
    surroundMixR.fill (0.0f);
    surroundMixCount = std::min (layout.size(), justcomp::Compressor::kMaxSurroundCh);
    float sumSqL = 0.0f, sumSqR = 0.0f;
    for (int c = 0; c < surroundMixCount; ++c)
    {
        using CT = juce::AudioChannelSet::ChannelType;
        const auto type = layout.getTypeOfChannel (c);
        if (type == CT::LFE || type == CT::LFE2) continue;
        float wl = 0.0f, wr = 0.0f;
        const bool isLeft = type == CT::left || type == CT::leftSurround || type == CT::leftSurroundRear ||
                            type == CT::leftSurroundSide || type == CT::topFrontLeft || type == CT::topRearLeft ||
                            type == CT::topSideLeft || type == CT::wideLeft || type == CT::leftCentre;
        const bool isRight = type == CT::right || type == CT::rightSurround || type == CT::rightSurroundRear ||
                             type == CT::rightSurroundSide || type == CT::topFrontRight || type == CT::topRearRight ||
                             type == CT::topSideRight || type == CT::wideRight || type == CT::rightCentre;
        if (isLeft)
            wl = 1.0f;
        else if (isRight)
            wr = 1.0f;
        else
            wl = wr = 0.70710678f;
        surroundMixL[(std::size_t) c] = wl;
        surroundMixR[(std::size_t) c] = wr;
        sumSqL += wl * wl;
        sumSqR += wr * wr;
    }
    surroundHasRight = sumSqR > 0.0f;
    if (sumSqL > 0.0f)
    {
        const float invL = 1.0f / std::sqrt (sumSqL);
        for (int c = 0; c < surroundMixCount; ++c)
            surroundMixL[(std::size_t) c] *= invL;
    }
    if (sumSqR > 0.0f)
    {
        const float invR = 1.0f / std::sqrt (sumSqR);
        for (int c = 0; c < surroundMixCount; ++c)
            surroundMixR[(std::size_t) c] *= invR;
    }
    syncFreePpq = 0.0;

    midiTrigBuf.assign ((std::size_t) std::max (4096, samplesPerBlock), 0.0f);
    midiHeldNotes = 0;
    midiTrigHoldSamples = 0;
    midiTrigVel = 0.0f;

    const int lat = compressor.latencySamples();
    reportedLatency.store (lat, std::memory_order_relaxed);
    setLatencySamples (lat);

    scopeSampleAccum = 0;
    scopeChunkInDb = -100.0f;
    scopeChunkOutDb = -100.0f;
    scopeChunkGrDb = 0.0f;
    scopeChunkGrDbR = 0.0f;
}

double justCompProcessor::syncedReleaseMs (int division, double bpm)
{
    // Off, 1/4, 1/8, 1/16, 1/32, 1/4T, 1/8T, 1/16T, 1/4D, 1/8D  (in quarter-note beats)
    static constexpr double kBeats[10]{ 0.0, 1.0, 0.5, 0.25, 0.125, 2.0 / 3.0, 1.0 / 3.0, 1.0 / 6.0, 1.5, 0.75 };
    if (division <= 0 || division >= 10 || !std::isfinite (bpm) || bpm <= 0.0) return 0.0;
    return std::clamp (kBeats[division] * 60000.0 / bpm, 5.0, 2500.0);
}

bool justCompProcessor::applyReleaseSync (justcomp::CompParams& p, double bpm) const
{
    const double ms = syncedReleaseMs ((int) std::round (pReleaseSync->load (std::memory_order_relaxed)), bpm);
    if (ms <= 0.0) return false;
    p.releaseMs = (float) ms; // overrides the knob and any Auto-Ride release scaling: the release lands on the grid
    return true;
}

justcomp::CompParams justCompProcessor::readBaseParams() const
{
    justcomp::CompParams p;
    p.thresholdDb = pThreshold->load (std::memory_order_relaxed);
    p.ratio = pRatio->load (std::memory_order_relaxed);
    p.attackMs = pAttack->load (std::memory_order_relaxed);
    p.releaseMs = pRelease->load (std::memory_order_relaxed);
    p.kneeDb = pKnee->load (std::memory_order_relaxed);
    p.scHpfHz = pScHpf->load (std::memory_order_relaxed);
    p.inputGainDb = pInputGain->load (std::memory_order_relaxed);
    p.makeupDb = pMakeup->load (std::memory_order_relaxed);
    p.outputGainDb = pOutputGain->load (std::memory_order_relaxed);
    p.mix = pMix->load (std::memory_order_relaxed) * 0.01f;
    p.style = (justcomp::CompStyle) std::clamp ((int) std::round (pStyle->load (std::memory_order_relaxed)), 0,
                                                justcomp::kNumStyles - 1);
    p.lookaheadMs = pLookahead->load (std::memory_order_relaxed);
    p.stereoLink = pStereoLink->load (std::memory_order_relaxed) * 0.01f;
    p.oversamplingOrder = std::clamp ((int) std::round (pOversampling->load (std::memory_order_relaxed)), 0, 4);
    p.softClip = pSoftClip->load (std::memory_order_relaxed) > 0.5f;
    p.clipCeilingDb = pClipCeiling->load (std::memory_order_relaxed);
    p.autoLufsMatch = pAutoMakeup->load (std::memory_order_relaxed) > 0.5f;
    p.extSidechain = pExtSc->load (std::memory_order_relaxed) > 0.5f;
    p.midiSidechain = pMidiSc->load (std::memory_order_relaxed) > 0.5f;
    p.bypass = pBypass->load (std::memory_order_relaxed) > 0.5f;
    p.mode = (justcomp::CompMode) std::clamp ((int) std::round (pMode->load (std::memory_order_relaxed)), 0, 4);
    p.holdMs = pHold->load (std::memory_order_relaxed);
    p.rangeDb = pRange->load (std::memory_order_relaxed);
    p.floorDb = pFloor->load (std::memory_order_relaxed);
    p.rmsMix = pRmsMix->load (std::memory_order_relaxed) * 0.01f;
    p.rmsLengthMs = pRmsLength->load (std::memory_order_relaxed);
    p.scGainDb = pScGain->load (std::memory_order_relaxed);
    p.scHpfSlope = std::clamp ((int) std::round (pScHpfSlope->load (std::memory_order_relaxed)), 0, 2);
    p.scLpfSlope = std::clamp ((int) std::round (pScLpfSlope->load (std::memory_order_relaxed)), 0, 2);
    p.scBellQ = pScBellQ->load (std::memory_order_relaxed);
    p.scBell2Hz = pScBell2Hz->load (std::memory_order_relaxed);
    p.scBell2Db = pScBell2Db->load (std::memory_order_relaxed);
    p.scBell2Q = pScBell2Q->load (std::memory_order_relaxed);
    p.scShelfHz = pScShelfHz->load (std::memory_order_relaxed);
    p.scShelfDb = pScShelfDb->load (std::memory_order_relaxed);
    p.scLpfHz = pScLpf->load (std::memory_order_relaxed);
    p.scBellHz = pScBellHz->load (std::memory_order_relaxed);
    p.scBellDb = pScBellDb->load (std::memory_order_relaxed);
    p.stereoMode =
        (justcomp::StereoMode) std::clamp ((int) std::round (pStereoMode->load (std::memory_order_relaxed)), 0, 3);
    p.midSide = (p.stereoMode != justcomp::StereoMode::LR);
    p.listen = (justcomp::ListenMode) std::clamp ((int) std::round (pListen->load (std::memory_order_relaxed)), 0, 2);
    p.autoRelease = pAutoRelease->load (std::memory_order_relaxed) > 0.5f;
    p.feedback = pFeedback->load (std::memory_order_relaxed) > 0.5f;
    p.spectral = pSpectral->load (std::memory_order_relaxed) * 0.01f;
    p.minPhaseOs = pOsPhase->load (std::memory_order_relaxed) > 0.5f;
    p.driveDb = pDrive->load (std::memory_order_relaxed);
    p.character = (justcomp::Character) std::clamp ((int) std::round (pCharacter->load (std::memory_order_relaxed)), 0,
                                                    justcomp::kNumCharacters - 1);
    p.drivePre = pDrivePos->load (std::memory_order_relaxed) > 0.5f;
    p.truePeakCeiling = pTpCeiling->load (std::memory_order_relaxed) > 0.5f;
    p.specLowHz = pSpecLow->load (std::memory_order_relaxed);
    p.specHighHz = pSpecHigh->load (std::memory_order_relaxed);
    p.specTiltDb = pSpecTilt->load (std::memory_order_relaxed);
    p.specSelectivity = pSpecSelect->load (std::memory_order_relaxed) * 0.01f;
    p.peakReleaseMs = pPeakRelease->load (std::memory_order_relaxed);
    p.rmsReleaseMs = pRmsRelease->load (std::memory_order_relaxed);
    p.crestDb = pCrest->load (std::memory_order_relaxed);
    return p;
}

void justCompProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;

    auto mainBuf = getBusBuffer (buffer, false, 0);
    const int mainCh = mainBuf.getNumChannels();
    const int n = mainBuf.getNumSamples();
    if (n <= 0 || mainCh == 0) return;

    float* left = mainBuf.getWritePointer (0);
    float* right = mainCh > 1 ? mainBuf.getWritePointer (1) : nullptr;

    // Optional External Sidechain input bus
    const bool hasScBus = getBusCount (true) > 1 && getBus (true, 1)->isEnabled();
    scBusAvailable.store (hasScBus, std::memory_order_relaxed);
    auto scBuf = hasScBus ? getBusBuffer (buffer, true, 1) : juce::AudioBuffer<float>();
    const float* extScL = (hasScBus && scBuf.getNumChannels() > 0) ? scBuf.getReadPointer (0) : nullptr;
    const float* extScR = (hasScBus && scBuf.getNumChannels() > 1) ? scBuf.getReadPointer (1) : extScL;

    const auto base = readBaseParams();
    const int syncIdx = std::clamp ((int) std::round (pSyncRate->load (std::memory_order_relaxed)), 0, 7);
    const bool useMidiSc = base.midiSidechain || syncIdx > 0; // tempo sync drives the same trigger input as MIDI
    const bool useExtSc = !useMidiSc && base.extSidechain && extScL != nullptr;
    const double srNow = std::clamp (currentSampleRate.load (std::memory_order_relaxed), 8000.0, 768000.0);

    // Host tempo (for the tempo-synced trigger and Release Sync); 120 BPM when the host gives none.
    double bpm = 120.0, ppq = std::isfinite (syncFreePpq) ? syncFreePpq : 0.0;
    if (auto* ph = getPlayHead())
        if (const auto pos = ph->getPosition())
        {
            if (const auto b = pos->getBpm(); b && std::isfinite (*b)) bpm = std::clamp (*b, 20.0, 999.0);
            if (pos->getIsPlaying())
                if (const auto q = pos->getPpqPosition(); q && std::isfinite (*q)) ppq = *q;
        }
    hostBpm.store (bpm, std::memory_order_relaxed);

    // Apply base compressor parameters + Live Auto-Ride offsets (Option C) once for the block.
    justcomp::CompParams effective = base;
    if (useMidiSc)
    {
        effective.extSidechain = false;
        effective.midiSidechain = true;
    }
    if (pAutoRide->load (std::memory_order_relaxed) > 0.5f && !base.bypass)
    {
        justcomp::AutoRideOffsets ride;
        ride.thresholdDeltaDb = rideThreshDelta.load (std::memory_order_relaxed);
        ride.attackScale = rideAttackScale.load (std::memory_order_relaxed);
        ride.releaseScale = rideReleaseScale.load (std::memory_order_relaxed);
        ride.scHpfDeltaHz = rideScHpfDelta.load (std::memory_order_relaxed);
        ride.makeupDeltaDb = rideMakeupDelta.load (std::memory_order_relaxed);
        ride.ratioScale = rideRatioScale.load (std::memory_order_relaxed);
        ride.active = rideActive.load (std::memory_order_relaxed);
        effective = justcomp::AiEngine::combineWithRide (effective, ride);
    }
    applyReleaseSync (effective, bpm);

    const bool snap = snapDspRequested.exchange (false, std::memory_order_acq_rel);
    compressor.setParams (effective, snap);

    const int maxChunk = std::max (1, (int) midiTrigBuf.size());
    const int minHold = std::max (1, (int) (0.010 * srNow));
    const double beatsPerSample = bpm / (60.0 * srNow);
    const float mainGain = juce::Decibels::decibelsToGain (base.inputGainDb);
    const float scGain = useExtSc ? 1.0f : mainGain;

    justcomp::BlockMeters m{};
    bool firstChunk = true;
    auto midiIt = midiMessages.cbegin();
    const auto midiEnd = midiMessages.cend();

    for (int offset = 0; offset < n;)
    {
        const int chunk = std::min (n - offset, maxChunk);
        const int chunkEnd = offset + chunk;

        // Sample-accurate MIDI note trigger waveform (RT-safe: inspect raw MIDI bytes directly, no heap allocs).
        int pos = 0;
        while (midiIt != midiEnd)
        {
            const auto meta = *midiIt;
            const int evSample = std::clamp (meta.samplePosition, 0, n - 1);
            if (evSample >= chunkEnd) break;
            const int localEv = std::max (pos, evSample - offset);
            for (; pos < localEv; ++pos)
            {
                const bool active = midiHeldNotes > 0 || midiTrigHoldSamples > 0;
                midiTrigBuf[(std::size_t) pos] = active ? midiTrigVel : 0.0f;
                if (midiTrigHoldSamples > 0) --midiTrigHoldSamples;
            }
            if (meta.data != nullptr && meta.numBytes > 0 && meta.data[0] >= 0x80 && meta.data[0] < 0xF0 &&
                juce::MidiMessage::getMessageLengthFromFirstByte (meta.data[0]) == meta.numBytes)
            {
                const auto msg = meta.getMessage();
                if (msg.isNoteOn())
                {
                    ++midiHeldNotes;
                    midiTrigVel = 0.25f + 0.75f * msg.getFloatVelocity();
                    midiTrigHoldSamples = minHold;
                }
                else if (msg.isNoteOff())
                {
                    midiHeldNotes = std::max (0, midiHeldNotes - 1);
                }
                else if (msg.isAllSoundOff() || msg.isAllNotesOff())
                {
                    midiHeldNotes = 0;
                    midiTrigHoldSamples = 0;
                }
            }
            ++midiIt;
        }
        for (; pos < chunk; ++pos)
        {
            const bool active = midiHeldNotes > 0 || midiTrigHoldSamples > 0;
            midiTrigBuf[(std::size_t) pos] = active ? midiTrigVel : 0.0f;
            if (midiTrigHoldSamples > 0) --midiTrigHoldSamples;
        }

        if (syncIdx > 0)
        {
            static constexpr double kDivBeats[8]{ 0.0, 4.0, 2.0, 1.0, 0.5, 0.25, 2.0 / 3.0, 1.0 / 3.0 };
            const double div = kDivBeats[syncIdx];
            const double phaseOff = pSyncPhase->load (std::memory_order_relaxed) * 0.01;
            const double pulse = std::min (0.5, 0.030 * bpm / (60.0 * div));
            const bool withNotes = base.midiSidechain;
            const double chunkPpq = ppq + (double) offset * beatsPerSample;
            for (int i = 0; i < chunk; ++i)
            {
                double ph = (chunkPpq + i * beatsPerSample) / div - phaseOff;
                ph -= std::floor (ph);
                const float trig = ph < pulse ? 1.0f : 0.0f;
                midiTrigBuf[(std::size_t) i] = withNotes ? std::max (midiTrigBuf[(std::size_t) i], trig) : trig;
            }
        }

        // 1. Push audio into lock-free AI FIFO (main track audio unless external sidechain) and mono SC ring buffer.
        {
            const float* fifoSrcL = useExtSc ? (extScL + offset) : (left + offset);
            const float* fifoSrcR =
                useExtSc ? ((extScR != nullptr ? extScR : extScL) + offset)
                         : ((right != nullptr ? right : left) + offset);
            const auto scope = audioFifo.write (chunk);
            const int s1 = scope.startIndex1, n1 = scope.blockSize1;
            const int s2 = scope.startIndex2, n2 = scope.blockSize2;
            // Reserve stream positions before copying so Start can exclude a block already being written.
            fifoWritePosition.fetch_add ((std::uint64_t) (n1 + n2), std::memory_order_release);

            if (!useExtSc && mainCh > 2)
            {
                const int activeCh = std::min ({ mainCh, surroundMixCount, justcomp::Compressor::kMaxSurroundCh });
                const float* mainPtrs[justcomp::Compressor::kMaxSurroundCh]{};
                for (int c = 0; c < activeCh; ++c)
                    mainPtrs[c] = mainBuf.getReadPointer (c) + offset;
                auto copySurround = [&] (int dstOff, int srcOff, int count)
                {
                    if (count <= 0) return;
                    auto* dstL = fifoL.data() + dstOff;
                    auto* dstR = fifoR.data() + dstOff;
                    juce::FloatVectorOperations::clear (dstL, count);
                    for (int c = 0; c < activeCh; ++c)
                        if (surroundMixL[(std::size_t) c] > 0.0f)
                            juce::FloatVectorOperations::addWithMultiply (dstL, mainPtrs[c] + srcOff,
                                                                          surroundMixL[(std::size_t) c] * mainGain,
                                                                          count);
                    if (surroundHasRight)
                    {
                        juce::FloatVectorOperations::clear (dstR, count);
                        for (int c = 0; c < activeCh; ++c)
                            if (surroundMixR[(std::size_t) c] > 0.0f)
                                juce::FloatVectorOperations::addWithMultiply (dstR, mainPtrs[c] + srcOff,
                                                                              surroundMixR[(std::size_t) c] * mainGain,
                                                                              count);
                    }
                    else
                    {
                        juce::FloatVectorOperations::copy (dstR, dstL, count);
                    }
                };
                copySurround (s1, 0, n1);
                copySurround (s2, n1, n2);
            }
            else
            {
                if (n1 > 0)
                {
                    juce::FloatVectorOperations::copyWithMultiply (fifoL.data() + s1, fifoSrcL, scGain, n1);
                    juce::FloatVectorOperations::copyWithMultiply (fifoR.data() + s1, fifoSrcR, scGain, n1);
                }
                if (n2 > 0)
                {
                    juce::FloatVectorOperations::copyWithMultiply (fifoL.data() + s2, fifoSrcL + n1, scGain, n2);
                    juce::FloatVectorOperations::copyWithMultiply (fifoR.data() + s2, fifoSrcR + n1, scGain, n2);
                }
            }

            const float* scRingL = useMidiSc ? midiTrigBuf.data() : fifoSrcL;
            const float* scRingR = useMidiSc ? midiTrigBuf.data() : fifoSrcR;
            const float scRingGain = (useMidiSc || useExtSc) ? 1.0f : mainGain;
            int w = scRingWrite.load (std::memory_order_relaxed);
            for (int i = 0; i < chunk; ++i)
            {
                const float sl = std::isfinite (scRingL[i]) ? scRingL[i] : 0.0f;
                const float sr = std::isfinite (scRingR[i]) ? scRingR[i] : 0.0f;
                scRing[(std::size_t) w].store (0.5f * (sl + sr) * scRingGain, std::memory_order_relaxed);
                w = (w + 1) % kScHistory;
            }
            scRingWrite.store (w, std::memory_order_release);
        }

        // 2. Process chunk through DSP.
        justcomp::BlockMeters cm{};
        if (mainCh <= 2)
        {
            const float* scL = useMidiSc ? midiTrigBuf.data() : (extScL != nullptr ? extScL + offset : nullptr);
            const float* scR = useMidiSc ? midiTrigBuf.data() : (extScR != nullptr ? extScR + offset : nullptr);
            cm = compressor.process (left + offset, right != nullptr ? (right + offset) : nullptr, (std::size_t) chunk,
                                     scL, scR);
        }
        else
        {
            float* chPtrs[justcomp::Compressor::kMaxSurroundCh]{};
            const int activeCh = std::min (mainCh, justcomp::Compressor::kMaxSurroundCh);
            for (int c = 0; c < activeCh; ++c)
                chPtrs[c] = mainBuf.getWritePointer (c) + offset;
            const float* scPtrs[justcomp::Compressor::kMaxSurroundCh]{};
            int scCnt = 0;
            if (useMidiSc)
            {
                scPtrs[0] = midiTrigBuf.data();
                scCnt = 1;
            }
            else if (hasScBus)
            {
                scCnt = std::min (scBuf.getNumChannels(), justcomp::Compressor::kMaxSurroundCh);
                for (int c = 0; c < scCnt; ++c)
                    scPtrs[c] = scBuf.getReadPointer (c) + offset;
            }
            cm = compressor.processMulti (chPtrs, activeCh, (std::size_t) chunk, scCnt > 0 ? scPtrs : nullptr, scCnt,
                                          lfeChannel);
        }

        if (firstChunk)
        {
            m = cm;
            firstChunk = false;
        }
        else
        {
            m.inputPeakDb = std::max (m.inputPeakDb, cm.inputPeakDb);
            m.outputPeakDb = std::max (m.outputPeakDb, cm.outputPeakDb);
            m.inputPeakDbL = std::max (m.inputPeakDbL, cm.inputPeakDbL);
            m.inputPeakDbR = std::max (m.inputPeakDbR, cm.inputPeakDbR);
            m.outputPeakDbL = std::max (m.outputPeakDbL, cm.outputPeakDbL);
            m.outputPeakDbR = std::max (m.outputPeakDbR, cm.outputPeakDbR);
            m.outputTruePeakDb = std::max (m.outputTruePeakDb, cm.outputTruePeakDb);
            if (std::fabs (cm.gainReductionDb) >= std::fabs (m.gainReductionDb))
                m.gainReductionDb = cm.gainReductionDb;
            if (std::fabs (cm.gainReductionDbL) >= std::fabs (m.gainReductionDbL))
                m.gainReductionDbL = cm.gainReductionDbL;
            if (std::fabs (cm.gainReductionDbR) >= std::fabs (m.gainReductionDbR))
                m.gainReductionDbR = cm.gainReductionDbR;
            m.outputLufs = cm.outputLufs;
            m.detectorDb = cm.detectorDb;
            m.autoLufsTrimDb = cm.autoLufsTrimDb;
        }

        offset = chunkEnd;
    }
    if (syncIdx > 0) syncFreePpq = ppq + (double) n * beatsPerSample;

    {
        const auto cuts = compressor.spectralCutsDb();
        for (std::size_t b = 0; b < cuts.size(); ++b)
            meterSpecCutDb[b].store (cuts[b], std::memory_order_relaxed);
    }

    meterGrBoost.store (m.gainReductionDb < 0.0f, std::memory_order_relaxed);
    m.gainReductionDb = std::fabs (m.gainReductionDb);
    m.gainReductionDbL = std::fabs (m.gainReductionDbL);
    m.gainReductionDbR = std::fabs (m.gainReductionDbR);

    // 3. Publish peak/GR/TruePeak/LUFS meters with smooth studio meter ballistics (~180 ms visual decay).
    const float grDecay = std::exp (-(float) n / std::max (1.0f, (float) (0.18 * srNow)));
    auto smoothGr = [grDecay] (std::atomic<float>& atom, float cur)
    {
        const float prev = atom.load (std::memory_order_relaxed);
        atom.store (cur >= prev ? cur : prev * grDecay + cur * (1.0f - grDecay), std::memory_order_relaxed);
    };
    smoothGr (meterGrDb, m.gainReductionDb);
    smoothGr (meterGrDbL, m.gainReductionDbL);
    smoothGr (meterGrDbR, m.gainReductionDbR);
    meterInPeakDb.store (m.inputPeakDb, std::memory_order_relaxed);
    meterOutPeakDb.store (m.outputPeakDb, std::memory_order_relaxed);
    meterInPeakDbL.store (m.inputPeakDbL, std::memory_order_relaxed);
    meterInPeakDbR.store (m.inputPeakDbR, std::memory_order_relaxed);
    meterOutPeakDbL.store (m.outputPeakDbL, std::memory_order_relaxed);
    meterOutPeakDbR.store (m.outputPeakDbR, std::memory_order_relaxed);
    meterOutTruePeakDb.store (m.outputTruePeakDb, std::memory_order_relaxed);
    meterOutLufs.store (m.outputLufs, std::memory_order_relaxed);
    meterDetectorDb.store (m.detectorDb, std::memory_order_relaxed);
    meterAutoLufsTrimDb.store (m.autoLufsTrimDb, std::memory_order_relaxed);

    // 4. Decimate into ~60 Hz scope history columns.
    const int samplesPerCol = std::max (128, (int) (srNow / 60.0));
    scopeSampleAccum += n;
    scopeChunkInDb = std::max (scopeChunkInDb, m.inputPeakDb);
    scopeChunkOutDb = std::max (scopeChunkOutDb, m.outputPeakDb);
    scopeChunkGrDb = std::max (scopeChunkGrDb, m.gainReductionDbL);
    scopeChunkGrDbR = std::max (scopeChunkGrDbR, m.gainReductionDbR);
    if (scopeSampleAccum >= samplesPerCol)
    {
        while (scopeSampleAccum >= samplesPerCol)
        {
            scopeSampleAccum -= samplesPerCol;
            const int idx = scopeWriteIdx.load (std::memory_order_relaxed);
            auto& slot = scopeRing[(std::size_t) idx];
            slot.inputDb.store (scopeChunkInDb, std::memory_order_relaxed);
            slot.outputDb.store (scopeChunkOutDb, std::memory_order_relaxed);
            slot.grDb.store (scopeChunkGrDb, std::memory_order_relaxed);
            slot.grDbR.store (scopeChunkGrDbR, std::memory_order_relaxed);
            scopeWriteIdx.store ((idx + 1) % kScopePoints, std::memory_order_release);
        }
        scopeChunkInDb = -100.0f;
        scopeChunkOutDb = -100.0f;
        scopeChunkGrDb = 0.0f;
        scopeChunkGrDbR = 0.0f;
    }
}

void justCompProcessor::startLearn()
{
    {
        const juce::ScopedLock lock (learnLock);
        learnThreadCancel.store (false, std::memory_order_release);
        learnStartPosition.store (fifoWritePosition.load (std::memory_order_acquire), std::memory_order_relaxed);
        learnProgressState.store (0.0f, std::memory_order_relaxed);
        waitingAudioState.store (true, std::memory_order_relaxed);
        learnFinishRequested.store (false, std::memory_order_relaxed);
        learningState.store (true, std::memory_order_release);
        learnApplying.store (false, std::memory_order_release);
        learnGeneration.fetch_add (1, std::memory_order_release);
    }
    notify();
    sendChangeMessage();
}

void justCompProcessor::cancelLearn()
{
    invalidateLearn();
    sendChangeMessage();
}

void justCompProcessor::invalidateLearn()
{
    learnThreadCancel.store (true, std::memory_order_release);
    const juce::ScopedLock lock (learnLock);
    learningState.store (false, std::memory_order_release);
    learnApplying.store (false, std::memory_order_release);
    learnFinishRequested.store (false, std::memory_order_relaxed);
    waitingAudioState.store (false, std::memory_order_relaxed);
    learnProgressState.store (0.0f, std::memory_order_relaxed);
    learnGeneration.fetch_add (1, std::memory_order_release);
}

void justCompProcessor::finishLearn()
{
    {
        const juce::ScopedLock lock (learnLock);
        if (!learningState.load (std::memory_order_relaxed)) return;
        learnFinishRequested.store (true, std::memory_order_release);
    }
    notify();
}

void justCompProcessor::undo()
{
    if (undoManager.undo()) sendChangeMessage();
}

void justCompProcessor::redo()
{
    if (undoManager.redo()) sendChangeMessage();
}

void justCompProcessor::toggleAbSlot()
{
    abSlots[(std::size_t) activeAbSlot] = createStateTree();
    const int next = 1 - activeAbSlot;
    activeAbSlot = next;
    const auto& tree = abSlots[(std::size_t) next];
    if (!tree.isValid())
    {
        abSlots[(std::size_t) next] = createStateTree();
        sendChangeMessage();
        return;
    }

    suppressIntensityCallback.fetch_add (1, std::memory_order_acq_rel);
    invalidateLearn();
    undoManager.beginNewTransaction ("Switch A/B");
    {
        const juce::ScopedLock sl (stateLock);
        const bool sameLearned =
            (bool) tree.getProperty ("hasLearned", false) == hasLearned.load (std::memory_order_relaxed) &&
            tree.getProperty ("learnedExplanation", juce::String()).toString() == lastExplanation;
        restoreLearnedFromTree (tree, sameLearned);
    }
    for (auto* param : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (param))
            if (const auto child = tree.getChildWithProperty ("id", rp->paramID); child.hasProperty ("value"))
            {
                const float norm = rp->convertTo0to1 ((float) child.getProperty ("value"));
                if (std::abs (rp->getValue() - norm) > 1.0e-6f)
                    setParameterWithGesture (*rp, norm);
            }
    syncCurrentProgramFromPresetName();
    suppressIntensityCallback.fetch_sub (1, std::memory_order_acq_rel);
    sendChangeMessage();
}

void justCompProcessor::copyAbSlot()
{
    abSlots[(std::size_t) (1 - activeAbSlot)] = createStateTree();
    sendChangeMessage();
}

void justCompProcessor::setParameterWithGesture (juce::RangedAudioParameter& param, float normalized)
{
    // A host can load a preset from inside a Learn parameter's gesture or value callback.
    const bool hasGesture = activeLearnGesture.load (std::memory_order_acquire) == &param;
    if (!hasGesture) param.beginChangeGesture();
    param.setValueNotifyingHost (normalized);
    if (!hasGesture) param.endChangeGesture();
}

void justCompProcessor::applyCompParamsToHost (const justcomp::CompParams& p,
                                               std::optional<std::uint64_t> generation, bool resetNeutral,
                                               bool smartDucking)
{
    const auto isCurrent = [&]
    {
        return !generation || (*generation == learnGeneration.load (std::memory_order_acquire) &&
                               suppressIntensityCallback.load (std::memory_order_acquire) == 0);
    };
    if (!isCurrent()) return;
    if (resetNeutral) undoManager.beginNewTransaction ("Smart Learn");

    const auto setParam = [&] (const char* id, float plainValue)
    {
        if (!isCurrent()) return;
        if (auto* param = apvts.getParameter (id))
        {
            const float norm = param->convertTo0to1 (plainValue);
            if (!generation)
            {
                setParameterWithGesture (*param, norm);
                return;
            }

            const auto previous = activeLearnGesture.exchange (param, std::memory_order_acq_rel);
            const bool ownGesture = previous != param;
            if (ownGesture) param->beginChangeGesture();
            bool wroteValue = false;
            {
                const juce::ScopedLock lock (learnLock);
                if (isCurrent())
                {
                    // The plain JUCE parameters used by this processor only store the value here.
                    // Serialize the write with invalidation, then let JUCE notify listeners outside the lock.
                    param->setValue (norm);
                    wroteValue = true;
                }
            }
            if (wroteValue)
            {
                const auto notifiedValue = param->getValue();
                param->sendValueChangedMessageToListeners (notifiedValue);
                // A reentrant preset load can change the parameter before all listeners have seen this event.
                const auto currentValue = param->getValue();
                if (!isCurrent() && !juce::approximatelyEqual (currentValue, notifiedValue))
                    param->sendValueChangedMessageToListeners (currentValue);
            }
            if (ownGesture) param->endChangeGesture();
            activeLearnGesture.store (previous, std::memory_order_release);
        }
    };

    if (smartDucking) setParam ("auto_makeup", 0.0f);
    setParam ("threshold", p.thresholdDb);
    setParam ("ratio", p.ratio);
    setParam ("attack", p.attackMs);
    setParam ("release", p.releaseMs);
    setParam ("knee", p.kneeDb);
    setParam ("sc_hpf", p.scHpfHz);
    setParam ("makeup", p.makeupDb);
    setParam ("mode", 0.0f); // Smart Learn targets assume downward compression
    setParam ("style", (float) (int) p.style);
    setParam ("lookahead", p.lookaheadMs);
    setParam ("stereo_link", p.stereoLink * 100.0f);
    setParam ("soft_clip", p.softClip ? 1.0f : 0.0f);
    setParam ("oversampling", (float) p.oversamplingOrder);
    setParam ("hold", p.holdMs);
    setParam ("range", p.rangeDb);
    setParam ("rms_mix", p.rmsMix * 100.0f);
    setParam ("rms_length", p.rmsLengthMs);
    setParam ("sc_lpf", p.scLpfHz);
    setParam ("sc_hpf_slope", (float) p.scHpfSlope);
    setParam ("sc_shelf_freq", p.scShelfHz);
    setParam ("sc_shelf_gain", p.scShelfDb);
    setParam ("auto_release", p.autoRelease ? 1.0f : 0.0f);
    setParam ("feedback", p.feedback ? 1.0f : 0.0f);
    setParam ("spectral", p.spectral * 100.0f);
    if (resetNeutral)
    {
        // Clear any leftover preset settings (M/S, parallel mix, narrow SC bells, Delta/SC listen).
        setParam ("mix", 100.0f);
        setParam ("stereo_mode", 0.0f);
        setParam ("os_phase", 0.0f);
        setParam ("floor", -72.0f);
        setParam ("sc_gain", 0.0f);
        setParam ("sc_lpf_slope", 0.0f);
        setParam ("sc_bell_freq", 3000.0f);
        setParam ("sc_bell_gain", 0.0f);
        setParam ("sc_bell_q", 1.2f);
        setParam ("sc_bell2_freq", 1000.0f);
        setParam ("sc_bell2_gain", 0.0f);
        setParam ("sc_bell2_q", 1.2f);
        setParam ("listen", 0.0f);
        setParam ("clip_ceiling", -0.1f);
        setParam ("tp_ceiling", 0.0f);
        setParam ("midi_sc", 0.0f);
        setParam ("sync_rate", 0.0f);
        setParam ("release_sync", 0.0f);
        setParam ("drive", 0.0f);
        setParam ("drive_pos", 0.0f);
        setParam ("spec_low", 20.0f);
        setParam ("spec_high", 20000.0f);
        setParam ("spec_tilt", 0.0f);
        setParam ("spec_select", 50.0f);
        setParam ("peak_release", 0.0f);
        setParam ("rms_release", 0.0f);
        setParam ("crest", 7.2f);
    }
    if (pBypass->load (std::memory_order_relaxed) > 0.5f) setParam ("bypass", 0.0f);
}

void justCompProcessor::parameterChanged (const juce::String& parameterID, float)
{
    const bool onMessageThread = juce::MessageManager::existsAndIsCurrentThread();
    if (parameterID == "lookahead" || parameterID == "oversampling" || parameterID == "os_phase" ||
        parameterID == "soft_clip" || parameterID == "tp_ceiling")
    {
        if (onMessageThread)
        {
            const int totalLat =
                justcomp::Compressor::latencyFor (readBaseParams(), currentSampleRate.load (std::memory_order_relaxed));
            if (reportedLatency.exchange (totalLat, std::memory_order_relaxed) != totalLat)
                setLatencySamples (totalLat);
        }
        else
        {
            latencyDirty.store (true, std::memory_order_release);
        }
        return;
    }

    if (parameterID == "auto_ride")
    {
        if (pAutoRide->load (std::memory_order_relaxed) <= 0.5f)
        {
            rideThreshDelta.store (0.0f, std::memory_order_relaxed);
            rideAttackScale.store (1.0f, std::memory_order_relaxed);
            rideReleaseScale.store (1.0f, std::memory_order_relaxed);
            rideScHpfDelta.store (0.0f, std::memory_order_relaxed);
            rideMakeupDelta.store (0.0f, std::memory_order_relaxed);
            rideRatioScale.store (1.0f, std::memory_order_relaxed);
            rideActive.store (false, std::memory_order_relaxed);
        }
        return;
    }

    const auto generation = learnGeneration.load (std::memory_order_acquire);
    if (suppressIntensityCallback.load (std::memory_order_relaxed) > 0 ||
        !hasLearned.load (std::memory_order_acquire))
        return;

    if (!onMessageThread)
    {
        aiIntensityDirty.store (true, std::memory_order_release);
        return;
    }

    messageBridge.post ([this, generation] { applyIntensityUpdate (generation); });
}

void justCompProcessor::applyIntensityUpdate (std::uint64_t generation)
{
    justcomp::AiPrediction copy;
    {
        const juce::ScopedLock lock (learnLock);
        if (generation != learnGeneration.load (std::memory_order_relaxed) ||
            suppressIntensityCallback.load (std::memory_order_acquire) > 0 ||
            !hasLearned.load (std::memory_order_acquire))
            return;
        const juce::ScopedLock sl (stateLock);
        copy = learnedPrediction;
    }
    const float intensity = pIntensity->load (std::memory_order_relaxed) * 0.01f;
    const bool autoMakeup = pAutoMakeup->load (std::memory_order_relaxed) > 0.5f;
    const auto goal =
        (justcomp::AiGoal) std::clamp ((int) std::round (pAiGoal->load (std::memory_order_relaxed)), 0, 4);
    const auto updated = justcomp::AiEngine::applyIntensity (copy, intensity, autoMakeup, goal);
    applyCompParamsToHost (updated, generation);
    sendChangeMessage();
}

void justCompProcessor::handleDispatchTick()
{
    if (latencyDirty.exchange (false, std::memory_order_acq_rel))
    {
        const int totalLat =
            justcomp::Compressor::latencyFor (readBaseParams(), currentSampleRate.load (std::memory_order_relaxed));
        if (reportedLatency.exchange (totalLat, std::memory_order_relaxed) != totalLat) setLatencySamples (totalLat);
    }
    if (aiIntensityDirty.exchange (false, std::memory_order_acq_rel))
    {
        if (suppressIntensityCallback.load (std::memory_order_acquire) == 0 &&
            hasLearned.load (std::memory_order_acquire))
            applyIntensityUpdate (learnGeneration.load (std::memory_order_acquire));
    }
}

void justCompProcessor::run()
{
    juce::ScopedNoDenormals noDenormals;
    std::vector<float> tempL (4096), tempR (4096);
    justcomp::FeatureAnalyzer learnAnalyzer;
    std::vector<float> learnAudioPendingL, learnAudioPendingR;
    std::uint64_t fifoReadPosition = 0;
    std::uint64_t captureGeneration = 0;
    std::uint64_t captureStartPosition = 0;
    double captureRate = 48000.0;
    int framesSinceRide = 0;
    int framesSinceClassify = 0;

    while (!threadShouldExit())
    {
        const bool reconfigured = analyzerNeedsPrepare.exchange (false, std::memory_order_acq_rel);
        if (reconfigured)
        {
            // Drain stale stream samples on the reader thread instead of resetting the FIFO from prepareToPlay.
            if (const int stale = audioFifo.getNumReady(); stale > 0)
            {
                const auto drained = audioFifo.read (stale);
                fifoReadPosition += (std::uint64_t) (drained.blockSize1 + drained.blockSize2);
            }
            captureRate = currentSampleRate.load (std::memory_order_relaxed);
            analyzer.prepare (captureRate);
            aiEngine.resetAutoRide();
        }

        const auto generation = learnGeneration.load (std::memory_order_acquire);
        if (reconfigured || captureGeneration != generation)
        {
            captureGeneration = generation;
            captureStartPosition = learnStartPosition.load (std::memory_order_relaxed);
            learnAudioPendingL.clear();
            learnAudioPendingR.clear();
            if (learningState.load (std::memory_order_acquire))
            {
                learnAnalyzer.prepare (captureRate);
                learnAudioPendingL.reserve ((std::size_t) (15.5 * captureRate));
                learnAudioPendingR.reserve ((std::size_t) (15.5 * captureRate));
            }
        }

        const bool finishNow = learningState.load (std::memory_order_acquire) &&
                               learnFinishRequested.load (std::memory_order_acquire) &&
                               learnAnalyzer.activeLearnFrames() >= kLearnFramesMin;

        int ready = audioFifo.getNumReady();
        if (ready <= 0 && !finishNow)
        {
            wait (25);
            continue;
        }

        int completedFrames = 0;
        int completedLearnFrames = 0;
        while (ready > 0 && !threadShouldExit() && generation == learnGeneration.load (std::memory_order_acquire))
        {
            const int chunk = std::min (ready, (int) tempL.size());
            std::size_t samples = 0;
            std::uint64_t firstPosition = 0;
            {
                const auto scope = audioFifo.read (chunk);
                if (scope.blockSize1 > 0)
                {
                    std::copy_n (fifoL.data() + scope.startIndex1, scope.blockSize1, tempL.data());
                    std::copy_n (fifoR.data() + scope.startIndex1, scope.blockSize1, tempR.data());
                }
                if (scope.blockSize2 > 0)
                {
                    std::copy_n (fifoL.data() + scope.startIndex2, scope.blockSize2, tempL.data() + scope.blockSize1);
                    std::copy_n (fifoR.data() + scope.startIndex2, scope.blockSize2, tempR.data() + scope.blockSize1);
                }
                samples = (std::size_t) (scope.blockSize1 + scope.blockSize2);
                firstPosition = fifoReadPosition;
                fifoReadPosition += samples;
            }
            completedFrames += analyzer.pushSamples (tempL.data(), tempR.data(), samples);
            ready = audioFifo.getNumReady();

            // The rolling analyzer sees the full stream. Learn starts at the sample boundary recorded by Start.
            if (learningState.load (std::memory_order_relaxed) &&
                generation == learnGeneration.load (std::memory_order_acquire) &&
                fifoReadPosition > captureStartPosition)
            {
                const auto offset = (std::size_t) (std::max (captureStartPosition, firstPosition) - firstPosition);
                const auto captureSamples = samples - offset;
                const auto* left = tempL.data() + offset;
                const auto* right = tempR.data() + offset;
                completedLearnFrames += learnAnalyzer.pushSamples (left, right, captureSamples);

                // Retain the audible portion to test the candidate compressor settings afterwards.
                if (learnAudioPendingL.size() < (std::size_t) (15.0 * captureRate) && captureSamples > 0)
                {
                    const auto mmL = juce::FloatVectorOperations::findMinAndMax (left, captureSamples);
                    const auto mmR = juce::FloatVectorOperations::findMinAndMax (right, captureSamples);
                    const float peak = std::max ({ std::fabs (mmL.getStart()), std::fabs (mmL.getEnd()),
                                                   std::fabs (mmR.getStart()), std::fabs (mmR.getEnd()) });
                    if (peak > juce::Decibels::decibelsToGain (-58.0f))
                    {
                        learnAudioPendingL.insert (learnAudioPendingL.end(), left, left + captureSamples);
                        learnAudioPendingR.insert (learnAudioPendingR.end(), right, right + captureSamples);
                    }
                }
            }
        }

        if (completedFrames <= 0 && completedLearnFrames <= 0 && !finishNow) continue;

        meterInLufs.store (analyzer.recentLufs (60), std::memory_order_relaxed);

        framesSinceClassify += completedFrames;
        if (framesSinceClassify >= 25)
        {
            framesSinceClassify = 0;
            const auto recent = analyzer.computeRecentFeatures (200);
            if (recent.valid)
            {
                justcomp::SourceProfile top = justcomp::SourceProfile::Auto;
                float conf = 0.0f;
                justcomp::AiEngine::classify (recent, top, conf);
                meterCrestDb.store (recent.crestDb, std::memory_order_relaxed);
                meterSubRatio.store (recent.subEnergyRatio, std::memory_order_relaxed);
                meterDetectedProfile.store ((int) top, std::memory_order_relaxed);
                meterDetectedConf.store (conf, std::memory_order_relaxed);
            }
        }

        // Option A: Smart Learn state machine (15 s of active audio, or Finish after 3 s)
        bool completeLearn = false;
        if (learningState.load (std::memory_order_acquire))
        {
            const juce::ScopedLock lock (learnLock);
            if (generation == learnGeneration.load (std::memory_order_relaxed) &&
                learningState.load (std::memory_order_relaxed))
            {
                const int activeFrames = learnAnalyzer.activeLearnFrames();
                const bool silentNow = learnAnalyzer.recentPeakDb (20) < -58.0f;
                completeLearn = activeFrames >= kLearnFramesNeeded ||
                                (activeFrames >= kLearnFramesMin && learnFinishRequested.load (std::memory_order_relaxed));
                if (completeLearn)
                {
                    // Keep isLearning() true until the message thread applies this session's result.
                    learnApplying.store (true, std::memory_order_release);
                    learningState.store (false, std::memory_order_release);
                    learnFinishRequested.store (false, std::memory_order_relaxed);
                }
                waitingAudioState.store (silentNow && !completeLearn, std::memory_order_relaxed);
                learnProgressState.store (completeLearn ? 1.0f : (float) activeFrames / (float) kLearnFramesNeeded,
                                          std::memory_order_release);
            }
        }

        if (completeLearn && generation == learnGeneration.load (std::memory_order_acquire))
        {
            const auto feat = learnAnalyzer.computeLearnFeatures();
            const auto selProfile = (justcomp::SourceProfile) std::clamp ((int) std::round (pProfile->load()), 0,
                                                                          justcomp::kNumProfiles);
            const float intensity = pIntensity->load (std::memory_order_relaxed) * 0.01f;
            const bool autoMakeup = pAutoMakeup->load (std::memory_order_relaxed) > 0.5f;
            const int syncIdx = std::clamp ((int) std::round (pSyncRate->load (std::memory_order_relaxed)), 0, 7);
            const bool midiActive = pMidiSc->load (std::memory_order_relaxed) > 0.5f || syncIdx > 0;
            const bool extSc = pExtSc->load (std::memory_order_relaxed) > 0.5f &&
                               scBusAvailable.load (std::memory_order_relaxed) && !midiActive;
            const auto goal =
                (justcomp::AiGoal) std::clamp ((int) std::round (pAiGoal->load (std::memory_order_relaxed)), 0, 4);

            auto pred = justcomp::AiEngine::predictSmartLearn (feat, selProfile, intensity, autoMakeup, extSc, goal);
            justcomp::AiEngine::refineOnAudio (pred, intensity, autoMakeup, learnAudioPendingL.data(),
                                               learnAudioPendingR.data(), learnAudioPendingL.size(), captureRate,
                                               &learnThreadCancel);
            if (threadShouldExit() || generation != learnGeneration.load (std::memory_order_acquire)) continue;

            const auto sep = juce::String::fromUTF8 ("  \xc2\xb7  ");
            const auto source = pred.smartDucking ? juce::String ("Smart Duck")
                                                 : juce::String (justcomp::profileName (pred.detectedProfile));
            const auto summary = source + sep + justcomp::styleName (pred.params.style) + sep +
                                 juce::String (feat.lufsIntegrated, 1) + " LUFS";
            const auto explanation = juce::String (justcomp::AiEngine::explain (pred));
            auto pendingL = std::make_shared<std::vector<float>> (std::move (learnAudioPendingL));
            auto pendingR = std::make_shared<std::vector<float>> (std::move (learnAudioPendingR));
            messageBridge.post (
                [this, generation, pred, summary, explanation, rate = captureRate, pendingL, pendingR]
                {
                    applyCompParamsToHost (pred.params, generation, true, pred.smartDucking);

                    {
                        const juce::ScopedLock lock (learnLock);
                        if (generation != learnGeneration.load (std::memory_order_relaxed) ||
                            suppressIntensityCallback.load (std::memory_order_acquire) > 0)
                            return;
                        const juce::ScopedLock sl (stateLock);
                        learnedPrediction = pred;
                        learnAudioL.swap (*pendingL);
                        learnAudioR.swap (*pendingR);
                        learnAudioRate = rate;
                        lastExplanation = explanation;
                        lastSummary = summary;
                        hasLearned.store (true, std::memory_order_release);
                        meterDetectedProfile.store ((int) pred.detectedProfile, std::memory_order_relaxed);
                        meterDetectedConf.store (pred.confidence, std::memory_order_relaxed);
                        learnApplying.store (false, std::memory_order_release);
                    }
                    sendChangeMessage();
                });
        }

        // Option C: Continuous Live Auto-Ride (~every 80 ms)
        framesSinceRide += completedFrames;
        if (framesSinceRide >= 8)
        {
            framesSinceRide = 0;
            if (pAutoRide->load (std::memory_order_relaxed) > 0.5f)
            {
                const auto shortF = analyzer.computeRecentFeatures (40);
                const auto phraseF = analyzer.computeRecentFeatures (250);
                const auto base = readBaseParams();
                const float intensity = pIntensity->load (std::memory_order_relaxed) * 0.01f;
                const bool autoMakeup = pAutoMakeup->load (std::memory_order_relaxed) > 0.5f;

                justcomp::SignalFeatures learnedFeat{};
                if (hasLearned.load (std::memory_order_acquire))
                {
                    justcomp::AiPrediction lp;
                    {
                        const juce::ScopedLock sl (stateLock);
                        lp = learnedPrediction;
                    }
                    const auto goal = (justcomp::AiGoal) std::clamp (
                        (int) std::round (pAiGoal->load (std::memory_order_relaxed)), 0, 4);
                    const float expectedThresh =
                        justcomp::AiEngine::applyIntensity (lp, intensity, autoMakeup, goal).thresholdDb;
                    if (!lp.smartDucking && lp.learnedFeatures.valid &&
                        std::fabs (base.thresholdDb - expectedThresh) < 6.0f)
                    {
                        learnedFeat = lp.learnedFeatures;
                    }
                }

                const auto offsets = aiEngine.updateAutoRide (shortF, phraseF, base, intensity, autoMakeup,
                                                              learnedFeat.valid ? &learnedFeat : nullptr);
                rideThreshDelta.store (offsets.thresholdDeltaDb, std::memory_order_relaxed);
                rideAttackScale.store (offsets.attackScale, std::memory_order_relaxed);
                rideReleaseScale.store (offsets.releaseScale, std::memory_order_relaxed);
                rideScHpfDelta.store (offsets.scHpfDeltaHz, std::memory_order_relaxed);
                rideMakeupDelta.store (offsets.makeupDeltaDb, std::memory_order_relaxed);
                rideRatioScale.store (offsets.ratioScale, std::memory_order_relaxed);
                rideActive.store (offsets.active, std::memory_order_relaxed);
            }
            else
            {
                aiEngine.resetAutoRide();
                rideActive.store (false, std::memory_order_relaxed);
            }
        }
    }
}

justCompProcessor::Telemetry justCompProcessor::getTelemetry() const
{
    Telemetry t;
    t.inputPeakDb = meterInPeakDb.load (std::memory_order_relaxed);
    t.outputPeakDb = meterOutPeakDb.load (std::memory_order_relaxed);
    t.inputPeakDbL = meterInPeakDbL.load (std::memory_order_relaxed);
    t.inputPeakDbR = meterInPeakDbR.load (std::memory_order_relaxed);
    t.outputPeakDbL = meterOutPeakDbL.load (std::memory_order_relaxed);
    t.outputPeakDbR = meterOutPeakDbR.load (std::memory_order_relaxed);
    t.outputTruePeakDb = meterOutTruePeakDb.load (std::memory_order_relaxed);
    t.detectorDb = meterDetectorDb.load (std::memory_order_relaxed);
    t.gainReductionDb = meterGrDb.load (std::memory_order_relaxed);
    t.gainReductionDbL = meterGrDbL.load (std::memory_order_relaxed);
    t.gainReductionDbR = meterGrDbR.load (std::memory_order_relaxed);
    t.gainIsBoost = meterGrBoost.load (std::memory_order_relaxed);
    t.autoLufsTrimDb = meterAutoLufsTrimDb.load (std::memory_order_relaxed);
    t.inputLufs = meterInLufs.load (std::memory_order_relaxed);
    t.outputLufs = meterOutLufs.load (std::memory_order_relaxed);
    t.outputLufsEst = t.outputLufs;
    t.crestDb = meterCrestDb.load (std::memory_order_relaxed);
    t.subRatio = meterSubRatio.load (std::memory_order_relaxed);
    t.latencySamples = reportedLatency.load (std::memory_order_relaxed);
    t.sampleRate = currentSampleRate.load (std::memory_order_relaxed);
    t.sidechainBusConnected = scBusAvailable.load (std::memory_order_relaxed);
    t.detectedProfile = (justcomp::SourceProfile) meterDetectedProfile.load (std::memory_order_relaxed);
    t.detectedConfidence = meterDetectedConf.load (std::memory_order_relaxed);
    for (std::size_t b = 0; b < t.spectralCutsDb.size(); ++b)
        t.spectralCutsDb[b] = meterSpecCutDb[b].load (std::memory_order_relaxed);
    t.tempoSync = pSyncRate->load (std::memory_order_relaxed) > 0.5f;

    t.learning = isLearning();
    t.waitingForAudio = waitingAudioState.load (std::memory_order_relaxed);
    t.learnProgress = learnProgressState.load (std::memory_order_acquire);

    t.baseParams = readBaseParams();
    if (pAutoRide->load (std::memory_order_relaxed) > 0.5f && !t.baseParams.bypass)
    {
        t.ride.thresholdDeltaDb = rideThreshDelta.load (std::memory_order_relaxed);
        t.ride.attackScale = rideAttackScale.load (std::memory_order_relaxed);
        t.ride.releaseScale = rideReleaseScale.load (std::memory_order_relaxed);
        t.ride.scHpfDeltaHz = rideScHpfDelta.load (std::memory_order_relaxed);
        t.ride.makeupDeltaDb = rideMakeupDelta.load (std::memory_order_relaxed);
        t.ride.ratioScale = rideRatioScale.load (std::memory_order_relaxed);
        t.ride.active = rideActive.load (std::memory_order_relaxed);
        t.effectiveParams = justcomp::AiEngine::combineWithRide (t.baseParams, t.ride);
    }
    else
    {
        t.effectiveParams = t.baseParams;
    }
    t.releaseSynced = applyReleaseSync (t.effectiveParams, hostBpm.load (std::memory_order_relaxed));

    return t;
}

void justCompProcessor::copySidechainHistory (std::array<float, kScHistory>& dest) const
{
    const int w = scRingWrite.load (std::memory_order_acquire);
    for (int i = 0; i < kScHistory; ++i)
        dest[(std::size_t) i] = scRing[(std::size_t) ((w + i) % kScHistory)].load (std::memory_order_relaxed);
}

void justCompProcessor::copyScopeHistory (std::array<ScopePoint, kScopePoints>& dest) const
{
    const int w = scopeWriteIdx.load (std::memory_order_acquire);
    for (int i = 0; i < kScopePoints; ++i)
    {
        const auto& slot = scopeRing[(std::size_t) ((w + i) % kScopePoints)];
        dest[(std::size_t) i] = { slot.inputDb.load (std::memory_order_relaxed),
                                  slot.outputDb.load (std::memory_order_relaxed),
                                  slot.grDb.load (std::memory_order_relaxed),
                                  slot.grDbR.load (std::memory_order_relaxed) };
    }
}

void justCompProcessor::startUpdateCheck() { updates->start(); }

juce::String justCompProcessor::newerVersion() const { return updates->newerVersion(); }

juce::String justCompProcessor::statusLine() const
{
    const juce::ScopedLock sl (stateLock);
    return lastSummary;
}

juce::String justCompProcessor::explanation() const
{
    const juce::ScopedLock sl (stateLock);
    return lastExplanation;
}

namespace
{
juce::String analyzeReferenceFeatures (const juce::File& file, const std::atomic<bool>* cancel,
                                       justcomp::SignalFeatures& outRef)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr) return "Couldn't read " + file.getFileName() + ".";
    if (!std::isfinite (reader->sampleRate) || reader->sampleRate < 8000.0 || reader->sampleRate > 384000.0)
        return "Unsupported reference sample rate.";
    if (reader->numChannels == 0) return "Couldn't read " + file.getFileName() + ".";

    // Skip a possible quiet intro: analyse from 20 % in (stream in small chunks to avoid large heap peaks).
    const juce::int64 total = std::max<juce::int64> (0, reader->lengthInSamples);
    const juce::int64 start = total > (juce::int64) (reader->sampleRate * 40.0) ? total / 5 : 0;
    const juce::int64 len = std::min<juce::int64> (std::max<juce::int64> (0, total - start),
                                                   (juce::int64) (reader->sampleRate * 60.0));
    if (len <= 0) return "The reference is silent.";

    constexpr int kChunk = 4096;
    const int chCount = (int) std::max (2u, reader->numChannels);
    juce::AudioBuffer<float> buf (chCount, kChunk);
    justcomp::FeatureAnalyzer fa;
    fa.prepare (reader->sampleRate);

    for (juce::int64 pos = 0; pos < len;)
    {
        if (cancel != nullptr && cancel->load (std::memory_order_acquire)) return {};
        const int nRead = (int) std::min<juce::int64> (kChunk, len - pos);
        buf.clear();
        if (!reader->read (&buf, 0, nRead, start + pos, true, true)) break;
        const float* lPtr = buf.getReadPointer (0);
        const float* rPtr = reader->numChannels > 1 ? buf.getReadPointer (1) : lPtr;
        fa.pushSamples (lPtr, rPtr, (std::size_t) nRead);
        pos += nRead;
    }
    if (cancel != nullptr && cancel->load (std::memory_order_acquire)) return {};
    outRef = fa.computeLearnFeatures();
    if (!outRef.valid) return "The reference is silent.";
    return {};
}

juce::String formatMatchExplanation (const juce::File& file, const justcomp::SignalFeatures& ref,
                                     const justcomp::AiPrediction& pred, float reached)
{
    auto text = juce::String ("Matched ") + file.getFileNameWithoutExtension() + ": loud-to-quiet spread " +
                juce::String (reached, 1) + " dB (reference " + juce::String (ref.dynamicSpreadDb, 1) +
                " dB, yours was " + juce::String (pred.learnedFeatures.dynamicSpreadDb, 1) + " dB), " +
                juce::String (pred.measuredGrDb, 1) + " dB of compression on loud parts.";
    if (std::fabs (reached - ref.dynamicSpreadDb) > 1.0f)
        text << (reached < ref.dynamicSpreadDb
                     ? " Your track is already denser than the reference, so this is as light as it goes."
                     : " The reference is denser than this compressor can get your track.");
    return text;
}
} // namespace

juce::String justCompProcessor::matchReference (const juce::File& file)
{
    justcomp::AiPrediction pred;
    std::vector<float> l, r;
    double learnedSr = 48000.0;
    {
        const juce::ScopedLock sl (stateLock);
        if (!hasLearned.load (std::memory_order_acquire) || learnAudioL.empty() || learnedPrediction.smartDucking)
            return "Press Learn on your track first, then match.";
        pred = learnedPrediction;
        l = learnAudioL;
        r = learnAudioR;
        learnedSr = learnAudioRate;
    }

    justcomp::SignalFeatures ref;
    if (const auto err = analyzeReferenceFeatures (file, nullptr, ref); err.isNotEmpty()) return err;

    const float intensity = pIntensity->load (std::memory_order_relaxed) * 0.01f;
    const bool autoMakeup = pAutoMakeup->load (std::memory_order_relaxed) > 0.5f;
    pred.goal = (justcomp::AiGoal) std::clamp ((int) std::round (pAiGoal->load (std::memory_order_relaxed)), 0, 4);
    const float reached =
        justcomp::AiEngine::matchReference (pred, ref, intensity, autoMakeup, l.data(), r.data(), l.size(), learnedSr);
    if (reached < 0.0f) return "Learned audio is too short to match a reference.";
    const auto text = formatMatchExplanation (file, ref, pred, reached);
    {
        const juce::ScopedLock sl (stateLock);
        learnedPrediction = pred;
        lastExplanation = text;
    }
    applyCompParamsToHost (pred.params);
    sendChangeMessage();
    return text;
}

void justCompProcessor::matchReferenceAsync (const juce::File& file, std::function<void (juce::String)> onDone)
{
    const auto matchGen = refMatchGeneration.fetch_add (1, std::memory_order_acq_rel) + 1;
    refMatchCancel.store (true, std::memory_order_release);
    if (refMatchThread.joinable()) refMatchThread.join();
    refMatchCancel.store (false, std::memory_order_release);

    justcomp::AiPrediction pred;
    std::vector<float> l, r;
    double learnedSr = 48000.0;
    const auto learnGen = learnGeneration.load (std::memory_order_acquire);
    const auto stGen = stateGeneration.load (std::memory_order_acquire);
    {
        const juce::ScopedLock sl (stateLock);
        if (!hasLearned.load (std::memory_order_acquire) || learnAudioL.empty() || learnedPrediction.smartDucking)
        {
            if (onDone) onDone ("Press Learn on your track first, then match.");
            return;
        }
        pred = learnedPrediction;
        l = learnAudioL;
        r = learnAudioR;
        learnedSr = learnAudioRate;
    }

    const float intensity = pIntensity->load (std::memory_order_relaxed) * 0.01f;
    const bool autoMakeup = pAutoMakeup->load (std::memory_order_relaxed) > 0.5f;
    pred.goal = (justcomp::AiGoal) std::clamp ((int) std::round (pAiGoal->load (std::memory_order_relaxed)), 0, 4);

    refMatchThread = std::thread (
        [this, file, pred, audioL = std::move (l), audioR = std::move (r), learnedSr, intensity, autoMakeup, learnGen,
         stGen, matchGen, cb = std::move (onDone)]() mutable
        {
            juce::ScopedNoDenormals noDenormals;
            justcomp::SignalFeatures ref;
            juce::String err = analyzeReferenceFeatures (file, &refMatchCancel, ref);
            if (refMatchCancel.load (std::memory_order_acquire)) return;
            juce::String msg = err;
            if (err.isEmpty())
            {
                const float reached = justcomp::AiEngine::matchReference (
                    pred, ref, intensity, autoMakeup, audioL.data(), audioR.data(), audioL.size(), learnedSr,
                    &refMatchCancel);
                if (refMatchCancel.load (std::memory_order_acquire)) return;
                if (reached < 0.0f)
                {
                    err = "Learned audio is too short to match a reference.";
                    msg = err;
                }
                else
                {
                    msg = formatMatchExplanation (file, ref, pred, reached);
                }
            }

            auto doneCb = std::make_shared<std::function<void (juce::String)>> (std::move (cb));
            messageBridge.post (
                [this, learnGen, stGen, matchGen, pred, err, msg, doneCb]
                {
                    if (matchGen != refMatchGeneration.load (std::memory_order_acquire) ||
                        learnGen != learnGeneration.load (std::memory_order_acquire) ||
                        stGen != stateGeneration.load (std::memory_order_acquire) ||
                        !hasLearned.load (std::memory_order_acquire))
                        return;
                    if (err.isEmpty())
                    {
                        undoManager.beginNewTransaction ("Match reference");
                        {
                            const juce::ScopedLock sl (stateLock);
                            learnedPrediction = pred;
                            lastExplanation = msg;
                        }
                        applyCompParamsToHost (pred.params);
                        sendChangeMessage();
                    }
                    if (*doneCb) (*doneCb) (msg);
                });
        });
}

justCompProcessor::Warning justCompProcessor::currentWarning (const Telemetry& t)
{
    // ~60 Hz from the editor timer: slow average plus a 1 s min/max window of the gain reduction.
    const bool playing = t.inputLufs > -60.0f && !t.baseParams.bypass && !t.learning;
    const float gr = t.gainIsBoost ? 0.0f : t.gainReductionDb;
    warnGrAvg += 0.015f * (gr - warnGrAvg);
    warnGrMax = std::max (gr, warnGrMax - 0.125f);
    warnGrMin = std::min (gr, warnGrMin + 0.125f);

    Warning w;
    const auto& p = t.baseParams;
    if (!playing)
    {
    }
    else if (std::max (t.outputPeakDb, t.outputTruePeakDb) > -0.3f && !p.softClip)
        w = { "Output is clipping. Fix: turn on Soft Clip", "soft_clip", 1.0f };
    else if (warnGrAvg > 14.0f && p.mode == justcomp::CompMode::Compress)
        w = { "Squashing hard (" + juce::String (warnGrAvg, 0) + " dB). Fix: threshold +4 dB", "threshold",
              juce::jmin (0.0f, p.thresholdDb + 4.0f) };
    else if (t.subRatio > 0.35f && p.scHpfHz < 90.0f && warnGrMax - warnGrMin > 6.0f && !p.extSidechain)
        w = { "Bass is pumping the compressor. Fix: SC high-pass 120 Hz", "sc_hpf", 120.0f };

    if (w.paramId.isNotEmpty())
    {
        heldWarning = w;
        warnHoldTicks = 180;
    } // keep it up ~3 s so it doesn't flicker
    else if (warnHoldTicks > 0 && --warnHoldTicks == 0)
        heldWarning = {};
    return heldWarning;
}

void justCompProcessor::applyWarningFix (const Warning& w)
{
    if (auto* param = apvts.getParameter (w.paramId))
    {
        param->beginChangeGesture();
        param->setValueNotifyingHost (param->convertTo0to1 (w.fixValue));
        param->endChangeGesture();
    }
    heldWarning = {};
    warnHoldTicks = 0;
    warnGrAvg = 0.0f;
}

void justCompProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    copyXmlToBinary (*createStateXml(), destData);
}

juce::ValueTree justCompProcessor::createStateTree()
{
    auto tree = apvts.copyState();
    for (auto* param : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (param))
            if (auto child = tree.getChildWithProperty ("id", rp->paramID); child.isValid())
                child.setProperty ("value", rp->convertFrom0to1 (rp->getValue()), nullptr);
    {
        const juce::ScopedLock sl (stateLock);
        tree.setProperty ("stateVersion", kStateVersion, nullptr);
        tree.setProperty ("hasLearned", hasLearned.load (std::memory_order_relaxed), nullptr);
        tree.setProperty ("learnedSummary", lastSummary, nullptr);
        tree.setProperty ("learnedExplanation", lastExplanation, nullptr);
        tree.setProperty ("presetName", currentPresetName, nullptr);
        if (hasLearned.load (std::memory_order_relaxed))
        {
            tree.setProperty ("ai_targetGr", learnedPrediction.baseTargetGrDb, nullptr);
            tree.setProperty ("ai_refDb", learnedPrediction.referenceLevelDb, nullptr);
            tree.setProperty ("ai_peakDb", learnedPrediction.peakCeilingDb, nullptr);
            tree.setProperty ("ai_ratio", learnedPrediction.params.ratio, nullptr);
            tree.setProperty ("ai_attack", learnedPrediction.params.attackMs, nullptr);
            tree.setProperty ("ai_release", learnedPrediction.params.releaseMs, nullptr);
            tree.setProperty ("ai_knee", learnedPrediction.params.kneeDb, nullptr);
            tree.setProperty ("ai_scHpf", learnedPrediction.params.scHpfHz, nullptr);
            tree.setProperty ("ai_lookahead", learnedPrediction.params.lookaheadMs, nullptr);
            tree.setProperty ("ai_link", learnedPrediction.params.stereoLink, nullptr);
            tree.setProperty ("ai_hold", learnedPrediction.params.holdMs, nullptr);
            tree.setProperty ("ai_range", learnedPrediction.params.rangeDb, nullptr);
            tree.setProperty ("ai_rmsMix", learnedPrediction.params.rmsMix, nullptr);
            tree.setProperty ("ai_rmsLen", learnedPrediction.params.rmsLengthMs, nullptr);
            tree.setProperty ("ai_scLpf", learnedPrediction.params.scLpfHz, nullptr);
            tree.setProperty ("ai_scHpfSlope", learnedPrediction.params.scHpfSlope, nullptr);
            tree.setProperty ("ai_scShelfHz", learnedPrediction.params.scShelfHz, nullptr);
            tree.setProperty ("ai_scShelfDb", learnedPrediction.params.scShelfDb, nullptr);
            tree.setProperty ("ai_style", (int) learnedPrediction.params.style, nullptr);
            tree.setProperty ("ai_autoRel", learnedPrediction.params.autoRelease, nullptr);
            tree.setProperty ("ai_feedback", learnedPrediction.params.feedback, nullptr);
            tree.setProperty ("ai_spectral", learnedPrediction.params.spectral, nullptr);
            tree.setProperty ("ai_softClip", learnedPrediction.params.softClip, nullptr);
            tree.setProperty ("ai_os", learnedPrediction.params.oversamplingOrder, nullptr);
            tree.setProperty ("ai_ducking", learnedPrediction.smartDucking, nullptr);
            tree.setProperty ("ai_profile", (int) learnedPrediction.detectedProfile, nullptr);
            tree.setProperty ("ai_conf", learnedPrediction.confidence, nullptr);
            tree.setProperty ("ai_featValid", learnedPrediction.learnedFeatures.valid, nullptr);
            tree.setProperty ("ai_lufs", learnedPrediction.learnedFeatures.lufsIntegrated, nullptr);
            tree.setProperty ("ai_peak", learnedPrediction.learnedFeatures.peakDb, nullptr);
            tree.setProperty ("ai_p90Db", learnedPrediction.learnedFeatures.rmsP90Db, nullptr);
            tree.setProperty ("ai_p50Db", learnedPrediction.learnedFeatures.rmsP50Db, nullptr);
            tree.setProperty ("ai_p10Db", learnedPrediction.learnedFeatures.rmsP10Db, nullptr);
            tree.setProperty ("ai_spread", learnedPrediction.learnedFeatures.dynamicSpreadDb, nullptr);
            tree.setProperty ("ai_sharp", learnedPrediction.learnedFeatures.attackSharpness, nullptr);
            tree.setProperty ("ai_trans", learnedPrediction.learnedFeatures.transientDensity, nullptr);
            tree.setProperty ("ai_decay", learnedPrediction.learnedFeatures.decayRate, nullptr);
            tree.setProperty ("ai_sub", learnedPrediction.learnedFeatures.subEnergyRatio, nullptr);
            tree.setProperty ("ai_crest", learnedPrediction.learnedFeatures.crestDb, nullptr);
            tree.setProperty ("ai_trim", learnedPrediction.thresholdTrimDb, nullptr);
            tree.setProperty ("ai_measuredGr", learnedPrediction.measuredGrDb, nullptr);
            tree.setProperty ("ai_goal", (int) learnedPrediction.goal, nullptr);

            const auto& base =
                learnedPrediction.hasBaseParams ? learnedPrediction.baseParams : learnedPrediction.params;
            tree.setProperty ("ai_hasBase", true, nullptr);
            tree.setProperty ("ai_base_thresh", base.thresholdDb, nullptr);
            tree.setProperty ("ai_base_makeup", base.makeupDb, nullptr);
            tree.setProperty ("ai_base_ratio", base.ratio, nullptr);
            tree.setProperty ("ai_base_attack", base.attackMs, nullptr);
            tree.setProperty ("ai_base_release", base.releaseMs, nullptr);
            tree.setProperty ("ai_base_knee", base.kneeDb, nullptr);
            tree.setProperty ("ai_base_scHpf", base.scHpfHz, nullptr);
            tree.setProperty ("ai_base_lookahead", base.lookaheadMs, nullptr);
            tree.setProperty ("ai_base_link", base.stereoLink, nullptr);
            tree.setProperty ("ai_base_hold", base.holdMs, nullptr);
            tree.setProperty ("ai_base_range", base.rangeDb, nullptr);
            tree.setProperty ("ai_base_rmsMix", base.rmsMix, nullptr);
            tree.setProperty ("ai_base_rmsLen", base.rmsLengthMs, nullptr);
            tree.setProperty ("ai_base_scLpf", base.scLpfHz, nullptr);
            tree.setProperty ("ai_base_scHpfSlope", base.scHpfSlope, nullptr);
            tree.setProperty ("ai_base_scShelfHz", base.scShelfHz, nullptr);
            tree.setProperty ("ai_base_scShelfDb", base.scShelfDb, nullptr);
            tree.setProperty ("ai_base_style", (int) base.style, nullptr);
            tree.setProperty ("ai_base_autoRel", base.autoRelease, nullptr);
            tree.setProperty ("ai_base_feedback", base.feedback, nullptr);
            tree.setProperty ("ai_base_spectral", base.spectral, nullptr);
            tree.setProperty ("ai_base_softClip", base.softClip, nullptr);
            tree.setProperty ("ai_base_os", base.oversamplingOrder, nullptr);
        }
    }
    return tree;
}

std::unique_ptr<juce::XmlElement> justCompProcessor::createStateXml()
{
    return createStateTree().createXml();
}

void justCompProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));
    if (xml != nullptr) applyStateXml (*xml, true);
}

void justCompProcessor::restoreLearnedFromTree (const juce::ValueTree& tree, bool keepLearnAudio)
{
    const bool learned = (bool) tree.getProperty ("hasLearned", false);
    lastSummary = tree.getProperty ("learnedSummary", juce::String()).toString();
    lastExplanation = tree.getProperty ("learnedExplanation", juce::String()).toString();
    if (!keepLearnAudio)
    {
        learnAudioL.clear(); // the audio itself isn't saved; Learn again to test or match
        learnAudioR.clear();
    }
    if (tree.hasProperty ("presetName")) currentPresetName = tree.getProperty ("presetName").toString();
    if (learned)
    {
        learnedPrediction = {};
        auto finiteLimit = [] (float lo, float hi, float fallback, const juce::var& v) -> float
        {
            const float f = (float) v;
            return std::isfinite (f) ? juce::jlimit (lo, hi, f) : fallback;
        };
        auto restoreParams = [&] (justcomp::CompParams& dst, const juce::String& pfx, const justcomp::CompParams* fb)
        {
            auto prop = [&] (const char* name, float defVal) -> juce::var
            {
                const auto key = pfx + name;
                return tree.hasProperty (key) ? tree.getProperty (key) : juce::var (defVal);
            };
            dst.ratio = finiteLimit (1.0f, 100.0f, fb ? fb->ratio : 4.0f, prop ("ratio", fb ? fb->ratio : 4.0f));
            dst.attackMs =
                finiteLimit (0.01f, 250.0f, fb ? fb->attackMs : 10.0f, prop ("attack", fb ? fb->attackMs : 10.0f));
            dst.releaseMs =
                finiteLimit (5.0f, 2500.0f, fb ? fb->releaseMs : 120.0f, prop ("release", fb ? fb->releaseMs : 120.0f));
            dst.kneeDb = finiteLimit (0.0f, 60.0f, fb ? fb->kneeDb : 6.0f, prop ("knee", fb ? fb->kneeDb : 6.0f));
            dst.scHpfHz =
                finiteLimit (20.0f, 400.0f, fb ? fb->scHpfHz : 60.0f, prop ("scHpf", fb ? fb->scHpfHz : 60.0f));
            dst.lookaheadMs = finiteLimit (-20.0f, 20.0f, fb ? fb->lookaheadMs : 0.0f,
                                           prop ("lookahead", fb ? fb->lookaheadMs : 0.0f));
            dst.stereoLink =
                finiteLimit (0.0f, 1.0f, fb ? fb->stereoLink : 1.0f, prop ("link", fb ? fb->stereoLink : 1.0f));
            dst.holdMs = finiteLimit (0.0f, 500.0f, fb ? fb->holdMs : 0.0f, prop ("hold", fb ? fb->holdMs : 0.0f));
            dst.rangeDb = finiteLimit (0.0f, 48.0f, fb ? fb->rangeDb : 48.0f, prop ("range", fb ? fb->rangeDb : 48.0f));
            dst.rmsMix = finiteLimit (0.0f, 1.0f, fb ? fb->rmsMix : 0.0f, prop ("rmsMix", fb ? fb->rmsMix : 0.0f));
            dst.rmsLengthMs =
                finiteLimit (1.0f, 300.0f, fb ? fb->rmsLengthMs : 30.0f, prop ("rmsLen", fb ? fb->rmsLengthMs : 30.0f));
            dst.scLpfHz = finiteLimit (1000.0f, 20000.0f, fb ? fb->scLpfHz : 20000.0f,
                                       prop ("scLpf", fb ? fb->scLpfHz : 20000.0f));
            dst.scHpfSlope = juce::jlimit (0, 2, (int) tree.getProperty (pfx + "scHpfSlope", fb ? fb->scHpfSlope : 0));
            dst.scShelfHz = finiteLimit (1000.0f, 16000.0f, fb ? fb->scShelfHz : 8000.0f,
                                         prop ("scShelfHz", fb ? fb->scShelfHz : 8000.0f));
            dst.scShelfDb = finiteLimit (-18.0f, 18.0f, fb ? fb->scShelfDb : 0.0f,
                                         prop ("scShelfDb", fb ? fb->scShelfDb : 0.0f));
            dst.style = (justcomp::CompStyle) juce::jlimit (
                0, justcomp::kNumStyles - 1, (int) tree.getProperty (pfx + "style", fb ? (int) fb->style : 1));
            dst.autoRelease = (bool) tree.getProperty (pfx + "autoRel", fb ? fb->autoRelease : false);
            dst.feedback = (bool) tree.getProperty (pfx + "feedback", fb ? fb->feedback : false);
            dst.spectral =
                finiteLimit (0.0f, 1.0f, fb ? fb->spectral : 0.0f, prop ("spectral", fb ? fb->spectral : 0.0f));
            dst.softClip = (bool) tree.getProperty (pfx + "softClip", fb ? fb->softClip : false);
            dst.oversamplingOrder =
                juce::jlimit (0, 4, (int) tree.getProperty (pfx + "os", fb ? fb->oversamplingOrder : 0));
        };

        learnedPrediction.baseTargetGrDb =
            finiteLimit (0.5f, 16.0f, 5.0f, tree.getProperty ("ai_targetGr", 5.0));
        learnedPrediction.referenceLevelDb =
            finiteLimit (-60.0f, 0.0f, -16.0f, tree.getProperty ("ai_refDb", -16.0));
        learnedPrediction.peakCeilingDb =
            finiteLimit (-60.0f, 0.0f, -6.0f, tree.getProperty ("ai_peakDb", -6.0));
        restoreParams (learnedPrediction.params, "ai_", nullptr);
        if ((bool) tree.getProperty ("ai_hasBase", false) || tree.hasProperty ("ai_base_ratio"))
        {
            learnedPrediction.baseParams = learnedPrediction.params;
            restoreParams (learnedPrediction.baseParams, "ai_base_", &learnedPrediction.params);
            learnedPrediction.baseParams.thresholdDb = finiteLimit (
                -60.0f, 0.0f, learnedPrediction.params.thresholdDb,
                tree.getProperty ("ai_base_thresh", learnedPrediction.params.thresholdDb));
            learnedPrediction.baseParams.makeupDb = finiteLimit (
                -24.0f, 24.0f, learnedPrediction.params.makeupDb,
                tree.getProperty ("ai_base_makeup", learnedPrediction.params.makeupDb));
            learnedPrediction.hasBaseParams = true;
        }
        else
        {
            learnedPrediction.baseParams = learnedPrediction.params;
            learnedPrediction.hasBaseParams = true;
        }
        learnedPrediction.smartDucking = (bool) tree.getProperty ("ai_ducking", false);
        learnedPrediction.detectedProfile = (justcomp::SourceProfile) juce::jlimit (
            0, justcomp::kNumProfiles, (int) tree.getProperty ("ai_profile", 1));
        learnedPrediction.confidence = finiteLimit (0.0f, 1.0f, 0.9f, tree.getProperty ("ai_conf", 0.9));
        learnedPrediction.learnedFeatures.valid = (bool) tree.getProperty ("ai_featValid", false);
        learnedPrediction.learnedFeatures.lufsIntegrated =
            finiteLimit (-70.0f, 0.0f, -24.0f, tree.getProperty ("ai_lufs", -24.0));
        learnedPrediction.learnedFeatures.peakDb =
            finiteLimit (-70.0f, 6.0f, learnedPrediction.peakCeilingDb,
                         tree.getProperty ("ai_peak", learnedPrediction.peakCeilingDb));
        learnedPrediction.learnedFeatures.rmsP90Db =
            finiteLimit (-70.0f, 0.0f, learnedPrediction.referenceLevelDb,
                         tree.getProperty ("ai_p90Db", learnedPrediction.referenceLevelDb));
        learnedPrediction.learnedFeatures.rmsP50Db =
            finiteLimit (-70.0f, 0.0f, learnedPrediction.referenceLevelDb - 4.0f,
                         tree.getProperty ("ai_p50Db", learnedPrediction.referenceLevelDb - 4.0f));
        learnedPrediction.learnedFeatures.rmsP10Db =
            finiteLimit (-70.0f, 0.0f, learnedPrediction.learnedFeatures.rmsP90Db - 8.0f,
                         tree.getProperty ("ai_p10Db", learnedPrediction.learnedFeatures.rmsP90Db - 8.0f));
        learnedPrediction.learnedFeatures.dynamicSpreadDb =
            finiteLimit (0.0f, 40.0f,
                         std::max (0.0f, learnedPrediction.learnedFeatures.rmsP90Db -
                                             learnedPrediction.learnedFeatures.rmsP10Db),
                         tree.getProperty ("ai_spread",
                                           std::max (0.0f, learnedPrediction.learnedFeatures.rmsP90Db -
                                                               learnedPrediction.learnedFeatures.rmsP10Db)));
        learnedPrediction.learnedFeatures.attackSharpness =
            finiteLimit (0.0f, 40.0f, 7.0f, tree.getProperty ("ai_sharp", 7.0));
        learnedPrediction.learnedFeatures.transientDensity =
            finiteLimit (0.0f, 30.0f, 4.0f, tree.getProperty ("ai_trans", 4.0));
        learnedPrediction.learnedFeatures.decayRate =
            finiteLimit (0.0f, 20.0f, 2.0f, tree.getProperty ("ai_decay", 2.0));
        learnedPrediction.learnedFeatures.subEnergyRatio =
            finiteLimit (0.0f, 1.0f, 0.35f, tree.getProperty ("ai_sub", 0.35));
        learnedPrediction.learnedFeatures.crestDb = finiteLimit (0.0f, 40.0f, 10.0f, tree.getProperty ("ai_crest", 10.0));
        learnedPrediction.thresholdTrimDb =
            finiteLimit (-12.0f, 12.0f, 0.0f, tree.getProperty ("ai_trim", 0.0));
        learnedPrediction.measuredGrDb =
            finiteLimit (-1.0f, 60.0f, -1.0f, tree.getProperty ("ai_measuredGr", -1.0));
        learnedPrediction.goal = (justcomp::AiGoal) juce::jlimit (0, 4, (int) tree.getProperty ("ai_goal", 0));
    }
    hasLearned.store (learned, std::memory_order_release);
}

void justCompProcessor::applyStateXml (const juce::XmlElement& xml, bool snapDsp)
{
    if (!xml.hasTagName (apvts.state.getType())) return;

    auto tree = juce::ValueTree::fromXml (xml);
    justcomp::sanitizeStateParameters (*this, tree);
    suppressIntensityCallback.fetch_add (1, std::memory_order_acq_rel);
    invalidateLearn();
    const bool onMessageThread = juce::MessageManager::existsAndIsCurrentThread();
    std::uint64_t stGen = 0;
    {
        const juce::ScopedLock sl (stateLock);
        stGen = stateGeneration.fetch_add (1, std::memory_order_acq_rel) + 1;
        restoreLearnedFromTree (tree, false);
        if (!onMessageThread) justcomp::restoreStateParameters (*this, tree);
    }

    if (onMessageThread)
    {
        apvts.replaceState (tree);
        justcomp::restoreStateParameters (*this, apvts.state);
        syncCurrentProgramFromPresetName();
        suppressIntensityCallback.fetch_sub (1, std::memory_order_acq_rel);
        if (snapDsp) // host restore; signal audio thread to snap DSP without racing processBlock
        {
            snapDspRequested.store (true, std::memory_order_release);
            undoManager.clearUndoHistory();
        }
        const int lat = justcomp::Compressor::latencyFor (readBaseParams(), currentSampleRate.load());
        reportedLatency.store (lat, std::memory_order_relaxed);
        setLatencySamples (lat);
        sendChangeMessage();
        return;
    }

    suppressIntensityCallback.fetch_sub (1, std::memory_order_acq_rel);
    if (snapDsp) snapDspRequested.store (true, std::memory_order_release);
    latencyDirty.store (true, std::memory_order_release);

    messageBridge.post (
        [this, stGen, tree, snapDsp]
        {
            if (stGen != stateGeneration.load (std::memory_order_acquire)) return;
            suppressIntensityCallback.fetch_add (1, std::memory_order_acq_rel);
            apvts.replaceState (tree);
            justcomp::restoreStateParameters (*this, apvts.state);
            syncCurrentProgramFromPresetName();
            suppressIntensityCallback.fetch_sub (1, std::memory_order_acq_rel);
            if (snapDsp) undoManager.clearUndoHistory();
            latencyDirty.store (false, std::memory_order_release);
            const int lat = justcomp::Compressor::latencyFor (readBaseParams(), currentSampleRate.load());
            if (reportedLatency.exchange (lat, std::memory_order_relaxed) != lat) setLatencySamples (lat);
            sendChangeMessage();
        });
}

// ---------------------------------------------------------------- presets
namespace
{
struct FactoryPreset
{
    const char* category;
    const char* name;
    std::vector<std::pair<const char*, float>> values; // plain values applied on top of defaults
};

const std::vector<FactoryPreset>& factoryPresets()
{
    // Style: 0 Clean, 1 VCA, 2 Opto, 3 FET, 4 Mastering, 5 Punch, 6 Vari-Mu.  Mode: 0 Compress, 1 Expand, 2 Upward, 3 Inflate, 4 Shape.
    // Character: 0 Tube, 1 Diode, 2 Tape, 3 Transformer.  Sync: 0 Off, 1 1/1, 2 1/2, 3 1/4, 4 1/8, 5 1/16, 6 1/4T, 7 1/8T.
    static const std::vector<FactoryPreset> presets{
        { "Default", "Init", {} },
        { "Vocals",
          "Vocal Leveler",
          { { "style", 2 },
            { "threshold", -24 },
            { "ratio", 3 },
            { "attack", 8 },
            { "release", 160 },
            { "knee", 8 },
            { "sc_hpf", 100 } } },
        { "Vocals",
          "De-Esser",
          { { "style", 0 },
            { "threshold", -32 },
            { "ratio", 6 },
            { "attack", 0.5f },
            { "release", 60 },
            { "knee", 3 },
            { "sc_hpf", 400 },
            { "sc_hpf_slope", 2 },
            { "sc_bell_freq", 6500 },
            { "sc_bell_gain", 12 },
            { "sc_bell_q", 1.5f },
            { "range", 8 },
            { "lookahead", 2 },
            { "auto_makeup", 0 } } },
        { "Drums",
          "Drum Bus Glue",
          { { "style", 1 },
            { "threshold", -18 },
            { "ratio", 2 },
            { "attack", 30 },
            { "release", 100 },
            { "knee", 4 },
            { "sc_hpf", 90 } } },
        { "Drums",
          "Drum Bus Punch",
          { { "style", 5 },
            { "threshold", -20 },
            { "ratio", 4 },
            { "attack", 25 },
            { "release", 80 },
            { "knee", 4 },
            { "sc_hpf", 80 },
            { "lookahead", -3.0f },
            { "auto_release", 1 } } },
        { "Drums",
          "Parallel Smash",
          { { "style", 3 },
            { "threshold", -36 },
            { "ratio", 12 },
            { "attack", 1 },
            { "release", 80 },
            { "mix", 35 },
            { "soft_clip", 1 },
            { "sc_hpf", 90 } } },
        { "Bass",
          "Bass Control",
          { { "style", 1 },
            { "threshold", -20 },
            { "ratio", 4 },
            { "attack", 15 },
            { "release", 150 },
            { "hold", 20 },
            { "sc_hpf", 20 },
            { "sc_lpf", 2000 } } },
        { "Mastering",
          "Mastering Glue",
          { { "style", 0 },
            { "threshold", -12 },
            { "ratio", 1.5f },
            { "attack", 30 },
            { "release", 200 },
            { "knee", 10 },
            { "sc_hpf", 120 },
            { "lookahead", 1 },
            { "oversampling", 1 },
            { "soft_clip", 1 } } },
        { "Mastering",
          "Mastering Transparent",
          { { "style", 4 },
            { "threshold", -14 },
            { "ratio", 1.8f },
            { "attack", 25 },
            { "release", 180 },
            { "knee", 24 },
            { "sc_hpf", 60 },
            { "oversampling", 2 },
            { "soft_clip", 1 },
            { "clip_ceiling", -0.3f } } },
        { "Mastering",
          "Brickwall Limit",
          { { "style", 0 },
            { "threshold", -10 },
            { "ratio", 100 },
            { "attack", 0.05f },
            { "release", 60 },
            { "knee", 0 },
            { "lookahead", 2 },
            { "oversampling", 2 },
            { "soft_clip", 1 },
            { "clip_ceiling", -0.3f } } },
        { "Creative",
          "Upward Detail",
          { { "mode", 2 },
            { "style", 0 },
            { "threshold", -30 },
            { "ratio", 2 },
            { "attack", 5 },
            { "release", 120 },
            { "knee", 8 },
            { "range", 9 } } },
        { "Creative",
          "Noise Gate",
          { { "mode", 1 },
            { "style", 0 },
            { "threshold", -45 },
            { "ratio", 4 },
            { "attack", 0.5f },
            { "release", 120 },
            { "hold", 50 },
            { "knee", 2 },
            { "lookahead", 1 },
            { "auto_makeup", 0 } } },
        { "Sidechain",
          "Sidechain Duck",
          { { "style", 0 },
            { "ext_sc", 1 },
            { "threshold", -30 },
            { "ratio", 6 },
            { "attack", 1 },
            { "release", 180 },
            { "hold", 40 },
            { "sc_hpf", 20 },
            { "auto_makeup", 0 } } },
        { "Sidechain",
          "Spectral Vocal Duck",
          { { "style", 0 },
            { "ext_sc", 1 },
            { "threshold", -26 },
            { "ratio", 4 },
            { "attack", 3 },
            { "release", 140 },
            { "spectral", 100 },
            { "sc_hpf", 20 },
            { "auto_makeup", 0 } } },
        { "Sidechain",
          "MIDI Pump",
          { { "style", 0 },
            { "midi_sc", 1 },
            { "threshold", -18 },
            { "ratio", 6 },
            { "attack", 1 },
            { "release", 160 },
            { "range", 14 },
            { "auto_makeup", 0 } } },
        { "Creative",
          "Inflate Punch",
          { { "mode", 3 },
            { "style", 1 },
            { "threshold", -18 },
            { "ratio", 2 },
            { "attack", 1 },
            { "release", 80 },
            { "knee", 6 },
            { "range", 4 },
            { "oversampling", 1 },
            { "soft_clip", 1 },
            { "auto_makeup", 0 } } },
        { "Creative",
          "Shape Squash",
          { { "mode", 4 },
            { "style", 0 },
            { "threshold", -24 },
            { "ratio", 3 },
            { "attack", 5 },
            { "release", 120 },
            { "knee", 6 },
            { "range", 12 },
            { "mix", 60 } } },
        { "Mastering",
          "M/S Width Tamer",
          { { "style", 0 },
            { "stereo_mode", 1 },
            { "stereo_link", 0 },
            { "threshold", -24 },
            { "ratio", 3 },
            { "attack", 10 },
            { "release", 150 } } },
        { "Mastering",
          "Vari-Mu Glue",
          { { "style", 6 },
            { "threshold", -20 },
            { "ratio", 2 },
            { "attack", 25 },
            { "release", 300 },
            { "knee", 8 },
            { "sc_hpf", 80 },
            { "drive", 4 },
            { "character", 0 } } },
        { "Mastering",
          "True Peak Master",
          { { "style", 4 },
            { "threshold", -12 },
            { "ratio", 2 },
            { "attack", 20 },
            { "release", 200 },
            { "knee", 12 },
            { "peak_release", 60 },
            { "rms_release", 900 },
            { "crest", 7 },
            { "oversampling", 1 },
            { "soft_clip", 1 },
            { "tp_ceiling", 1 },
            { "clip_ceiling", -1.0f } } },
        { "Sidechain",
          "Tempo Pump 1/4",
          { { "style", 0 },
            { "sync_rate", 3 },
            { "threshold", -18 },
            { "ratio", 6 },
            { "attack", 1 },
            { "release", 180 },
            { "range", 12 },
            { "auto_makeup", 0 } } },
        { "Creative",
          "Tape Warmth",
          { { "style", 1 },
            { "threshold", -16 },
            { "ratio", 2 },
            { "attack", 15 },
            { "release", 120 },
            { "drive", 10 },
            { "character", 2 },
            { "oversampling", 1 } } },
        // Producer practice: 1176-style peak catcher feeding an LA-2A-style leveler (Vocal Leveler), ~3-5 dB each.
        { "Vocals",
          "Vocal Peak Catch",
          { { "style", 3 },
            { "threshold", -22 },
            { "ratio", 4 },
            { "attack", 1 },
            { "release", 50 },
            { "knee", 2 },
            { "sc_hpf", 100 } } },
        // SSL G-bus recipe: 2:1, slow attack lets the drums through, Auto release, 1-3 dB of gain reduction.
        { "Mastering",
          "Mix Bus Glue",
          { { "style", 1 },
            { "threshold", -14 },
            { "ratio", 2 },
            { "attack", 30 },
            { "release", 200 },
            { "knee", 4 },
            { "sc_hpf", 90 },
            { "auto_release", 1 } } },
        // 808s: gentle 2-3:1 with a slow attack (keeps the thump), clip/saturate for translation instead of squashing.
        { "Bass",
          "808 Sub Tamer",
          { { "style", 0 },
            { "threshold", -16 },
            { "ratio", 2.5f },
            { "attack", 30 },
            { "release", 120 },
            { "knee", 6 },
            { "drive", 6 },
            { "character", 2 },
            { "soft_clip", 1 } } },
        // Kick ducks the 808/bass: 4:1, ~5 ms attack, 60-100 ms release.
        { "Sidechain",
          "Kick Duck (808)",
          { { "style", 0 },
            { "ext_sc", 1 },
            { "threshold", -26 },
            { "ratio", 4 },
            { "attack", 5 },
            { "release", 80 },
            { "sc_hpf", 20 },
            { "auto_makeup", 0 } } },
    };
    return presets;
}

constexpr const char* kPresetParamIds[]{
    "threshold",     "ratio",         "attack",       "release",   "knee",          "sc_hpf",        "input_gain",
    "makeup",        "output_gain",   "mix",          "bypass",    "auto_ride",     "auto_makeup",   "style",
    "lookahead",     "stereo_link",   "oversampling", "os_phase",  "soft_clip",     "clip_ceiling",  "ext_sc",
    "midi_sc",       "mode",          "hold",         "range",     "floor",         "rms_mix",       "rms_length",
    "auto_release",  "feedback",      "spectral",     "sc_gain",   "sc_lpf",        "sc_bell_freq",  "sc_bell_gain",
    "stereo_mode",   "listen",        "sc_hpf_slope", "sc_lpf_slope", "sc_bell_q",  "sc_bell2_freq", "sc_bell2_gain",
    "sc_bell2_q",    "sc_shelf_freq", "sc_shelf_gain", "drive",    "character",     "drive_pos",     "tp_ceiling",
    "spec_low",      "spec_high",     "spec_tilt",    "spec_select", "sync_rate",   "sync_phase",    "release_sync",
    "peak_release",  "rms_release",   "crest"
};
} // namespace

int justCompProcessor::getNumPrograms() { return (int) factoryPresets().size(); }

void justCompProcessor::syncCurrentProgramFromPresetName()
{
    const auto& presets = factoryPresets();
    const auto name = presetName();
    currentProgram = -1;
    for (int i = 0; i < (int) presets.size(); ++i)
    {
        if (name == presets[(std::size_t) i].name)
        {
            currentProgram = i;
            break;
        }
    }
}

const juce::String justCompProcessor::getProgramName (int index)
{
    const auto& presets = factoryPresets();
    return juce::isPositiveAndBelow (index, (int) presets.size()) ? juce::String (presets[(size_t) index].name)
                                                                  : juce::String();
}

juce::String justCompProcessor::presetCategory (int index)
{
    const auto& presets = factoryPresets();
    return juce::isPositiveAndBelow (index, (int) presets.size()) ? juce::String (presets[(size_t) index].category)
                                                                  : juce::String();
}

void justCompProcessor::stepPreset (int delta)
{
    const int nFactory = getNumPrograms();
    const auto folder = userPresetFolder();
    auto userFiles = folder.findChildFiles (juce::File::findFiles, false, "*.jcpreset");
    userFiles.sort();
    const int total = nFactory + userFiles.size();
    if (total <= 0) return;

    int cur = -1;
    const auto curName = presetName();
    if (currentProgram >= 0 && currentProgram < nFactory)
    {
        cur = currentProgram;
    }
    else
    {
        for (int i = 0; i < userFiles.size(); ++i)
            if (userFiles[i].getFileNameWithoutExtension() == curName)
            {
                cur = nFactory + i;
                break;
            }
        if (cur < 0)
            for (int i = 0; i < nFactory; ++i)
                if (getProgramName (i) == curName)
                {
                    cur = i;
                    break;
                }
    }
    if (cur < 0) cur = 0;
    const int next = juce::negativeAwareModulo (cur + delta, total);
    if (next < nFactory)
        selectFactoryPreset (next);
    else
        loadUserPreset (userFiles[next - nFactory]);
}

void justCompProcessor::setCurrentProgram (int index)
{
    const auto& presets = factoryPresets();
    // Hosts often re-select the current program after restoring state; don't clobber the restored values.
    if (!juce::isPositiveAndBelow (index, (int) presets.size()) || index == currentProgram) return;
    selectFactoryPreset (index);
}

void justCompProcessor::selectFactoryPreset (int index)
{
    const auto& presets = factoryPresets();
    if (!juce::isPositiveAndBelow (index, (int) presets.size())) return;
    currentProgram = index;

    const auto& overrides = presets[(size_t) index].values;
    // Don't let the intensity listener re-apply stale Smart Learn settings over the preset.
    suppressIntensityCallback.fetch_add (1, std::memory_order_acq_rel);
    invalidateLearn();
    undoManager.beginNewTransaction ("Load Preset");
    hasLearned.store (false, std::memory_order_release);
    for (const char* id : kPresetParamIds)
    {
        if (auto* param = apvts.getParameter (id))
        {
            float targetNorm = param->getDefaultValue();
            for (const auto& [ovId, ovVal] : overrides)
                if (std::strcmp (id, ovId) == 0)
                {
                    targetNorm = param->convertTo0to1 (ovVal);
                    break;
                }
            if (std::abs (param->getValue() - targetNorm) > 1.0e-6f) setParameterWithGesture (*param, targetNorm);
        }
    }
    suppressIntensityCallback.fetch_sub (1, std::memory_order_acq_rel);

    {
        const juce::ScopedLock sl (stateLock);
        currentPresetName = presets[(size_t) index].name;
        lastSummary.clear();
        lastExplanation.clear();
    }
    updateHostDisplay (ChangeDetails().withProgramChanged (true));
    sendChangeMessage();
}

juce::File justCompProcessor::userPresetFolder()
{
    return justcomp::paths::presets();
}

bool justCompProcessor::saveUserPreset (const juce::File& file)
{
    if (!file.getParentDirectory().createDirectory()) return false;
    juce::String prevName;
    const int prevProgram = currentProgram;
    {
        const juce::ScopedLock sl (stateLock);
        prevName = currentPresetName;
        currentPresetName = file.getFileNameWithoutExtension();
    }
    currentProgram = -1;
    if (!createStateXml()->writeTo (file))
    {
        currentProgram = prevProgram;
        const juce::ScopedLock sl (stateLock);
        currentPresetName = prevName;
        return false;
    }
    sendChangeMessage();
    return true;
}

bool justCompProcessor::loadUserPreset (const juce::File& file)
{
    const auto xml = juce::XmlDocument::parse (file);
    if (xml == nullptr || !xml->hasTagName (apvts.state.getType())) return false;
    applyStateXml (*xml, false);
    currentProgram = -1;
    {
        const juce::ScopedLock sl (stateLock);
        currentPresetName = file.getFileNameWithoutExtension();
    }
    sendChangeMessage();
    return true;
}

juce::AudioProcessorEditor* justCompProcessor::createEditor() { return new justCompEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new justCompProcessor(); }
