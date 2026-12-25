#pragma once

#include "ModelWeights.h"
#include <RTNeural/config.h>
#include <RTNeural/dense/dense_eigen.h>
#include <cmath>

namespace justcomp
{
class SmartLearnRegressor
{
    template <int In, int Out>
    static void load (RTNeural::DenseT<float, In, Out>& layer, std::array<float, In * Out> weights,
                      const std::array<float, Out>& bias)
    {
        std::array<float*, Out> rows;
        for (int o = 0; o < Out; ++o)
            rows[(std::size_t) o] = weights.data() + o * In;
        layer.setWeights (rows.data());
        layer.setBias (bias.data());
    }

    RTNeural::DenseT<float, model::kRegIn, model::kRegHidden1> first;
    RTNeural::DenseT<float, model::kRegHidden1, model::kRegHidden2> second;
    RTNeural::DenseT<float, model::kRegHidden2, model::kRegOut> output;

public:
    SmartLearnRegressor()
    {
        load<model::kRegIn, model::kRegHidden1> (first, model::kRegW1, model::kRegB1);
        load<model::kRegHidden1, model::kRegHidden2> (second, model::kRegW2, model::kRegB2);
        load<model::kRegHidden2, model::kRegOut> (output, model::kRegW3, model::kRegB3);
    }

    auto predict (const std::array<float, model::kRegIn>& input)
    {
        const auto silu = [] (float x) { return x / (1.0f + std::exp (-x)); };
        first.forward (Eigen::Map<const Eigen::Matrix<float, model::kRegIn, 1>> (input.data()));
        second.forward (first.outs.unaryExpr (silu));
        output.forward (second.outs.unaryExpr (silu));
        std::array<float, model::kRegOut> result;
        Eigen::Map<Eigen::Matrix<float, model::kRegOut, 1>> values (result.data());
        values = output.outs.unaryExpr ([] (float x) { return 1.0f / (1.0f + std::exp (-x)); });
        return result;
    }
};
} // namespace justcomp
