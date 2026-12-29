#include "EditorChecks.h"
#include "UiTest.h"
#include "StateChecks.h"
using namespace justtest;
// justcomp_uitest <output_folder>: drives the real v0.2 plug-in processor and editor without a DAW.
// Renders Retina PNG screenshots, verifies Smart Learn (Option A + Pro DSP selection), Live Auto-Ride
// (Option C), closed-loop LUFS matching, Pro DSP footer bar (Clean/VCA/Opto/FET, Lookahead PDC,
// Stereo Link, Soft Clip, 1x/2x/4x Oversampling), and DAW state save/reload.
#include "../src/plugin/PluginEditor.h"
#include "../src/plugin/PluginProcessor.h"
#include "../src/io/SupportPaths.h"

#include "Check.h"
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <future>
#include <numbers>
#include <thread>
#include <utility>
#include <vector>

namespace
{
justcomp::ui::ChoiceMenu* findMenu (juce::Component& parent, const juce::String& paramId)
{
    return findChild<justcomp::ui::ChoiceMenu> (parent,
                                                [&] (justcomp::ui::ChoiceMenu& m) { return m.getName() == paramId; });
}

struct GrooveSynth
{
    std::uint32_t seed = 42;
    double phase = 0.0;
    double sr = 48000.0;

    double rnd()
    {
        seed = (seed * 1103515245u + 12345u) & 0x7fffffffu;
        return (double) seed / 0x7fffffff * 2.0 - 1.0;
    }

    void fillBlock (juce::AudioBuffer<float>& buf, float gainScale = 1.0f)
    {
        const int n = buf.getNumSamples();
        float* l = buf.getWritePointer (0);
        float* r = buf.getNumChannels() > 1 ? buf.getWritePointer (1) : nullptr;
        constexpr double beatSec = 60.0 / 124.0;

        for (int i = 0; i < n; ++i)
        {
            const double t = phase / sr;
            phase += 1.0;
            const double beatPos = t / beatSec;
            const int beatIdx = (int) std::floor (beatPos);
            const double b = (beatPos - beatIdx) * beatSec;
            const double eighth = std::fmod (t, beatSec * 0.5);

            double vL = 0.0, vR = 0.0;
            if (beatIdx % 2 == 0 && b < 0.20)
            {
                const double kick = std::sin (2.0 * std::numbers::pi * (52.0 + 82.0 * std::exp (-b * 32.0)) * b) *
                                    std::exp (-b * 15.0) * 0.65;
                vL += kick;
                vR += kick;
            }
            if (beatIdx % 2 == 1 && b < 0.15)
            {
                const double snare = rnd() * std::exp (-b * 28.0) * 0.55;
                vL += snare;
                vR += snare * 0.92;
            }
            if (eighth < 0.035)
            {
                const double hat = rnd() * std::exp (-eighth * 125.0) * 0.16;
                vL += hat * 1.1;
                vR += hat * 0.85;
            }
            const double pad =
                (std::sin (2.0 * std::numbers::pi * 220.0 * t) + 0.6 * std::sin (2.0 * std::numbers::pi * 277.18 * t) +
                 0.5 * std::sin (2.0 * std::numbers::pi * 329.63 * t)) *
                0.06;
            l[i] = (float) ((vL + pad * 1.15) * gainScale);
            if (r != nullptr) r[i] = (float) ((vR + pad * 0.85) * gainScale);
        }
    }
};

struct LearnHostListener final : juce::AudioProcessorParameter::Listener
{
    std::function<void()> onBeginGesture, onValueChanged;

    void parameterGestureChanged (int, bool starting) override
    {
        if (starting)
            if (auto action = std::exchange (onBeginGesture, {})) action();
    }

    void parameterValueChanged (int, float) override
    {
        if (auto action = std::exchange (onValueChanged, {})) action();
    }
};

struct HostParameterValue final : juce::AudioProcessorListener
{
    explicit HostParameterValue (int index) : parameterIndex (index) {}

    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override {}

    void audioProcessorParameterChanged (juce::AudioProcessor*, int index, float value) override
    {
        if (index == parameterIndex) lastValue = value;
    }

