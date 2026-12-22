/*
  Mythos chess engine, a UCI chess playing engine derived from Stockfish 19
  Copyright (C) 2026 Antonio Calzada.
*/

// Code for calculating NNUE evaluation function

#include "nnue_misc.h"

#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iosfwd>
#include <iostream>
#include <memory>
#include <sstream>

#include "../position.h"
#include "../misc.h"
#include "../types.h"
#include "../uci.h"
#include "network.h"
#include "nnue_accumulator.h"

namespace Stockfish::Eval::NNUE {


namespace {


// Converts a Value into pawns, always keeping two decimals
void format_cp_aligned_dot(Value v, std::stringstream& stream, const Position& pos) {

    const double pawns = std::abs(0.01 * UCIEngine::to_cp(v, pos));

    stream << (v < 0   ? '-'
               : v > 0 ? '+'
                       : ' ')
           << std::setiosflags(std::ios::fixed) << std::setw(6) << std::setprecision(2) << pawns;
}
}


// Returns a string with the table for evaluation values bucket by bucket.
std::string
trace(Position& pos, const Eval::NNUE::Network& network, Eval::NNUE::AccumulatorCaches& caches) {

    std::stringstream ss;

    auto accumulators = std::make_unique<AccumulatorStack>();
    accumulators->reset();

    auto t = network.trace_evaluate(pos, *accumulators, caches);

    ss << "NNUE network contributions (Normalized, "
       << (pos.side_to_move() == WHITE ? "White to move)" : "Black to move)") << std::endl
       << "+------------+------------+\n"
       << "|   Bucket   | Evaluation |\n"
       << "+------------+------------+\n";

    for (usize bucket = 0; bucket < t.layerStacks; ++bucket)
    {
        ss << "|  " << std::left << std::setw(10) << bucket << std::right << "|  ";
        format_cp_aligned_dot(t.positional[bucket], ss, pos);
        ss << "   |";
        if (bucket == t.correctBucket)
            ss << " <-- this bucket is used";
        ss << '\n';
    }

    ss << "+------------+------------+\n";

    return ss.str();
}


}  // namespace Stockfish::Eval::NNUE
