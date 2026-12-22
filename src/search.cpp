/*
  Mythos chess engine, a UCI chess playing engine derived from Stockfish 19
  Copyright (C) 2026 Antonio Calzada.
*/

#include "search.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <memory>
#include <ratio>
#include <string>
#include <utility>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

#if defined(MYTHOS_ZOBRIST)
#include "experience.h"
#endif

#include "bitboard.h"
#include "evaluate.h"
#include "history.h"
#include "misc.h"
#include "movegen.h"
#include "movepick.h"
#include "nnue/network.h"
#include "nnue/nnue_accumulator.h"
#include "position.h"
#include "syzygy/tbprobe.h"
#include "thread.h"
#include "timeman.h"
#include "tt.h"
#include "types.h"
#include "uci.h"
#include "ucioption.h"

namespace Stockfish {

inline int lmr_history(int history, int depth) {
    // The weighted sum of four i16 histories has magnitude below 2^18.
    // Rounding the reciprocal up adds less than 2^-14 to the quotient
    // magnitude, less than one remainder unit for any divisor below 2^14.
    constexpr i64         Scale       = i64(1) << 32;
    static constexpr auto Multipliers = [] {
        std::array<int, 17> table{};
        for (int d = 0; d <= 16; ++d)
        {
            const int divisor = 2989 + 6 * (d - 9) * (d - 8);
            assert(divisor > 1 && divisor < (1 << 14));
            table[d] = int((Scale + divisor - 1) / divisor);
        }
        return table;
    }();
    assert(depth > 0 && std::abs(history) < (1 << 18));
    return int(i64(history) * Multipliers[std::min(depth, 16)] / Scale);
}

namespace TB = Tablebases;

void syzygy_extend_pv(const OptionsMap&            options,
                      const Search::LimitsType&    limits,
                      Stockfish::Position&         root,
                      Stockfish::Search::RootMove& rootMove,
                      Value&                       v,
                      const usize                  multiPV);

using namespace Search;

namespace {

constexpr u64 NODES_LIMIT_OUTPUT = 10'000'000;

constexpr int SEARCHEDLIST_CAPACITY = 32;
using SearchedList                  = ValueList<Move, SEARCHEDLIST_CAPACITY>;

// Reductions lookup table indexed by depth or move number.
const std::array<int, MAX_MOVES> reductions = [] {
    std::array<int, MAX_MOVES> table{};
    for (usize i = 1; i < table.size(); ++i)
        table[i] = int(2872 / 128.0 * std::log(i));
    return table;
}();

// (*Scalers):
// The values with Scaler asterisks have proven non-linear scaling.
// They are optimized to time controls of 180 + 1.8 and longer,
// so changing them or adding conditions that are similar requires
// tests at these types of time controls.

// (*Scaler) All tuned parameters at time controls shorter than
// optimized for require verifications at longer time controls.

int correction_value(const Worker& w, const Position& pos, const Stack* const ss) {
    const auto  m      = (ss - 1)->currentMove;
    const auto& shared = w.sharedHistory;
    const int   pcv    = shared.pawn_correction_entry(pos).pawn[bool(pos.pieces(QUEEN))];
    const int   micv   = shared.minor_piece_correction_entry(pos).minor;
    const int   wnpcv  = shared.nonpawn_correction_entry<WHITE>(pos).nonPawnWhite;
    const int   bnpcv  = shared.nonpawn_correction_entry<BLACK>(pos).nonPawnBlack;
    const int   cntcv =
      m.is_ok()
          ? 8335 * (*(ss - 2)->continuationCorrectionHistory)[pos.piece_on(m.to_sq())][m.to_sq()]
            + 8337 * (*(ss - 4)->continuationCorrectionHistory)[pos.piece_on(m.to_sq())][m.to_sq()]
            + 6237 * (*(ss - 6)->continuationCorrectionHistory)[pos.piece_on(m.to_sq())][m.to_sq()]
          : 76511;

    return 14120 * pcv + 9650 * micv + 12401 * (wnpcv + bnpcv) + cntcv;
}

// Add correctionHistory value to raw staticEval and guarantee evaluation
// does not hit the tablebase range.
Value to_corrected_static_eval(const Value v, const int cv) {
    return std::clamp(v + cv / 131072, VALUE_TB_LOSS_IN_MAX_PLY + 1, VALUE_TB_WIN_IN_MAX_PLY - 1);
}

bool supports_eval_adjustment(const TTData& ttData, Value staticEval) {
    return is_valid(ttData.value)
        && (ttData.bound & (ttData.value > staticEval ? BOUND_LOWER : BOUND_UPPER));
}

void update_correction_history(const Position& pos,
                               Stack* const    ss,
                               Search::Worker& workerThread,
                               const int       bonus) {
    const Move m = (ss - 1)->currentMove;

    constexpr int nonPawnWeight = 179;
    auto&         shared        = workerThread.sharedHistory;

    shared.pawn_correction_entry(pos).pawn[bool(pos.pieces(QUEEN))] << bonus;
    shared.minor_piece_correction_entry(pos).minor << bonus * 144 / 128;
    shared.nonpawn_correction_entry<WHITE>(pos).nonPawnWhite << bonus * nonPawnWeight / 128;
    shared.nonpawn_correction_entry<BLACK>(pos).nonPawnBlack << bonus * nonPawnWeight / 128;

    if (m.is_ok())
    {
        const Square to = m.to_sq();
        const Piece  pc = pos.piece_on(to);
        (*(ss - 2)->continuationCorrectionHistory)[pc][to] << bonus * 124 / 128;
        (*(ss - 4)->continuationCorrectionHistory)[pc][to] << bonus * 70 / 128;
        (*(ss - 6)->continuationCorrectionHistory)[pc][to] << bonus * 32 / 128;
    }
}

// Contempt (commercial r2). A draw is not free.
//
// Measured before this fix: 308 of 310 tournament games were drawn, and the
// experience learner - which only fires on a DECISIVE trail (+/-400 raw, about
// +/-132 cp, or a collapse above TdThreshold) - never received a single lesson,
// because the engine had no reason to leave a balanced position. Contempt
// biases the score of a DRAW as seen from the side the engine plays for: the
// root side values a draw BELOW equality (it would rather keep the game
// alive), the opponent is assumed to be content with it. It is applied through
// with_contempt() ONLY at consummated draws - the is_draw() returns below, where
// the 50-move counter or a repetition is already on the board - so every drawn
// line carries the same bias. The upcoming_repetition() floors use the plain
// draw value: a repetition that is merely AVAILABLE is not a draw, and pricing
// it as one leaked the bias into balanced positions (C4b: 4 cp at depth 16,
// -11 cp and a move change at depth 20). Zero restores the exact legacy
// behaviour of value_draw().
//
// The colour the engine plays for CANNOT be read from rootPos.side_to_move()
// inside the tree: search<Root>() is invoked as search<Root>(rootPos, ...), so
// `pos` and `rootPos` are the same object and the root node's pos.do_move()
// walks rootPos along with it. Comparing against it made "us == root" true at
// every node, the bias collapsed to a constant -c, and negamax then surfaced it
// with the SIGN OF THE PLY'S PARITY - measurably, a forced draw scored +c at
// odd plies and -c at even ones, so contempt cancelled itself out and rewarded
// draws half the time. The root colour is therefore captured ONCE, before any
// search starts, by set_contempt_root() (see thread.cpp, next to rootPos.set()).
std::atomic<int> g_contempt{0};
std::atomic<int> g_contempt_root{0};

Value with_contempt(Value v, Color us) {
    const int c = g_contempt.load(std::memory_order_relaxed);
    if (c == 0)
        return v;
    const bool rootSide = int(us) == g_contempt_root.load(std::memory_order_relaxed);
    return Value(v + (rootSide ? -c : c));
}


bool can_probe_tablebase(const Position& pos, Depth depth, const TB::Config& config) {
    if (!config.cardinality)
        return false;

    const int pieces = pos.count<ALL_PIECES>();
    return pieces <= config.cardinality
        && (pieces < config.cardinality || depth >= config.probeDepth) && pos.rule50_count() == 0
        && !pos.can_castle(ANY_CASTLING);
}

std::pair<Value, Bound> tablebase_score(TB::WDLScore wdl, int ply, bool useRule50) {
    const int drawRange = useRule50 ? 1 : 0;
    // Use the range VALUE_TB to VALUE_TB_WIN_IN_MAX_PLY to score
    if (wdl < -drawRange)
        return {-VALUE_TB + ply, BOUND_UPPER};
    if (wdl > drawRange)
        return {VALUE_TB - ply, BOUND_LOWER};

    return {VALUE_DRAW + 2 * wdl, BOUND_EXACT};
}

// Add a small random component to draw evaluations to avoid 3-fold blindness
Value value_draw(usize nodes, Color us) {
    return with_contempt(VALUE_DRAW - 1 + Value(nodes & 0x2), us);
}
Value value_to_tt(Value v, int ply);
Value value_from_tt(Value v, int ply, int r50c);
void  update_continuation_histories(Stack* ss, Piece pc, Square to, int bonus);
void  update_quiet_histories(
   const Position& pos, Stack* ss, Search::Worker& workerThread, Move move, int bonus);
void update_all_stats(const Position& pos,
                      Stack*          ss,
                      Search::Worker& workerThread,
                      Move            bestMove,
                      Square          prevSq,
                      SearchedList&   quietsSearched,
                      SearchedList&   capturesSearched,
                      Depth           depth,
                      Move            ttMove);

// Detect shuffling moves in order to limit search explosions. This code was
// added in #6447 as non-regression, and so its parameters should not be tuned.
bool is_shuffling(Move move, Stack* const ss, const Position& pos) {
    if (pos.capture_stage(move) || pos.rule50_count() < 10)
        return false;
    if (pos.rep_window() < 6 || ss->ply < 20)
        return false;
    return move.from_sq() == (ss - 2)->currentMove.to_sq()
        && (ss - 2)->currentMove.from_sq() == (ss - 4)->currentMove.to_sq();
}

void recover_aborted_multipv(RootMoves& moves, usize pvIdx, usize multiPV) {
    assert(pvIdx > 0 && pvIdx < multiPV);

    const RootMove& completed     = moves[pvIdx - 1];
    RootMove&       current       = moves[pvIdx];
    const bool      completedLoss = is_loss(completed.score);

    // In multiPV analysis we do not let aborted searches spoil
    // mated-in/TB loss scores from a completed search in an earlier
    // PV line. Hence we guard against an aborted pvIdx line overtaking
    // pvIdx - 1 when pvIdx - 1 is a proven loss. Moreover, we do not
    // trust an exact loss score from an aborted search.
    if ((completedLoss && current < completed) || current.is_exact_loss())
    {
        // If previousScore is exact and worse than pvIdx - 1, we
        // can safely use it. If it is equal, we make sure it cannot
        // overtake pvIdx - 1.
        if (current.previousScore != -VALUE_INFINITE && current.previousScoreExact
            && current.previousScore <= completed.score)
        {
            current.score = current.uciScore = current.previousScore;
            current.pv                       = current.previousPV;
            current.unset_inexact();
            current.previousScore = -VALUE_INFINITE;
        }
        // Otherwise, if we can, we cap the score to the best possible, and mark
        // the score as inexact (also a valid excuse for the incomplete PV).
        else
        {
            if (completedLoss)
            {
                current.score = current.uciScore = completed.score;
                current.previousScore            = -VALUE_INFINITE;
                current.pv.resize(1);
            }
            current.inexactUpper = completedLoss;
            current.inexactLower = !completedLoss;
        }
    }

    // Finally, we mark all loss scores from partially searched moves as inexact.
    for (usize i = pvIdx + 1; i < multiPV; ++i)
        if (moves[i].is_exact_loss())
            moves[i].inexactLower = true;
}

// With rootInTB, root moves are searched in same-tbRank-groups for draws,
// and in a single win-group, or in a single loss-group.
bool same_tb_group(const RootMove& a, const RootMove& b) {
    return a.tbRank == b.tbRank || (is_decisive(a.tbScore) && a.tbScore == b.tbScore);
}

// Within a W/L group, root moves are sorted by score. If the bestmove does not have an
// exact mate score, we need to promote the best tbRank move to bestmove.
void promote_best_tb_move(RootMoves& rootMoves, const usize pvIdx, const bool stop) {
    if (!rootMoves[0].is_inexact()
        && (is_mate(rootMoves[0].score) || (is_mated(rootMoves[0].score) && (pvIdx || !stop))))
        return;

    usize last = 1;
    while (last < rootMoves.size() && same_tb_group(rootMoves[last], rootMoves[0]))
        ++last;

    // Proven mated-ins should never be promoted based on their tbRank.
    if (rootMoves[0].tbScore < 0)
        for (usize i = 1; i <= pvIdx && i < last; ++i)
            if (is_mated(rootMoves[i].score) && (rootMoves[i].is_exact_loss()))
            {
                last = i;
                break;
            }

    auto best =
      std::max_element(rootMoves.begin(), rootMoves.begin() + last,
                       [](const RootMove& a, const RootMove& b) { return a.tbRank < b.tbRank; });
    if (best->tbRank == rootMoves[0].tbRank)
        return;

    std::rotate(rootMoves.begin(), best, best + 1);

    // The promoted move may be unsearched or partially searched.
    if (rootMoves[0].score == -VALUE_INFINITE || is_mated(rootMoves[0].score))
    {
        rootMoves[0].score = rootMoves[0].uciScore = rootMoves[0].tbScore;
        rootMoves[0].unset_inexact();
    }
}

}  // namespace

// Setter for the hidden 'Contempt' option (engine.cpp). Lives outside the
// anonymous namespace on purpose: it is the only door into g_contempt.
void set_contempt(int raw) { g_contempt.store(raw, std::memory_order_relaxed); }

// The colour the engine plays for in the current game. Captured once, next to
// rootPos.set() (thread.cpp), because inside the tree rootPos is the node
// itself and its side_to_move() walks with the search.
void set_contempt_root(Color c) {
    g_contempt_root.store(int(c), std::memory_order_relaxed);
    // The evaluation needs the same fact for the same reason: the ambition term
    // (evaluate.cpp) is paid to the root side only, and inside the tree that
    // colour cannot be recovered. Collected here so that thread.cpp keeps a
    // single call site for "the colour the engine plays for".
    Eval::set_ambition_root(c);
}

#if defined(MYTHOS_ZOBRIST)
namespace {
// While the search thread runs a search (book probe + the post-search learning
// block included), no other phase may mutate experience entries and no UCI
// boundary may claim to be in Idle.
//
// Commit 2 (H1.2/R2): the guard publishes the phase next to g_searching. Being a
// member, its PhaseScope is constructed before the constructor body and
// destroyed after it, and both run on every exit path (early return with no root
// moves, a played book move, 'stop' during the search), so the phase can never
// be left stale.
//
// This guard runs on search thread 0, which is NOT the UCI thread:
// ThreadPool::start_thinking() signals that thread and it runs
// Search::Worker::start_searching() on its own std::thread.
struct SearchingGuard {
    Experience::PhaseScope phase{Experience::ExperiencePhase::Searching};

