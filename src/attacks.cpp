/*
  Mythos chess engine, a UCI chess playing engine derived from Stockfish 19
  Copyright (C) 2026 Antonio Calzada.
*/

#include "attacks.h"

#include "misc.h"

namespace Stockfish::Attacks {

static constexpr Bitboard line_mask(Square sq, Direction d1, Direction d2) {
    Bitboard mask = 0;
    for (Direction d : {d1, d2})
    {
        Square s = sq;
        while (Bitboard dest = safe_destination(s, d))
        {
            mask |= dest;
            s += d;
        }
    }
    return mask;
}

alignas(64) extern constexpr DualMagicTable DualMagics = [] {
    DualMagicTable table{};
    // The ray masks exclude the origin, so hyperbola subtracts square rather than 2 * square.
    for (Square s = SQ_A1; s <= SQ_H8; ++s)
        table[s] = {line_mask(s, NORTH_EAST, SOUTH_WEST), line_mask(s, NORTH_WEST, SOUTH_EAST),
                    file_bb(s) ^ s, square_bb(s)};
    return table;
}();

alignas(64) extern constexpr RankAttackTable RankAttacks = [] {
    RankAttackTable table{};
    for (int occ6 = 0; occ6 < 64; ++occ6)
        for (int file = 0; file < FILE_NB; ++file)
            table[occ6][file] = u8(sliding_attack(ROOK, Square(file), occ6 << 1));
    return table;
}();

alignas(64) extern constexpr SquarePairBB LineBB = []() {
    SquarePairBB t{};
    for (Square s1 = SQ_A1; s1 <= SQ_H8; ++s1)
        for (PieceType pt : {BISHOP, ROOK})
            for (Square s2 = SQ_A1; s2 <= SQ_H8; ++s2)
                if (PseudoAttacks[pt][s1] & s2)
                    t[s1][s2] = (PseudoAttacks[pt][s1] & PseudoAttacks[pt][s2]) | s1 | s2;
    return t;
}();

alignas(64) extern constexpr SquarePairBB BetweenBB = []() {
    SquarePairBB t{};
    for (Square s1 = SQ_A1; s1 <= SQ_H8; ++s1)
        for (Square s2 = SQ_A1; s2 <= SQ_H8; ++s2)
            t[s1][s2] =
              (LineBB[s1][s2] & ((~Bitboard(0) << s1) ^ (~Bitboard(0) << s2)) & ~square_bb(s1))
              | s2;
    return t;
}();

alignas(64) extern constexpr SquarePairBB inverse_RayPassBB = []() {
    SquarePairBB t{};
    for (Square s1 = SQ_A1; s1 <= SQ_H8; ++s1)
        for (Square s2 = SQ_A1; s2 <= SQ_H8; ++s2)
            t[s2][s1] = LineBB[s1][s2] & (s2 > s1 ? ~Bitboard(0) << (s1 + 1) : square_bb(s1) - 1);
    return t;
}();

}  // namespace Stockfish::Attacks
