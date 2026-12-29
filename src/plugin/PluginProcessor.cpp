#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <algorithm>
#include <cmath>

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

void justCompProcessor::startUpdateCheck() { updates->start(); }

juce::String justCompProcessor::newerVersion() const { return updates->newerVersion(); }

juce::AudioProcessorEditor* justCompProcessor::createEditor() { return new justCompEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new justCompProcessor(); }
