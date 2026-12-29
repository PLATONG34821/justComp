// justcomp_selftest: deterministic verification of v0.2 Pro DSP + AI features:
// - Gain computer & Clean/VCA/Opto/FET character topologies
// - Linear-phase 2x/4x halfband oversampling (exact integer latency + >75 dB SNR) & soft clipper
// - True PDC lookahead, Dual-Mono vs Stereo Link, External Sidechain & Smart Ducking
// - Closed-loop real-time BS.1770-4 LUFS loudness matcher
// - Option A (Smart Learn 8-target neural predictor) & Option C (Live Auto-Ride)
#include "../src/core/Analyzer.h"
#include "AnalyzerChecks.h"
#include "selftest/Checks.h"

using namespace justcomp::tests;

int main()
{
    checkAnalyzerRecovery<justcomp::FeatureAnalyzer>();
    testGainAndTopologies();
    testOversamplingAndSidechain();
    testSmartLearn();
    testAutoRide();
    testModesAndListen();
    testAuditFixes();
    testAnalogModels();
    testCpuBenchmark();
    testAuditRegressions();
    testExtraRegressions();
    return finishChecks();
}
