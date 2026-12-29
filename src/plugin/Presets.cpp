#include "PluginProcessor.h"
#include "../io/SupportPaths.h"
#include <cmath>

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
    currentPreset.program = -1;
    for (int i = 0; i < (int) presets.size(); ++i)
    {
        if (name == presets[(std::size_t) i].name)
        {
            currentPreset.program = i;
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
    if (currentPreset.program >= 0 && currentPreset.program < nFactory)
    {
        cur = currentPreset.program;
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
    if (!juce::isPositiveAndBelow (index, (int) presets.size()) || index == currentPreset.program) return;
    selectFactoryPreset (index);
}

void justCompProcessor::selectFactoryPreset (int index)
{
    const auto& presets = factoryPresets();
    if (!juce::isPositiveAndBelow (index, (int) presets.size())) return;
    currentPreset.program = index;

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
        currentPreset.name = presets[(size_t) index].name;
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
    if (!currentPreset.save (file, stateLock, [this] { return createStateXml(); })) return false;
    sendChangeMessage();
    return true;
}

bool justCompProcessor::loadUserPreset (const juce::File& file)
{
    const auto xml = juce::XmlDocument::parse (file);
    if (xml == nullptr || !xml->hasTagName (apvts.state.getType())) return false;
    applyStateXml (*xml, false);
    currentPreset.program = -1;
    {
        const juce::ScopedLock sl (stateLock);
        currentPreset.name = file.getFileNameWithoutExtension();
    }
    sendChangeMessage();
    return true;
}