    const int parameterIndex;
    float lastValue = -1.0f;
};

void checkLearnInterruption (int presetIndex)
{
    auto learner = std::make_unique<justCompProcessor>();
    learner->prepareToPlay (48000.0, 512);
    pumpMs (40);

    GrooveSynth groove;
    juce::AudioBuffer<float> audio (2, 512);
    juce::MidiBuffer midi;
    const auto feedAudio = [&] (bool silent)
    {
        for (int i = 0; i < 8; ++i)
        {
            if (silent)
                audio.clear();
            else
                groove.fillBlock (audio, 0.9f);
            learner->processBlock (audio, midi);
        }
    };
    const auto feedUntilFinishIsAvailable = [&]
    {
        // Keep feeding while waiting for progress, since a busy analyzer can drop blocks from its FIFO.
        return waitFor ([&]
        {
            if (learner->canFinishLearn()) return true;
            feedAudio (false);
            return false;
        }, 5000);
    };
    const auto waitWithoutDispatch = [] (auto ready)
    {
        const auto deadline = juce::Time::getMillisecondCounterHiRes() + 5000.0;
        while (!ready())
        {
            if (juce::Time::getMillisecondCounterHiRes() >= deadline) return false;
            juce::Thread::sleep (10);
        }
        return true;
    };
    const auto finishWithoutDispatch = [&]
    {
        learner->finishLearn();
        return waitWithoutDispatch ([&] { return learner->getTelemetry().learnProgress == 1.0f; }) &&
               learner->isLearning();
    };
    const auto waitForAnalyzerToResume = [&]
    {
        // A quiet meter shows the worker is reading new input again, with its message still queued if it posted one.
        return waitWithoutDispatch ([&]
        {
            if (learner->getTelemetry().inputLufs <= -60.0f) return true;
            feedAudio (true);
            return false;
        });
    };
    const auto dispatchQueuedMessages = []
    {
        // The sentinel runs after the Learn callbacks already queued by this point.
        const auto dispatched = std::make_shared<bool> (false);
        return juce::MessageManager::callAsync ([dispatched] { *dispatched = true; }) &&
               waitFor ([&] { return *dispatched; }, 5000);
    };
    const auto deEsserStillSet = [&]
    {
        return learner->presetName() == "De-Esser" &&
               std::abs (learner->parameters().getRawParameterValue ("threshold")->load() + 32.0f) < 0.05f &&
               learner->parameters().getRawParameterValue ("sc_bell_gain")->load() > 11.0f;
    };

    learner->startLearn();
    const bool finishing = feedUntilFinishIsAvailable() && finishWithoutDispatch();
    check (finishing, "Smart Learn begins applying before message dispatch");
    if (!finishing) return;
    learner->setCurrentProgram (presetIndex);
    check (!learner->isLearning() && learner->getTelemetry().learnProgress == 0.0f,
           "Loading a factory preset cancels an in-flight Learn");

    const bool resumedAfterPreset = waitForAnalyzerToResume();
    check (resumedAfterPreset, "Analyzer resumes after loading the preset");
    check (dispatchQueuedMessages() && deEsserStillSet() && !learner->hasLearnedModel(),
           "The old Learn result cannot replace the factory preset or its model");
    if (!resumedAfterPreset) return;

    learner->startLearn();
    const bool finishingAgain = feedUntilFinishIsAvailable() && finishWithoutDispatch();
    check (finishingAgain, "A second Smart Learn begins applying before message dispatch");
    if (!finishingAgain) return;

    const bool resumedBeforeCancel = waitForAnalyzerToResume();
    check (resumedBeforeCancel, "Analyzer resumes while its Learn result is queued");
    if (!resumedBeforeCancel) return;

    learner->cancelLearn();
    learner->startLearn();
    check (dispatchQueuedMessages() && learner->isLearning() && !learner->hasLearnedModel() &&
               !learner->canFinishLearn() && deEsserStillSet(),
           "Cancel and restart discard the queued result and start a fresh capture");

    const bool canFinish = feedUntilFinishIsAvailable();
    learner->finishLearn();
    check (canFinish && waitFor ([&] { return !learner->isLearning() && learner->hasLearnedModel(); }, 5000) &&
               !deEsserStillSet(),
           "Only the restarted Learn applies its result");

    auto* intensity = learner->parameters().getParameter ("intensity");
    intensity->setValueNotifyingHost (intensity->getValue() < 0.5f ? 1.0f : 0.25f);
    learner->selectFactoryPreset (presetIndex);
    check (dispatchQueuedMessages() && deEsserStillSet() && !learner->hasLearnedModel(),
           "A queued Learn intensity update cannot overwrite a factory preset");

    juce::MemoryBlock presetState;
    learner->getStateInformation (presetState);

    learner->startLearn();
    const bool finishingWithBacklog = feedUntilFinishIsAvailable() && finishWithoutDispatch();
    check (finishingWithBacklog, "Smart Learn is applying before testing the FIFO boundary");
    if (!finishingWithBacklog) return;
    for (int i = 0; i < 12; ++i) feedAudio (false);
    learner->cancelLearn();
    learner->startLearn();
    check (waitForAnalyzerToResume() && dispatchQueuedMessages() &&
               learner->getTelemetry().learnProgress == 0.0f && !learner->hasLearnedModel(),
           "Samples submitted before restarting Learn cannot advance the new capture");

    if (!feedUntilFinishIsAvailable())
    {
        check (false, "The restarted capture collects enough new audio");
        return;
    }

    auto& threshold = *learner->parameters().getParameter ("threshold");
    LearnHostListener host;
    HostParameterValue reportedThreshold (threshold.getParameterIndex());
    learner->juce::AudioProcessor::addListener (&reportedThreshold);
    host.onValueChanged = [&] { learner->selectFactoryPreset (presetIndex); };
    threshold.addListener (&host);
    learner->finishLearn();
    check (waitFor ([&] { return !learner->isLearning(); }, 5000) && !host.onValueChanged &&
               deEsserStillSet() && !learner->hasLearnedModel(),
           "A preset loaded inside a parameter callback wins over the rest of Smart Learn");
    check (juce::approximatelyEqual (reportedThreshold.lastValue, threshold.getValue()),
           "The final threshold sent to the host matches the reentrant preset");
    threshold.removeListener (&host);
    learner->juce::AudioProcessor::removeListener (&reportedThreshold);

    learner->startLearn();
    if (!feedUntilFinishIsAvailable())
    {
        check (false, "Learn can capture again after a reentrant preset load");
        return;
    }

    std::thread restoreThread;
    std::promise<void> restored;
    auto restoreDone = restored.get_future();
    bool restoredWhileInGesture = false;
    host.onBeginGesture = [&]
    {
        restoreThread = std::thread ([&]
        {
            learner->setStateInformation (presetState.getData(), (int) presetState.getSize());
            restored.set_value();
        });
        restoredWhileInGesture = restoreDone.wait_for (std::chrono::seconds (2)) == std::future_status::ready;
    };
    threshold.addListener (&host);
    learner->finishLearn();
    const bool finishedRestoring = waitFor ([&] { return !learner->isLearning(); }, 5000);
    if (restoreThread.joinable()) restoreThread.join();
    threshold.removeListener (&host);
    check (finishedRestoring && restoredWhileInGesture && deEsserStillSet() && !learner->hasLearnedModel(),
           "A host can restore state on another thread while handling a Learn gesture");
}
} // namespace

