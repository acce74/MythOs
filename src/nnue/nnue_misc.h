/*
  Mythos chess engine, a UCI chess playing engine derived from Stockfish 19
  Copyright (C) 2026 Antonio Calzada.
*/

#ifndef NNUE_MISC_H_INCLUDED
#define NNUE_MISC_H_INCLUDED

#include <string>
#include <string_view>
#include <optional>
#include <filesystem>

#include "../misc.h"
#include "../types.h"
#include "nnue_architecture.h"
#include "../evaluate.h"

namespace Stockfish {

class Position;

namespace Eval::NNUE {

struct EvalFile {
    // Default net name, will use one of the EvalFileDefaultName* macros defined
    // in evaluate.h
    constexpr static std::string_view defaultName = EvalFileDefaultName;
    // Selected net name, either via uci option or default
    std::optional<std::filesystem::path> current;
};

struct NnueEvalTrace {
    Value positional[LayerStacks];
    usize correctBucket;
    usize layerStacks;
};

class Network;
struct AccumulatorCaches;

std::string trace(Position& pos, const Network& network, AccumulatorCaches& caches);

}  // namespace Stockfish::Eval::NNUE
}  // namespace Stockfish

#endif  // #ifndef NNUE_MISC_H_INCLUDED
