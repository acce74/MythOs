/*
  Mythos chess engine, a UCI chess playing engine derived from Stockfish 19
  Copyright (C) 2026 Antonio Calzada.
*/

#ifndef PERFT_H_INCLUDED
#define PERFT_H_INCLUDED

#include <cstdint>
#include <memory>
#include <variant>

#include "movegen.h"
#include "position.h"
#include "types.h"
#include "uci.h"

namespace Stockfish::Benchmark {

// Utility to verify move generation. All the leaf nodes up
// to the given depth are generated and counted, and the sum is returned.
template<bool Root>
u64 perft(Position& pos, Depth depth) {

    u64        cnt, nodes = 0;
    const bool leaf = (depth == 2);

    for (const auto& m : MoveList<LEGAL>(pos))
    {
        if (Root && depth <= 1)
            cnt = 1, nodes++;
        else
        {
            pos.do_move(m);
            cnt = leaf ? MoveList<LEGAL>(pos).size() : perft<false>(pos, depth - 1);
            nodes += cnt;
            pos.undo_move(m);
        }
        if (Root)
            sync_cout << UCIEngine::move(m, pos.is_chess960()) << ": " << cnt << sync_endl;
    }
    return nodes;
}

inline std::variant<u64, PositionSetError>
perft(const std::string& fen, Depth depth, bool isChess960) {
    std::unique_ptr<Position> p = std::make_unique<Position>();

    // Every ply keeps a StateInfo and a MoveList<LEGAL> on the stack, so an
    // unbounded depth is a stack overflow. Same ceiling the search uses.
    if (depth < 1 || depth > MAX_PLY - 1)
        return {PositionSetError("perft depth out of range")};

    if (auto err = p->set(fen, isChess960))
        return {*err};

    return perft<true>(*p, depth);
}
}

#endif  // PERFT_H_INCLUDED
