/*
  Mythos chess engine, a UCI chess playing engine derived from Stockfish 19
  Copyright (C) 2026 Antonio Calzada.
*/

#ifndef NETWORK_H_INCLUDED
#define NETWORK_H_INCLUDED

#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <string_view>
#include <filesystem>

#include "../misc.h"
#include "../types.h"
#include "nnue_architecture.h"
#include "nnue_common.h"
#include "nnue_feature_transformer.h"
#include "nnue_misc.h"

namespace Stockfish {
class Position;
}

namespace Stockfish::Eval::NNUE {

class AccumulatorStack;
struct AccumulatorCaches;

// The network must be a trivial type, i.e. the memory must be in-line.
// This is required to allow sharing the network via shared memory, as
// there is no way to run destructors.
class Network {
   public:
    Network() = default;

    Network(const Network& other) = default;
    Network(Network&& other)      = default;

    Network& operator=(const Network& other) = default;
    Network& operator=(Network&& other)      = default;

    void load(const std::filesystem::path& rootDirectory,
              std::filesystem::path        evalfilePath,
              EvalFile&                    evalFile);

    static void export_embedded(const std::optional<std::filesystem::path>& filename);

    usize get_content_hash() const;

    Value evaluate(const Position&    pos,
                   AccumulatorStack&  accumulatorStack,
                   AccumulatorCaches& cache) const;


    void verify(const std::function<void(std::string_view)>& f,
                const EvalFile&                              evalFile,
                std::filesystem::path                        evalfilePath) const;

    NnueEvalTrace trace_evaluate(const Position&    pos,
                                 AccumulatorStack&  accumulatorStack,
                                 AccumulatorCaches& cache) const;

    void load_external(const std::filesystem::path&, const std::filesystem::path&, EvalFile&);
    void load_internal(EvalFile&);

   private:
    void initialize();

    bool load(std::istream&);

    bool read_header(std::istream&, u32*) const;

    bool read_parameters(std::istream&);

    int layer_stack(const Position& pos) const;

    // Input feature converter
    FeatureTransformer featureTransformer;

    // Evaluation function
    NetworkArchitecture network[LayerStacks];
    u16                 layerStackFallback[RawLayerStacks];
    u16                 layerStackIndex[RawLayerStacks];
    IndexType           storedLayerStacks = 0;

    bool initialized = false;

    static constexpr u32 LayerStackTableHash = 0x5A7AB1E5u;

    // Hash value of evaluation function structure
    static constexpr u32 hash = FeatureTransformer::get_hash_value()
                              ^ NetworkArchitecture::get_hash_value() ^ LayerStackTableHash;

    friend struct AccumulatorCaches;
};


}  // namespace Stockfish::Eval::NNUE

template<>
struct std::hash<Stockfish::Eval::NNUE::Network> {
    Stockfish::usize operator()(const Stockfish::Eval::NNUE::Network& network) const noexcept {
        return network.get_content_hash();
    }
};

#endif
