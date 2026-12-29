#pragma once
#include "Compressor.h"
#include <cmath>

namespace justcomp::compressor_math
{
inline float dbToLin (float db) { return std::pow (10.0f, db * 0.05f); }

// 16 half-octave spectral bands: band 0 = 80 Hz LS/LP, bands 1..14 = symmetric bells/BP, band 15 = 9.62 kHz HS/HP.
inline constexpr std::array<double, Compressor::kSpectralBands> kSpecCenters{
    80.0, 95.0, 133.0, 187.0, 264.0, 372.0, 523.0, 737.0, 1038.0, 1462.0, 2059.0, 2900.0, 4085.0, 5754.0, 8105.0, 9620.0
};
inline constexpr double kSpecBellQ = 2.871;            // exact 1/2-octave Q = sqrt(sqrt(2)) / (sqrt(2) - 1)
inline constexpr double kSpecBellK = 1.0 / kSpecBellQ; // ~0.34831
} // namespace justcomp::compressor_math