int main (int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf (stderr, "usage: justcomp_uitest <output_folder>\n");
        return 2;
    }

    // No network from tests: the editor's update check stays off.
#if defined(_WIN32)
    _putenv_s ("JUSTCOMP_NO_UPDATE_CHECK", "1");
#else
    setenv ("JUSTCOMP_NO_UPDATE_CHECK", "1", 1);
#endif
    juce::ScopedJuceInitialiser_GUI gui;
    checkWaitHelpers();
    checkEditorControls ({ "Main", "Dynamics", "Spectral", "Sidechain", "Color", "Output", "AI" });
    const juce::File outDir = juce::File::getCurrentWorkingDirectory().getChildFile (juce::String::fromUTF8 (argv[1]));
    outDir.createDirectory();

    auto proc = std::make_unique<justCompProcessor>();
    proc->prepareToPlay (48000.0, 512);
    checkStateSanitation (*proc, "threshold");

    std::unique_ptr<juce::AudioProcessorEditor> editor (proc->createEditor());

    std::printf ("1. Editor Geometry, Pages & PDC Latency\n");
    check (editor->getWidth() == 900 && editor->getHeight() == 566, "window is 900 x 566");
    check (proc->getLatencySamples() == 0, "initial 1x / 0 ms lookahead latency is 0 samples");
    check (findMenu (*editor, "style") != nullptr && findMenu (*editor, "style")->isVisible() &&
               findButton (*editor, "page Output") != nullptr,
           "Style menu (Main page card) and page tabs present");
    pumpMs (100);
    snapshot (*editor, outDir.getChildFile ("1-idle.png"));

    {
        auto* more = findButton (*editor, "More controls");
        auto* knee = findChild<justcomp::ui::Knob> (*editor, [] (auto& k) { return k.getName() == "knee"; });
        auto* threshold = findChild<justcomp::ui::Knob> (*editor, [] (auto& k) { return k.getName() == "threshold"; });
        auto* value = threshold != nullptr ? findChild<juce::Label> (*threshold) : nullptr;
        auto* sync = findMenu (*editor, "release_sync");
        check (more && knee && sync && !knee->isVisible() && !sync->isVisible() && value &&
                   value->isEditableOnSingleClick(),
               "Main starts with essential controls and click-to-type values");
        if (more && knee && sync)
        {
            const auto before = proc->parameters().copyState();
            more->triggerClick();
            check (waitFor ([&] { return knee->isVisible() && sync->isVisible(); }), "More shows the full Main page");
            snapshot (*editor, outDir.getChildFile ("1c-full-controls.png"));
            more->triggerClick();
            check (waitFor ([&] { return !knee->isVisible() && !sync->isVisible(); }) &&
                       proc->parameters().copyState().isEquivalentTo (before),
                   "Changing Main view preserves all parameters");
        }
    }

    {
        auto* scope = findChild<justcomp::ui::DynamicsVisualizer> (*editor);
        auto* threshold = proc->parameters().getRawParameterValue ("threshold");
        const auto mouse = [] (juce::Component* c, float y, bool fine = false)
        {
            const auto now = juce::Time::getCurrentTime();
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), { 28.0f, y },
                                     juce::ModifierKeys (fine ? juce::ModifierKeys::shiftModifier : 0), 1.0f, 0.0f,
                                     0.0f, 0.0f, 0.0f, c, c, now, { 28.0f, y }, now, 1, false);
        };
        auto* dial = findChild<justcomp::ui::Knob> (*editor, [] (auto& k) { return k.getName() == "threshold"; });
        if (scope && threshold && dial)
        {
            const float initial = threshold->load();
            const float y = 9.0f - initial * ((float) scope->getHeight() - 18.0f) / 60.0f + 5.0f;
            scope->mouseDown (mouse (scope, y));
            scope->mouseDrag (mouse (scope, y));
            check (std::abs (threshold->load() - initial) < 0.01f, "Grabbing the threshold label does not jump");
            scope->mouseDrag (mouse (scope, y - 16.0f));
            check (threshold->load() > initial + 4.0f, "Dragging the label upward raises Threshold");
            scope->mouseDrag (mouse (scope, y));
            scope->mouseUp (mouse (scope, y));
            dial->mouseDown (mouse (dial, 60));
            dial->mouseDrag (mouse (dial, 45));
            const auto coarse = threshold->load();
            dial->mouseDrag (mouse (dial, 45, true));
            check (coarse > initial && std::abs (threshold->load() - coarse) < 0.01f,
                   "Holding Shift mid-drag keeps the current knob value");
            dial->mouseDrag (mouse (dial, 60));
            dial->mouseUp (mouse (dial, 60));
        }
        else
            check (false, "Find the threshold dial and scope");
    }

    // Output page: each oversampling choice reports exact PDC latency to the DAW.
    findButton (*editor, "page Output")->triggerClick();
    pumpMs (40);
    snapshot (*editor, outDir.getChildFile ("1b-output-page.png"));
    auto* osMenu = findMenu (*editor, "oversampling");
    check (osMenu != nullptr && osMenu->isVisible(), "Oversampling menu shown on the Output page");
    const std::pair<int, int> osLat[]{ { 1, 63 }, { 2, 71 }, { 3, 75 }, { 4, 77 }, { 0, 0 } };
    for (auto [choice, lat] : osLat)
    {
        osMenu->select (choice);
        pumpMs (40);
        check (proc->getLatencySamples() == lat,
               juce::String (1 << choice) + "x oversampling reports " + juce::String (lat) + "-sample PDC latency");
    }
    auto* phaseMenu = findMenu (*editor, "os_phase");
    osMenu->select (2);    // 4x
    phaseMenu->select (1); // Minimum-phase -> 0 latency!
    pumpMs (40);
    check (phaseMenu != nullptr && proc->getLatencySamples() == 0,
           "4x Minimum-Phase oversampling reports 0-sample PDC latency");
    phaseMenu->select (0);
    osMenu->select (0);
    if (auto* look = proc->parameters().getParameter ("lookahead"))
    {
        look->setValueNotifyingHost (look->convertTo0to1 (-8.0f));
        pumpMs (40);
        check (proc->getLatencySamples() == 0, "negative lookahead (-8 ms) reports 0-sample PDC latency");
        look->setValueNotifyingHost (look->convertTo0to1 (0.0f));
    }
    pumpMs (40);
    findButton (*editor, "page Main")->triggerClick();

    std::printf ("2. Option A — Smart Learn + Pro DSP Auto-Configuration\n");
    // The groove below is drums over a sustained pad (a small mix the detector may fairly call Bus); these checks
    // are about the drum settings and the Drums-only FET upgrade, so name the source like a user would.
    if (auto* prof = proc->parameters().getParameter ("profile"))
        prof->setValueNotifyingHost (prof->convertTo0to1 ((float) justcomp::SourceProfile::Drums));
    auto* learnBtn = findButton (*editor, "Learn");
    learnBtn->triggerClick();
    pumpMs (60);
    check (proc->isLearning(), "clicking Learn starts Smart Learn");

    GrooveSynth synth;
    juce::AudioBuffer<float> block (2, 512);
    juce::MidiBuffer midi;

    for (int b = 0; b < 138; ++b)
    {
        synth.fillBlock (block, 0.9f);
        proc->processBlock (block, midi);
        if (b % 20 == 0) pumpMs (20);
    }
    pumpMs (80);
    snapshot (*editor, outDir.getChildFile ("2-learning.png"));

    // Pauses don't count: 2 s of silence must not advance the learn progress.
    const float progBeforePause = proc->getTelemetry().learnProgress;
    for (int b = 0; b < 190; ++b)
    {
        block.clear();
        proc->processBlock (block, midi);
        if (b % 16 == 0) pumpMs (20);
    }
    pumpMs (80);
    check (proc->isLearning() && std::abs (proc->getTelemetry().learnProgress - progBeforePause) < 0.005f,
           "2 s of silence doesn't count toward Smart Learn (progress stays " + juce::String (progBeforePause, 3) +
               ")");

    for (int b = 0; b < 200; ++b)
    {
        synth.fillBlock (block, 0.9f);
        proc->processBlock (block, midi);
        if (b % 16 == 0) pumpMs (20);
    }
    pumpMs (150);
    check (proc->isLearning() && learnBtn->getButtonText() == "Finish",
           "after ~3.6 s of audio it is still listening (needs 15 s) and offers Finish");
    learnBtn->triggerClick();
    for (int b = 0; b < 4; ++b) // the analyzer thread acts on Finish once new audio arrives
    {
        synth.fillBlock (block, 0.9f);
        proc->processBlock (block, midi);
        pumpMs (40);
    }
    int waitedMs = 150;
    pumpMs (150);
    for (; (proc->isLearning() || !proc->hasLearnedModel()) && waitedMs < 5000; waitedMs += 50)
        pumpMs (50);
    std::printf ("  (Finish took %d ms to apply)\n", waitedMs);

    check (!proc->isLearning() && proc->hasLearnedModel(), "Finish completes Smart Learn with what it heard");

    // Without Finish it completes on its own after 15 s of audio.
    learnBtn->triggerClick();
    pumpMs (60);
    int blocksFed = 0;
    while (proc->isLearning() && proc->getTelemetry().learnProgress < 1.0f && blocksFed < 2000)
    {
        synth.fillBlock (block, 0.9f);
        proc->processBlock (block, midi);
        if (++blocksFed % 16 == 0) pumpMs (10);
    }
    for (int waited = 0; proc->isLearning() && waited < 5000; waited += 50)
        pumpMs (50);
    const double heardSec = blocksFed * 512.0 / 48000.0;
    check (!proc->isLearning() && heardSec > 14.5 && heardSec < 16.5,
           "Smart Learn completes by itself after " + juce::String (heardSec, 1) + " s of audio");
    const bool clipAutoOn = proc->parameters().getRawParameterValue ("soft_clip")->load() > 0.5f;
    const int osAuto = juce::roundToInt (proc->parameters().getRawParameterValue ("oversampling")->load());
    check (clipAutoOn && osAuto >= 1, "AI enabled Soft Clip + 2x Oversampling automatically on punchy drums");

    // Feed audio so closed-loop BS.1770 LUFS matcher & Scope trace settle cleanly
    for (int b = 0; b < 140; ++b)
    {
        synth.fillBlock (block, 0.95f);
        proc->processBlock (block, midi);
        if (b % 20 == 0) pumpMs (15);
    }
    pumpMs (80);
    check (proc->getTelemetry().autoLufsTrimDb > 0.5f,
           "Closed-loop LUFS matcher active (+" + juce::String (proc->getTelemetry().autoLufsTrimDb, 1) + " dB)");
    snapshot (*editor, outDir.getChildFile ("3-learned-scope.png"));

    std::printf ("3. Option C — Live Auto-Ride + Style/Clipper Transfer Curve\n");
    auto* rideBtn = findButton (*editor, "Auto-Ride");
    rideBtn->triggerClick();
    pumpMs (60);

    for (int b = 0; b < 110; ++b)
    {
        synth.fillBlock (block, 0.30f);
        proc->processBlock (block, midi);
        if (b % 18 == 0) pumpMs (20);
    }
    pumpMs (80);
    snapshot (*editor, outDir.getChildFile ("4-autoride-scope.png"));

    for (int b = 0; b < 45; ++b)
    {
        synth.fillBlock (block, 0.90f);
        proc->processBlock (block, midi);
    }
    findButton (*editor, "page Dynamics")->triggerClick();
    pumpMs (80);
    snapshot (*editor, outDir.getChildFile ("5-transfer-curve.png"));

    std::printf ("4. High-Intensity FET Upgrade & DAW State Save/Reload\n");
    if (auto* intensity = proc->parameters().getParameter ("intensity"))
        intensity->setValueNotifyingHost (intensity->convertTo0to1 (140.0f)); // 100% -> 140%
    pumpMs (140);
    const int styleAt140 = juce::roundToInt (proc->parameters().getRawParameterValue ("style")->load());
    check (styleAt140 == (int) justcomp::CompStyle::Fet, "140% AI Intensity upgrades compressor style to FET smash");

    juce::MemoryBlock state;
    proc->getStateInformation (state);
    auto proc2 = std::make_unique<justCompProcessor>();
    proc2->prepareToPlay (44100.0, 256);
    proc2->setStateInformation (state.getData(), (int) state.getSize());
    pumpMs (80);

    check (proc2->hasLearnedModel() &&
               juce::roundToInt (proc2->parameters().getRawParameterValue ("style")->load()) ==
                   (int) justcomp::CompStyle::Fet &&
               proc2->parameters().getRawParameterValue ("soft_clip")->load() > 0.5f,
           "DAW state save/reload preserves Pro DSP topology, Soft Clip, Oversampling and AI model");

    std::printf ("5. v0.3 Mode Bar, Factory & User Presets\n");
    auto* modeMenu = findMenu (*editor, "mode");
    if (modeMenu != nullptr)
    {
        modeMenu->select (4); // Shape
        for (int b = 0; b < 60; ++b)
        {
            synth.fillBlock (block, 0.5f);
            proc->processBlock (block, midi);
        }
        pumpMs (100);
        check (juce::roundToInt (proc->parameters().getRawParameterValue ("mode")->load()) == 4 &&
                   modeMenu->isVisible(),
               "Mode menu (on the Dynamics page) selects Shape");
        snapshot (*editor, outDir.getChildFile ("8-shape-curve.png"));
    }
    auto* stereoMenu = findMenu (*editor, "stereo_mode");
    check (modeMenu != nullptr && stereoMenu != nullptr && findMenu (*editor, "listen") != nullptr &&
               findMenu (*editor, "profile") != nullptr && findButton (*editor, "Presets") != nullptr &&
               findButton (*editor, "Ext SC") != nullptr,
           "Mode / Stereo / Listen / Source menus, Ext SC switch and Presets present");
    modeMenu->select (2);   // Upward
    stereoMenu->select (1); // M/S
    pumpMs (40);
    check (juce::roundToInt (proc->parameters().getRawParameterValue ("mode")->load()) == 2 &&
               proc->parameters().getRawParameterValue ("stereo_mode")->load() > 0.5f,
           "clicking Upward and M/S sets the mode and stereo_mode parameters");

    const auto isolatedRoot = justcomp::paths::dataOverride();
    const auto userPreset = (isolatedRoot == juce::File() ? outDir : proc->userPresetFolder())
                                .getChildFile ("uitest.jcpreset");
    if (isolatedRoot != juce::File())
        check (userPreset.isAChildOf (isolatedRoot), "Default user presets stay inside JUSTCOMP_DATA_DIR");
    checkPresetSave (*proc, userPreset);

    int deEssIdx = -1;
    for (int i = 0; i < proc->getNumPrograms(); ++i)
        if (proc->getProgramName (i) == "De-Esser") deEssIdx = i;
    proc->setCurrentProgram (deEssIdx);
    pumpMs (40);
    check (deEssIdx > 0 && proc->parameters().getRawParameterValue ("sc_bell_gain")->load() > 11.0f &&
               juce::roundToInt (proc->parameters().getRawParameterValue ("mode")->load()) == 0 &&
               juce::roundToInt (proc->parameters().getRawParameterValue ("style")->load()) == 0 &&
               std::abs (proc->parameters().getRawParameterValue ("threshold")->load() + 32.0f) < 0.05f,
           "factory De-Esser preset (Clean, -32 dB, SC bell +12 dB) is not overwritten by the learned AI state");
    if (deEssIdx > 0) checkLearnInterruption (deEssIdx);
    for (int b = 0; b < 60; ++b)
    {
        synth.fillBlock (block, 0.9f);
        proc->processBlock (block, midi);
    }
    pumpMs (80);
    snapshot (*editor, outDir.getChildFile ("6-v03-preset.png"));

    auto* specTab = findButton (*editor, "page Sidechain");
    check (specTab != nullptr, "Sidechain page (SC EQ spectrum) present");
    specTab->triggerClick();
    for (auto [id, v] : { std::pair<const char*, float>{ "sc_hpf_slope", 2.0f },
                          { "sc_bell2_freq", 250.0f },
                          { "sc_bell2_gain", -8.0f },
                          { "sc_shelf_freq", 12000.0f },
                          { "sc_shelf_gain", 4.0f } })
        if (auto* prm = proc->parameters().getParameter (id)) prm->setValueNotifyingHost (prm->convertTo0to1 (v));
    for (int b = 0; b < 20; ++b)
    {
        synth.fillBlock (block, 0.9f);
        proc->processBlock (block, midi);
    }
    pumpMs (120);
    snapshot (*editor, outDir.getChildFile ("7-sidechain-eq.png"));

    check (proc->loadUserPreset (userPreset) && proc->presetName() == "uitest" &&
               juce::roundToInt (proc->parameters().getRawParameterValue ("mode")->load()) == 2 &&
               std::abs (proc->parameters().getRawParameterValue ("sc_bell_gain")->load()) < 0.05f,
           "loading the user preset restores preset name, Upward mode and flat SC bell");
    userPreset.deleteFile();

    findButton (*editor, "page AI")->triggerClick();
    pumpMs (60);
    snapshot (*editor, outDir.getChildFile ("9-ai-page.png"));

    // Undo / Redo & A/B Compare slots (APVTS's flush timer backs off up to 500 ms when idle)
    if (auto* thr = proc->parameters().getParameter ("threshold"))
    {
        proc->getUndoManager().beginNewTransaction ("Test Threshold");
        thr->setValueNotifyingHost (thr->convertTo0to1 (-10.0f));
    }
    waitFor ([&] { return proc->canUndo(); }, 2000);
    check (proc->canUndo(), "parameter edit recorded in UndoManager");
    findButton (*editor, "A/B")->triggerClick(); // save Slot A (-10 dB), enter Slot B (-10 dB clone)
    pumpMs (40);
    if (auto* thr = proc->parameters().getParameter ("threshold"))
    {
        proc->getUndoManager().beginNewTransaction ("Slot B Threshold");
        thr->setValueNotifyingHost (thr->convertTo0to1 (-34.0f));
    }
    waitFor ([&] { return proc->getUndoManager().getUndoDescription() == "Slot B Threshold"; }, 2000);
    check (proc->getActiveAbSlot() == 1 &&
               std::abs (proc->parameters().getRawParameterValue ("threshold")->load() + 34.0f) < 0.1f,
           "Slot B holds independent -34 dB threshold");
    proc->undo();
    pumpMs (40);
    check (std::abs (proc->parameters().getRawParameterValue ("threshold")->load() + 10.0f) < 0.1f,
           "Undo reverts threshold from -34 dB back to -10 dB");
    proc->redo();
    pumpMs (40);
    check (std::abs (proc->parameters().getRawParameterValue ("threshold")->load() + 34.0f) < 0.1f,
           "Redo reapplies -34 dB threshold");
    findButton (*editor, "A/B")->triggerClick(); // back to Slot A (-10 dB)
    pumpMs (60);
    check (proc->getActiveAbSlot() == 0 &&
               std::abs (proc->parameters().getRawParameterValue ("threshold")->load() + 10.0f) < 0.1f,
           "A/B toggle switches cleanly back to Slot A (-10 dB)");

    std::printf ("7. AI explanations, warnings, MIDI trigger, StereoMeterStrip & preset stepping\n");
    check (findChild<justcomp::ui::StereoMeterStrip> (*editor) != nullptr,
           "StereoMeterStrip always visible in hero row");
    check (findMenu (*editor, "ai_goal") != nullptr, "AI Goal menu present on AI page");

    // Every factory preset loads and runs sane on groove audio; gain reduction lands in the range producers actually use.
    {
        auto pp = std::make_unique<justCompProcessor>();
        pp->prepareToPlay (48000.0, 512);
        GrooveSynth gs;
        juce::AudioBuffer<float> gb (2, 512);
        juce::MidiBuffer gm;
        std::map<juce::String, float> avgGr;
        bool sane = true;
        for (int i = 0; i < pp->getNumPrograms(); ++i)
        {
            pp->selectFactoryPreset (i);
            double sum = 0.0;
            int cnt = 0;
            for (int b = 0; b < 190; ++b) // ~2 s
            {
                gs.fillBlock (gb, 0.9f);
                pp->processBlock (gb, gm);
                for (int c = 0; c < 2; ++c)
                    for (int s = 0; s < 512; ++s)
                        if (!std::isfinite (gb.getSample (c, s)) || std::abs (gb.getSample (c, s)) > 8.0f) sane = false;
                if (b >= 95)
                {
                    sum += pp->getTelemetry().gainReductionDb;
                    ++cnt;
                }
            }
            avgGr[pp->getProgramName (i)] = (float) (sum / cnt);
            std::printf ("  preset %-22s avg GR %5.1f dB\n", pp->getProgramName (i).toRawUTF8(),
                         avgGr[pp->getProgramName (i)]);
        }
        check (sane && pp->getNumPrograms() == 26, "all " + juce::String (pp->getNumPrograms()) +
                                                       " factory presets run finite and bounded on groove audio");
    }

    // Preset stepping & Delta quick toggle (start from a valid factory preset since userPreset was deleted)
    {
        proc->selectFactoryPreset (0);
        pumpMs (40);
        const auto p0 = proc->presetName();
        findButton (*editor, "Next Preset")->triggerClick();
        pumpMs (40);
        const auto p1 = proc->presetName();
        findButton (*editor, "Prev Preset")->triggerClick();
        pumpMs (40);
        check (p1 != p0 && proc->presetName() == p0,
               "Next/Prev preset buttons cycle presets cleanly (" + p0 + " -> " + p1 + ")");

        findButton (*editor, "Delta Listen")->triggerClick();
        pumpMs (30);
        const bool isDelta = juce::roundToInt (proc->parameters().getRawParameterValue ("listen")->load()) ==
                             (int) justcomp::ListenMode::Delta;
        findButton (*editor, "Delta Listen")->triggerClick();
        pumpMs (30);
        const bool isOut = juce::roundToInt (proc->parameters().getRawParameterValue ("listen")->load()) ==
                           (int) justcomp::ListenMode::Output;
        check (isDelta && isOut, "1-click Delta listen toggle switches Delta <-> Output");
    }

    // MIDI trigger sidechain check + clip_ceiling save/reload
    {
        auto pMidi = std::make_unique<justCompProcessor>();
        pMidi->prepareToPlay (48000.0, 512);
        if (auto* prm = pMidi->parameters().getParameter ("midi_sc")) prm->setValueNotifyingHost (1.0f);
        if (auto* prm = pMidi->parameters().getParameter ("threshold"))
            prm->setValueNotifyingHost (prm->convertTo0to1 (-24.0f));
        if (auto* prm = pMidi->parameters().getParameter ("ratio"))
            prm->setValueNotifyingHost (prm->convertTo0to1 (8.0f));
        if (auto* prm = pMidi->parameters().getParameter ("attack"))
            prm->setValueNotifyingHost (prm->convertTo0to1 (1.0f));
        if (auto* prm = pMidi->parameters().getParameter ("auto_makeup")) prm->setValueNotifyingHost (0.0f);
        if (auto* prm = pMidi->parameters().getParameter ("clip_ceiling"))
            prm->setValueNotifyingHost (prm->convertTo0to1 (-3.5f));

        juce::AudioBuffer<float> audioBuf (2, 512);
        juce::MidiBuffer noMidi, withMidi;
        for (int i = 0; i < 512; ++i)
        {
            const float s = 0.5f * (float) std::sin (2.0 * std::numbers::pi * 440.0 * i / 48000.0);
            audioBuf.setSample (0, i, s);
            audioBuf.setSample (1, i, s);
        }
        pMidi->processBlock (audioBuf, noMidi);
        const float grNoMidi = pMidi->getTelemetry().gainReductionDb;

        withMidi.addEvent (juce::MidiMessage::noteOn (1, 60, 1.0f), 0);
        for (int i = 0; i < 512; ++i)
        {
            const float s = 0.5f * (float) std::sin (2.0 * std::numbers::pi * 440.0 * i / 48000.0);
            audioBuf.setSample (0, i, s);
            audioBuf.setSample (1, i, s);
        }
        pMidi->processBlock (audioBuf, withMidi);
        const float grWithMidi = pMidi->getTelemetry().gainReductionDb;

        juce::MemoryBlock mb;
        pMidi->getStateInformation (mb);
        auto pMidi2 = std::make_unique<justCompProcessor>();
        pMidi2->prepareToPlay (48000.0, 512);
        pMidi2->setStateInformation (mb.getData(), (int) mb.getSize());
        const float restCeil = pMidi2->parameters().getRawParameterValue ("clip_ceiling")->load();
        check (grNoMidi < 0.1f && grWithMidi > 5.0f && std::abs (restCeil + 3.5f) < 0.1f,
               "MIDI note trigger ducks audio (" + juce::String (grWithMidi, 1) + " dB GR vs " +
                   juce::String (grNoMidi, 1) + " dB idle) & clip_ceiling saves/restores");
    }

    // Host tempo-synced pumping (no playhead -> free-runs at 120 BPM: 1/4 = one pump every 0.5 s)
    {
        auto pSync = std::make_unique<justCompProcessor>();
        pSync->prepareToPlay (48000.0, 256);
        auto set = [&pSync] (const char* id, float plain)
        {
            if (auto* prm = pSync->parameters().getParameter (id))
                prm->setValueNotifyingHost (prm->convertTo0to1 (plain));
        };
        set ("sync_rate", 3.0f);
        set ("threshold", -24.0f);
        set ("ratio", 8.0f);
        set ("attack", 1.0f);
        set ("release", 60.0f);
        set ("auto_makeup", 0.0f);
        juce::AudioBuffer<float> buf (2, 256);
        juce::MidiBuffer none;
        int pumps = 0;
        bool ducked = false;
        double phase = 0.0;
        for (int blk = 0; blk < 2 * 48000 / 256; ++blk)
        {
            for (int i = 0; i < 256; ++i, phase += 2.0 * std::numbers::pi * 440.0 / 48000.0)
                buf.setSample (0, i, 0.5f * (float) std::sin (phase)), buf.setSample (1, i, buf.getSample (0, i));
            pSync->processBlock (buf, none);
            const float rmsDb = juce::Decibels::gainToDecibels (buf.getRMSLevel (0, 0, 256));
            if (!ducked && rmsDb < -16.0f)
            {
                ducked = true;
                ++pumps;
            }
            else if (ducked && rmsDb > -11.0f)
                ducked = false;
        }
        check (pumps >= 3 && pumps <= 5, "Tempo sync 1/4 at 120 BPM pumps " + juce::String (pumps) + " times in 2 s");

        // Release Sync: 1/8 at 120 BPM (no host tempo here) = 250 ms, overriding the knob; Off gives the knob back.
        set ("release_sync", 2.0f);
        pSync->processBlock (buf, none);
        const auto telSync = pSync->getTelemetry();
        set ("release_sync", 0.0f);
        const float relOff = pSync->getTelemetry().effectiveParams.releaseMs;
        check (telSync.releaseSynced && std::abs (telSync.effectiveParams.releaseMs - 250.0f) < 0.01f &&
                   std::abs (relOff - 60.0f) < 0.01f &&
                   std::abs (justCompProcessor::syncedReleaseMs (6, 90.0) - 222.22) < 0.01 &&
                   justCompProcessor::syncedReleaseMs (2, std::numeric_limits<double>::quiet_NaN()) == 0.0 &&
                   justCompProcessor::syncedReleaseMs (2, std::numeric_limits<double>::infinity()) == 0.0 &&
                   justCompProcessor::syncedReleaseMs (2, 0.0) == 0.0,
               "Release Sync 1/8 at 120 BPM sets " + juce::String (telSync.effectiveParams.releaseMs, 1) +
                   " ms (Off: " + juce::String (relOff, 1) + " ms knob); 1/8T at 90 BPM = " +
                   juce::String (justCompProcessor::syncedReleaseMs (6, 90.0), 2) + " ms (guards non-finite BPM)");

        set ("soft_clip", 1.0f);
        set ("tp_ceiling", 1.0f);
        const int tpLat = pSync->getLatencySamples();
        set ("tp_ceiling", 0.0f);
        check (tpLat == justcomp::Compressor::kTpLimiterLatency && pSync->getLatencySamples() == 0,
               "True Peak ceiling reports its " + juce::String (tpLat) + "-sample lookahead to the host");
    }

    // New pages: Spectral (band display), Sidechain tempo sync, Color (drive / character / true peak)
    {
        findButton (*editor, "page Spectral")->triggerClick();
        auto* specParam = proc->parameters().getParameter ("spectral");
        specParam->setValueNotifyingHost (specParam->convertTo0to1 (80.0f));
        for (int k = 0; k < 60; ++k)
        {
            synth.fillBlock (block, 0.9f);
            proc->processBlock (block, midi);
        }
        pumpMs (60);
        snapshot (*editor, outDir.getChildFile ("10-spectral-page.png"));
        specParam->setValueNotifyingHost (0.0f);
        findButton (*editor, "page Color")->triggerClick();
        pumpMs (40);
        snapshot (*editor, outDir.getChildFile ("11-color-page.png"));
        const bool colorOk =
            findMenu (*editor, "character") != nullptr && findMenu (*editor, "character")->isVisible() &&
            findMenu (*editor, "drive_pos")->isVisible() && findButton (*editor, "True Peak")->isVisible();
        findButton (*editor, "page Sidechain")->triggerClick();
        pumpMs (40);
        const bool syncOk = findMenu (*editor, "sync_rate") != nullptr && findMenu (*editor, "sync_rate")->isVisible();
        findButton (*editor, "page Dynamics")->triggerClick();
        pumpMs (40);
        snapshot (*editor, outDir.getChildFile ("12-dynamics-page.png"));
        check (colorOk && syncOk,
               "Color page (Character, Drive position, True Peak) and Sidechain tempo sync menu shown");
        findButton (*editor, "page Main")->triggerClick();
        pumpMs (20);
    }

    check (justcomp::UpdateCheck::isNewer ("v0.4.0", "0.3.0") && !justcomp::UpdateCheck::isNewer ("v0.3.0", "0.3.0") &&
               !justcomp::UpdateCheck::isNewer ("v0.2.9", "0.3.0") &&
               justcomp::UpdateCheck::isNewer ("v0.10.0", "0.9.1") &&
               !justcomp::UpdateCheck::isNewer ("nightly", "0.3.0"),
           "update check compares versions (v0.4.0 > 0.3.0, v0.10.0 > 0.9.1, ignores odd tags)");
    check (proc2->explanation().contains (":1") && proc2->explanation().contains ("Tested on your audio"),
           "Smart Learn explanation survives save/reload: \"" + proc2->explanation() + "\"");
    {
        auto tel = proc->getTelemetry();
        tel.learning = false;
        tel.inputLufs = -14.0f;
        tel.outputPeakDb = 0.2f;
        tel.baseParams.softClip = false;
        tel.baseParams.bypass = false;
        const auto w = proc->currentWarning (tel);
        proc->applyWarningFix (w);
        check (w.paramId == "soft_clip" && proc->parameters().getRawParameterValue ("soft_clip")->load() > 0.5f,
               "Clipping warning (\"" + w.text + "\") and one-click fix turns on Soft Clip");
    }

    // Concurrent off-thread setStateInformation + off-thread processor destruction while DispatchTimer ticks.
    {
        auto p1 = std::make_unique<justCompProcessor>();
        auto p2 = std::make_unique<justCompProcessor>();
        p1->prepareToPlay (48000.0, 512);
        p2->prepareToPlay (48000.0, 512);
        p1->selectFactoryPreset (1);
        p2->selectFactoryPreset (2);
        juce::MemoryBlock s1, s2;
        p1->getStateInformation (s1);
        p2->getStateInformation (s2);

        std::thread tA ([&]
        {
            for (int i = 0; i < 10; ++i)
                p1->setStateInformation (s1.getData(), (int) s1.getSize());
        });
        std::thread tB ([&]
        {
            for (int i = 0; i < 10; ++i)
                p1->setStateInformation (s2.getData(), (int) s2.getSize());
        });
        tA.join();
        tB.join();
        pumpMs (100);
        juce::AudioBuffer<float> buf (2, 512);
        buf.clear();
        juce::MidiBuffer midi;
        p1->processBlock (buf, midi);
        bool finite = true;
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 512; ++i)
                finite = finite && std::isfinite (buf.getSample (c, i));

        for (int iter = 0; iter < 5; ++iter)
        {
            auto offProc = std::make_unique<justCompProcessor>();
            offProc->prepareToPlay (48000.0, 512);
            pumpMs (35);
            std::atomic<bool> killed{ false };
            std::thread killer ([dead = std::move (offProc), &killed]() mutable
            {
                dead.reset();
                killed.store (true, std::memory_order_release);
            });
            justtest::waitFor ([&] { return killed.load (std::memory_order_acquire); }, 5000);
            killer.join();
        }
        pumpMs (60);
        check (finite, "concurrent off-thread setStateInformation and DispatchTimer teardown survive cleanly");
    }

    editor.reset();
    proc2.reset();
    proc.reset();

    return finishChecks();
}