    // H-3: g_searching may already be true (set in ThreadPool::start_thinking
    // before the UCI thread returns). Re-store is intentional and cheap; the
    // destructor remains the single place that clears the flag when search +
    // post-search learning finish on this thread.
    SearchingGuard() { Experience::g_searching.store(true, std::memory_order_release); }
    ~SearchingGuard() { Experience::g_searching.store(false, std::memory_order_release); }
};
}
#endif

Search::Worker::Worker(SharedState&                    sharedState,
                       std::unique_ptr<SearchManager> sm,
                       usize                           threadId,
                       usize                           numaThreadId,
                       usize                           numaTotalThreads,
                       NumaReplicatedAccessToken       token) :
    // Unpack the SharedState struct into member variables
    sharedHistory(sharedState.sharedHistories.at(token.get_numa_index())),
    continuationHistory(sharedHistory.continuationHistory()),
    threadIdx(threadId),
    numaThreadIdx(numaThreadId),
    numaTotal(numaTotalThreads),
    numaAccessToken(token),
    manager(std::move(sm)),
    options(sharedState.options),
    threads(sharedState.threads),
    tt(sharedState.tt),
    network(sharedState.network),
    refreshTable(network[token]) {
    clear();
}

void Search::Worker::ensure_network_replicated() {
    // Access once to force lazy initialization, avoiding initialization during search
    (void) network[numaAccessToken];
}

void Search::Worker::start_searching() {

    accumulatorStack.reset();

    // Non-main threads go directly to iterative_deepening()
    if (!is_mainthread())
    {
        iterative_deepening();
        return;
    }

#if defined(MYTHOS_ZOBRIST)
    SearchingGuard expSearchingGuard;
#endif

    main_manager()->tm.init(limits, rootPos.side_to_move(), rootPos.game_ply(), options,
                            main_manager()->originalTimeAdjust);
    tt.new_search();
#if defined(MYTHOS_ZOBRIST)
    // Make sure experience has finished loading
    Experience::wait_for_loading_finished();

    // 16-nov-2026: READ EPOCH. From here until the tree walk ends, the book maps
    // are read under a shared lock; every global writer that mutates them takes
    // the exclusive half with try_lock and is refused (counted) if it arrives
    // mid-search. The old code relied on the written promise "no writer runs
    // while searching" alone; now the promise is enforced. Closed before the
    // Learning phase, which mutates the book on this same thread.
    Experience::BookReadEpoch experienceReadEpoch;
#endif
    main_manager()->updates.onStart();

    Move bookMove = Move::none();
#if defined(MYTHOS_ZOBRIST)
    const Experience::ExpEntryEx* chosenEntry = nullptr;
    // Fase 0 (auditoria-lote30): contexto de la decision de libro para la linea
    // '[EXP] book pick'. Se rellena en la seleccion y se imprime solo cuando la
    // jugada se juega de verdad (mas abajo), para que 'served' signifique
    // "sustituyo a la busqueda" y no "se eligio".
    int chosenRank    = -1;
    int chosenQuality = 0;
    int chosenCand    = 0;
    int chosenScanned = 0;
    bool expBookVerbose = false;
#endif

    if (rootMoves.empty())
    {
        main_manager()->updates.onUpdateNoMoves(
          {0, {rootPos.checkers() ? -VALUE_MATE : VALUE_DRAW, rootPos}});
        // Wait for "stop" or "ponderhit" in ponder and infinite mode (see below)
        while (!threads.stop && (main_manager()->ponder || limits.infinite))
        {}
        main_manager()->updates.onBestmove(UCIEngine::move(Move::none()), "");
        return;
    }
    else
    {
#if defined(MYTHOS_ZOBRIST)
        // --- Syzygy (root short-circuit; mandate 03-oct-2026, seccion 6.3) --
        // Root-only tablebase short-circuit reimplemented from the
        // hpoiters/Stockfish19plus release diff (not merged blind). Retired by
        // the owner on 13-oct-2026 while no tablebase sat on the probe path;
        // re-enabled 15-nov-2026 for the D:\SYZYGY deployment. A root
        // tablebase hit is exact, so it short-circuits the search the way a
        // played book move does. Gates, all of which must hold:
        //   1. Only a clocked 'go' takes it. bench/perft/kiwipete and every
        //      fixed-limit analysis command use 'go depth/nodes/mate/infinite',
        //      so excluding them keeps the bench byte-identical and every
        //      contract deterministic.
        //   2. Behind the hidden option 'Syzygy' (default on), never a
        //      visible 'Use Syzygy': the 21-visible-options gate holds and
        //      coverage stays owned by SyzygyPath / SyzygyProbeLimit.
        //   3. Full root coverage: tbConfig.rootInTB (published by
        //      rank_root_moves in start_thinking) plus a re-probe here. DTZ is
        //      tried first (rankDTZ=true); when the DTZ recursion fails -
        //      typical in 6-man pawn roots, where a zeroing promotion probes a
        //      7-man table that is not on disk - the WDL fallback ranks the
        //      moves instead. WDL ranking is exact for draws and preserves the
        //      result (incl. Syzygy50MoveRule) for wins and losses.
        //   4. The learning trail is cut cleanly: no search runs, so we return
        //      before the post-search Layer A/B blocks, exactly like the
        //      '!bookMovePlayed' guard that already protects those blocks.
        if (bool(options["Syzygy"])
            && !main_manager()->ponder
            && (limits.use_time_management() || limits.movetime)
            && !limits.depth && !limits.nodes && !limits.mate && !limits.infinite
            && limits.searchmoves.empty()
            && int(options["MultiPV"]) == 1
            && !rootPos.is_chess960()
            && tbConfig.rootInTB
            && rootPos.count<ALL_PIECES>() <= TB::MaxCardinality)
        {
            RootMoves directMoves = rootMoves;
            const bool rule50     = bool(options["Syzygy50MoveRule"]);

            if (TB::root_probe(rootPos, directMoves, rule50, true, []() { return false; })
                || TB::root_probe_wdl(rootPos, directMoves, rule50))
            {
                // Fastest result-preserving progress under Syzygy50MoveRule:
                // highest tbRank first (winning side minimises DTZ, losing side
                // maximises it - both already folded into tbRank).
                std::stable_sort(directMoves.begin(), directMoves.end(),
                                 [](const RootMove& a, const RootMove& b) {
                                     return a.tbRank > b.tbRank;
                                 });

                const Move directMove = directMoves[0].pv[0];
                const int  pieces     = rootPos.count<ALL_PIECES>();

                // The tablebase is exact, so it outranks the experience book
                // and any stored veto. A contradiction is recorded, never
                // obeyed.
                if (Experience::enabled()
                    && Experience::is_forbidden(rootPos.key(), directMove))
                    sync_cout << "info string [EXP] Syzygy overrides veto on "
                              << UCIEngine::move(directMove, rootPos.is_chess960())
                              << " (tablebase is exact)" << sync_endl;

                // One 'info' line carrying the book signature 'time 0' (same
                // keys LA-1 and verify use to recognise a stored-move play),
                // scored through the engine's own Score formatter so a TB win
                // reads as 'mate N' and a draw/curse as 'cp N' (never a raw
                // VALUE_MATE centipawn dump), then the log line the mandate
                // fixes, then bestmove. No PV extension: the chosen move
                // already is the tablebase's DTZ-optimal choice.
                sync_cout << "info depth " << pieces << " seldepth " << pieces
                          << " multipv 1"
                          << " score "
                          << UCIEngine::format_score(Score(directMoves[0].tbScore, rootPos))
                          << " nodes 0 nps 0 tbhits 1 time 0 pv "
                          << UCIEngine::move(directMove, rootPos.is_chess960()) << sync_endl;

                sync_cout << "info string Syzygy: ROOT HIT, " << pieces
                          << " pieces" << sync_endl;

                main_manager()->updates.onBestmove(
                  UCIEngine::move(directMove, rootPos.is_chess960()), "");
                return;
            }
        }
#endif

        if (!limits.infinite && !limits.mate)
        {
#if defined(MYTHOS_ZOBRIST)
            // Experience Book
            if ((bool) options["Experience Book"]
                && rootPos.game_ply() / 2 < (int) options["Experience Book Max Moves"]
                && Experience::enabled())
            {
                const auto  expBookMinDepth = Depth(options["Experience Book Min Depth"]);
                auto        expRead        = Experience::begin_read();
                const auto* exp             = expRead->probe(rootPos.key());

                // Fase 0 (auditoria-lote30): una sonda por jugada propia. El
                // flag de verbose se lee una vez por decision (una consulta al
                // mapa de opciones por jugada, no por nodo).
                Experience::g_book_probes.fetch_add(1, std::memory_order_relaxed);
                expBookVerbose = (bool) options["Experience Verbose"];

                if (exp)
                {
                    const auto  evalImportance = int(options["Experience Book Eval Importance"]);
                    const auto* temp           = exp;

                    // Did this position carry any explicit rank at all? Tracks
                    // pins even when Layer C or the depth gate rejects them, so
                    // the fallback to statistics can be logged (not silent).
                    bool sawPinned = false;
                    for (const auto* t = exp; t; t = t->next)
                        if (t->manualRank)
                        {
                            sawPinned = true;
                            break;
                        }

                    // Hex like the viewer/book tools, not decimal: a fallback
                    // line must be crossable with the .exp by hand.
                    char keyHex[20];
                    std::snprintf(keyHex, sizeof keyHex, "0x%016llX",
                                  (unsigned long long) rootPos.key());

                    std::vector<std::pair<const Experience::ExpEntryEx*, int>> quality;

                    // Filter by depth and quality > 0; discard possibly drawn lines.
                    // Only the first Experience::ExpBookMaxCandidates entries are
                    // evaluated: chains are sorted by pseudo-quality and quality()
                    // does a look-ahead per candidate, so the cap keeps the cost
                    // paid at search start constant no matter how big the file is.
                    int expScanned = 0;

                    // --- Mythos Experience: Layer C (Security Filter) ---
                    // Prevents the engine from playing moves that have been penalized
                    // by Layers A/B (TD/Trail). For White: requires entryCp >= 0.
                    // This is NOT a strictly non-negative test on the stored value:
                    // to_cp() rounds, so a slightly negative raw entry can read as
                    // 0 cp and still pass. For Black: requires entryCp >=
                    // margin (retired 24-oct) to allow slight inaccuracies
                    // without being overly strict. This ensures the book only
                    // suggests moves that are at least neutral or acceptable,
                    // filtering out known blunders.
                    //
                    // Black is given a small negative margin here (read-side only;
                    // the stored .exp value is never modified) because a well-played
                    // opening naturally evaluates a bit below zero for Black due to
                    // White's tempo advantage.
                    //
                    // The margin is expressed in normalized centipawns (same units
                    // the "show" command and the option itself use), not raw
                    // internal Value units, so the stored value must be converted
                    // the same way before comparing -- otherwise the NNUE
                    // normalization scale silently shifts the effective threshold.
                    while (temp && expScanned < Experience::ExpBookMaxCandidates)
                    {
                        ++expScanned;

                        // Commit 3 (H1.3/R3): single Layer C acceptance
                        // predicate. The book is the only consumer with a
                        // colour-dependent extra (White cp >= 0; Black has only
                        // the raw floor); floor, forbidden veto, validity and
                        // legality are shared with every other consumer. The
                        // depth gate stays book-specific.
                        //
                        // 4.3 (operator authority at the root): the gate reads
                        // the RAW stored depth (temp->depth), never
                        // effective_depth(). A deliberate 'exp_addmove' at a
                        // declared depth must still clear the book min-depth
                        // gate and be played from the root; the effective_depth
                        // cap that stops a declared line outranking a searched
                        // one lives only where entries contend (merge / tree /
                        // bonus), never at the root gate. A searched entry
                        // below the min depth is correctly NOT played.
                        //
                        // A manual rank is the one exception: a pin is an
                        // explicit operator instruction, not a confidence
                        // estimate, so it bypasses the min-depth gate (the
                        // viewer must be able to record a shallow verified move
                        // and have it played whatever Book Min Depth the GUI
                        // sets). Ranks are priority GROUPS, not unique slots:
                        // every accepted entry sharing the best rank competes,
                        // and the pick below draws uniformly inside that group.
                        // Layer C still applies, so a pinned illegal move or
                        // known blunder is never played.
                        if (Experience::layerC_accepts(&rootPos, rootPos.key(), *temp,
                                                       Experience::LayerCPolicy::for_book(
                                                           int(options["Experience Book White Margin"])))
                            && (temp->manualRank != 0 || temp->depth >= expBookMinDepth))
                        {
                            const auto [q, maybeDraw] = temp->quality(rootPos, evalImportance);

                    // Fix 1 (veto de tablas): Layer C already rejected
                    // blunders (floor + forbidden veto) above, so a
                    // candidate that survives it is at worst drawish --
                    // still a sound opening choice. Do not veto it on
                    // maybeDraw alone; keep it, ranked just below a
                    // proven non-draw line of the same quality, so a
                    // drawish entry only wins when nothing better is
                    // stored for the position.
                    if (q > 0)
                        quality.emplace_back(temp, maybeDraw ? std::max(1, q / 2) : q);
                        }
                        temp = temp->next;
                    }

                    if (!quality.empty())
                    {
                        // Sort by quality descending
                        std::stable_sort(
                            quality.begin(), quality.end(),
                            [](const std::pair<const Experience::ExpEntryEx*, int>& a,
                               const std::pair<const Experience::ExpEntryEx*, int>& b) {
                                return a.second > b.second;
                            });

                        // Info to GUI about candidates. 'quality' is sorted
                        // descending, so walk it forward: the first line the GUI
                        // sees must be the best candidate, not the worst.
                        int expCount = 0;

                        for (auto it = quality.begin(); it != quality.end(); ++it)
                        {
                            ++expCount;

                            sync_cout << "info "
                                      << " depth " << it->first->depth << " seldepth "
                                      << it->first->depth << " multipv 1"
                                      << " score cp "
                                      << UCIEngine::to_cp(static_cast<Value>(it->first->value), rootPos)
                                      << " nodes " << expCount << " nps " << expCount
                                      << " tbhits " << expCount
                                      << " time 0"
                                      << " pv "
                                      << UCIEngine::move(it->first->move, rootPos.is_chess960())
                                      << sync_endl;
                        }

                        // Apply BestMove. Ranks are priority GROUPS: take the
                        // best (lowest) rank present among the accepted entries
                        // and draw uniformly inside it, so four moves in PIN#1
                        // are 25% each. With unique ranks this is exactly the old
                        // behaviour: a one-member group. With no playable pin the
                        // book falls back to the statistical best and says so.
                        int bestRank = 0;
                        for (const auto& pr : quality)
                            if (const u8 rank = pr.first->manualRank;
                                rank && (!bestRank || rank < bestRank))
                                bestRank = rank;

                        const Experience::ExpEntryEx* picked = nullptr;
                        if (bestRank)
                        {
                            std::vector<const Experience::ExpEntryEx*> group;
                            group.reserve(quality.size());
                            for (const auto& pr : quality)
                                if (pr.first->manualRank == bestRank)
                                    group.push_back(pr.first);

                            if (!group.empty())
                            {
                                // One draw per book decision. Seed: a fixed
                                // option for tests, otherwise clock mixed with
                                // PID so concurrent instances differ.
                                // Function-local static: seeded ONCE per
                                // process; setoption later or ucinewgame do
                                // not re-seed it. Main-thread only: this block
                                // is in start_searching() after the non-main
                                // early return and before threads.start_searching().
                                static PRNG bookRng = [&] {
                                    const int configured = int(options["Experience Book Seed"]);
                                    if (configured > 0)
                                        return PRNG(u64(configured));
                                    const u64 t = u64(std::chrono::high_resolution_clock::now()
                                                          .time_since_epoch()
                                                          .count());
#if defined(_WIN32)
                                    const u64 p = u64(_getpid());
#else
                                    const u64 p = u64(getpid());
#endif
                                    const u64 s = t ^ (p * 0x9E3779B97F4A7C15ULL);
                                    return PRNG(s ? s : 1);
                                }();
                                picked = group[bookRng.rand<u64>() % group.size()];
                            }
                        }

                        if (!picked)
                        {
                            picked = quality.front().first;
                            if (sawPinned)
                                sync_cout << "info string [EXP] book: pins present but none "
                                             "playable key="
                                          << keyHex
                                          << "; falling back to statistical selection" << sync_endl;
                        }

                        chosenEntry   = picked;
                        chosenRank    = picked->manualRank;
                        chosenQuality = chosenRank ? std::numeric_limits<int>::max() - int(chosenRank)
                                                   : quality.front().second;
                        bookMove      = chosenEntry->move;

                        chosenCand    = int(quality.size());
                        chosenScanned = expScanned;
                    }
                    else
                    {
                        // Fase 0 (auditoria-lote30): habia entrada, pero TODO
                        // candidato quedo fuera (suelo, forbidden, legalidad,
                        // depth o quality<=0). Este embudo no dejaba rastro y es
                        // justo el que puede explicar un libro que "no dispara".
                        Experience::g_book_rejected.fetch_add(1, std::memory_order_relaxed);

                        if (expBookVerbose)
                            sync_cout << "info string [EXP] book miss key=" << rootPos.key()
                                      << " scanned=" << expScanned << " reason=all_filtered"
                                      << sync_endl;
                        if (sawPinned)
                            sync_cout << "info string [EXP] book: pins present but none "
                                         "playable key="
                                      << keyHex << "; no candidate survived" << sync_endl;
                    }
                }
                else
                {
                    Experience::g_book_no_entry.fetch_add(1, std::memory_order_relaxed);

                    if (expBookVerbose)
                        sync_cout << "info string [EXP] book miss key=" << rootPos.key()
                                  << " scanned=0 reason=no_entry" << sync_endl;
                }
            }
#endif // MYTHOS_ZOBRIST
        }

        bool uciPvSent      = false;
        bool bookForcedRoot = false;   // the book narrowed the root: no searchmoves flush
        bool bookMovePlayed = false;   // 'Experience Book Zero Nodes': played without search

        if (bookMove != Move::none()
            && std::find(rootMoves.begin(), rootMoves.end(), bookMove) != rootMoves.end())
        {
#if defined(MYTHOS_ZOBRIST)
            // Fase 0 (auditoria-lote30): M1 - la jugada de libro SE JUGO. Desde
            // el 22-oct la raiz se recorta a ella y se busca igual (abajo), asi
            // que 'served' significa "el libro decidio la jugada", no "no hubo
            // busqueda". Contrastarla con la que habria buscado el motor exige
            // una referencia offline, que es M3.
            Experience::g_book_served.fetch_add(1, std::memory_order_relaxed);

            if (expBookVerbose && chosenEntry)
                sync_cout << "info string [EXP] book pick key=" << rootPos.key()
                          << " move=" << UCIEngine::move(bookMove, rootPos.is_chess960())
                          << " value=" << int(chosenEntry->value) << " cp="
                          << UCIEngine::to_cp(static_cast<Value>(chosenEntry->value), rootPos)
                          << " depth=" << int(chosenEntry->depth)
                          << " count=" << int(chosenEntry->count)
                          << " quality=" << chosenQuality << " cand=" << chosenCand
                          << " rank=" << chosenRank << " scanned=" << chosenScanned
                          << sync_endl;
#endif
            if ((bool) options["Experience Book Zero Nodes"])
            {
                // Palanca de operacion: jugada de libro instantanea, sin busqueda y
                // sin aprendizaje. Es el comportamiento previo al 22-oct, para bullet.
                for (auto&& th : threads)
                    std::swap(th->worker.get()->rootMoves[0],
                              *std::find(th->worker.get()->rootMoves.begin(),
                                         th->worker.get()->rootMoves.end(), bookMove));
#if defined(MYTHOS_ZOBRIST)
                // Sin busqueda, learn_step() no la vera: el rastro la recibe aqui
                // con su valor guardado para que una linea de libro perdida siga
                // siendo candidata a veto (Capa B).
                if (chosenEntry)
                    Experience::note_book_choice(rootPos.key(), bookMove,
                                                 chosenEntry->value, chosenEntry->depth,
                                                 rootPos.fen());
#endif
                bookMovePlayed = true;
            }
            else if (limits.searchmoves.empty())
            {
                // 22-oct-2026: la jugada de libro ya NO corta la busqueda. El
                // libro conserva su autoridad (esta es la jugada que se juega)
                // pero la lista de raices de CADA hilo se recorta a ella, asi que
                // la busca de verdad: su score/profundidad son reales y
                // learn_step() la registra. Antes 'bookMovePlayed' saltaba la
                // busqueda y esa posicion no aprendia nada (ni se re-evaluaba con
                // la red actual). No se toca limits.searchmoves: rootMoves ya se
                // construyo en start_thinking y el limite solo serviria para que
                // el flush por searchmoves disparase en cada jugada de libro.
                for (auto&& th : threads)
                {
                    auto& rm = th->worker.get()->rootMoves;
                    auto  it = std::find(rm.begin(), rm.end(), bookMove);
                    if (it == rm.end()) continue;
                    const Search::RootMove keep = *it;
                    rm.clear();
                    rm.push_back(keep);
                }
                bookForcedRoot = true;
            }
            else
            {
                // El llamante ya restringio la raiz (searchmoves): la jugada de
                // libro solo ordena, como en HypnoS; decide la busqueda.
                for (auto&& th : threads)
                    std::swap(th->worker.get()->rootMoves[0],
                              *std::find(th->worker.get()->rootMoves.begin(),
                                         th->worker.get()->rootMoves.end(), bookMove));
            }
        }

        // La busqueda arranca salvo en el modo instantaneo: ahi no hay nada que aprender.
        if (!bookMovePlayed)
        {
            threads.start_searching();
            uciPvSent = iterative_deepening();
        }

        // When we reach the maximum depth, we can arrive here without a raise of
        // threads.stop. However, if we are pondering or in an infinite search,
        // the UCI protocol states that we shouldn't print the best move before the
        // GUI sends a "stop" or "ponderhit" command. We therefore simply wait here
        // until the GUI sends one of those commands.
        while (!threads.stop && (main_manager()->ponder || limits.infinite))
        {}

        // Stop the threads if not already stopped (also raise the stop if "ponderhit"
        // just reset threads.ponder).
        threads.stop = true;

        // Wait until all threads have finished
        threads.wait_for_search_finished();

#if defined(MYTHOS_ZOBRIST)
        // Commit 2 (H1.2/R2): from here to the end of start_searching() this is
        // the post-search Learning phase. learn_step(), add_pv/multipv_experience(),
        // the 'searchmoves' flush and the 'bestmove' flush
        // (UCIEngine::on_bestmove() -> Experience::save()) all run on this thread
        // with the phase published, so the writer asserts in experience.cpp accept
        // them and still reject anything coming from a worker thread.
        //
        // The scope ends with the function, i.e. after the bestmove flush and
        // before the SearchingGuard restores Idle.
        // The tree walk is over: release the read epoch before learning, which
        // writes to the same maps.
        experienceReadEpoch.close();

        Experience::PhaseScope learningScope(Experience::ExperiencePhase::Learning);

        // An abandoned ponder. start_thinking() sets this flag from
        // limits.ponderMode on every 'go' and 'ponderhit' clears it, so a flag
        // still raised here means the opponent played something else and the GUI
        // sent 'stop'. Everything below would then describe a position that was
        // never on the board: a valid-looking score for a hypothetical move,
        // which is worse than a placeholder because no value guard catches it.
        const bool abandonedPonder = main_manager()->ponder;

        // Always write the PV to the Experience file even for single-run searches.
        // Use the best thread's data (depth, move, score) so that the stored
        // entry reflects the deepest completed search across all threads, not
        // just the main thread which may have stopped earlier.
        // If the GUI requested 'go depth N' but issued 'stop' before the engine
        // actually reached N, use N as a fallback for the MinDepth gate.
        //
        // A played book move short-circuits the search: start_searching() is
        // never called, so every thread keeps rootMoves[0].score at
        // -VALUE_INFINITE and completedDepth at the value reached on the
        // PREVIOUS move. Neither block below may learn from numbers that
        // describe nothing.
        if (!bookMovePlayed
            && !abandonedPonder
            && !Experience::is_learning_paused()
            && !rootPos.is_chess960()
            && !(bool) options["Experience Readonly"]
            && !(bool) options["UCI_LimitStrength"])
        {
            // Select the best thread: same logic as the bestmove selection below.
            // When limits.depth is fixed, 'this' (main thread) is the reference;
            // otherwise pick the thread that produced the deepest/best result.
            Worker* bt = this;
            if (int(options["MultiPV"]) == 1 && !limits.depth && !limits.mate)
            {
                Skill skill_check(options["Skill Level"],
                                  options["UCI_LimitStrength"] ? int(options["UCI_Elo"]) : 0);
                if (!skill_check.enabled())
                    bt = threads.get_best_thread()->worker.get();
            }

            // The effDepth gate below is not sufficient on its own: with
            // 'go depth N' the fallback lifts effDepth to N even when no
            // iteration completed, so an early 'stop' or an aborted ponder still
            // reaches the learning calls with a placeholder score. A genuine
            // search value always lies strictly inside (-VALUE_INFINITE,
            // VALUE_INFINITE), which excludes all three sentinels
            // (-VALUE_INFINITE, VALUE_INFINITE and VALUE_NONE) at once.
            if (bt && !bt->rootMoves.empty()
                && !bt->rootMoves[0].pv.empty()
                && bt->rootMoves[0].pv[0] != Move::none()
                && bt->rootMoves[0].score > -VALUE_INFINITE
                && bt->rootMoves[0].score < VALUE_INFINITE)
            {
                // Use the actual completed depth, not the requested depth limit.
                // The completedDepth is already capped by limits.depth in the iterative
                // deepening loop, so using it directly avoids inflating the recorded
                // depth when the search is stopped early (e.g., 'go depth 20' stopped at 10).
                Depth effDepth = bt->completedDepth;

                if (effDepth >= Experience::MinDepth)
                {
                    // Intelligent experience (layers A/B): temporal-difference
                    // bookForcedRoot: el libro recorto la raiz a esta jugada, asi
                    // que la entrada del rastro lleva fromBook=true (la Capa B
                    // conserva el veto sobre la linea de libro).
                    Experience::learn_step(bt->rootPos.key(),
                                           bt->rootMoves[0].pv[0],
                                           bt->rootMoves[0].score,
                                           effDepth,
                                           bookForcedRoot,
                                           bt->rootPos.fen());

                    // Store the current observation after Layer A has compared
                    // it with the previous stable entry. This prevents a
                    // same-position merge from changing the baseline before
                    // the TD update is applied.
                    Experience::add_pv_experience(bt->rootPos.key(),
                                                  bt->rootMoves[0].pv[0],
                                                  bt->rootMoves[0].score,
                                                  effDepth);

                    // If this run was invoked with 'searchmoves' (typical of the viewer),
                    // flush immediately so the external tool sees the entry right away.
                    // Otherwise the write is deferred: entries accumulate in memory and
                    // are flushed at UCI command boundaries (position/ucinewgame/quit)
                    // or by the Experience autosave thresholds, keeping disk I/O out of
                    // the per-move path.
                    if (!limits.searchmoves.empty() && !bookForcedRoot)
                        Experience::save();
                }
            }
        }

        // --- Mythos Experience: MultiPV (legacy-style aggregation) -----------------
        // Collect the first PV of each thread (skipping the overall best move),
        // merge duplicates by move, keep the highest depth for that move, and
        // average the scores when depth is equal. Then store as MultiPV experience.
        // Skipped when a book move was played: completedDepth is stale there, so
        // the MinDepth filter below would let placeholder scores of
        // -VALUE_INFINITE through.
        // Skipped on an abandoned ponder for a different reason: there the scores
        // ARE valid, they just describe a position the opponent never allowed, and
        // neither the value guard nor the MinDepth filter can see that.
        // Same eligibility guards as the PV block above: the Chess960 veto path
        // has no UCI-move analogue, and UCI_LimitStrength must not pollute the
        // experience file with deliberately weakened scores.
        if (!bookMovePlayed && !abandonedPonder && !rootPos.is_chess960()
            && !(bool) options["UCI_LimitStrength"]
            && !(bool) options["Experience Readonly"]
            && !Experience::is_learning_paused())
        {
            struct UniqueMoveInfo {
                Move  move;     // root move
                Depth depth;    // best depth observed for this move
                Value scoreSum; // sum of scores at the same depth (for averaging)
                int   count;    // number of scores added to scoreSum
            };

            std::vector<UniqueMoveInfo> uniqueMoves;

            // Defect 2 (auditoria capas): excluye EXACTAMENTE la jugada que el
            // bloque PV de arriba escribio. Ese bloque usa la del MEJOR hilo solo
            // con MultiPV==1 sin limite de depth ni Skill; en los demas casos
            // escribe la del hilo principal (bt == this). Excluir siempre la del
            // mejor hilo duplicaria su registro (merge() suma counts) cuando los
            // hilos discrepan; excluir siempre la del principal haria lo propio
            // con MultiPV>1.
            Move bestMv = Move::none();
            {
                Worker* bt = this;
                if (int(options["MultiPV"]) == 1 && !limits.depth && !limits.mate)
                {
                    Skill skill_check(options["Skill Level"],
                                      options["UCI_LimitStrength"] ? int(options["UCI_Elo"]) : 0);
                    if (!skill_check.enabled())
                        bt = threads.get_best_thread()->worker.get();
                }
                if (bt && !bt->rootMoves.empty() && !bt->rootMoves[0].pv.empty())
                    bestMv = bt->rootMoves[0].pv[0];
            }

            // Collect alternatives from all threads
            for (auto&& th : threads)
            {
                auto* w = th->worker.get();
                if (!w || w->rootMoves.empty() || w->rootMoves[0].pv.empty())
                    continue;

                const Move m0 = w->rootMoves[0].pv[0];
                if (m0 == Move::none() || m0 == bestMv)
                    continue; // skip the best PV move

                UniqueMoveInfo thisMove{ m0, w->completedDepth,
                                         w->rootMoves[0].score, 1 };

                bool merged = false;
                for (auto& um : uniqueMoves)
                {
                    if (um.move == thisMove.move)
                    {
                        // Keep the entry with greater depth; if equal, accumulate score
                        if (thisMove.depth > um.depth)
                            um = thisMove;
                        else if (thisMove.depth == um.depth) {
                            um.scoreSum += thisMove.scoreSum;
                            um.count++;
                        }
                        merged = true;
                        break;
                    }
                }
                if (!merged)
                    uniqueMoves.push_back(thisMove);
            }

            // --- Mythos Experience: MultiPV Aggregation ---
            // At the end of the search, gathers alternative moves evaluated by
            // other threads (excluding the main best move). This enriches the
            // experience file with high-quality alternatives, not just the
            // single best move. During the save process, duplicates are merged,
            // keeping the highest depth and averaging the scores to build a more
            // robust opening book.
            // Writes are deferred (see the PV learning block above): no flush here.
            for (const auto& info : uniqueMoves)
            {
                if (info.depth < Experience::MinDepth)
                    continue;

                Experience::add_multipv_experience(rootPos.key(),
                                                   info.move,
                                                   info.scoreSum / info.count,
                                                   info.depth);
            }
        }
#endif

        // When playing in 'nodes as time' mode, subtract the searched nodes from
        // the available ones before exiting.
        if (limits.npmsec)
            main_manager()->tm.advance_nodes_time(threads.nodes_searched()
                                                  - limits.inc[rootPos.side_to_move()]);

        Worker* bestThread = this;
        Skill   skill =
          Skill(options["Skill Level"], options["UCI_LimitStrength"] ? int(options["UCI_Elo"]) : 0);

        if (!limits.depth && !skill.enabled())
            bestThread = threads.get_best_thread()->worker.get();

        main_manager()->bestPreviousScore        = bestThread->rootMoves[0].score;
        main_manager()->bestPreviousAverageScore = bestThread->rootMoves[0].averageScore;

        if (bestThread->rootMoves[0].pv.size() == 1
            && bestThread->rootMoves[0].extract_ponder_from_tt(tt, rootPos))
            uciPvSent = false;

        // Send PV info if it has changed since last output in iterative_deepening()
        if (!uciPvSent || bestThread != this)
            main_manager()->output_pv(*bestThread, threads, tt, bestThread->rootDepth);

        // In rare cases, output_pv() may change the ponder move through syzygy_extend_pv()
        std::string ponder;
        if (bestThread->rootMoves[0].pv.size() > 1)
            ponder = UCIEngine::move(bestThread->rootMoves[0].pv[1], rootPos.is_chess960());

        auto bestmove = UCIEngine::move(bestThread->rootMoves[0].pv[0], rootPos.is_chess960());

#if defined(MYTHOS_ZOBRIST)
        // Flag-fall evidence (26-oct-2026). Did this search spend the whole clock
        // the GUI gave us for this move? Measured over limits.startTime, which is
        // the same wall time the arbiter charges, and only under real time
        // management ('go wtime/btime'); 'go movetime' or 'go infinite' carry no
        // clock and say nothing about a flag. reset_game() consumes the value of
        // the LAST search of the game, which is exactly this one when the game
        // ends with our flag down.
        if (limits.use_time_management())
            Experience::note_search_budget(int(limits.time[rootPos.side_to_move()]),
                                           int(now() - limits.startTime));
#endif

        main_manager()->updates.onBestmove(bestmove, ponder);
    }
}

// Main iterative deepening loop. It calls search() repeatedly with increasing
// depth until the allocated thinking time has been consumed, the user stops
// the search, or the maximum search depth is reached.
bool Search::Worker::iterative_deepening() {

    SearchManager* mainThread = (is_mainthread() ? main_manager() : nullptr);

    PVMoves pv;

    RootPVMoves lastBestMovePV;
    Depth       lastBestMoveDepth = 0;
    Value       lastBestMoveScore = -VALUE_INFINITE;

    double timeReduction = 1, totBestMoveChanges = 0;
    int    iterIdx = 0;

    // Allocate stack with extra size to allow access from (ss - 7) to (ss + 2):
    // (ss - 7) is needed for update_continuation_histories(ss - 1) which accesses (ss - 6),
    // (ss + 2) is needed for initialization of cutOffCnt.
    Stack  stack[MAX_PLY + 10] = {};
    Stack* ss                  = stack + 7;

    for (int i = 7; i > 0; --i)
    {
        (ss - i)->continuationHistory =
          &continuationHistory[0][0][NO_PIECE][0];  // Use as a sentinel
        (ss - i)->continuationCorrectionHistory = &continuationCorrectionHistory[NO_PIECE][0];
        (ss - i)->staticEval                    = VALUE_NONE;
    }

    for (int i = 0; i <= MAX_PLY + 2; ++i)
        (ss + i)->ply = i;

    ss->pv = &pv;

#if defined(MYTHOS_ZOBRIST)
    // Remove confirmed bad root moves before MultiPV sizing and final
    // bestmove selection. If every legal root move is marked, retain the
    // original list: a forced position must still return a legal move.
    if (Experience::enabled())
    {
        RootMoves safeRootMoves;
        for (const auto& rootMove : rootMoves)
            if (rootMove.pv.empty() || !Experience::is_forbidden(rootPos.key(), rootMove.pv[0]))
                safeRootMoves.push_back(rootMove);
        if (!safeRootMoves.empty())
            rootMoves = std::move(safeRootMoves);
    }
#endif

    if (mainThread)
    {
        if (mainThread->bestPreviousScore == VALUE_INFINITE)
            mainThread->iterValue.fill(VALUE_ZERO);
        else
            mainThread->iterValue.fill(mainThread->bestPreviousScore);
    }

    usize multiPV = usize(options["MultiPV"]);
    Skill skill(options["Skill Level"], options["UCI_LimitStrength"] ? int(options["UCI_Elo"]) : 0);

    // When playing with strength handicap enable MultiPV search that we will
    // use behind-the-scenes to retrieve a set of possible moves.
    if (skill.enabled())
        multiPV = std::max(multiPV, usize(4));

    multiPV = std::min(multiPV, rootMoves.size());

    int  searchAgainCounter = 0;
    // Upstream (20-nov), TM/MultiPV: the effort ratio uses only the nodes spent
    // on the FIRST root move of this iteration, not the whole iteration
    // (multiPV, and moves searched after the first PV line, must not dilute it).
    u64  totalEffort        = 0;
    bool uciPvSent          = false;

    lowPlyHistory.fill(102);

    completedDepth = 0;

    for (Color c : {WHITE, BLACK})
        for (int i = 0; i < UINT_16_HISTORY_SIZE; i++)
            mainHistory[c][i] = mainHistory[c][i] * 729 / 1024;

    // Iterative deepening loop until requested to stop or the target depth is reached
    while (rootDepth + 1 < MAX_PLY && !threads.stop
           && !(limits.depth && mainThread && rootDepth >= limits.depth))
    {
        rootDepth++;

        // Do not tune these values. They are not intended for playing strength.
        int seekMateThreshold = 750 + 220000 / (rootDepth * rootDepth);

        // Signal the start of a new iteration
        if (mainThread)
            uciPvSent = false;

        // Save the last iteration's scores before the first PV line is searched and
        // all the move scores except the (new) PV are set to -VALUE_INFINITE.
        for (usize i = 0; i < rootMoves.size(); ++i)
        {
            rootMoves[i].previousScore      = rootMoves[i].score;
            rootMoves[i].previousPV         = rootMoves[i].pv;
            rootMoves[i].previousScoreExact = i < multiPV;
        }

        usize pvFirst = pvLast = 0;

        if (!threads.increaseDepth)
            searchAgainCounter++;

        // MultiPV loop: we perform a full root search for each PV line
        for (pvIdx = 0; pvIdx < multiPV; ++pvIdx)
        {
            // Define the group of rootMoves being searched together
            if (!tbConfig.rootInTB)
                pvLast = rootMoves.size();
            else if (pvIdx == pvLast)
            {
                pvFirst = pvLast;
                for (pvLast++; pvLast < rootMoves.size(); pvLast++)
                    if (!same_tb_group(rootMoves[pvLast], rootMoves[pvFirst]))
                        break;
            }

            lastIterationIdxPV = rootMoves[pvIdx].previousPV;

            // Reset UCI info selDepth for each depth and each PV line
            selDepth = 0;

            // For pvIdx == 0, score is always equal to previousScore, so the
            // special case was unnecessary (upstream 2035dde, non-functional).
            // upstream bd7666cf43 + 99b07a0838: seekMate tambien cuando la raiz
            // esta en TB, y forma ternaria (limpieza).
            seekMate = tbConfig.rootInTB
                       ? is_decisive(rootMoves[pvIdx].tbScore)
                       : rootMoves[pvIdx].previousScore != -VALUE_INFINITE
                           && std::abs(rootMoves[pvIdx].previousScore) >= seekMateThreshold;

            search_aspiration_window(ss, multiPV, searchAgainCounter);

            if (threads.stop && pvIdx)
                recover_aborted_multipv(rootMoves, pvIdx, multiPV);

            // Sort the PV lines searched so far in this group
            std::stable_sort(rootMoves.begin() + pvFirst, rootMoves.begin() + pvIdx + 1);

            // With rootInTB, ensure that the best move has the best tbRank unless it has
            // an exact mate score.
            if (tbConfig.rootInTB && is_decisive(rootMoves[0].tbScore)
                && (pvIdx + 1 == multiPV || threads.stop))
                promote_best_tb_move(rootMoves, pvIdx, threads.stop);

            // Having sorted the PV lines searched so far, we update the GUI
            if (mainThread && !threads.stop && (pvIdx + 1 == multiPV || nodes > NODES_LIMIT_OUTPUT))
            {
                main_manager()->output_pv(*this, threads, tt, rootDepth);
                uciPvSent = (pvIdx + 1 == multiPV);
            }

            if (mainThread && !pvIdx)
                totalEffort = u64(nodes);

            if (threads.stop)
                break;
        }

        const bool forgottenMate = lastBestMoveScore != -VALUE_INFINITE
                                && is_mate_or_mated(lastBestMoveScore)
                                && (std::abs(rootMoves[0].score) < std::abs(lastBestMoveScore)
                                    || rootMoves[0].is_inexact());

        if (!threads.stop)
        {
            completedDepth = rootDepth;

            if (lastBestMovePV.empty() || lastBestMovePV[0] != rootMoves[0].pv[0])
                lastBestMoveDepth = rootDepth;

            // Do not replace (shorter) mate scores from a previous iteration
            if (!forgottenMate)
            {
                lastBestMovePV    = rootMoves[0].pv;
                lastBestMoveScore = rootMoves[0].score;
            }
        }

        const bool abortedLossSearch = threads.stop && !pvIdx && rootMoves[0].is_exact_loss();

        // An exact mated-in/TB-loss score from an aborted search cannot be
        // trusted: the loss could be delayed or refuted upon exploring the
        // remaining root-moves. Thus here we roll back to the score from the
        // previous iteration. We do the same if a search has failed to recover
        // a mate score that was found in a previous iteration.
        if (abortedLossSearch || (rootMoves[0].score != -VALUE_INFINITE && forgottenMate))
        {
            // Bring the last best move to the front for best thread selection
            if (!lastBestMovePV.empty())
            {
                Utility::move_to_front(rootMoves, [&lastPV = std::as_const(lastBestMovePV)](
                                                    const auto& rm) { return rm == lastPV[0]; });
                rootMoves[0].score = rootMoves[0].uciScore = lastBestMoveScore;
                rootMoves[0].pv                            = lastBestMovePV;
                rootMoves[0].unset_inexact();

                if (mainThread)
                    uciPvSent = false;
            }
            // For an aborted d1 search we label the loss score as inexact
            else if (abortedLossSearch)
                rootMoves[0].inexactLower = true;
        }

        // Have we found a "mate in x" after a completed iteration?
        if (limits.mate && !threads.stop && is_mate_or_mated(rootMoves[0].score)
            && VALUE_MATE - std::abs(rootMoves[0].score) <= 2 * limits.mate)
            threads.stop = true;

        if (!mainThread)
            continue;

        // If the skill level is enabled and time is up, pick a sub-optimal best move
        if (skill.enabled() && skill.time_to_pick(rootDepth))
            skill.pick_best(rootMoves, multiPV);

        // Do we have time for the next iteration? Can we stop searching now?
        if (limits.use_time_management() && !threads.stop && !mainThread->stopOnPonderhit)
        {
            u64 nodesEffort = rootMoves[0].effort * 100000 / std::max(u64(1), totalEffort);

            // Upstream (20-nov), TM/MultiPV: use the ROOT score of this
            // iteration (rootMoves[0].score), not bestValue: with multiPV the
            // latter tracks whichever line the loop is currently reporting.
            double fallingEval =
              (11.48 + 2.30 * (mainThread->bestPreviousAverageScore - rootMoves[0].score)
               + 1.1 * (mainThread->iterValue[iterIdx] - rootMoves[0].score))
              / 100.0;
            fallingEval = std::clamp(fallingEval, 0.576, 1.728);

            // If the bestMove is stable over several iterations, reduce time accordingly
            timeReduction = std::clamp(
              interpolate(double(rootDepth - lastBestMoveDepth), 4.96, 18.79, 0.639, 1.712), 0.629,
              1.544);

            double reduction =
              (1.468 + mainThread->previousTimeReduction) / (2.284 * timeReduction);

            // Age out and update PV variability metric
            totBestMoveChanges /= 2;
            for (auto&& th : threads)
            {
                totBestMoveChanges += th->worker->bestMoveChanges;
                th->worker->bestMoveChanges = 0;
            }

            double bestMoveInstability = 1.077 + 2.229 * totBestMoveChanges / threads.size();

            double highBestMoveEffort = std::clamp(
              interpolate(i64(nodesEffort), i64(75800), i64(104510), 0.969, 0.714), 0.693, 0.838);

            double totalTime = mainThread->tm.optimum() * fallingEval * reduction
                             * bestMoveInstability * highBestMoveEffort;

            if (rootMoves.size() == 1)
                // Cap used time to 0.5s for a better viewer experience
                totalTime = std::min(500.0 * std::max(limits.npmsec, TimePoint(1)), totalTime);

            auto elapsedTime = elapsed();

            // Stop the search if we have exceeded totalTime or maximum time,
            // or if we know that there are no better moves in the analysed line(s).
            if (elapsedTime > std::min(totalTime, double(mainThread->tm.maximum()))
                || rootMoves[multiPV - 1].score >= mate_in(3) || rootMoves[0].score == mated_in(2))
            {
                // If we are allowed to ponder do not stop the search now but
                // keep pondering until the GUI sends "ponderhit" or "stop".
                if (mainThread->ponder)
                    mainThread->stopOnPonderhit = true;
                else
                    threads.stop = true;
            }
            else
                threads.increaseDepth = mainThread->ponder || elapsedTime <= totalTime * 0.50;
        }

        mainThread->iterValue[iterIdx] = rootMoves[0].score;
        iterIdx                        = (iterIdx + 1) & 3;
    }

    if (!mainThread)
        return false;

    mainThread->previousTimeReduction = timeReduction;

    // If the skill level is enabled, swap the best PV line with the sub-optimal one
    if (skill.enabled())
    {
        Move pick = skill.best ? skill.best : skill.pick_best(rootMoves, multiPV);
        if (pick != rootMoves[0].pv[0])
        {
            // Upstream (20-nov): a sub-optimal pick that traded a shorter mate
            // for a longer one announced a too-short mate. The score is then
            // only an inexact lower bound; the GUI gets the reliable value.
            const auto bestScore = rootMoves[0].score;
            std::swap(rootMoves[0], *std::find(rootMoves.begin(), rootMoves.end(), pick));
            RootMove& rm = rootMoves[0];

            // Make sure we do not show an exact and too short mated-in score
            if (rm.score == -VALUE_INFINITE)
            {
                if (rm.previousScore != -VALUE_INFINITE && is_loss(rm.previousScore)
                    && rm.previousScore < bestScore)
                {
                    rm.score = rm.uciScore = rm.previousScore;
                    rm.pv                  = rm.previousPV;
                    rm.inexactLower        = true;
                    rm.inexactUpper        = false;
                }
            }
            else if (is_loss(rm.score) && rm.score < bestScore)
            {
                rm.inexactLower = true;
                rm.inexactUpper = false;
            }

            uciPvSent = false;
        }
    }

    return uciPvSent;
}

void Search::Worker::search_aspiration_window(Stack* ss, usize multiPV, int searchAgainCounter) {
    // Reset aspiration window starting size
    const Value average = rootMoves[pvIdx].averageScore;
    int         delta   = 5 + threadIdx % 8 + std::abs(rootMoves[pvIdx].meanSquaredScore) / 10193;
    Value       alpha   = std::max(average - delta, -VALUE_INFINITE);
    Value       beta    = std::min(average + delta, VALUE_INFINITE);

    // Start with a small aspiration window and, in the case of a fail
    // high/low, enlarge the window progressively.
    int failedHighCnt = 0;
    while (true)
    {
        // Adjust the effective depth searched, but ensure at least one
        // effective increment for every four searchAgain steps (see issue #2717).
        const Depth adjustedDepth =
          std::max(1, rootDepth - failedHighCnt - 3 * (searchAgainCounter + 1) / 4);
        const Value bestValue = search<Root>(rootPos, ss, alpha, beta, adjustedDepth, false);

        // Bring the best move to the front. It is critical that sorting
        // is done with a stable algorithm because all the values but the
        // first and eventually the new best one is set to -VALUE_INFINITE
        // and we want to keep the same order for all the moves except the
        // new PV that goes to the front. Note that in the case of MultiPV
        // search the already searched PV lines are preserved.
        std::stable_sort(rootMoves.begin() + pvIdx, rootMoves.begin() + pvLast);

        // If search has been stopped, we break immediately. Sorting is
        // safe because RootMoves is still valid, although it refers to
        // the previous iteration.
        if (threads.stop || (bestValue > alpha && bestValue < beta))
            return;

        // When failing high/low give some update before a re-search. To avoid
        // excessive output that could hang GUIs like Fritz 19, only start
        // at nodes > 10M (rather than depth N, which can be reached quickly).
        if (is_mainthread() && multiPV == 1 && nodes > NODES_LIMIT_OUTPUT)
            main_manager()->output_pv(*this, threads, tt, rootDepth);

        // In case of failing low/high increase aspiration window and re-search,
        // otherwise exit the loop.
        if (bestValue <= alpha)
        {
            beta  = alpha;
            alpha = std::max(bestValue - delta, -VALUE_INFINITE);

            failedHighCnt = 0;
            if (is_mainthread())
                main_manager()->stopOnPonderhit = false;
        }
        else
        {
            alpha = std::max(beta - delta, alpha);
            beta  = std::min(bestValue + delta, VALUE_INFINITE);
            ++failedHighCnt;
        }

        delta += 47 * delta / 128;

        assert(alpha >= -VALUE_INFINITE && beta <= VALUE_INFINITE);
    }
}

void Search::Worker::do_move(
  Position& pos, const Move move, const bool givesCheck, const bool capture, Stack& ss) {

    // prefetch_key() does not model castling, en passant or promotion exactly.
    // The correction-history prefetches also approximate castling and promotion.
    // For these rare moves the prefetches land on unused lines.
    prefetch(tt.get_cluster(pos.prefetch_key(move)));

    const Piece  pc = pos.moved_piece(move);
    const Square to = move.to_sq();

    prefetch(&(*(&ss - 1)->continuationCorrectionHistory)[pc][to]);
    prefetch(&(*(&ss - 3)->continuationCorrectionHistory)[pc][to]);
    prefetch(&(*(&ss - 5)->continuationCorrectionHistory)[pc][to]);

    if (capture)
        ss.captureEntry = &capture_entry(captureHistory, pos, move, pos.threats_by(ALL_PIECES));

    ++nodes;

    Dirties& dirties = accumulatorStack.push(pos);
    pos.do_move(move, givesCheck, dirties, &sharedHistory);

    ss.currentMove                   = move;
    ss.continuationHistory           = &continuationHistory[ss.inCheck][capture][pc][to];
    ss.continuationCorrectionHistory = &continuationCorrectionHistory[pc][to];
}

void Search::Worker::do_null_move(Position& pos, Stack* const ss) {
    pos.do_null_move();
    ss->currentMove                   = Move::null();
    ss->continuationHistory           = &continuationHistory[0][0][NO_PIECE][0];
    ss->continuationCorrectionHistory = &continuationCorrectionHistory[NO_PIECE][0];
}

void Search::Worker::undo_move(Position& pos, const Move move) {
    pos.undo_move(move);
    accumulatorStack.pop();
}

void Search::Worker::undo_null_move(Position& pos) { pos.undo_null_move(); }


// Reset histories, usually before a new game
void Search::Worker::clear() {
    mainHistory.fill(-5);
    captureHistory.fill(-731);

    // Each thread clears its part of the dynamically-sized shared histories.
    // The constant-size continuation history is initialized by thread 0 of each NUMA node.
    sharedHistory.correctionHistory.clear_range(-5, numaThreadIdx, numaTotal);
    sharedHistory.pawnHistory.clear_range(-1292, numaThreadIdx, numaTotal);

    if (numaThreadIdx == 0)
        for (bool inCheck : {false, true})
            for (StatsType c : {NoCaptures, Captures})
                for (auto& to : continuationHistory[inCheck][c])
                    for (auto& h : to)
                        h.fill(-553);

    ttMoveHistory = -40;

    for (auto& to : continuationCorrectionHistory)
        for (auto& h : to)
            h.fill(5);

    refreshTable.clear(network[numaAccessToken]);
}


// Main search function for both PV and non-PV nodes
template<NodeType nodeType>
Value Search::Worker::search(
  Position& pos, Stack* ss, Value alpha, Value beta, Depth depth, const bool cutNode) {

    constexpr bool PvNode   = nodeType != NonPV;
    constexpr bool rootNode = nodeType == Root;
    const bool     allNode  = !(PvNode || cutNode);

    // Dive into quiescence search when the depth reaches zero
    if (depth <= 0)
        return qsearch<PvNode ? PV : NonPV>(pos, ss, alpha, beta);

    // Limit the depth if extensions made it too large
    depth = std::min(depth, MAX_PLY - 1);

    assert(-VALUE_INFINITE <= alpha && alpha < beta && beta <= VALUE_INFINITE);
    assert(PvNode || (alpha == beta - 1));
    assert(0 < depth && depth < MAX_PLY);
    assert(!(PvNode && cutNode));

    // Check if we have an upcoming move that draws by repetition
    if (!rootNode && alpha < VALUE_DRAW && pos.upcoming_repetition(ss->ply))
    {
        // A repetition that is only available is not a draw: no contempt here.
        alpha = VALUE_DRAW - 1 + Value(nodes & 0x2);
        if (alpha >= beta)
            return alpha;
    }

    PVMoves pv;

    Move  move, bestMove;
    Depth extension, newDepth;
    Value bestValue, value, eval, maxValue, probCutBeta;
    bool  improving, opponentWorsening;

    SearchedList capturesSearched;
    SearchedList quietsSearched;

    // Step 1. Initialize node
    ss->inCheck   = pos.checkers();
    ss->moveCount = 0;
    ss->followPV =
      rootNode
      || ((ss - 1)->followPV && static_cast<usize>(ss->ply - 1) < lastIterationIdxPV.size()
          && (ss - 1)->currentMove == lastIterationIdxPV[ss->ply - 1]);

    // Check for the available remaining time
    if (is_mainthread())
        main_manager()->check_time(*this);

    // Used to send selDepth info to GUI (selDepth counts from 1, ply from 0)
    if (PvNode && selDepth < ss->ply + 1)
        selDepth = ss->ply + 1;

    if (!rootNode)
    {
        // Step 2. Check for aborted search or immediate draw
        if (threads.stop.load(std::memory_order_relaxed) || pos.is_draw(ss->ply)
            || ss->ply >= MAX_PLY)
            return (ss->ply >= MAX_PLY && !ss->inCheck)
                       ? evaluate(pos)
                       : value_draw(nodes, pos.side_to_move());

        // Step 3. Mate distance pruning. Even if we mate at the next move our score
        // would be at best mate_in(ss->ply + 1), but if alpha is already bigger because
        // a shorter mate was found upward in the tree then there is no need to search
        // because we will never beat the current alpha. Equal and opposite logic applies
        // when being mated. In either case, return a fail-high score.
        alpha = std::max(mated_in(ss->ply), alpha);
        beta  = std::min(mate_in(ss->ply + 1), beta);
        if (alpha >= beta)
            return alpha;
    }

    assert(0 <= ss->ply && ss->ply < MAX_PLY);

    const Color us             = pos.side_to_move();
    const bool  priorCapture   = pos.captured_piece();
    const Move  excludedMove   = ss->excludedMove;
    const int   priorReduction = (ss - 1)->reduction;

    const Square prevSq = (ss - 1)->currentMove.is_ok() ? (ss - 1)->currentMove.to_sq() : SQ_NONE;
    (ss - 1)->reduction = 0;
    ss->statScore       = 0;
    (ss + 2)->cutoffCnt = 0;
    (ss + 1)->priorNMPFailHigh = 0;
    ss->evalRecord             = VALUE_NONE;

    bestValue = -VALUE_INFINITE;
    maxValue  = VALUE_INFINITE;
    bestMove  = Move::none();

    const auto correctionValue = correction_value(*this, pos, ss);

    // Step 4. Transposition table lookup
    const Key posKey               = pos.key();
    auto [ttHit, ttData, ttWriter] = tt.probe(posKey);

    // upstream 1fc0bfe23d: el probe TT garantiza ttData coherente tambien sin
    // hit (move=none/value=NONE), simplificando is_pv y la expansion.
    assert(ttHit || (ttData.move == Move::none() && ttData.value == VALUE_NONE));

    ss->ttHit            = ttHit;
    ttData.move          = rootNode ? rootMoves[pvIdx].pv[0] : ttData.move;
    ttData.value         = value_from_tt(ttData.value, ss->ply, pos.rule50_count());
    ss->ttPv             = excludedMove ? ss->ttPv : PvNode || ttData.is_pv;
    bool ttCapture = ttData.move && pos.capture_stage(ttData.move);

#if defined(MYTHOS_ZOBRIST)
    {
     Experience::ReadSession expRead;

    // Probe experience data
    const Experience::ExpEntryEx* expEx =
         (!excludedMove && Experience::enabled()) ? expRead.probe(pos.key()) : nullptr;
     const Experience::ExpEntryEx* tempExp = expEx;
     const Experience::ExpEntryEx* bestExp = nullptr;
     const Experience::ExpEntryEx* bestExpEntry = nullptr;

    // Update quiet stats, continuation histories, and main history from experience data
    int expScanned = 0;

    while (tempExp)
    {
        // Bound every node's work, including invalid, forbidden and shallow
        // records. Counting only accepted entries allowed a hostile or highly
        // fragmented chain to bypass the intended hot-path limit.
        if (expScanned >= Experience::ExpBookMaxCandidates)
            break;
        ++expScanned;

        // NPS hot-path fix: cheapest gate first. is_ok() is a bit test and
        // the raw floor an integer compare; BOTH are re-checked inside
        // layerC_accepts(), so rejecting here cannot change any decision.
        // The old per-candidate pos.legal()/is_forbidden() pre-checks were
        // removed as redundant duplicates of what layerC_accepts() already
        // runs (they made legality and the forbidden veto fire twice per
        // candidate on every book node).
        if (!tempExp->move.is_ok() || tempExp->value < Experience::BookSafetyFloor)
        {
            tempExp = tempExp->next;
            continue;
        }

        // Commit 3 (H1.3/R3): single Layer C acceptance predicate (default
        // policy: floor + validity + legality + forbidden veto), evaluated
        // exactly once per candidate (Commit 7, audit D-2).
        const bool layerCAccepts = Experience::layerC_accepts(&pos, posKey, *tempExp);

        // Fase 2.1: absolute depth floor for every below-root experience->TT /
        // tree consumer. Layer C stays the ONLY acceptance predicate; this adds
        // a depth floor on top of it (it does not re-check legality/veto). The
        // root book has its own play-gate ('Experience Book Min Depth'); the tree
        // path used to be relative only (effective_depth >= depth), so a shallow
        // node accepted any entry above that node and the 14-21 band fired
        // without ever winning roots. A Layer-C entry under ExpTreeInjectFloor is
        // counted (telemetry) and kept out of bestExpEntry and the injection /
        // history block below, so the effect is measured, not assumed free.
        const bool layerCInjectable =
            layerCAccepts && tempExp->effective_depth() >= Experience::ExpTreeInjectFloor;

        if (layerCAccepts && tempExp->effective_depth() < Experience::ExpTreeInjectFloor)
            Experience::g_layerC_tree_belowfloor.fetch_add(1, std::memory_order_relaxed);

        if (layerCInjectable && (!bestExpEntry || tempExp->compare(bestExpEntry) > 0))
            bestExpEntry = tempExp;

        // Commit 3 intent now fully enforced: scoring, expCount and the
        // history updates require the same Layer C filter as the TT
        // injection. Previously only illegal/forbidden records were
        // excluded (by the removed pre-checks); below-floor entries could
        // still reach the history block. The loader purges below-floor
        // records, so healthy books see no difference.
        if (layerCInjectable && tempExp->effective_depth() >= depth)
        {
            // The candidate limit is based on records scanned, not accepted
            // records; this keeps the cost bounded for every position.

            // Better than current TT entry? Commit 3 (H1.3/R3): the TT
            // injection candidate must pass the same Layer C predicate as
            // every other consumer; the enclosing block is now gated by
            // layerCAccepts, so the term is not repeated here.
            if (!bestExp && (!ss->ttHit || tempExp->effective_depth() > ttData.depth))
            {
                bestExp     = tempExp;
                Experience::g_layerC_tree_injections.fetch_add(1, std::memory_order_relaxed);
                ss->ttHit   = true;
                ttData.move = bestExp->move;
                ttData.value =
                    value_from_tt(bestExp->value, ss->ply, pos.rule50_count());
                ss->ttPv = true;

                // Align also local depth/bound and write into the TT
                const Bound bnd = (ttData.value >= beta ? BOUND_LOWER : BOUND_EXACT);
                ttData.bound = bnd;
                ttData.depth = bestExp->effective_depth();

                ttWriter.write(posKey,
                               value_to_tt(ttData.value, ss->ply),
                               /*pv*/ true,
                               bnd,
                               ttData.depth,
                               ttData.move,
                               VALUE_NONE,
                               tt.generation());

                // Stop here if PV
                if constexpr (PvNode)
                    break;
            }

            if constexpr (!PvNode)
            {
                const Value expValue = value_from_tt(tempExp->value, ss->ply, pos.rule50_count());

                if (expValue >= beta)
                {
                    if (!pos.capture(tempExp->move))
                    {
                        // TT-hit style bonus: min(130*depth - 71, 1043)
                        // Fase 3.1: credit the effective (searched) depth, so a
                        // declared-depth injected record cannot grant an
                        // outsized history bonus over a searched one.
                        const int bonus =
                          std::min(130 * tempExp->effective_depth() - 71, 1043);
                        update_quiet_histories(pos, ss, *this, tempExp->move, bonus);
                    }

                    // Extra malus for early quiet moves of the previous ply
                    if (prevSq != SQ_NONE && (ss - 1)->moveCount <= 2 && !priorCapture)
                    {
                        const int malus_prev =
                          -(std::min(130 * (tempExp->effective_depth() + 1) - 71, 1043));
                        update_continuation_histories(ss - 1, pos.piece_on(prevSq), prevSq, malus_prev);
                    }
                }
                // Malus for quiet that fails low
                else if (!pos.capture(tempExp->move))
                {
                    const int penalty = -(std::min(130 * tempExp->effective_depth() - 71, 1043));
                    mainHistory[us][(tempExp->move).raw()] << penalty;
                    update_continuation_histories(ss,
                                                  pos.moved_piece(tempExp->move),
                                                  (tempExp->move).to_sq(),
                                                  penalty);
                }
            }
        }

        tempExp = tempExp->next;
    }

    // Step 3bis. Experience lookup with priority if deeper than the TT
    if (!excludedMove && Experience::enabled())
    {
        if (bestExpEntry && bestExpEntry->move.is_ok()
            && (!ss->ttHit || bestExpEntry->effective_depth() > ttData.depth))
        {
            // Fase 2.1: bestExpEntry is already floor-filtered in the scan above,
            // so reaching here is a real below-root experience fire (cutoff or TT
            // materialisation); count it alongside the probe-loop injections.
            Experience::g_layerC_tree_injections.fetch_add(1, std::memory_order_relaxed);
            const Depth expDepth = bestExpEntry->effective_depth();
            const Move  expMove  = bestExpEntry->move;
            const Value expValue = value_from_tt(bestExpEntry->value, ss->ply, pos.rule50_count());

            // Early cutoff with TT bound but Experience depth (as in the old code)
            if (!PvNode
                && expDepth > depth - (expValue <= beta)
                && is_valid(expValue)
                && (ttData.bound & (expValue >= beta ? BOUND_LOWER : BOUND_UPPER))
                && (cutNode == (expValue >= beta) || depth > 5)
                // Avoid cutoff if rule50 is high and the move is zeroing
                && (depth > 8 || expMove == Move::none() || pos.rule50_count() < 80
                    || (!pos.capture_stage(expMove)
                        && type_of(pos.moved_piece(expMove)) != PAWN)))
            {
                return expValue;
            }

            // Materialize the Experience entry locally and in the TT
            // Keep the deeper version; if equal, accumulate the score
            ss->ttHit    = true;
            ss->ttPv     = true;
            ttData.move  = expMove;
            ttData.value = expValue;
            ttData.depth = expDepth;
            ttData.bound = (expValue >= beta ? BOUND_LOWER : BOUND_EXACT);
            ttCapture    = ttData.move && pos.capture_stage(ttData.move);

            ttWriter.write(posKey,
                           value_to_tt(expValue, ss->ply),
                           /*pv*/ true,
                           ttData.bound,
                           expDepth,
                           expMove,
                           VALUE_NONE,
                           tt.generation());
        }
    }
    }
#endif

    // Step 5. Static evaluation of the position
    Value unadjustedStaticEval = VALUE_NONE;

    // Skip early pruning when in check
    if (ss->inCheck)
        ss->staticEval = eval = (ss - 2)->staticEval;
    else if (excludedMove)
        unadjustedStaticEval = eval = ss->staticEval;
    else
    {
        // Never assume anything about values stored in TT
        unadjustedStaticEval = ttHit && is_valid(ttData.eval) ? ttData.eval : evaluate(pos);
        ss->staticEval       = to_corrected_static_eval(unadjustedStaticEval, correctionValue);
        // ttValue can be used as a better position evaluation
        eval =
          ttHit && supports_eval_adjustment(ttData, ss->staticEval) ? ttData.value : ss->staticEval;

        // Static evaluation is saved as it was before adjustment by correction history
        if (!ttHit)
            ttWriter.write(posKey, VALUE_NONE, ss->ttPv, BOUND_NONE, DEPTH_UNSEARCHED, Move::none(),
                           unadjustedStaticEval, tt.generation());
    }

    // Set up the improving flag, which is true if current static evaluation is
    // bigger than the previous static evaluation at our turn (if we were in
    // check at our previous move we go back until we weren't in check) and is
    // false otherwise. The improving flag is used in various pruning heuristics.
    // Similarly, opponentWorsening is true if our static evaluation is better
    // for us than at the last ply.
    // upstream db13f96310: el diff solo es fiable si AMBOS staticEval son
    // validos (sin jaque entre medias); si no, 0.
    const int staticEvalDiff = is_valid((ss - 1)->staticEval) && is_valid(ss->staticEval)
                               ? (ss - 1)->staticEval + ss->staticEval
                               : 0;
    improving                = ss->staticEval > (ss - 2)->staticEval;
    opponentWorsening        = staticEvalDiff > 0;

    // Hindsight adjustment of reductions based on static evaluation difference
    if (priorReduction >= 3 && !opponentWorsening)
        depth++;
    if (priorReduction >= 2 && depth >= 2 && staticEvalDiff > 166)
        depth--;

    // A reduced move whose static eval gain beats that of every reduced
    // sibling before it gets one ply back.
    if (priorReduction >= 1 && !ss->inCheck && !(ss - 1)->inCheck && !(ss - 1)->excludedMove)
    {
        const Value gain = -staticEvalDiff;

        if (!is_valid((ss - 1)->evalRecord))
            (ss - 1)->evalRecord = gain;
        else if (gain > (ss - 1)->evalRecord)
        {
            (ss - 1)->evalRecord = gain;
            depth++;
        }
    }

    // Step 6. At non-PV nodes we check for an early TT cutoff. Note that we
    //         always check the validity of the TT value because of access races.
    if (!PvNode && !excludedMove && is_valid(ttData.value)
        && ttData.depth > depth - (ttData.value <= beta))
    {
        // Case A: TT entry can produce a cutoff
        if ((ttData.bound & (ttData.value >= beta ? BOUND_LOWER : BOUND_UPPER))
            && (cutNode == (ttData.value >= beta) || depth > 4))
        {
            // If the ttMove is quiet, update move sorting heuristics on TT hit
            if (ttData.move && ttData.value >= beta)
            {
                // Bonus for a quiet ttMove that fails high
                if (!ttCapture)
                    update_quiet_histories(pos, ss, *this, ttData.move, 142 * depth);

                // Extra penalty for early quiet moves of the previous ply
                if (prevSq != SQ_NONE && (ss - 1)->moveCount < 5 && !priorCapture)
                    update_continuation_histories(ss - 1, pos.piece_on(prevSq), prevSq, -2240);
            }

            // Partial workaround for the graph history interaction problem.
            // For high rule50 counts don't produce transposition table cutoffs.
            if (pos.rule50_count() < 96)
            {
                if (depth >= 7 && ttData.move && pos.legal(ttData.move)
                    && !is_decisive(ttData.value))
                {
                    pos.do_move(ttData.move);
                    Key nextPosKey                             = pos.key();
                    auto [ttHitNext, ttDataNext, ttWriterNext] = tt.probe(nextPosKey);
                    pos.undo_move(ttData.move);

                    // Check that the ttValue after the tt move would also trigger a cutoff
                    if (!is_valid(ttDataNext.value))
                        return ttData.value;

                    if ((ttData.value >= beta) == (-ttDataNext.value >= beta))
                        return ttData.value;
                }
                else
                    return ttData.value;
            }
        }
        // Case B: No cutoff, but depth was sufficient, so the bound points the wrong way.
        else if (depth > 5)
        {
            assert(!(ttData.bound & (ttData.value >= beta ? BOUND_LOWER : BOUND_UPPER)));

            // If such a mismatch is the only reason cutoff failed, the TT entry is now useless
            // (*Scaler) This is very close to secondary aging, a known antiscaler. The depth
            // and window conditions seem to be key to decent scaling.
            ttWriter.penalize(1);
        }
    }

    // Step 7. Tablebases probe
    if (!rootNode && !excludedMove && can_probe_tablebase(pos, depth, tbConfig))
    {
        TB::ProbeState err;
        TB::WDLScore   wdl = TB::probe_wdl(pos, &err);

        // Force check of time on the next occasion
        if (is_mainthread())
            main_manager()->callsCnt = 0;

        if (err != TB::ProbeState::FAIL)
        {
            ++tbHits;

            const auto [tbValue, bound] = tablebase_score(wdl, ss->ply, tbConfig.useRule50);

            if (bound == BOUND_EXACT || (bound == BOUND_LOWER ? tbValue >= beta : tbValue <= alpha))
            {
                ttWriter.write(posKey, value_to_tt(tbValue, ss->ply), ss->ttPv, bound,
                               std::min(MAX_PLY - 1, depth + 6), Move::none(), VALUE_NONE,
                               tt.generation());

                return tbValue;
            }

            if (PvNode)
            {
                if (bound == BOUND_LOWER)
                {
                    bestValue = tbValue;
                    alpha     = std::max(alpha, bestValue);
                }
                else
                    maxValue = tbValue;
            }
        }
    }

    if (ss->inCheck)
        goto moves_loop;

    // Use static evaluation difference to improve quiet move ordering
    if ((ss - 1)->currentMove.is_ok() && !(ss - 1)->inCheck && !priorCapture)
    {
        int evalDiff = std::clamp(-staticEvalDiff, -191, 177) + 60;
        mainHistory[~us][(ss - 1)->currentMove.raw()] << evalDiff * 10;
        if (!ttHit && type_of(pos.piece_on(prevSq)) != PAWN
            && (ss - 1)->currentMove.type_of() != PROMOTION)
            sharedHistory.pawn_entry(pos)[pos.piece_on(prevSq)][prevSq] << evalDiff * 14;
    }


    // Step 8. Razoring
    // If eval is really low, skip search entirely and return the qsearch value
    if (allNode && eval < alpha - 339 * depth && !seekMate)
        return qsearch<NonPV>(pos, ss, alpha, beta);

    // Step 9. Futility pruning: child node
    // The depth condition is important for mate finding. It should NOT be tuned.
    if (!ss->ttPv && depth < (seekMate ? 6 : 19) && eval >= beta && (!ttData.move || ttCapture)
        && !is_loss(beta) && !is_win(eval))
    {
        Value futilityMult = std::min(45 + depth * 4, 87);
        futilityMult -= 20 * !ss->ttHit;

        Value futilityMargin = futilityMult * depth
                             - (2790 * improving + 316 * opponentWorsening) * futilityMult / 1024
                             + std::abs(correctionValue) / 187260;

        if (eval - futilityMargin >= beta)
            return (702 * beta + 322 * eval) / 1024;
    }

    // Step 10. Null move search with verification search
    if (cutNode
        && ss->staticEval + 50 * ss->priorNMPFailHigh >= beta - 14 * depth - 46 * improving + 368
        && !excludedMove && pos.non_pawn_material(us) && ss->ply >= nmpMinPly && beta >= -2028)
    {
        assert((ss - 1)->currentMove != Move::null());

        // Null move dynamic reduction based on depth
        // Odd threads reduce one ply less
        Depth R = 7 + depth / 3 + std::clamp((ss->staticEval - beta) / 261, 0, ss->ply / 2)
                - int(threadIdx & 1);
        R -= seekMate * R / 2;
        do_null_move(pos, ss);

        Value nullValue = -search<NonPV>(pos, ss + 1, -beta, -beta + 1, depth - R, false);

        undo_null_move(pos);

        // Do not return unproven mate or TB scores
        if (nullValue >= beta && !is_win(nullValue))
        {
            if (nmpMinPly || depth < 16)
            {
                ++ss->priorNMPFailHigh;
                return nullValue;
            }

            // Recursive verification is not allowed
            assert(!nmpMinPly);

            // Do verification search at high depths, with null move pruning
            // disabled until ply exceeds nmpMinPly.
            nmpMinPly = ss->ply + 3 * (depth - R) / 4;

            Value v = search<NonPV>(pos, ss, beta - 1, beta, depth - R, false);

            nmpMinPly = 0;

            if (v >= beta)
            {
                ++ss->priorNMPFailHigh;
                return nullValue;
            }
        }
        // If the null move search only just failed low, a real move is likely
        // to hold beta, so search the rest of the node one ply shallower.
        else if (nullValue >= beta - 57 && depth >= 2)
            depth--;
    }

    improving |= ss->staticEval >= beta;

    // Step 11. Internal iterative reductions
    // At sufficient depth, reduce depth for PV/Cut nodes without a TTMove.
    // (*Scaler) Making IIR more aggressive scales poorly.
    if (!allNode && depth >= 6 && !ttData.move)
        depth--;

    // Step 12. ProbCut
    // If we have a good enough capture (or queen promotion) and a reduced search
    // returns a value much above beta, we can (almost) safely prune the previous move.
    probCutBeta = beta + 242 - 66 * improving;
    if (depth >= 3 && !is_decisive(beta) && !(is_valid(ttData.value) && ttData.value < probCutBeta))
    {
        assert(probCutBeta < VALUE_INFINITE && probCutBeta > beta);

        MovePicker mp(pos, ttData.move, probCutBeta - ss->staticEval, &captureHistory);
        Depth      probCutDepth = depth - (improving ? 5 : 3);

        while ((move = mp.next_move()) != Move::none())
        {
            assert(move.is_ok());

            if (move == excludedMove || !pos.legal(move))
                continue;

            assert(pos.capture_stage(move));

            do_move(pos, move, pos.gives_check(move), true, *ss);
            // Perform a preliminary qsearch to verify that the move holds
            value = -qsearch<NonPV>(pos, ss + 1, -probCutBeta, -probCutBeta + 1);

            // If the qsearch held, perform the regular search
            if (value >= probCutBeta && probCutDepth > 0)
                value = -search<NonPV>(pos, ss + 1, -probCutBeta, -probCutBeta + 1, probCutDepth,
                                       !cutNode);

            undo_move(pos, move);

            if (value >= probCutBeta)
            {
                // Save ProbCut data into transposition table
                ttWriter.write(posKey, value_to_tt(value, ss->ply), ss->ttPv, BOUND_LOWER,
                               probCutDepth + 1, move, unadjustedStaticEval, tt.generation());

                if (!is_decisive(value))
                    return value - (probCutBeta - beta);
            }
        }
    }

moves_loop:  // When in check, search starts here

    // Step 13. A small ProbCut idea
    probCutBeta = beta + 404;
    if ((ttData.bound & BOUND_LOWER) && ttData.depth >= depth - 4 && ttData.value >= probCutBeta
        && !is_decisive(beta) && is_valid(ttData.value) && !is_decisive(ttData.value) && !seekMate)
        return probCutBeta;

    const PieceToHistory* contHist[] = {
      (ss - 1)->continuationHistory, (ss - 2)->continuationHistory, (ss - 3)->continuationHistory,
      (ss - 4)->continuationHistory, (ss - 5)->continuationHistory, (ss - 6)->continuationHistory};


    MovePicker mp(pos, ttData.move, depth, &mainHistory, &lowPlyHistory, &captureHistory, contHist,
                  &sharedHistory, ss->ply);

    value = bestValue;

    int moveCount = 0;

#if defined(MYTHOS_ZOBRIST)
    // NPS hot-path fix: one cheap per-node membership test against the set
    // of positions that carry at least one forbidden move, replacing a
    // hash-set probe per generated move (~30-50 per node). position_
    // has_forbidden() is a superset gate of is_forbidden() over the same
    // published snapshot, so the veto below fires on exactly the same moves.
    const bool mayHaveForbidden = Experience::enabled()
                               && Experience::position_has_forbidden(posKey);
#endif

    // Step 14. Loop through all pseudo-legal moves until no moves remain
    // or a beta cutoff occurs.
    while ((move = mp.next_move()) != Move::none())
    {
        assert(move.is_ok());

        if (move == excludedMove)
            continue;

#if defined(MYTHOS_ZOBRIST)
        // A confirmed Experience error is a hard exclusion, not merely a
        // lower-quality hint. This applies to normal search as well as the
        // book/TT paths, preventing the same position/move from recurring.
        if (mayHaveForbidden && Experience::is_forbidden(pos.key(), move))
        {
            bool hasSafeAlternative = false;
            for (const auto& legalMove : MoveList<LEGAL>(pos))
                if (legalMove != excludedMove
                    && !Experience::is_forbidden(pos.key(), legalMove)
                    // Hunk M3 (81): at the root the rescue must come from a move
                    // that is actually going to be searched. 'searchmoves' (the
                    // viewer, and any GUI that restricts the root) narrows
                    // rootMoves while MoveList<LEGAL> still enumerates every
                    // legal move, so a safe move that will never be searched
                    // used to mark every restricted root move as skippable. With
                    // the root sanitizer at the top of search() keeping the
                    // all-forbidden list, the loop then skipped all of them,
                    // moveCount stayed 0 and the engine answered 'bestmove (none)'.
                    && (!rootNode
                        || std::count(rootMoves.begin() + pvIdx,
                                      rootMoves.begin() + pvLast, legalMove)))
                {
                    hasSafeAlternative = true;
                    break;
                }
            if (hasSafeAlternative)
                continue;
        }
#endif

        // Check for legality
        if (!pos.legal(move))
            continue;

        // At root obey the "searchmoves" option and skip moves not listed in Root
        // Move List. In MultiPV mode we also skip PV moves that have been already
        // searched and those of lower "TB rank" if we are in a TB root position.
        if (rootNode && !std::count(rootMoves.begin() + pvIdx, rootMoves.begin() + pvLast, move))
            continue;

        ss->moveCount = ++moveCount;

        if (rootNode && is_mainthread() && nodes > NODES_LIMIT_OUTPUT)
            main_manager()->updates.onIter(
              {depth, UCIEngine::move(move, pos.is_chess960()), moveCount + pvIdx});
        if (PvNode)
            (ss + 1)->pv = nullptr;

        extension              = 0;
        const bool  capture    = pos.capture_stage(move);
        const bool  givesCheck = pos.gives_check(move);
        const Piece movedPiece = pos.moved_piece(move);

        // Calculate new depth for this move
        newDepth = depth - 1;

        int r = reduction(improving, depth, moveCount);

        // Decrease reduction for PvNodes
        if (PvNode)
            r -= 532;

        // Increase reduction for ttPv nodes
        // (*Scaler) Larger values scale well.
        if (ss->ttPv)
            r += 958;

        // Step 15. Pruning at shallow depths.
        // Depth conditions are important for mate finding.
        if (!rootNode && pos.non_pawn_material(us) && !is_loss(bestValue))
        {
            // Skip quiet moves if movecount exceeds our threshold
            if (moveCount >= (3 + depth * depth) / (2 - improving))
                mp.skip_quiet_moves();

            // Reduced depth of the next LMR search
            int lmrDepth = newDepth - r / 1024;

            if (capture || givesCheck)
            {
                const Piece capturedPiece = pos.piece_on(move.to_sq());
                const int   captHist =
                  capture_entry(captureHistory, pos, move, pos.threats_by(ALL_PIECES));

                // Futility pruning for captures
                if (!givesCheck && lmrDepth < 8)
                {
                    Value futilityValue = ss->staticEval + 234 + 238 * lmrDepth
                                        + PieceValue[capturedPiece] + 117 * captHist / 1024;

                    if (futilityValue <= alpha)
                        continue;
                }

                // SEE based pruning for captures and checks.
                // Avoid pruning sacrifices of our last piece for stalemate.
                int margin = 173 * depth + captHist * 33 / 1024;
                if ((alpha >= VALUE_DRAW || pos.non_pawn_material(us) != PieceValue[movedPiece])
                    && !pos.see_ge(move, -margin))
                    continue;
            }
            else if (!ss->followPV || !PvNode)
            {
                int history = (961 * (*contHist[0])[movedPiece][move.to_sq()]
                               + 923 * (*contHist[1])[movedPiece][move.to_sq()]
                               + 1012 * sharedHistory.pawn_entry(pos)[movedPiece][move.to_sq()])
                            / 1024;

                // Continuation history based pruning
                if (history < -4346 * depth)
                    continue;

                history += 69 * mainHistory[us][move.raw()] / 32;

                // (*Scaler): Generally, lower divisors scale well
                lmrDepth += lmr_history(history, depth);

                Value futilityValue =
                  ss->staticEval + 112 * lmrDepth + 86 * (ss->staticEval > alpha) + 152;

                // Futility pruning: parent node
                // (*Scaler): Generally, more frequent futility pruning scales well
                if (!ss->inCheck && lmrDepth < 12 && futilityValue <= alpha)
                {
                    if (bestValue <= futilityValue && !is_win(futilityValue))
                        bestValue = futilityValue;
                    continue;
                }

                lmrDepth = std::max(lmrDepth, 0);

                // Prune moves with negative SEE
                if (!pos.see_ge(move, -25 * lmrDepth * lmrDepth))
                    continue;
            }
        }

        // Step 16. Singular Extensions
        //
        // We check for "only moves": if one move fails high on (alpha, beta) but all
        // others fail low on (alpha-s, beta-s), then that move is singular. Singular
        // moves are extended to better estimate the result of the (putatively)
        // forced line. If it's non-singular, we may do some pruning or reduction.
        //
        // Recursive excluded search is avoided. The `excludedMove` mechanism
        // was historically a hack and remains a bit fragile.
        //
        // (*Scaler) Generally, higher singularBeta (i.e closer to ttValue)
        // and lower extension margins scale well.
        if (!rootNode && move == ttData.move && !excludedMove && depth >= 6 + ss->ttPv
            && is_valid(ttData.value) && !is_decisive(ttData.value) && (ttData.bound & BOUND_LOWER)
            && ttData.depth >= depth - 3 && !is_shuffling(move, ss, pos) && !seekMate)
        {
            Value singularBeta =
              ttData.value - (947 * depth + 970 * (ss->ttPv && !PvNode) * depth) / 1024;
            Depth singularDepth = newDepth / 2;

            ss->excludedMove = move;
            value = search<NonPV>(pos, ss, singularBeta - 1, singularBeta, singularDepth, cutNode);
            ss->excludedMove = Move::none();

            if (value < singularBeta)
            {
                int corrValAdj   = std::abs(correctionValue) / 201447;
                int doubleMargin = -2 + 191 * PvNode - 161 * !ttCapture - corrValAdj
                                 - 383 * ttMoveHistory / 32768 - (ss->ply > rootDepth) * 37;
                int tripleMargin = 70 + 267 * PvNode - 198 * !ttCapture + 79 * ss->ttPv - corrValAdj
                                 - (ss->ply > rootDepth) * 42;

                extension =
                  1 + (value < singularBeta - doubleMargin) + (value < singularBeta - tripleMargin);

                depth++;
            }

            // Multi-cut pruning
            // Our ttMove is assumed to fail high based on the bound of the TT entry,
            // and if after excluding the ttMove with a reduced search we fail high
            // over the original beta, we assume this expected cut-node is not
            // singular (multiple moves fail high), and we can prune the whole
            // subtree by returning a softbound.
            else if (value >= beta && !is_decisive(value))
            {
                ttMoveHistory << -396 - 102 * depth;

                if (!ss->inCheck && value > ss->staticEval)
                {
                    const int bonus =
                      std::clamp(int(value - ss->staticEval) * 704 / 1024,
                                 -CORRECTION_HISTORY_LIMIT / 4, CORRECTION_HISTORY_LIMIT / 4);
                    update_correction_history(pos, ss, *this, 1098 * bonus / 1024);
                }

                return value;
            }

            // Negative extensions
            // If other moves failed high over (ttValue - margin) without the
            // ttMove on a reduced search, but we cannot do multi-cut because
            // (ttValue - margin) is lower than the original beta, we do not know
            // if the ttMove is singular or can do a multi-cut, so we reduce the
            // ttMove in favor of other moves based on some conditions:

            // If the ttMove is assumed to fail high over current beta or
            // if we are on a cutNode
            else if (ttData.value >= beta || cutNode)
                extension = -3;
        }

        u64 nodeCount = rootNode ? u64(nodes) : 0;

        // Step 17. Make the move
        do_move(pos, move, givesCheck, capture, *ss);

        // Add extension to new depth
        newDepth += extension;

        // Step 18. Compute and apply late moves reductions/extensions (LMR)

        if (PvNode || depth > 1)
        {
            // Decrease reduction for PvNodes (*Scaler)
            if (ss->ttPv)
                r -= 3188 + PvNode * 986 + (is_valid(ttData.value) && ttData.value > alpha) * 889
                   + (ttData.depth >= depth) * (834 + cutNode * 933);

            // Base reduction offset to compensate for other tweaks
            r += 696;

            r -= moveCount * 70;
            r -= std::abs(correctionValue) / 25622;

            // Increase reduction for cut nodes
            if (cutNode)
                r += 4267 + 1031 * !ttData.move;

            // Increase reduction if ttMove is a capture
            if (ttCapture)
                r += 1057;

            // Increase reduction if next ply has a lot of fail high
            if ((ss + 1)->cutoffCnt > 1)
                r += 257 + 1061 * ((ss + 1)->cutoffCnt > 2) + 1154 * allNode;

            // For first picked move (ttMove) reduce reduction
            else if (move == ttData.move)
                r -= 1909;

            if (capture)
                ss->statScore =
                  (973 * int(PieceValue[pos.captured_piece()]) + 124 * *ss->captureEntry) / 128;
            else
                ss->statScore = (2236 * mainHistory[us][move.raw()]
                                 + 1160 * (*contHist[0])[movedPiece][move.to_sq()]
                                 + 1082 * (*contHist[1])[movedPiece][move.to_sq()])
                              / 1024;

            // Decrease/increase reduction for moves with a good/bad history
            r -= ss->statScore * 429 / 4096;

            if (!capture && !is_decisive(alpha))
                r += 3 * std::clamp(alpha - eval, -64, 96);

            // Scale up reductions for expected ALL nodes
            if (allNode)
                r += r * 268 / (256 * depth + 286);

            // When seeking a mate, reduce non-checking moves more and checking moves less
            if (seekMate && r > 0)
                r += (givesCheck ? -r : r) / 4;
        }

        // Apply the computed LMR
        if (depth >= 2 && moveCount > 1)
        {
            // In general we want to cap the LMR depth search at newDepth, but when
            // reduction is negative, we allow this move a limited search extension
            // beyond the first move depth. To avoid search explosion, extensions
            // are not allowed deep, relative to rootDepth, in the search tree.
            Depth d =
              std::max(1, newDepth + std::min(-r / 1024, ss->ply < 2 * rootDepth ? 2 : 0)) + PvNode;

            ss->reduction = newDepth - d;
            value         = -search<NonPV>(pos, ss + 1, -(alpha + 1), -alpha, d, true);
            ss->reduction = 0;

            // Do a full-depth search when reduced LMR search fails high
            // (*Scaler) Shallower searches here don't scale well
            if (value > alpha)
            {
                // Adjust full-depth search based on LMR results - if the result was
                // good enough search deeper, if it was bad enough search shallower.
                const bool doDeeperSearch    = d < newDepth && value > bestValue + 58;
                const bool doShallowerSearch = value < bestValue + 8;

                newDepth += doDeeperSearch - doShallowerSearch;

                if (newDepth > d)
                    value = -search<NonPV>(pos, ss + 1, -(alpha + 1), -alpha, newDepth, !cutNode);

                // Post LMR continuation history updates
                update_continuation_histories(ss, movedPiece, move.to_sq(), 1305);
            }
        }

        // Step 19. Full-depth search when LMR is skipped
        else if (!PvNode || moveCount > 1)
        {
            // Increase reduction if ttMove is not present
            if (!ttData.move)
                r += 1244;

            // If expected reduction is high, we reduce search depth here
            value = -search<NonPV>(pos, ss + 1, -(alpha + 1), -alpha,
                                   newDepth - (r > 5114) - (r > 5309 && newDepth > 2), !cutNode);
        }

        // Step 20. For PV nodes only, do a full PV search on the first move
        // or after a fail high, otherwise let the parent node fail low with
        // value <= alpha and try another move.
        if (PvNode && (moveCount == 1 || value > alpha))
        {
            (ss + 1)->pv = &pv;
            (ss + 1)->pv->clear();

            // Extend 1-move PVs and moves from transposition table if we are
            // about to dive into qsearch. Decisive score handling improves
            // mate finding and retrograde analysis.
            if (rootNode
                || (move == ttData.move
                    && ((is_valid(ttData.value) && is_decisive(ttData.value) && ttData.depth > 0)
                        || ttData.depth > 1)))
                newDepth = std::max(newDepth, 1);

            value = -search<PV>(pos, ss + 1, -beta, -alpha, newDepth, false);
        }

        // Step 21. Undo move
        undo_move(pos, move);

        assert(value > -VALUE_INFINITE && value < VALUE_INFINITE);

        // Step 22. Check for a new best move
        // If a stop occurred, the value of the search cannot be trusted,
        // and we return immediately without updating the best move,
        // principal variation or transposition table.
        if (threads.stop.load(std::memory_order_relaxed))
            return VALUE_ZERO;

        if (rootNode)
        {
            RootMove& rm = *std::find(rootMoves.begin(), rootMoves.end(), move);

            rm.update_statistics(value, nodes - nodeCount);

            // PV move or new best move?
            if (moveCount == 1 || value > alpha)
            {
                assert((ss + 1)->pv);
                rm.update_pv(value, alpha, beta, selDepth, *(ss + 1)->pv);

                // We record how often the best move has been changed in each iteration.
                // This information is used for time management. In MultiPV mode,
                // we must take care to only do this for the first PV line.
                if (moveCount > 1 && !pvIdx)
                    ++bestMoveChanges;
            }
            else
                // All other moves but the PV are set to the lowest value: this
                // is not a problem when sorting because the sort is stable and the
                // move position in the list is preserved -- just the PV is pushed up.
                rm.score = -VALUE_INFINITE;
        }

        // If we have an alternative move equal in value to the current bestmove,
        // we sometimes promote it to bestmove by pretending it just exceeds
        // alpha (but not beta).
        int inc = value == bestValue && ss->ply + 2 >= rootDepth && (int(nodes) & 14) == 0
               && !is_win(std::abs(value) + 1);

        if (value + inc > bestValue)
        {
            bestValue = value;

            if (value + inc > alpha)
            {
                bestMove = move;

                // Update PV even in fail-high case
                if (PvNode && !rootNode)
                    ss->pv->update(move, (ss + 1)->pv);

                if (value < beta)
                {
                    // Reduce other moves if we have found at least one score improvement
                    if (depth > 3 && depth < 12 && !is_decisive(value))
                        depth -= 3;

                    assert(depth > 0);
                    alpha = value;  // Update alpha here!
                }
                else
                {
                    // (*Scaler) Infrequent and small updates scale well
                    ss->cutoffCnt += (extension < 2) || PvNode;
                    break;  // Fail high
                }
            }
        }

        // If the move is worse than some previously searched move,
        // remember it, to update its stats later.
        if (move != bestMove && moveCount <= SEARCHEDLIST_CAPACITY)
            (capture ? capturesSearched : quietsSearched).push_back(move);
    }

    // Step 23. Check for mate and stalemate, otherwise update best move and history stats

    assert(moveCount || !ss->inCheck || excludedMove || !MoveList<LEGAL>(pos).size());

    // Adjust best value for fail high cases
    if (!is_decisive(bestValue) && bestValue > beta && !is_decisive(alpha))
        bestValue = (bestValue * depth + beta) / (depth + 1);

    // All legal moves have been searched: if there are no legal moves, it
    // must be a mate or a stalemate (just a fail low score if we are in a
    // singular extension search).
    if (!moveCount)
        bestValue = excludedMove ? alpha : ss->inCheck ? mated_in(ss->ply) : VALUE_DRAW;

    // If there is a move that produces search value greater than alpha,
    // we update the stats of searched moves.
    else if (bestMove)
    {
        update_all_stats(pos, ss, *this, bestMove, prevSq, quietsSearched, capturesSearched,
                         depth + (!ss->inCheck && ss->staticEval <= bestValue), ttData.move);
        if (!PvNode)
            ttMoveHistory << (bestMove == ttData.move ? 948 : -786);
    }

    // Bonus for the prior quiet move that caused the fail low
    else if (!priorCapture && prevSq != SQ_NONE)
    {
        int bonusScale = -235;
        bonusScale -= (ss - 1)->statScore / 109;
        bonusScale += std::min(59 * depth, 431);
        bonusScale += 200 * ((ss - 1)->moveCount > 8);
        bonusScale += 152 * (!ss->inCheck && bestValue <= ss->staticEval - 111);
        bonusScale += 153 * (!(ss - 1)->inCheck && bestValue <= -(ss - 1)->staticEval - 64);

        bonusScale = std::max(bonusScale, 0);

        // scaledBonus ranges from 0 to roughly 2.3M, overflows happen for
        // multipliers larger than 900
        const int scaledBonus = std::min(148 * depth - 83, 1217) * bonusScale;

        update_continuation_histories(ss - 1, pos.piece_on(prevSq), prevSq,
                                      scaledBonus * 286 / 16384);

        mainHistory[~us][(ss - 1)->currentMove.raw()] << scaledBonus * 212 / 32768;

        if (type_of(pos.piece_on(prevSq)) != PAWN && (ss - 1)->currentMove.type_of() != PROMOTION)
            sharedHistory.pawn_entry(pos)[pos.piece_on(prevSq)][prevSq] << scaledBonus * 329 / 8192;
    }

    // Bonus for the prior capture that caused the fail low
    else if (prevSq != SQ_NONE)
    {
        assert(priorCapture);

        *(ss - 1)->captureEntry << 847;
    }

    if (PvNode)
        bestValue = std::min(bestValue, maxValue);

    // If no good move is found and the previous position was ttPv, then the previous
    // opponent move is probably good and the new position is added to the search tree.
    if (bestValue <= alpha)
        ss->ttPv = ss->ttPv || (ss - 1)->ttPv;

    // Step 24. Write gathered information in transposition table. Note that the
    // static evaluation is saved as it was before correction history.
    if (!excludedMove && !(rootNode && pvIdx))
        ttWriter.write(posKey, value_to_tt(bestValue, ss->ply), ss->ttPv,
                       bestValue >= beta    ? BOUND_LOWER
                       : PvNode && bestMove ? BOUND_EXACT
                                            : BOUND_UPPER,
                       moveCount != 0 ? depth : std::min(MAX_PLY - 1, depth + 6), bestMove,
                       unadjustedStaticEval, tt.generation());

    // Adjust correction history if the best move is not a capture and
    // the error direction matches whether we are above/below bounds.
    if (!ss->inCheck && !(bestMove && pos.capture(bestMove))
        && (bestValue > ss->staticEval) == bool(bestMove))
    {
        auto bonus =
          std::clamp(int(bestValue - ss->staticEval) * depth * (bestMove ? 12 : 19) / 128,
                     -CORRECTION_HISTORY_LIMIT / 4, CORRECTION_HISTORY_LIMIT / 4);
        update_correction_history(pos, ss, *this, 1057 * bonus / 1024);
    }

    // The search is now complete
    assert(-VALUE_INFINITE < bestValue && bestValue < VALUE_INFINITE);
    return bestValue;
}


// Quiescence search extends the main search with tactical moves to reduce
// the horizon effect when static evaluation alone would be misleading.
// See https://www.chessprogramming.org/Horizon_Effect
// and https://www.chessprogramming.org/Quiescence_Search
template<NodeType nodeType>
Value Search::Worker::qsearch(Position& pos, Stack* ss, Value alpha, Value beta) {
// Commit 4: Unify common logic in main search and qsearch - MstemberaVondele

    static_assert(nodeType != Root);
    constexpr bool PvNode = nodeType == PV;

    assert(-VALUE_INFINITE <= alpha && alpha < beta && beta <= VALUE_INFINITE);
    assert(PvNode || (alpha == beta - 1));

    // Check if we have an upcoming move that draws by repetition
    if (alpha < VALUE_DRAW && pos.upcoming_repetition(ss->ply))
    {
        // A repetition that is only available is not a draw: no contempt here.
        alpha = VALUE_DRAW - 1 + Value(nodes & 0x2);
        if (alpha >= beta)
            return alpha;
    }

    PVMoves pv;

    Move  move, bestMove;
    Value bestValue, value, futilityBase;
    int   moveCount;

    // Step 1. Initialize node
    if (PvNode)
    {
        (ss + 1)->pv = &pv;
        ss->pv->clear();
    }

    bestMove    = Move::none();
    ss->inCheck = pos.checkers();
    moveCount   = 0;

    // Used to send selDepth info to GUI (selDepth counts from 1, ply from 0)
    if (PvNode && selDepth < ss->ply + 1)
        selDepth = ss->ply + 1;

    // Step 2. Check for an immediate draw or maximum ply reached
    if (pos.is_draw(ss->ply) || ss->ply >= MAX_PLY)
        return (ss->ply >= MAX_PLY && !ss->inCheck)
                   ? evaluate(pos)
                   : with_contempt(VALUE_DRAW, pos.side_to_move());

    assert(0 <= ss->ply && ss->ply < MAX_PLY);

    // Step 3. Transposition table lookup
    const Key posKey               = pos.key();
    auto [ttHit, ttData, ttWriter] = tt.probe(posKey);

    ss->ttHit    = ttHit;
    assert(ttHit || (ttData.move == Move::none() && ttData.value == VALUE_NONE));
    ttData.value = value_from_tt(ttData.value, ss->ply, pos.rule50_count());

    // At non-PV nodes we check for an early TT cutoff
    if (!PvNode && ttData.depth >= DEPTH_QS && is_valid(ttData.value)
        && (ttData.bound & (ttData.value >= beta ? BOUND_LOWER : BOUND_UPPER)))
        return ttData.value;

    // Step 4. Static evaluation of the position
    Value unadjustedStaticEval = VALUE_NONE;
    if (ss->inCheck)
        bestValue = futilityBase = -VALUE_INFINITE;
    else
    {
        const auto correctionValue = correction_value(*this, pos, ss);

        // Never assume anything about values stored in TT
        unadjustedStaticEval = ttHit && is_valid(ttData.eval) ? ttData.eval : evaluate(pos);
        ss->staticEval       = to_corrected_static_eval(unadjustedStaticEval, correctionValue);

        // ttValue can be used as a better position evaluation
        bestValue =
          ttHit && supports_eval_adjustment(ttData, ss->staticEval) && !is_decisive(ttData.value)
            ? ttData.value
            : ss->staticEval;

        // Stand pat. Return immediately if static value is at least beta
        if (bestValue >= beta)
        {
            assert(!is_decisive(bestValue));
            bestValue = (478 * bestValue + 546 * beta) / 1024;

            if (!ss->ttHit)
                ttWriter.write(posKey, VALUE_NONE, false, BOUND_NONE, DEPTH_UNSEARCHED,
                               Move::none(), unadjustedStaticEval, tt.generation());
            return bestValue;
        }

        if (bestValue > alpha)
            alpha = bestValue;

        futilityBase = ss->staticEval + 316;
    }

    const PieceToHistory* contHist[] = {(ss - 1)->continuationHistory};

    Square prevSq = (ss - 1)->currentMove.is_ok() ? (ss - 1)->currentMove.to_sq() : SQ_NONE;

    // Initialize a MovePicker object for the current position, and prepare
    // to search the moves. We presently use two stages of move generator in
    // quiescence search: captures, or evasions only when in check.
    MovePicker mp(pos, ttData.move, DEPTH_QS, &mainHistory, &lowPlyHistory, &captureHistory,
                  contHist, &sharedHistory, ss->ply);

    // Step 5. Loop through all pseudo-legal moves until no moves remain
    // or a beta cutoff occurs.
    while ((move = mp.next_move()) != Move::none())
    {
        assert(move.is_ok());

        if (!pos.legal(move))
            continue;

        const bool givesCheck = pos.gives_check(move);
        const bool capture    = pos.capture_stage(move);

        moveCount++;

        // Step 6. Pruning
        if (!is_loss(bestValue))
        {
            // Futility pruning and moveCount pruning
            if (!givesCheck && move.to_sq() != prevSq && !is_loss(futilityBase))
            {
                if (moveCount > 2)
                    continue;

                Value futilityValue = futilityBase + PieceValue[pos.piece_on(move.to_sq())];

                // If static eval + value of piece we are going to capture is
                // much lower than alpha, we can prune this move.
                if (futilityValue <= alpha)
                {
                    bestValue = std::max(bestValue, futilityValue);
                    continue;
                }

                // If static exchange evaluation is low enough, we can prune
                if (!pos.see_ge(move, alpha - futilityBase))
                {
                    bestValue = std::max(bestValue, std::min(alpha, futilityBase));
                    continue;
                }
            }

            // Skip non-captures
            if (!capture)
                continue;

            // Do not search moves with bad enough SEE values
            if (!pos.see_ge(move, -74))
                continue;
        }

        // Step 7. Make and search the move
        do_move(pos, move, givesCheck, capture, *ss);

        value = -qsearch<nodeType>(pos, ss + 1, -beta, -alpha);
        undo_move(pos, move);

        assert(value > -VALUE_INFINITE && value < VALUE_INFINITE);

        // Step 8. Check for a new best move
        if (value > bestValue)
        {
            bestValue = value;

            if (value > alpha)
            {
                bestMove = move;

                // Update PV even in fail-high case
                if (PvNode)
                    ss->pv->update(move, (ss + 1)->pv);

                if (value < beta)  // Update alpha here!
                    alpha = value;
                else
                    break;  // Fail high
            }
        }
    }

    // Step 9. Check for mate and stalemate
    // All legal moves have been searched. A special case: if we are
    // in check and no legal moves were found, it is checkmate.
    if (!moveCount)
    {
        if (ss->inCheck)  // Checkmate!
        {
            assert(!MoveList<LEGAL>(pos).size());
            return mated_in(ss->ply);  // Plies to mate from the root
        }

        // Only check for stalemate under specific conditions
        Color us = pos.side_to_move();
        if (!(pawn_single_push_bb(us, pos.pieces(us, PAWN)) & ~pos.pieces())
            && !pos.non_pawn_material(us) && type_of(pos.captured_piece()) >= KNIGHT
            && !MoveList<LEGAL>(pos).size())
            bestValue = VALUE_DRAW;
    }

    if (!is_decisive(bestValue) && bestValue > beta)
        bestValue = (482 * bestValue + 542 * beta) / 1024;

    // Step 10. Save gathered info in transposition table. The static evaluation
    // is saved as it was before adjustment by correction history.
    ttWriter.write(posKey, value_to_tt(bestValue, ss->ply), ttData.is_pv,
                   bestValue >= beta ? BOUND_LOWER : BOUND_UPPER, DEPTH_QS, bestMove,
                   unadjustedStaticEval, tt.generation());

    // The search is now complete
    assert(-VALUE_INFINITE < bestValue && bestValue < VALUE_INFINITE);
    return bestValue;
}

int Search::Worker::reduction(bool i, Depth d, int mn) const {
    const unsigned reductionScale = reductions[d] * reductions[mn];
    return reductionScale + !i * reductionScale * 193 / 512 + 961;
}

// elapsed() returns the time elapsed since the search started. If the
// 'nodestime' option is enabled, it will return the count of nodes searched
// instead. This function is called to check whether the search should be
// stopped based on predefined thresholds like time limits or nodes searched.
TimePoint Search::Worker::elapsed() const {
    return main_manager()->tm.elapsed([this]() { return threads.nodes_searched(); });
}


// Evaluate the current position of the game tree, from the point of view of
// the side to move.
Value Search::Worker::evaluate(const Position& pos) {
    return Eval::evaluate(network[numaAccessToken], pos, accumulatorStack, refreshTable);
}

namespace {

// Adjusts a mate or TB score from "plies to mate from the root" to
// "plies to mate from the current position". Standard scores are unchanged.
// The function is called before storing a value in the transposition table.
Value value_to_tt(Value v, int ply) { return is_win(v) ? v + ply : is_loss(v) ? v - ply : v; }


// Inverse of value_to_tt(): it adjusts a mate or TB score from the transposition
// table (which refers to the plies to mate/be mated from current position) to
// "plies to mate/be mated (TB win/loss) from the root". However, to avoid
// potentially false mate or TB scores related to the 50 moves rule and the
// graph history interaction, we return the highest non-TB score instead.
Value value_from_tt(Value v, int ply, int r50c) {

    if (!is_valid(v))
        return VALUE_NONE;

    // Handle TB win or better
    if (is_win(v))
    {
        // Downgrade a potentially false mate score
        if (is_mate(v) && VALUE_MATE - v > 100 - r50c)
            return VALUE_TB_WIN_IN_MAX_PLY - 1;

        // Downgrade a potentially false TB score
        if (VALUE_TB - v > 100 - r50c)
            return VALUE_TB_WIN_IN_MAX_PLY - 1;

        return v - ply;
    }

    // Handle TB loss or worse
    if (is_loss(v))
    {
        // Downgrade a potentially false mate score
        if (is_mated(v) && VALUE_MATE + v > 100 - r50c)
            return VALUE_TB_LOSS_IN_MAX_PLY + 1;

        // Downgrade a potentially false TB score
        if (VALUE_TB + v > 100 - r50c)
            return VALUE_TB_LOSS_IN_MAX_PLY + 1;

        return v + ply;
    }

    return v;
}


// Updates stats at the end of search() when a bestMove is found
void update_all_stats(const Position& pos,
                      Stack*          ss,
                      Search::Worker& workerThread,
                      Move            bestMove,
                      Square          prevSq,
                      SearchedList&   quietsSearched,
                      SearchedList&   capturesSearched,
                      Depth           depth,
                      Move            ttMove) {

    CapturePieceToHistory& captureHistory = workerThread.captureHistory;
    const Bitboard         threats        = pos.threats_by(ALL_PIECES);
// Commit 2: Accelerate TI calculating threat updates in rayspace (AVX512 impl) - 87flowersVondele

    int bonus = std::min(133 * depth - 85, 1379) + 378 * (bestMove == ttMove)
              + 38 * (ss - 1)->statScore / 1024;
    int malus = std::min(968 * depth - 235, 2244);

    // Important: don't remove the cast to a 64-bit number else the multiplication
    // can overflow on 32-bit platforms which would change the bench signature
    bonus += int(bonus * u64(quietsSearched.size() + capturesSearched.size()) / 256);

    if (!pos.capture_stage(bestMove))
    {
        update_quiet_histories(pos, ss, workerThread, bestMove, bonus * 903 / 1024);

        // Decrease stats for all non-best quiet moves
        int actualMalus = malus * 1168 / 1024;
        for (Move move : quietsSearched)
        {
            actualMalus = actualMalus * 922 / 1024;
            update_quiet_histories(pos, ss, workerThread, move, -actualMalus);
        }
    }
    else
    {
        // Increase stats for the best move in case it was a capture move
        capture_entry(captureHistory, pos, bestMove, threats) << bonus * 1423 / 1024;
    }

    // Extra penalty for a quiet early move that was not a TT move in
    // previous ply when it gets refuted.
    if ((ss - 1)->moveCount == 1 + (ss - 1)->ttHit && !pos.captured_piece())
        update_continuation_histories(ss - 1, pos.piece_on(prevSq), prevSq, -malus * 704 / 1024);

    // Decrease stats for all non-best capture moves
    for (const Move move : capturesSearched)
        capture_entry(captureHistory, pos, move, threats) << -malus * 1380 / 1024;
}


// Updates the continuation histories for the move pairs formed by
// the current move and the moves played in previous plies.
void update_continuation_histories(Stack* ss, Piece pc, Square to, int bonus) {
    static constexpr std::array<ConthistBonus, 5> conthist_bonuses = {
      {{1, 511}, {2, 345}, {3, 151}, {4, 257}, {6, 203}}};

    // Multipliers for positive history consistency
    constexpr int CMHCMultipliers[] = {95, 98, 113, 108, 123, 119};
    int           positiveCount     = 0;

    for (const auto [i, weight] : conthist_bonuses)
    {
        // Only update the first 2 continuation histories if we are in check
        if (ss->inCheck && i > 2)
            break;

        if ((ss - i)->currentMove.is_ok())
        {
            auto& historyEntry = (*(ss - i)->continuationHistory)[pc][to];
            if (historyEntry > 0)
                positiveCount++;

            int multiplier = CMHCMultipliers[positiveCount];
            historyEntry << bonus * weight * multiplier / 65536 + 73 * (i < 2);
        }
    }
}

// Updates move sorting heuristics

void update_quiet_histories(
  const Position& pos, Stack* ss, Search::Worker& workerThread, Move move, int bonus) {

    Color us = pos.side_to_move();
    workerThread.mainHistory[us][move.raw()] << bonus;  // Untuned to prevent duplicate effort

    if (ss->ply < LOW_PLY_HISTORY_SIZE)
        workerThread.lowPlyHistory[ss->ply][move.raw()] << bonus * 734 / 1024;

    update_continuation_histories(ss, pos.moved_piece(move), move.to_sq(), bonus * 795 / 1024);

    workerThread.sharedHistory.pawn_entry(pos)[pos.moved_piece(move)][move.to_sq()]
      << bonus * (bonus > -5 ? 1056 : 423) / 1024;
}
}

// When playing with strength handicap, choose the best move among a set of
// RootMoves using a statistical rule dependent on 'level'.
// Idea by Heinz van Saanen.
Move Skill::pick_best(const RootMoves& rootMoves, usize multiPV) {
    static PRNG rng(now());  // PRNG sequence should be non-deterministic

    // With tablebases at the root, rootMoves are ordered by tbRank rather
    // than by score, so compute the score range explicitly to keep 'delta'
    // non-negative.
    Value topScore = rootMoves[0].score;
    Value minScore = rootMoves[0].score;
    for (usize i = 1; i < multiPV; ++i)
    {
        topScore = std::max(topScore, rootMoves[i].score);
        minScore = std::min(minScore, rootMoves[i].score);
    }
    int    delta    = std::min(topScore - minScore, int(PawnValue));
    int    maxScore = -VALUE_INFINITE;
    double weakness = 120 - 2 * level;

    // Choose best move. For each move score we add two terms dependent on
    // weakness. One is deterministic and bigger for weaker levels, and one
    // is random. Then we choose the move with the resulting highest score.
    for (usize i = 0; i < multiPV; ++i)
    {
        // This is our magic formula
        int push = int(weakness * int(topScore - rootMoves[i].score)
                       + delta * (rng.rand<unsigned>() % int(weakness)))
                 / 128;

        if (rootMoves[i].score + push >= maxScore)
        {
            maxScore = rootMoves[i].score + push;
            best     = rootMoves[i].pv[0];
        }
    }

    return best;
}

// Function to detect when we are out of available time and stop the search,
// and to print debug info.
void SearchManager::check_time(Search::Worker& worker) {

    if (--callsCnt > 0)
        return;

    // When using nodes, ensure checking rate is not lower than 0.1% of nodes
    callsCnt = worker.limits.nodes ? std::min(512, int(worker.limits.nodes / 1024)) : 512;

    static TimePoint lastInfoTime = now();

    TimePoint elapsed = tm.elapsed([&worker]() { return worker.threads.nodes_searched(); });
    TimePoint tick    = worker.limits.startTime + elapsed;

    if (tick - lastInfoTime >= 1000)
    {
        lastInfoTime = tick;
        dbg_print();
    }

    // We should not stop pondering until told so by the GUI
    if (ponder)
        return;

    if ((worker.limits.use_time_management() && (elapsed > tm.maximum() || stopOnPonderhit))
        || (worker.limits.movetime && elapsed >= worker.limits.movetime)
        || (worker.limits.nodes && worker.threads.nodes_searched() >= worker.limits.nodes))
        worker.threads.stop = true;
}

void SearchManager::clear() {
    // These two affect the time taken on the first move of a game:
    bestPreviousAverageScore = VALUE_INFINITE;
    previousTimeReduction    = 0.85;

    callsCnt           = 0;
    bestPreviousScore  = VALUE_INFINITE;
    originalTimeAdjust = -1;
    tm.clear();
}

// Used to correct and extend PVs for moves that have a TB (but not a mate) score.
// Keeps the search based PV for as long as it is verified to maintain the game
// outcome, truncates afterwards. Finally, extends to mate the PV, providing a
// possible continuation (but not a proven mating line).
void syzygy_extend_pv(const OptionsMap&         options,
                      const Search::LimitsType& limits,
                      Position&                 root,
                      RootMove&                 rootMove,
                      Value&                    v,
                      const usize               multiPV) {

    auto t_start      = std::chrono::steady_clock::now();
    int  moveOverhead = int(options["Move Overhead"]);
    bool rule50       = bool(options["Syzygy50MoveRule"]);

    // Do not use more than moveOverhead / 2 ms, if time management is active.
    // Under 'nodestime' the pos.do_move() calls come for free.
    auto time_abort = [&t_start, &moveOverhead, &limits, &multiPV]() -> bool {
        auto t_end = std::chrono::steady_clock::now();
        return !limits.npmsec && limits.use_time_management()
            && 2 * multiPV * std::chrono::duration<double, std::milli>(t_end - t_start).count()
                 >= moveOverhead;
    };

    if (time_abort())
        return;

    // Upstream (21-nov): walk the PV on a copy that is never undone. The PV may
    // exceed the MAX_HIST states the caller's own ring buffer keeps.
    std::unique_ptr<Position> walker = std::make_unique<Position>();
    Position&                 pos    = *walker;
    pos.set(root.fen(), root.is_chess960());
    pos.copy_state_infos(root);

    // Step 0, do the rootMove, no correction allowed, as needed for MultiPV in TB
    pos.do_move(rootMove.pv[0]);
    int ply = 1;

    // Step 1, walk the PV to the last position in TB with correct decisive score
    while (usize(ply) < rootMove.pv.size())
    {
        Move& pvMove = rootMove.pv[ply];

        RootMoves legalMoves;
        for (const auto& m : MoveList<LEGAL>(pos))
            legalMoves.emplace_back(m);

        TB::Config config = TB::rank_root_moves(options, pos, legalMoves, false, time_abort);
        RootMove&  rm     = *std::find(legalMoves.begin(), legalMoves.end(), pvMove);

        if (legalMoves[0].tbRank != rm.tbRank)
            break;

        ply++;

        pos.do_move(pvMove);

        // Do not allow for repetitions or drawing moves along the PV in TB regime
        if (config.rootInTB && ((rule50 && pos.is_draw(ply)) || pos.is_repetition(ply)))
        {
            pos.undo_move(pvMove);
            ply--;
            break;
        }

        // Full PV shown will thus be validated and end in TB. If we cannot
        // validate the full PV in time, we do not show it.
        if (config.rootInTB && time_abort())
            break;
    }

    // Resize the PV to the correct part
    rootMove.pv.resize(ply);

    // Step 2, now extend the PV to mate, as if the user explored syzygy-tables.info
    // using top ranked moves (minimal DTZ), which gives optimal mates only for simple
    // endgames e.g. KRvK.
    while (!(rule50 && pos.is_draw(0)))
    {
        if (time_abort())
            break;

        RootMoves legalMoves;
        for (const auto& m : MoveList<LEGAL>(pos))
        {
            auto& rm = legalMoves.emplace_back(m);
            pos.do_move(m);
            // Give a score of each move to break DTZ ties restricting opponent
            // mobility, but not giving the opponent a capture.
            for (const auto& mOpp : MoveList<LEGAL>(pos))
                rm.tbRank -= pos.capture(mOpp) ? 100 : 1;
            pos.undo_move(m);
        }

        // Mate found
        if (legalMoves.empty())
            break;

        // Sort moves according to their above assigned rank.
        // This will break ties for moves with equal DTZ in rank_root_moves.
        std::stable_sort(
          legalMoves.begin(), legalMoves.end(),
          [](const Search::RootMove& a, const Search::RootMove& b) { return a.tbRank > b.tbRank; });

        // The winning side tries to minimize DTZ, the losing side maximizes it
        TB::Config config = TB::rank_root_moves(options, pos, legalMoves, true, time_abort);

        if (!config.rootInTB)
            break;

        // If the best move only draws, so does the PV. Without DTZ we do not follow
        // it, and without the 50-move rule nothing would end it, so we stop here
        if (legalMoves[0].tbScore == VALUE_DRAW && (!config.dtzRanked || !rule50))
        {
            v = VALUE_DRAW;
            break;
        }

        // If DTZ is not available we might not find a mate, so we bail out
        if (!config.dtzRanked)
            break;

        ply++;

        Move& pvMove = legalMoves[0].pv[0];
        rootMove.pv.push_back(pvMove);
        pos.do_move(pvMove);
    }

    // Finding a draw in this function is an exceptional case, that cannot happen
    // during engine game play, since we have a winning score, and play correctly
    // with TB support. However, it can be that a position is draw due to the 50 move
    // rule if it has been reached on the board with a non-optimal 50 move counter
    // (e.g. 8/8/6k1/3B4/3K4/4N3/8/8 w - - 54 106 ) which TB with dtz counter rounding
    // cannot always correctly rank. See also
    // https://github.com/official-stockfish/Stockfish/issues/5175#issuecomment-2058893495
    // We adjust the score to match the found PV. Note that a TB loss score can be
    // displayed if the engine did not find a drawing move yet, but eventually search
    // will figure it out (e.g. 1kq5/q2r4/5K2/8/8/8/8/7Q w - - 96 1 )
    if (rule50 ? pos.is_draw(0) : pos.is_repetition(0))
        v = VALUE_DRAW;

    // Inform if we couldn't get a full extension in time
    if (time_abort())
        sync_cout
          << "info string Syzygy based PV extension requires more time, increase Move Overhead as needed."
          << sync_endl;
}

void SearchManager::output_pv(Search::Worker&           worker,
                              const ThreadPool&         threads,
                              const TranspositionTable& tt,
                              Depth                     depth) {

    const auto nodes     = threads.nodes_searched();
    auto&      rootMoves = worker.rootMoves;
    auto&      pos       = worker.rootPos;
    usize      multiPV   = std::min(usize(worker.options["MultiPV"]), rootMoves.size());
    u64        tbHits    = threads.tb_hits() + (worker.tbConfig.rootInTB ? rootMoves.size() : 0);

    for (usize i = 0; i < multiPV; ++i)
    {
        bool usePreviousScore = rootMoves[i].score == -VALUE_INFINITE;

        if (depth == 1 && usePreviousScore && i > 0)
            continue;

        Depth d = usePreviousScore ? std::max(1, depth - 1) : depth;
        Value v = usePreviousScore ? rootMoves[i].previousScore : rootMoves[i].uciScore;

        if (v == -VALUE_INFINITE)
            v = VALUE_ZERO;

        bool isTBScore = worker.tbConfig.rootInTB && !is_mate_or_mated(v);
        v              = isTBScore ? rootMoves[i].tbScore : v;

        // Potentially correct and extend the PV, and in exceptional cases v.
        // Previous PVs have already been extended. Inexact flags indicate an unreliable PV.
        if (is_decisive(v) && !is_mate_or_mated(v) && !usePreviousScore
            && (!rootMoves[i].is_inexact() || isTBScore))
            syzygy_extend_pv(worker.options, worker.limits, pos, rootMoves[i], v, multiPV);

        std::string pv;
        for (Move m : usePreviousScore ? rootMoves[i].previousPV : rootMoves[i].pv)
            pv += UCIEngine::move(m, pos.is_chess960()) + " ";

        // Remove last whitespace
        if (!pv.empty())
            pv.pop_back();

        auto wdl = worker.options["UCI_ShowWDL"] ? UCIEngine::wdl(v, pos) : "";

        // Scores cannot be both exact and inexact
        assert(!(rootMoves[i].inexactLower && rootMoves[i].inexactUpper));
        auto bound = rootMoves[i].inexactLower ? "lowerbound"
                   : rootMoves[i].inexactUpper ? "upperbound"
                                               : "";

        InfoFull info;

        info.depth    = d;
        info.selDepth = rootMoves[i].selDepth;
        info.multiPV  = i + 1;
        info.score    = {v, pos};
        info.wdl      = wdl;

        // TB and previous scores are exact, even though their flags may say otherwise
        if (!(isTBScore || usePreviousScore))
            info.bound = bound;

        TimePoint time = std::max(TimePoint(1), tm.elapsed_time());
        info.timeMs    = time;
        info.nodes     = nodes;
        info.nps       = nodes * 1000 / time;
        info.tbHits    = tbHits;
        info.pv        = pv;
        info.hashfull  = tt.hashfull();

        updates.onUpdateFull(info);
    }
}

void RootMove::update_pv(
  Value value, Value alpha, Value beta, int selectiveDepth, const PVMoves& childPv) {
    score        = value;
    uciScore     = std::clamp(value, alpha, beta);
    inexactLower = value >= beta;
    inexactUpper = value <= alpha;
    selDepth     = selectiveDepth;

    pv.resize(1);
    pv.insert(pv.end(), childPv.begin(), childPv.end());
}

void RootMove::update_statistics(Value value, u64 nodesSearched) {

    const u64 previousEffort = std::max(u64(1), effort);
    effort += nodesSearched;

    // Exponential moving average parameters for root move
    constexpr u64 Scale          = 32;
    constexpr u64 ChiNumerator   = 3;
    constexpr u64 ChiDenominator = 2;   // Chi = 3/2 = 1.5
    constexpr u64 MinWeight      = 12;  // 37.5% minimum weight
    constexpr u64 MaxWeight      = 24;  // 75% maximum weight

    u64 w     = std::clamp((Scale * nodesSearched * ChiDenominator)
                             / (nodesSearched * ChiDenominator + ChiNumerator * previousEffort),
                           MinWeight, MaxWeight);
    u64 w_mss = std::min(w, u64(16));
    const i64 sqValue = i64(value) * std::abs(value);

    if (averageScore == -VALUE_INFINITE)
        averageScore = value;
    else
        averageScore = Value((value * w + averageScore * (Scale - w)) / Scale);

    if (meanSquaredScore == -VALUE_INFINITE * VALUE_INFINITE)
        meanSquaredScore = value * std::abs(value);
    else
        meanSquaredScore =
          Value((sqValue * w_mss + int64_t(meanSquaredScore) * (Scale - w_mss)) / Scale);
}


// Called in case we have no ponder move before exiting the search,
// for instance, in case we stop the search during a fail high at root.
// We try hard to have a ponder move to return to the GUI, otherwise
// in case of 'ponder on' we have nothing to think about.
bool RootMove::extract_ponder_from_tt(const TranspositionTable& tt, Position& pos) {

    assert(pv.size() == 1 && pv[0] != Move::none());

    pos.do_move(pv[0]);

    if (!pos.is_draw(1))
    {
        auto [ttHit, ttData, ttWriter] = tt.probe(pos.key());
        if (ttHit && MoveList<LEGAL>(pos).contains(ttData.move))
            pv.push_back(ttData.move);
    }

    pos.undo_move(pv[0]);
    return pv.size() > 1;
}


}  // namespace Stockfish
