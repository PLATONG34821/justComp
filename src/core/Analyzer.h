#pragma once
#include "FeatureAnalyzer.h"

#include <array>
#include <cstddef>
#include <vector>

namespace justcomp
{


class FeatureAnalyzer : public FeatureAnalyzerCore
{
public:
    static constexpr std::size_t kMaxLearnFrames = 1500;
    FeatureAnalyzer() : FeatureAnalyzerCore (kMaxLearnFrames) {}
};
} // namespace justcomp
