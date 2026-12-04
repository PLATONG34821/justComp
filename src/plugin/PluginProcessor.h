#pragma once

#include "../core/AiEngine.h"
#include "../core/Analyzer.h"
#include "../core/Compressor.h"
#include "../io/UpdateCheck.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

class justCompProcessor final : public juce::AudioProcessor,
                                public juce::ChangeBroadcaster,
                                private juce::AudioProcessorValueTreeState::Listener,
                                private juce::Thread
{
public:
    static constexpr int kScopePoints = 300;
    static constexpr int kLearnFramesNeeded = 1500; // 15 s of active (> -58 dBFS) audio; silence doesn't count
    static constexpr int kLearnFramesMin = 300;     // Finish is allowed after 3 s
    static constexpr int kScHistory = 4096;         // mono detector-input history for the SC EQ spectrum

    struct ScopePoint
    {
        float inputDb = -100.0f;
        float outputDb = -100.0f;
        float grDb = 0.0f;
        float grDbR = 0.0f;
    };

    struct Telemetry
    {
        float inputPeakDb = -100.0f;
        float outputPeakDb = -100.0f;
        float inputPeakDbL = -100.0f;
        float inputPeakDbR = -100.0f;
        float outputPeakDbL = -100.0f;
        float outputPeakDbR = -100.0f;
        float outputTruePeakDb = -100.0f;
        float detectorDb = -100.0f;
        float gainReductionDb = 0.0f; // amount (>= 0); gainIsBoost says whether it is a lift
        float gainReductionDbL = 0.0f;
        float gainReductionDbR = 0.0f;
        bool gainIsBoost = false;
        float autoLufsTrimDb = 0.0f;
        float inputLufs = -70.0f;
        float outputLufs = -70.0f;
        float outputLufsEst = -70.0f;
        float crestDb = 0.0f;
        float subRatio = 0.0f; // share of energy below 120 Hz over the last 2 s
        int latencySamples = 0;
        double sampleRate = 48000.0;
        bool sidechainBusConnected = false;

        justcomp::SourceProfile detectedProfile = justcomp::SourceProfile::Auto;
        float detectedConfidence = 0.0f;

        bool learning = false;
        bool waitingForAudio = false;
        float learnProgress = 0.0f;

        std::array<float, 16> spectralCutsDb{}; // live dynamic cut of each spectral band (dB)
        bool tempoSync = false;
        bool releaseSynced = false; // Release Sync is setting the release from the host tempo

        justcomp::AutoRideOffsets ride{};
        justcomp::CompParams baseParams{};
        justcomp::CompParams effectiveParams{};
    };

    justCompProcessor();
    ~justCompProcessor() override;

    juce::AudioProcessorValueTreeState& parameters() { return apvts; }
    const juce::AudioProcessorValueTreeState& parameters() const { return apvts; }
    juce::UndoManager& getUndoManager() { return undoManager; }

    // ---- Undo / Redo & A/B Compare (message thread)
    bool canUndo() const { return undoManager.canUndo(); }
    bool canRedo() const { return undoManager.canRedo(); }
    void undo();
    void redo();
    int getActiveAbSlot() const { return activeAbSlot; }
    void toggleAbSlot();
    void copyAbSlot();

    // ---- AI controls (message thread)
    void startLearn();
    void cancelLearn();
    /** Stop listening early and use what was heard (needs kLearnFramesMin). */
    void finishLearn();
    bool canFinishLearn() const
    {
        return learnProgressState.load (std::memory_order_acquire) * kLearnFramesNeeded >= kLearnFramesMin;
    }
    bool isLearning() const
    {
        return learningState.load (std::memory_order_acquire) || learnApplying.load (std::memory_order_acquire);
    }
    bool hasLearnedModel() const { return hasLearned.load (std::memory_order_relaxed); }
    juce::String statusLine() const;
    juce::String explanation() const;

    /** Reference matching: sets the threshold so the learned audio, compressed, has the reference's
        crest factor. `matchReferenceAsync` runs file decoding + DSP search off the message thread. */
    juce::String matchReference (const juce::File& referenceAudio);
    void matchReferenceAsync (const juce::File& referenceAudio, std::function<void (juce::String)> onDone);

    void startUpdateCheck();
    juce::String newerVersion() const;

    /** One problem worth fixing right now, with a one-click fix (message thread). */
    struct Warning
    {
        juce::String text;
        juce::String paramId;
        float fixValue = 0.0f;
    };
    Warning currentWarning (const Telemetry&);
    void applyWarningFix (const Warning&);

    Telemetry getTelemetry() const;
    void copyScopeHistory (std::array<ScopePoint, kScopePoints>& dest) const;
    void copySidechainHistory (std::array<float, kScHistory>& dest) const;

    // ---- AudioProcessor
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    using juce::AudioProcessor::processBlock;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    // Factory presets are exposed as host programs; program 0 is "Init".
    int getNumPrograms() override;
    int getCurrentProgram() override { return currentProgram; }
    void setCurrentProgram (int index) override;
    void selectFactoryPreset (int index);
    const juce::String getProgramName (int index) override;
    static juce::String presetCategory (int index);
    void stepPreset (int delta);
    void changeProgramName (int, const juce::String&) override {}

    // User presets (.jcpreset XML files in userPresetFolder())
    static juce::File userPresetFolder();
    bool saveUserPreset (const juce::File& file);
    bool loadUserPreset (const juce::File& file);
    juce::String presetName() const
    {
        const juce::ScopedLock sl (stateLock);
        return currentPresetName;
    }

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    /** Release time (ms) of a Release Sync division (0 = Off) at `bpm`, clamped to the release range; 0 when off. */
    static double syncedReleaseMs (int division, double bpm);

private:
    void run() override;
    void handleDispatchTick();
    void invalidateLearn();
    void parameterChanged (const juce::String& parameterID, float newValue) override;
    void applyIntensityUpdate (std::uint64_t generation);
    void syncCurrentProgramFromPresetName();
    justcomp::CompParams readBaseParams() const;
    bool applyReleaseSync (justcomp::CompParams& p, double bpm) const;
    void applyCompParamsToHost (const justcomp::CompParams& p, std::optional<std::uint64_t> generation = {},
                                bool resetNeutral = false, bool smartDucking = false);
    void setParameterWithGesture (juce::RangedAudioParameter& param, float normalized);
    /** Saved with every session and preset ("stateVersion"); raise it, and migrate in applyStateXml, when the
        meaning of a saved property changes. Sessions saved before it existed have none (read as 0). */
    static constexpr int kStateVersion = 1;
    juce::ValueTree createStateTree();
    std::unique_ptr<juce::XmlElement> createStateXml();
    void applyStateXml (const juce::XmlElement& xml, bool snapDsp);
    void restoreLearnedFromTree (const juce::ValueTree& tree, bool keepLearnAudio);
    int currentProgram = 0;
    int activeAbSlot = 0;
    std::array<juce::ValueTree, 2> abSlots{};

    juce::UndoManager undoManager{ 30000, 30 };
    juce::AudioProcessorValueTreeState apvts;

    // Raw atomic parameter pointers (real-time safe)
    std::atomic<float>* pThreshold = nullptr;
    std::atomic<float>* pRatio = nullptr;
    std::atomic<float>* pAttack = nullptr;
    std::atomic<float>* pRelease = nullptr;
    std::atomic<float>* pKnee = nullptr;
    std::atomic<float>* pScHpf = nullptr;
    std::atomic<float>* pInputGain = nullptr;
    std::atomic<float>* pMakeup = nullptr;
    std::atomic<float>* pOutputGain = nullptr;
    std::atomic<float>* pMix = nullptr;
    std::atomic<float>* pBypass = nullptr;
    std::atomic<float>* pProfile = nullptr;
    std::atomic<float>* pAutoRide = nullptr;
    std::atomic<float>* pIntensity = nullptr;
    std::atomic<float>* pAutoMakeup = nullptr;

    // v0.2 Pro DSP atomic parameter pointers
    std::atomic<float>* pStyle = nullptr;
    std::atomic<float>* pLookahead = nullptr;
    std::atomic<float>* pStereoLink = nullptr;
    std::atomic<float>* pOversampling = nullptr;
    std::atomic<float>* pSoftClip = nullptr;
    std::atomic<float>* pClipCeiling = nullptr;
    std::atomic<float>* pExtSc = nullptr;
    std::atomic<float>* pMidiSc = nullptr;
    std::atomic<float>* pAiGoal = nullptr;

    // v0.3 detector & monitoring
    std::atomic<float>* pMode = nullptr;
    std::atomic<float>* pHold = nullptr;
    std::atomic<float>* pRange = nullptr;
    std::atomic<float>* pFloor = nullptr;
    std::atomic<float>* pRmsMix = nullptr;
    std::atomic<float>* pRmsLength = nullptr;
    std::atomic<float>* pScGain = nullptr;
    std::atomic<float>* pScHpfSlope = nullptr;
    std::atomic<float>* pScLpfSlope = nullptr;
    std::atomic<float>* pScBellQ = nullptr;
    std::atomic<float>* pScBell2Hz = nullptr;
    std::atomic<float>* pScBell2Db = nullptr;
    std::atomic<float>* pScBell2Q = nullptr;
    std::atomic<float>* pScShelfHz = nullptr;
    std::atomic<float>* pScShelfDb = nullptr;
    std::atomic<float>* pScLpf = nullptr;
    std::atomic<float>* pScBellHz = nullptr;
    std::atomic<float>* pScBellDb = nullptr;
    std::atomic<float>* pStereoMode = nullptr;
    std::atomic<float>* pListen = nullptr;
    std::atomic<float>* pAutoRelease = nullptr;
    std::atomic<float>* pFeedback = nullptr;
    std::atomic<float>* pSpectral = nullptr;
    std::atomic<float>* pOsPhase = nullptr;
    std::atomic<float>* pDrive = nullptr;
    std::atomic<float>* pCharacter = nullptr;
    std::atomic<float>* pDrivePos = nullptr;
    std::atomic<float>* pTpCeiling = nullptr;
    std::atomic<float>* pSpecLow = nullptr;
    std::atomic<float>* pSpecHigh = nullptr;
    std::atomic<float>* pSpecTilt = nullptr;
    std::atomic<float>* pSpecSelect = nullptr;
    std::atomic<float>* pSyncRate = nullptr;
    std::atomic<float>* pSyncPhase = nullptr;
    std::atomic<float>* pReleaseSync = nullptr;
    std::atomic<float>* pPeakRelease = nullptr;
    std::atomic<float>* pRmsRelease = nullptr;
    std::atomic<float>* pCrest = nullptr;

    // Real-time DSP (audio thread only)
    justcomp::Compressor compressor;
    std::atomic<int> reportedLatency{ 0 };
    std::atomic<bool> snapDspRequested{ false };
    std::atomic<bool> scBusAvailable{ false };

    // Lock-free SPSC audio FIFO -> analyzer thread
    static constexpr int kFifoCapacity = 65536;
    juce::AbstractFifo audioFifo{ kFifoCapacity };
    std::vector<float> fifoL, fifoR;
    std::atomic<std::uint64_t> fifoWritePosition{ 0 };
    std::atomic<double> currentSampleRate{ 48000.0 };
    std::atomic<bool> analyzerNeedsPrepare{ true };

    // Analyzer & AI state (owned by background thread, published via atomics)
    justcomp::FeatureAnalyzerCore analyzer{ 0 };
    justcomp::AiEngine aiEngine;
    // Protects session transitions and parameter writes. Host callbacks always run outside this lock.
    juce::CriticalSection learnLock;
    std::atomic<std::uint64_t> learnGeneration{ 0 };
    std::atomic<std::uint64_t> learnStartPosition{ 0 };
    std::atomic<juce::RangedAudioParameter*> activeLearnGesture{ nullptr };
    std::atomic<bool> learnFinishRequested{ false };
    std::atomic<bool> learningState{ false };
    std::atomic<bool> learnApplying{ false };
    std::atomic<bool> waitingAudioState{ false };
    std::atomic<float> learnProgressState{ 0.0f };

    // Live Auto-Ride atomic offsets
    std::atomic<float> rideThreshDelta{ 0.0f };
    std::atomic<float> rideAttackScale{ 1.0f };
    std::atomic<float> rideReleaseScale{ 1.0f };
    std::atomic<float> rideScHpfDelta{ 0.0f };
    std::atomic<float> rideMakeupDelta{ 0.0f };
    std::atomic<float> rideRatioScale{ 1.0f };
    std::atomic<bool> rideActive{ false };

    // Metering atomics
    std::atomic<float> meterInPeakDb{ -100.0f };
    std::atomic<float> meterOutPeakDb{ -100.0f };
    std::atomic<float> meterInPeakDbL{ -100.0f };
    std::atomic<float> meterInPeakDbR{ -100.0f };
    std::atomic<float> meterOutPeakDbL{ -100.0f };
    std::atomic<float> meterOutPeakDbR{ -100.0f };
    std::atomic<float> meterOutTruePeakDb{ -100.0f };
    std::atomic<float> meterOutLufs{ -70.0f };
    std::atomic<float> meterDetectorDb{ -100.0f };
    std::atomic<float> meterGrDb{ 0.0f };
    std::atomic<float> meterGrDbL{ 0.0f };
    std::atomic<float> meterGrDbR{ 0.0f };
    std::atomic<bool> meterGrBoost{ false };
    std::atomic<float> meterAutoLufsTrimDb{ 0.0f };
    std::atomic<float> meterInLufs{ -70.0f };
    std::atomic<float> meterCrestDb{ 0.0f };
    std::atomic<float> meterSubRatio{ 0.0f };
    std::atomic<int> meterDetectedProfile{ 0 };
    std::atomic<float> meterDetectedConf{ 0.0f };
    std::array<std::atomic<float>, 16> meterSpecCutDb{};

    // MIDI note trigger buffer (audio thread only, pre-allocated in prepareToPlay)
    std::vector<float> midiTrigBuf;
    int midiHeldNotes = 0;
    int midiTrigHoldSamples = 0;
    float midiTrigVel = 0.0f;
    double syncFreePpq = 0.0;             // tempo-sync beat position while the host is stopped
    std::atomic<double> hostBpm{ 120.0 }; // last host tempo seen by processBlock
    int lfeChannel = -1;                  // LFE index in the main bus (surround), cached in prepareToPlay

    // Scope ring buffer (~60 Hz columns written from audio thread via atomic fields)
    struct AtomicScopePoint
    {
        std::atomic<float> inputDb{ -100.0f };
        std::atomic<float> outputDb{ -100.0f };
        std::atomic<float> grDb{ 0.0f };
        std::atomic<float> grDbR{ 0.0f };
    };
    std::array<AtomicScopePoint, kScopePoints> scopeRing{};
    std::atomic<int> scopeWriteIdx{ 0 };

    // Detector input history (pre sidechain EQ, mono) for the spectrum view; relaxed atomics, display only
    std::array<std::atomic<float>, kScHistory> scRing{};
    std::atomic<int> scRingWrite{ 0 };
    int scopeSampleAccum = 0;
    float scopeChunkInDb = -100.0f, scopeChunkOutDb = -100.0f, scopeChunkGrDb = 0.0f, scopeChunkGrDbR = 0.0f;

    // Learned base prediction (guarded by stateLock)
    mutable juce::CriticalSection stateLock;
    justcomp::AiPrediction learnedPrediction{};
    std::atomic<bool> hasLearned{ false };
    juce::String lastSummary, lastExplanation;
    // Up to 15 s of the audio committed with the learned prediction.
    std::vector<float> learnAudioL, learnAudioR;
    double learnAudioRate = 48000.0;
    // Warning hysteresis (message thread)
    float warnGrAvg = 0.0f, warnGrMin = 0.0f, warnGrMax = 0.0f;
    int warnHoldTicks = 0;
    Warning heldWarning;
    juce::String currentPresetName{ "Init" };
    std::atomic<int> suppressIntensityCallback{ 0 };
    struct CallbackGuard
    {
        std::mutex mutex;
        bool alive = true;
    };
    struct DispatchTimer final : private juce::Timer
    {
        DispatchTimer (std::shared_ptr<CallbackGuard> g, std::function<void()> onTick)
            : guard (std::move (g)), tick (std::move (onTick))
        {
            startTimer (15);
        }
        ~DispatchTimer() override { stopTimer(); }
        void timerCallback() override
        {
            const std::lock_guard<std::mutex> lock (guard->mutex);
            if (!guard->alive)
            {
                stopTimer();
                return;
            }
            tick();
        }
        std::shared_ptr<CallbackGuard> guard;
        std::function<void()> tick;
    };
    std::shared_ptr<CallbackGuard> callbackGuard = std::make_shared<CallbackGuard>();
    std::unique_ptr<DispatchTimer> dispatchTimer;
    std::atomic<bool> learnThreadCancel{ false };
    std::atomic<bool> refMatchCancel{ false };
    std::atomic<std::uint64_t> refMatchGeneration{ 0 };
    std::thread refMatchThread;
    std::atomic<std::uint64_t> stateGeneration{ 0 };
    std::atomic<bool> latencyDirty{ false };
    std::atomic<bool> aiIntensityDirty{ false };
    juce::SharedResourcePointer<justcomp::UpdateCheck> updates;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (justCompProcessor)
};
