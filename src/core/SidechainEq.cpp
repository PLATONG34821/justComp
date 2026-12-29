#include "Compressor.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace justcomp
{
namespace
{
enum class ScFilter
{
    HighPass,
    LowPass,
    Bell,
    HighShelf
};

/** 64-bit Cytomic TPT SVF coefficient designer (matched Nyquist behavior without frequency cramping). */
template <typename Coeffs>
Coeffs designScSvf (ScFilter type, double hz, double q, double gainDb, double rate)
{
    const double fc = std::min (hz, 0.49 * rate);
    double g = std::tan (std::numbers::pi * fc / rate);
    double k = 1.0 / q;
    double m0 = 1.0, m1 = 0.0, m2 = 0.0;

    if (type == ScFilter::HighPass)
    {
        m0 = 1.0;
        m1 = -k;
        m2 = -1.0;
    }
    else if (type == ScFilter::LowPass)
    {
        m0 = 0.0;
        m1 = 0.0;
        m2 = 1.0;
    }
    else if (type == ScFilter::Bell)
    {
        const double A = std::pow (10.0, gainDb / 40.0);
        k = 1.0 / (q * A);
        m0 = 1.0;
        m1 = k * (A * A - 1.0);
        m2 = 0.0;
    }
    else // HighShelf
    {
        const double A = std::pow (10.0, gainDb / 40.0);
        g = g * std::sqrt (A);
        m0 = A * A;
        m1 = k * A * (1.0 - A);
        m2 = 1.0 - A * A;
    }

    const double a1 = 1.0 / (1.0 + g * (g + k));
    const double a2 = g * a1;
    const double a3 = g * a2;
    return { g, k, a1, a2, a3, m0, m1, m2 };
}

constexpr double kScPassQ = 0.70710678118654752; // Butterworth 2nd order

template <typename Coeffs>
double svfMagDb (const Coeffs& c, double hz, double rate)
{
    const double w = std::tan (std::numbers::pi * std::min (hz, 0.499 * rate) / rate);
    const double u = w / std::max (c.g, 1.0e-9);
    const double u2 = u * u;
    const double nr = c.m0 * (1.0 - u2) + c.m2;
    const double ni = (c.m0 * c.k + c.m1) * u;
    const double dr = 1.0 - u2;
    const double di = c.k * u;
    return 10.0 * std::log10 (std::max (1.0e-30, (nr * nr + ni * ni) / (dr * dr + di * di)));
}
} // namespace

int Compressor::designSidechain (const CompParams& p, double rate, std::array<SvfCoeffs, kMaxScSections>& out)
{
    int n = 0;
    // Butterworth cascade of `order` (2, 4, 8): section k gets Q = 1 / (2 cos((2k - 1) pi / (2 order))).
    auto addPass = [&] (ScFilter type, float hz, int slope)
    {
        const int order = 2 << std::clamp (slope, 0, 2);
        for (int k = 1; k <= order / 2; ++k)
            out[(size_t) n++] = designScSvf<SvfCoeffs> (
                type, hz, 1.0 / (2.0 * std::cos ((2 * k - 1) * std::numbers::pi / (2.0 * order))), 0.0, rate);
    };
    if (p.scHpfHz > 20.5f) addPass (ScFilter::HighPass, p.scHpfHz, p.scHpfSlope);
    if (p.scLpfHz < 19500.0f && p.scLpfHz < 0.48 * rate) addPass (ScFilter::LowPass, p.scLpfHz, p.scLpfSlope);
    if (std::fabs (p.scBellDb) > 0.05f)
        out[(size_t) n++] = designScSvf<SvfCoeffs> (ScFilter::Bell, p.scBellHz, p.scBellQ, p.scBellDb, rate);
    if (std::fabs (p.scBell2Db) > 0.05f)
        out[(size_t) n++] = designScSvf<SvfCoeffs> (ScFilter::Bell, p.scBell2Hz, p.scBell2Q, p.scBell2Db, rate);
    if (std::fabs (p.scShelfDb) > 0.05f)
        out[(size_t) n++] = designScSvf<SvfCoeffs> (ScFilter::HighShelf, p.scShelfHz, kScPassQ, p.scShelfDb, rate);
    return n;
}

bool Compressor::scEqNeedsUpdate (double rate) const
{
    const auto& a = target;
    const auto& b = scDesigned;
    const auto hzTol = juce::relativeTolerance (0.001f);
    return std::fabs (rate - lastScRate) > 1.0 || !juce::approximatelyEqual (a.scHpfHz, b.scHpfHz, hzTol) ||
           !juce::approximatelyEqual (a.scLpfHz, b.scLpfHz, hzTol) || a.scHpfSlope != b.scHpfSlope ||
           a.scLpfSlope != b.scLpfSlope || !juce::approximatelyEqual (a.scBellHz, b.scBellHz, hzTol) ||
           !juce::isWithin (a.scBellDb, b.scBellDb, 0.02f) || !juce::isWithin (a.scBellQ, b.scBellQ, 0.005f) ||
           !juce::approximatelyEqual (a.scBell2Hz, b.scBell2Hz, hzTol) ||
           !juce::isWithin (a.scBell2Db, b.scBell2Db, 0.02f) || !juce::isWithin (a.scBell2Q, b.scBell2Q, 0.005f) ||
           !juce::approximatelyEqual (a.scShelfHz, b.scShelfHz, hzTol) ||
           !juce::isWithin (a.scShelfDb, b.scShelfDb, 0.02f);
}

void Compressor::updateSidechainFilters (double effectiveSr)
{
    std::array<SvfCoeffs, kMaxScSections> coeffs;
    const int n = designSidechain (target, effectiveSr, coeffs);

    const bool oldLpfActive = scDesigned.scLpfHz < 19500.0f && scDesigned.scLpfHz < 0.48 * lastScRate;
    const bool newLpfActive = target.scLpfHz < 19500.0f && target.scLpfHz < 0.48 * effectiveSr;
    const bool layoutChanged = n != scSections || target.scHpfSlope != scDesigned.scHpfSlope ||
                               target.scLpfSlope != scDesigned.scLpfSlope ||
                               (scDesigned.scHpfHz > 20.5f) != (target.scHpfHz > 20.5f) ||
                               oldLpfActive != newLpfActive ||
                               (std::fabs (scDesigned.scBellDb) > 0.05f) != (std::fabs (target.scBellDb) > 0.05f) ||
                               (std::fabs (scDesigned.scBell2Db) > 0.05f) != (std::fabs (target.scBell2Db) > 0.05f) ||
                               (std::fabs (scDesigned.scShelfDb) > 0.05f) != (std::fabs (target.scShelfDb) > 0.05f);
    for (int i = 0; i < n; ++i)
    {
        scSecL[(size_t) i].c = coeffs[(size_t) i];
        scSecR[(size_t) i].c = coeffs[(size_t) i];
        if (layoutChanged)
        {
            scSecL[(size_t) i].reset();
            scSecR[(size_t) i].reset();
        }
        for (auto& sc : surround)
        {
            sc.scSec[(size_t) i].c = coeffs[(size_t) i];
            if (layoutChanged) sc.scSec[(size_t) i].reset();
        }
    }
    scSections = n;
    scDesigned = target;
    lastScRate = effectiveSr;
    surScRate = effectiveSr;

    // The same EQ at the base rate keys the 16-band spectral ducking detector (which runs before oversampling).
    const int nBase = std::fabs (effectiveSr - sr) < 1.0 ? n : designSidechain (target, sr, specScCoeffs);
    if (std::fabs (effectiveSr - sr) < 1.0) specScCoeffs = coeffs;
    const bool baseLayoutChanged = layoutChanged || nBase != specScSections || std::fabs (specScRate - sr) > 1.0;
    for (int i = 0; i < nBase; ++i)
    {
        for (auto* f : { &specScSecL[(size_t) i], &specScSecR[(size_t) i] })
        {
            f->c = specScCoeffs[(size_t) i];
            if (baseLayoutChanged) f->reset();
        }
        for (auto& sc : surround)
        {
            sc.specScSec[(size_t) i].c = specScCoeffs[(size_t) i];
            if (baseLayoutChanged) sc.specScSec[(size_t) i].reset();
        }
    }
    specScSections = nBase;
    specScRate = sr;
}

Compressor::SidechainCurve Compressor::buildSidechainCurve (const CompParams& p, double sampleRate)
{
    SidechainCurve curve;
    curve.sampleRate = std::isfinite (sampleRate) ? std::clamp (sampleRate, 8000.0, 768000.0) : 48000.0;
    std::array<SvfCoeffs, kMaxScSections> coeffs;
    curve.count = designSidechain (p, curve.sampleRate, coeffs);
    for (int i = 0; i < curve.count; ++i)
        curve.sections[(size_t) i] = { coeffs[(size_t) i].g, coeffs[(size_t) i].k, coeffs[(size_t) i].m0,
                                       coeffs[(size_t) i].m1, coeffs[(size_t) i].m2 };
    return curve;
}

float Compressor::SidechainCurve::responseDb (double freqHz) const noexcept
{
    double db = 0.0;
    for (int i = 0; i < count; ++i)
        db += svfMagDb (sections[(size_t) i], freqHz, sampleRate);
    return (float) db;
}

float Compressor::sidechainResponseDb (const CompParams& p, double freqHz, double sampleRate)
{
    return buildSidechainCurve (p, sampleRate).responseDb (freqHz);
}
} // namespace justcomp
