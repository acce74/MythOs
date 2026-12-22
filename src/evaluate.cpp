/*
  Mythos chess engine, a UCI chess playing engine derived from Stockfish 19
  Copyright (C) 2026 Antonio Calzada.
*/

#include "evaluate.h"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>

#include "misc.h"
#include "nnue/network.h"
#include "nnue/nnue_misc.h"
#include "position.h"
#include "types.h"
#include "uci.h"
#include "nnue/nnue_accumulator.h"

namespace Stockfish {

Value apply_ambition(Value v, const Position& pos);

// Applies material and rule50 scaling to the raw NNUE eval
static Value scale_evaluation(Value nnue, const Position& pos) {
    // Commit 1: Read affine layer weights in block - joeyhluVondele
    // Read NNUE affine layer weights in block for cache efficiency
    int v = nnue;
    // Scale the evaluation by total material
    int material = 521 * pos.count<PAWN>() + pos.non_pawn_material();
    v += i64(material) * v / 90649;

    // Damp down the evaluation linearly when shuffling
    v -= v * pos.rule50_count() / 189;

    // Guarantee that the evaluation does not hit the tablebase range
    v = std::clamp(v, VALUE_TB_LOSS_IN_MAX_PLY + 1, VALUE_TB_WIN_IN_MAX_PLY - 1);

    return v;
}

Value Eval::evaluate(const Eval::NNUE::Network&     network,
                     const Position&                pos,
                     Eval::NNUE::AccumulatorStack&  accumulators,
                     Eval::NNUE::AccumulatorCaches& caches) {

    assert(!pos.checkers());
    Value nnue = network.evaluate(pos, accumulators, caches);
    return apply_ambition(scale_evaluation(nnue, pos), pos);
}

// Like evaluate(), but instead of returning a value, it returns
// a string (suitable for outputting to stdout) that contains the detailed
// descriptions and values of each evaluation term. Useful for debugging.
// Trace scores are from white's point of view
std::string Eval::trace(Position& pos, const Eval::NNUE::Network& network) {

    if (pos.checkers())
        return "Final evaluation: none (in check)";

    auto accumulators = std::make_unique<Eval::NNUE::AccumulatorStack>();
    auto caches       = std::make_unique<Eval::NNUE::AccumulatorCaches>(network);

    std::stringstream ss;
    ss << std::showpoint << std::noshowpos << std::fixed << std::setprecision(2);
    ss << '\n' << NNUE::trace(pos, network, *caches) << '\n';

    ss << std::showpoint << std::showpos << std::fixed << std::setprecision(2) << std::setw(15);

    Value nnue = network.evaluate(pos, *accumulators, *caches);
    Value s_v  = scale_evaluation(nnue, pos);  // requires stm perspective

    ss << "NNUE evaluation          " << nnue << " (side to move, internal units)\n";

    nnue = pos.side_to_move() == WHITE ? nnue : -nnue;
    s_v  = pos.side_to_move() == WHITE ? s_v : -s_v;

    ss << "NNUE evaluation        " << 0.01 * UCIEngine::to_cp(nnue, pos) << " (white side)\n";
    ss << "Final evaluation      ";
    ss << 0.01 * UCIEngine::to_cp(s_v, pos) << " (white side)";
    ss << " [with scaled NNUE, ...]\n";

    return ss.str();
}

// ===== Ambition (commercial r3): a payment for keeping the tension =====
//
// Measured on the real 310-game tournament: 308 draws and not one win; the
// peak evaluation of a whole game around +0.03 pawn, not a single game ever
// reaching +1.00 pawn, and most games traded down to 2-5 pieces. Nothing paid
// the engine to seek an advantage, and an engine that is content with equality
// repeats.
//
// Ambition is a PER-LEAF charge: at every leaf where the engine's side is to
// move, it marks down the lines where that side has already traded non-pawn
// material, relative to a full set (both deficit and weight are evaluated at
// each leaf). It is NOT a constant at the root: it can change which move is
// chosen, and it can raise or lower the root score depending on the line that
// becomes best. The sign of that root effect is not stable: it depends on the
// PV and on the halfmove counter, because the weight is computed from the
// already rule50-damped evaluation. The point is still to refuse the trade that
// turns a game into a dead ending, not to shift the reported evaluation by a
// fixed amount.
//
// It is paid to the ROOT side only. A term symmetric in the two colours is
// negated by negamax on the next ply and cancels itself out: that is exactly
// what happened to the first contempt attempt (see the long note in
// search.cpp). The root colour is captured once per search by
// set_ambition_root(), which search.cpp calls from the same place that sets the
// contempt root.
//
// Faded out once the position stops being balanced, so a won position is still
// converted by normal play and a lost one is still defended by the normal
// search (trading is often the best defence). The real default is 50
// (engine.cpp:451-457); at 0 nothing is added and the evaluation is the legacy
// one bit-for-bit.
std::atomic<int> g_ambition{0};
std::atomic<int> g_ambition_root{0};

// Non-pawn material of a full set of pieces, both sides: 2 * (2N + 2B + 2R + Q)
constexpr int AmbitionFullMaterial =
  2 * (2 * KnightValue + 2 * BishopValue + 2 * RookValue + QueenValue);
// Raw |eval| below which the bonus is paid in full and above which it is gone.
constexpr Value AmbitionBalanced = 300;
constexpr Value AmbitionDecided  = 1300;

Value apply_ambition(Value v, const Position& pos) {
    const int a = g_ambition.load(std::memory_order_relaxed);
    if (a == 0)
        return v;

    const int av = std::abs(int(v));
    if (av >= int(AmbitionDecided))
        return v;

    const int weight = av <= int(AmbitionBalanced)
                       ? 1000
                       : 1000
                           - 1000 * (av - int(AmbitionBalanced))
                               / int(AmbitionDecided - AmbitionBalanced);

    const int deficit = AmbitionFullMaterial - int(pos.non_pawn_material());
    if (deficit <= 0)
        return v;

    const int bonus = -(a * deficit / AmbitionFullMaterial) * weight / 1000;

    const bool rootSide =
      int(pos.side_to_move()) == g_ambition_root.load(std::memory_order_relaxed);
    return Value(v + (rootSide ? bonus : -bonus));
}

namespace Eval {

void set_ambition(int raw) { g_ambition.store(raw, std::memory_order_relaxed); }

void set_ambition_root(Color c) { g_ambition_root.store(int(c), std::memory_order_relaxed); }

}  // namespace Eval

}  // namespace Stockfish
