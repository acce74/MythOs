/*
  Mythos chess engine, a UCI chess playing engine derived from Stockfish 19
  Copyright (C) 2026 Antonio Calzada.
*/

#include "engine.h"

#include <algorithm>
#include <cassert>
#include <filesystem>
#include <deque>
#include <iosfwd>
#include <memory>
#include <ostream>
#include <sstream>
#include <string_view>
#include <utility>
#include <vector>

#include "evaluate.h"
#include "misc.h"
#include "nnue/network.h"
#include "nnue/nnue_common.h"
#include "numa.h"
#include "perft.h"
#include "position.h"
#include "search.h"
#include "shm.h"
#include "syzygy/tbprobe.h"
#include "types.h"
#include "uci.h"
#include "ucioption.h"

// --- Mythos Experience integration ---
#ifdef MYTHOS_ZOBRIST
#include "experience.h"
#include "experience_compat.h"  // for Experience::g_options and utility
#include <cstdio>
#include <cstdlib>
#endif

namespace Stockfish {

#ifdef MYTHOS_ZOBRIST
static void on_exp_enabled(const Option& opt) {
    sync_cout << "info string Experience Enabled is now: "
              << (opt ? "enabled" : "disabled") << sync_endl;
    ::Experience::init();
    if (bool(opt))
        ::Experience::resume_learning();
}

static void on_exp_file(const Option&) { ::Experience::init(); }
#else
static void on_exp_enabled(const Option&) {}
static void on_exp_file(const Option&) {}
#endif

namespace NN = Eval::NNUE;

int MaxThreads = std::max(1024, 4 * int(get_hardware_concurrency()));

// The default configuration will attempt to group L3 domains up to 32 threads.
// This size was found to be a good balance between the Elo gain of increased
// history sharing and the speed loss from more cross-cache accesses (see
// PR#6526). The user can always explicitly override this behavior.
constexpr NumaAutoPolicy DefaultNumaPolicy = BundledL3Policy{32};

Engine::Engine(std::optional<std::filesystem::path> path) :
    binaryDirectory(path ? CommandLine::get_binary_directory(*path) : std::filesystem::path{}),
    numaContext(NumaConfig::from_system(DefaultNumaPolicy)),
    threads(),
    networkFile{std::nullopt},
    network(numaContext, get_default_network()) {

    pos.set(StartFEN, false);

#ifdef MYTHOS_ZOBRIST
    // Bridge to allow Experience::options() to access the engine options.
    if (!::Experience::bind_options(options))
    {
        std::fputs("Mythos Experience supports only one Engine instance per process\n", stderr);
        std::abort();
    }
#endif

    options.add(  //
      "Debug Log File", Option("", [](const Option& o) {
          start_logger(path_from_utf8(std::string(o)));
          return std::nullopt;
      }));

    options.add(  //
      "NumaPolicy", Option("auto", [this](const Option& o) {
          if (!set_numa_config_from_option(o))
              return "NumaPolicy: invalid value '" + std::string(o) + "', keeping previous config.";
          return numa_config_information_as_string() + "\n"
               + thread_allocation_information_as_string();
      }));

    options.add(  //
      "Threads", Option(1, 1, MaxThreads, [this](const Option& o) {
          if (dirty || threads.num_threads() != usize(o))
              resize_threads();
          return thread_allocation_information_as_string();
      }));

    options.add(  //
      "Hash", Option(16, 1, MaxHashMB, [this](const Option& o) {
          if (dirty || tt.size() != usize(o))
              set_tt_size(o);
          return std::nullopt;
      }));

    options.add(  //
      "Clear Hash", Option([this](const Option&) {
          search_clear();
          return std::nullopt;
      }));

    options.add(  //
      "Ponder", Option(false));

    // Hidden (21-oct-2026): a GUI that leaves MultiPV at 2 makes its evaluation
    // pane print two lines per iteration -- the best move and the second best --
    // with the same depth and node count. Read as a column that looks like the
    // engine contradicting itself (measured on game #302: -0.06 and -11.79 at
    // depth 30, the second one being the score of the only alternative that
    // drops the queen). Hiding it keeps the default of 1 everywhere the option
    // is not set on purpose, while the Viewer and the analysis pipeline, which
    // ask for MultiPV 4 explicitly, keep working.
    options.add(  //
      "MultiPV", Option(1, 1, MAX_MOVES), true);

    // Hidden: lowering the skill weakens the engine deliberately; it must keep
    // its default. Still readable by search.cpp, still settable via 'setoption'.
    options.add("Skill Level", Option(20, 0, 20), true);

    options.add("Move Overhead", Option(10, 0, 5000));

    options.add("nodestime", Option(0, 0, 10000));

    // Hidden: MYTHOS is not verified for Chess960; exposing it invites play on
    // variants the experience book and the NNUE cannot handle correctly.
    options.add("UCI_Chess960", Option(false), true);

    // Hidden together with UCI_Elo: rating-limited play costs strength.
    options.add("UCI_LimitStrength", Option(false), true);

    // Hidden together with UCI_LimitStrength: it is only read when that flag is
    // set, so on its own it is inert and only clutters the GUI.
    options.add("UCI_Elo",
                Option(Stockfish::Search::Skill::LowestElo, Stockfish::Search::Skill::LowestElo,
                       Stockfish::Search::Skill::HighestElo),
                true);

    options.add("UCI_ShowWDL", Option(false));

    options.add(  //
      "SyzygyPath", Option("", [](const Option& o) {
          Tablebases::init(o);
          return std::nullopt;
      }));

    options.add("SyzygyProbeDepth", Option(1, 1, 100));

    options.add("Syzygy50MoveRule", Option(true));

    options.add("SyzygyProbeLimit", Option(7, 0, 7));

    // Syzygy (root-only tablebase short-circuit; mandate 03-oct-2026,
    // secciones 6.2/6.3; default flipped ON by mandate cierre-final-r2 P1).
    // Reimplemented from the hpoiters/Stockfish19plus release diff rather than
    // merged blind. Retired 13-oct-2026 while no tablebase sat on the probe
    // path; re-enabled 15-nov-2026 for the D:\SYZYGY deployment. HIDDEN
    // (third argument true) on purpose: the visible-option gate counts
    // exactly 21 options, and the enable/coverage semantics already belong to
    // SyzygyPath + SyzygyProbeLimit (upstream behaviour, untouched). ON by
    // default is inert unless ALL its gates hold: the root fully covered by
    // loaded tables (empty SyzygyPath - the Stockfish default - never covers
    // anything, so bench, perft and every fixed-limit command are
    // byte-identical with the option on), a clocked 'go', root only,
    // MultiPV 1, no searchmoves/ponder/infinite/mate/depth/nodes.
    options.add("Syzygy", Option(true), true);

    // EMAN-style net hiding, taken one step further: the option is also hidden
    // from the UCI list (§ 54/§ 68 convention), so the GUI never sees it at
    // all and the embedded net can never be untuned by the user. The option
    // stays registered: setoption still works (console/reviewer), and a
    // concrete filename remains the external-override path for us.
    options.add(  //
      "EvalFile", Option("<internal>", [this](const Option& o) {
          std::string value(o);
          if (value == "<internal>")
              value = EvalFileDefaultName;
          load_network(path_from_utf8(value));
          return std::nullopt;
      }),
      true);

    // ===== Mythos Experience UCI options =====
    // Enabled by default: the file is loaded at the first
    // 'isready' and its statistics are printed, e.g.
    // "info string Mythos.exp -> Total moves: ... Total positions: ...
    //  Duplicate moves: ... Fragmentation: ...%"
    options.add("Experience Enabled",
                Option(true, [](const Option& opt) {
                    on_exp_enabled(opt);
                    return std::nullopt;
                }));

    // The DEFAULT book lives beside the executable, not beside the CWD: a GUI
    // that launches the engine from an arbitrary working directory (cutechess
    // GUI, double-click) used to split the book into a ghost 'Mythos.exp' in
    // its own CWD (§85(6) incident). Resolve the default once here against
    // binaryDirectory (computed from argv0 -> GetModuleFileName in misc.cpp),
    // so the loaded and saved book is always the one in the engine folder.
    // Explicit values keep the documented CWD contract: a relative path set by
    // the operator is still resolved against current_path() in
    // uci.cpp(normalize_experience_path) — tests/exp_contracts.py::phase_contract and
    // every scratch runner rely on that.
    std::string expFileDefault = "Mythos.exp";
    if (!binaryDirectory.empty())
        expFileDefault = (binaryDirectory / "Mythos.exp").u8string();

    options.add("Experience File",
                Option(expFileDefault.c_str(), [](const Option& opt) {
                    on_exp_file(opt);
                    return std::nullopt;
                }));

    options.add("Experience Readonly",
                Option(false, [](const Option& opt) {
                    sync_cout << "info string Experience Readonly is now: "
                              << (opt ? "enabled" : "disabled") << sync_endl;
                    return std::nullopt;
                }));

    // Hidden y en true desde el 29-oct-2026 (orden del propietario): el motor
    // juega y aprende la jugada de libro por defecto sin que la GUI tenga que
    // encender nada. Sigue siendo un check settable (el lote y los contratos
    // la apagan con setoption) pero no se anuncia: el unico knob visible del
    // libro es Zero Nodes (cero nodos para torneos vs buscar/aprender).
    options.add("Experience Book",
                Option(true, [](const Option& opt) {
                    sync_cout << "info string Experience Book is now: "
                              << (opt ? "enabled" : "disabled") << sync_endl;
                    return std::nullopt;
                }),
                true);

    // Visible desde el 29-oct-2026 (orden del propietario): por defecto (false)
    // la raiz se recorta a la jugada de libro y se busca de verdad, con score/
    // profundidad reales y aprendizaje. Con true recupera el comportamiento
    // zero-node de HypnoS: la jugada se juega sin busqueda y no se aprende de
    // ella (solo queda en el rastro de Capa B via note_book_choice), pensado
    // para torneos. El nombre dice el mecanismo (cero nodos); combinado con
    // Experience Book: false = sin libro, Book=true+Zero=false = juega/aprende,
    // Book=true+Zero=true = torneo.
    options.add("Experience Book Zero Nodes", Option(false));

    // Hidden (24-oct-2026): reproducible draws inside a priority group. 0
    // (default) seeds from the high-resolution clock mixed with the PID, so two
    // engines started together do not share a sequence; a positive value makes
    // the group draw deterministic for tests. Hidden: a test lever, not a knob.
    // The generator is a function-local static initialised on the FIRST group
    // draw: changing this option afterwards, or ucinewgame, does not re-seed it.
    // A fresh sequence requires a new process.
    options.add("Experience Book Seed", Option(0, 0, 2147483647), true);

    // Removed 21-oct-2026: 'Experience Book Width'. It drew uniformly at random
    // among the top N book candidates, so Width 2 played the second-best book
    // move half the time. That is not variety, it is a handicap applied to the
    // engine's own opening: measured over 302 games the openings were already
    // repetitive (14 distinct 6-ply prefixes, 30% sharing the same one), and the
    // cure for that is an opening suite, not a weaker book choice. The book now
    // always plays its best candidate (search.cpp).

    // Hidden: this weight is part of the tuned Layer C / book quality formula
    // (read by search.cpp and experience.cpp); changing it degrades book
    // selection, so it is frozen at its default for the user.
    options.add("Experience Book Eval Importance",
                Option(5, 0, 10, [](const Option& opt) {
                    sync_cout << "info string Experience Book Eval Importance = " << int(opt) << sync_endl;
                    return std::nullopt;
                }),
                true);

    // Default 20 (owner rule 10-nov-2026): the minimum learnable depth is 20
    // (NetRefreshMinDepth), and the book gate follows that same floor.
    options.add("Experience Book Min Depth",
                Option(20, Experience::MinDepth, 64, [](const Option& opt) {
                    sync_cout << "info string Experience Book Min Depth = " << int(opt) << sync_endl;
                    return std::nullopt;
                }));

    // Hidden (25-oct-2026): tolerance of Layer C's White colour gate. 0 keeps the
    // historical 'White needs cp >= 0'; N admits White entries down to -N cp.
    // Clamped at 50 so a stray value cannot turn the gate into 'no gate'.
    // Default 20 by owner decision (measured: book root playability 47.0% -> 72.6%
    // over the 6,828 own positions of the 60+1 lot, regret mean 0.1 cp / p90 0 over
    // the 1,746 newly playable ones).
    options.add("Experience Book White Margin", Option(20, 0, 50), true);

    // Default 50 and hard cap 100 by owner decision (28-oct-2026, revision):
    // the book may answer until full move 50 by default, and a profile can
    // lower or raise it within 1..100. The previous 30/30 policy is superseded.
    // The viewer reads this handshake value as its own play gate and keeps a
    // 100-move inspection window, so entries past the play gate are still
    // visible and marked MAX MOVES.
    options.add("Experience Book Max Moves",
                Option(50, 1, 100, [](const Option& opt) {
                    sync_cout << "info string Experience Book Max Moves = " << int(opt) << sync_endl;
                    return std::nullopt;
                }));

    // NOTE: the old Layer C Black margin was retired 24-oct-2026. The raw floor
    // (-100) converts to -29.09..-35.29 cp across the whole material range, so
    // it always bound first; Black now has only the raw floor.
    // Hidden: tuning lever of the training pipeline (protects the opening
    // phase); a GUI tweak would silently unbalance learning in that window.
    options.add(
      "Experience Opening Protection Moves",
      Option(8, 0, 50, [](const Option& opt) {
          sync_cout << "info string Experience Opening Protection Moves = " << int(opt)
                    << sync_endl;
          return std::nullopt;
      }),
      true);

    // 57 (H-03): when true (default), a loss is inferred from the trail itself
    // (finalV <= LossThreshold AND maxDrop > TdThreshold) and earns the full
    // severity plus the forbidden veto, even if the GUI never sends `result`.
    // Set to false to restore the pre-57 behaviour (no inference at all).
    // Hidden: turning it off disables H-03 loss inference, which the whole
    // batch-review contract depends on; never a user-facing choice.
    options.add(
      "Experience Infer Verdicts",
      Option(true, [](const Option& opt) {
          sync_cout << "info string Experience Infer Verdicts is now: "
                    << (opt ? "enabled" : "disabled") << sync_endl;
          return std::nullopt;
      }),
      true);

    // Fase 1.5 (10-nov-2026): a client that plays a REAL game one FEN at a
    // time (the tablet bot and anything else that sends 'position fen' per
    // ply) is not an analysis position, but the UCI loop pauses learning on
    // every 'position fen' by design (walkthrough H-V5-3) and a FEN-driven
    // game then learns nothing at all: measured, 'position fen' + depth 16
    // writes 0 records while 'position startpos' writes 1. The client cannot
    // send a move history it does not have, so it declares the intent here
    // instead. Default false keeps every analysis flow exactly as it was: the
    // pause is only lifted when a caller opts in. Hidden: a client contract,
    // not a per-game user choice.
    options.add(
      "Experience Learn From Fen",
      Option(false, [](const Option& opt) {
          sync_cout << "info string Experience Learn From Fen is now: "
                    << (opt ? "enabled" : "disabled") << sync_endl;
          return std::nullopt;
      }),
      true);

    // --- Mythos Experience: AutoClean options ---
    // When enabled, a successful load compares the on-disk group count with
    // the merged position count and atomically rewrites the file whenever
    // fragmentation reaches the threshold. Enabled by default for the training
    // phase: long batches fragment the file via incremental appends, and the
    // 10% threshold keeps automatic rewrites rare but the file healthy.
    // Hidden: disabling AutoClean lets fragmentation grow past the bounds the
    // reviewer's CRC/purge flow assumes; automatic by design.
    options.add(
      "Experience AutoClean",
      Option(true, [](const Option& opt) {
          sync_cout << "info string Experience AutoClean is now: " << (opt ? "enabled" : "disabled")
                    << sync_endl;
          return std::nullopt;
      }),
      true);

    // Hidden together with AutoClean: same contract, same rationale.
    options.add(
      "Experience AutoClean Threshold",
      Option(10, 1, 50, [](const Option& opt) {
          sync_cout << "info string Experience AutoClean Threshold = " << int(opt) << "%"
                    << sync_endl;
          return std::nullopt;
      }),
      true);

    // Fase 1.1 (deploy artifact): the veto sidecar '<book>.errors' holds the
    // engine's negative memory. Restoring a book WITHOUT its sidecar silently
    // drops every veto. Tanda final T1: the default is now PROTECTIVE (true)
    // because a GUI session cannot set a hidden option, so the default is the
    // only shield outside the lot launcher. Measured on the released binary with
    // the two options forced to their protective values: a clean boot (empty
    // book) still creates book+sidecar and persists learning WITHOUT poisoning
    // (the sidecar check only fires on a NON-EMPTY book, see experience.cpp), the
    // virgin bench stays exact and a valid own-fingerprint book loads clean. No
    // legitimate flow breaks, so 'true' becomes the default: a missing sidecar
    // beside a non-empty book is now a load error and the session refuses to
    // overwrite the book until the sidecar travels back with it (convention:
    // book and sidecar travel together). A lax flow (a contract that WANTS to
    // write beside a sidecar-less book) sets it back to false by 'setoption'.
    // Hidden: an ordinary user should never have to reason about it.
    options.add(
      "Experience Require Sidecar",
      Option(true, [](const Option& opt) {
          sync_cout << "info string Experience Require Sidecar is now: "
                    << (opt ? "enabled" : "disabled") << sync_endl;
          return std::nullopt;
      }),
      true);

    // Fase 1.2 (cross-net values): the V5 header stores a FNV-1a fingerprint of
    // the network NAME the book was written for. On a mismatch with the net this
    // build loads, the stored verdicts may be systematically off. Calibracion
    // 19-oct-2026: the default is now "log" (keep every entry, never purge),
    // because MYTHOS follows the Stockfish net cadence and the owner swaps nets
    // routinely; refusing the load would strand the trained book on every swap.
    // Four policies, chosen by 'Experience Net Mismatch Policy' (default
    // "serve", owner order 09-dic-2026). All four are non-destructive: the book
    // is never purged and stays byte-intact on refusal. Hidden: policy knob, not
    // a per-game user choice.
    //   serve   the owner's production workflow: ONE hand-curated file (the
    //           Experience Viewer edits moves and priorities directly), used
    //           unchanged across network rotations. On a fingerprint mismatch
    //           the file behaves EXACTLY like a same-net book: every entry
    //           serves, the classic merge rules govern updates (manualRank is
    //           preserved), no cross-net provenance marking, and the next full
    //           save re-stamps the header with the current net. The mismatch is
    //           still logged for the audit trail.
    //   log     like serve, but records are ALSO marked cross-net (staleNet) so
    //           a search of the current net at >= NetRefreshMinDepth depth can
    //           replace an older deeper value outright. The learning path
    //           overwrites them with fresh evidence, so the book revalidates
    //           itself and a full save re-stamps the header.
    //   degrade loads but makes the single Layer C predicate reject every
    //           cross-net entry (no steering until revalidated).
    //   strict  refuses the load outright and disables writes for the session,
    //           the protective flow a caller can still ask for explicitly by
    //           'setoption'.
    options.add(
      "Experience Net Mismatch Policy",
      Option(" serve log strict degrade ", "serve", [](const Option& opt) {
          sync_cout << "info string Experience Net Mismatch Policy = " << std::string(opt)
                    << sync_endl;
          return std::nullopt;
      }),
      true);

    // Commercial surface (modo comercial): the experience load/save accounting
    // ('[EXP] hardening:', 'bookkeeping:', the CRC notes, the rotation and the
    // defrag notices) is the OPERATOR's audit trail, not the user's interface.
    // A released engine must boot quiet, so every one of those lines prints
    // only when this is raised. Hidden and default false: an ordinary user
    // never sees it, and the internal tools (the lot launcher and the
    // contracts) raise it explicitly to read back the accounting they verify
    // by. Exception, by the owner's decision of 17-oct-2026: the load summary
    // ('<book> -> Total moves: ... Total positions: ...') IS user-facing and
    // prints with default options, so opening the console shows which book was
    // opened and how many positions it holds. Errors and safety warnings never
    // consult this option: a refused load or a corrupt book must still speak.
    options.add("Experience Verbose", Option(false), true);

    // How many previous book copies a changed full save keeps as
    // <book>.gen1 (most recent) .. <book>.genN. Hidden and default 0: a
    // released engine must not scatter backup files beside the user's book.
    // The training lots raise it (3) so a bad learning regression stays
    // rollback-able. 0 means rotate_book_copies() is a no-op.
    options.add("Experience Rotations", Option(0, 0, 3), true);

    // Contempt (commercial r2). A draw scored below equality for the side the
    // engine plays for makes it refuse a repetition in a balanced position
    // instead of shuffling into the adjudication. Raw internal units (400 raw
    // reads as about 132 cp). HIDDEN and DEFAULT 0 since 25-oct-2026, by owner
    // order: with 18 every drawn evaluation reached the GUI as -0.06 instead of
    // 0.00 and the learner stored -17/-19 for drawn positions (37% of the book),
    // which reads as a broken evaluator. 0 = a draw is exactly zero. Whoever
    // wants the anti-shuffle bias sets the hidden option explicitly.
    options.add("Contempt",
                Option(0, 0, 100, [](const Option& opt) {
                    set_contempt(int(opt));
                    return std::nullopt;
                }),
                true);
    // OptionsMap::add() registers the callback but does NOT fire it, so the
    // default would never reach the search. Publish it from the option itself
    // rather than repeating the literal.
    set_contempt(int(options["Contempt"]));

    // Ambition (commercial r3). Pays the engine's own side for the non-pawn
    // material still on the board, relative to a full set, i.e. it refuses the
    // trade that turns a game into a dead ending. Units are the internal ones of
    // evaluate.cpp, where 208 is a full pawn at a full board. See the long note
    // there, and the A/B campaign in the walkthrough's "Registro de cifras vigentes" for the
    // whole dose curve.
    // Hidden, default 50 = the measured best against the tournament rival
    // (CorChess): doubles the wins (8 -> 16 of 96, depth 14) for +4,9 +-2,8
    // points with the losses untouched (5 -> 4 of 96); 25 is flat (+0,0) and
    // 100 is already past the peak (+2,1). The sign of the gain flips with the
    // opponent (HORIZON pays -5,5), so a HORIZON-heavy pool wants 0, and 0 is
    // then bit-for-bit the legacy evaluation.
    options.add("Ambition",
                Option(50, 0, 400, [](const Option& opt) {
                    Eval::set_ambition(int(opt));
                    return std::nullopt;
                }),
                true);
    Eval::set_ambition(int(options["Ambition"]));

    // Soft verdict floor (calibration 2026-10-19). The draw sub-signal of
    // reset_game() used to require the game to have touched the absolute
    // Win/LossThreshold (+/-400 raw, about +/-132 cp) before it would penalize a
    // squandered lead or reward a rescue; a later revision lowered it to 120 raw
    // (about 58 cp) and it still never fired. Measured on 80 real games against
    // HypnoS (19-oct-2026): the engine's own peak never exceeded +69 raw (the
    // median peak was +19), so 120 was above anything the engine could produce
    // and the sub-signal stayed dormant for a whole batch. The default is now
    // 60 raw (about 29 cp): reachable by a game the engine actually led, still
    // above the search's own noise band. Only the SOFT path reads it: the full
    // loss penalty and the veto keep WinThreshold/LossThreshold untouched.
    // Hidden; 0 disables the draw sub-signal entirely.
    options.add("Experience Soft Verdict Floor", Option(60, 0, 400), true);

    // Drift cap (21-oct-2026). The penalty branch of adjust_entry() moves the
    // stored value toward the verdict score with a weighted mean, and halves the
    // count on the way, which keeps the prior small: repeated penalties ratchet an
    // entry away from the score the search actually measured. Measured on the
    // 21-oct book (865 KB, sha c71e302b...): |value - anchorValue| > 30 in 48% of
    // the ply links, and the negamax sign relation collapses exactly there (20.4%
    // opposite vs 91.9% on the untouched anchors). This caps how far a penalty may
    // drag a value below its anchor: target = max(score, anchorValue - cap). It
    // never lifts a value (that is the reinforcement's job) and never touches the
    // veto floor. NOT applied to an explicit Loss verdict: Layer C only vetoes
    // below BookSafetyFloor (-100), so capping a decided loss would leave a move
    // anchored at +50 stuck at -10 and never vetoed -- the cap would quietly
    // disable the protection for exactly the moves that lost games. 0 disables the
    // cap and restores the pre-21-oct behaviour.
    // Hidden: a training-pipeline lever, not a user option.
    options.add("Experience Drift Cap", Option(60, 0, 400), true);

    // Count halving on a penalty (21-oct-2026). The halving exists so a heavily
    // played entry can still be corrected, but applied to EVERY penalty it is the
    // ratchet: each halving shrinks the prior (count/2) and makes the next penalty
    // bite harder, with no symmetric way back (reinforcement is a max). Measured on
    // the 21-oct book: the negamax sign relation between consecutive plies is 91.9%
    // on the anchors and 45.6% on the learned values, degrading monotonically with
    // the adjustment count. Values:
    //   0 = never halve  (prior grows, penalties weaken with repetition)
    //   1 = only an explicit Loss verdict (default): a decided game is evidence,
    //       a mid-game swing and a draw sub-signal are not
    //   2 = every penalty (pre-21-oct-2026 behaviour, for A/B)
    // Hidden: training-pipeline lever.
    options.add("Experience Penalty Count Halving", Option(1, 0, 2), true);

    // Veto policy (calibration 2026-10-19). A single loss is evidence, not yet
    // a verdict: a forbidden move only blocks play once the same position+move
    // has earned 'quorum' strikes. The default (2) means "repeat offender",
    // which is the cheapest defence against a one-off collapse poisoning the
    // book. Strikes decay: every completed game without a re-offence ages the
    // record, and after 'Veto Decay Games' clean games it loses one strike; a
    // record at zero disappears. 0 disables decay (permanent blacklist, the
    // pre-calibration behaviour). Hidden tuning levers of the training pipeline.
    options.add("Experience Veto Quorum",
                Option(2, 1, 8, [](const Option& opt) {
                    sync_cout << "info string Experience Veto Quorum = " << int(opt) << sync_endl;
                    ::Experience::refresh_veto_policy();
                    return std::nullopt;
                }),
                true);

    options.add("Experience Veto Decay Games",
                Option(10, 0, 255, [](const Option& opt) {
                    sync_cout << "info string Experience Veto Decay Games = " << int(opt)
                              << sync_endl;
                    return std::nullopt;
                }),
                true);

    // Redirecting a veto from the searched blunder to a book move changes the
    // opening repertoire on evidence the engine did not evaluate itself, so it
    // is opt-in. Default false: the veto lands on the move the search produced.
    options.add("Experience Veto Book Redirect", Option(false), true);

    resize_threads();
    dirty = false;
}

std::variant<u64, PositionSetError>
Engine::perft(const std::string& fen, Depth depth, bool isChess960) {
    verify_network();

    return Benchmark::perft(fen, depth, isChess960);
}

void Engine::go(Search::LimitsType& limits) {
    dirty = true;
    assert(limits.perft == 0);
    verify_network();

    threads.start_thinking(options, pos, limits);
}
void Engine::stop() { threads.stop = true; }

void Engine::search_clear() {
    wait_for_search_finished();

    // TODO: does not work with multiple instances
    Tablebases::init(options["SyzygyPath"]);  // Free mapped files

    if (!dirty)
        return;

    tt.clear(threads);  // initializes TT
    threads.clear();    // initializes histories

    dirty = false;
}

void Engine::set_on_update_no_moves(std::function<void(const Engine::InfoShort&)>&& f) {
    updateContext.onUpdateNoMoves = std::move(f);
}

void Engine::set_on_update_full(std::function<void(const Engine::InfoFull&)>&& f) {
    updateContext.onUpdateFull = std::move(f);
}

void Engine::set_on_iter(std::function<void(const Engine::InfoIter&)>&& f) {
    updateContext.onIter = std::move(f);
}

void Engine::set_on_bestmove(std::function<void(std::string_view, std::string_view)>&& f) {
    updateContext.onBestmove = std::move(f);
}

void Engine::set_on_start(std::function<void()>&& f) { updateContext.onStart = std::move(f); }

void Engine::set_on_verify_network(std::function<void(std::string_view)>&& f) {
    onVerifyNetwork = std::move(f);
}

void Engine::wait_for_search_finished() const { threads.main_thread()->wait_for_search_finished(); }

bool Engine::wait_for_search_finished_for(std::chrono::milliseconds limit) {
    return threads.main_thread()->wait_for_search_finished_for(limit);
}

// Mandate 2026-09 par 6.2 ('exp_search'): read the main thread's just-finished root
// result. Safe here because the UCI loop calls this only after
// wait_for_search_finished(), when every worker has returned to its idle loop
// and the published root data no longer changes (search.cpp publishes the
// Learning phase and writes its own learning entries from the same data).
int Engine::completed_depth() const { return threads.main_thread()->worker->completed_depth(); }

const Search::RootMoves& Engine::root_moves() const {
    return threads.main_thread()->worker->completed_root_moves();
}

std::optional<PositionSetError> Engine::set_position(const std::string&              fen,
                                                     const std::vector<std::string>& moves) {
    auto err = pos.set(fen, options["UCI_Chess960"]);
    if (err.has_value())
        return err;

    for (const auto& move : moves)
    {
        auto m = UCIEngine::to_move(pos, move);

        if (m == Move::none())
            return PositionSetError("Illegal move: " + move);

        pos.do_move(m);
    }

    return std::nullopt;
}

// modifiers

bool Engine::set_numa_config_from_option(const std::string& o) {
    if (o == "auto" || o == "system")
        numaContext.set_numa_config(NumaConfig::from_system(DefaultNumaPolicy));
    else if (o == "hardware")
        // Don't respect affinity set in the system.
        numaContext.set_numa_config(NumaConfig::from_system(DefaultNumaPolicy, false));
    else if (o == "none")
        numaContext.set_numa_config(NumaConfig{});
    else
    {
        auto parsed = NumaConfig::from_string(o);
        if (!parsed.has_value())
            return false;
        numaContext.set_numa_config(std::move(*parsed));
    }

    // Force reallocation of threads in case affinities need to change.
    resize_threads();
    threads.ensure_network_replicated();
    return true;
}

void Engine::resize_threads() {
    threads.wait_for_search_finished();
    threads.set(numaContext.get_numa_config(), {options, threads, tt, sharedHists, network},
                updateContext);

    // Reallocate the hash with the new threadpool size
    set_tt_size(options["Hash"]);
    dirty = false;  // threads.set clears histories, set_tt_size clears tt
    threads.ensure_network_replicated();
}

void Engine::set_tt_size(usize mb) {
    wait_for_search_finished();
    tt.resize(mb, threads);
}

void Engine::set_ponderhit(bool b) { threads.main_manager()->ponder = b; }

// network related

void Engine::verify_network() const {
    std::string fileValue = options["EvalFile"];
    if (fileValue == "<internal>")
        fileValue = EvalFileDefaultName;
    const auto file = path_from_utf8(fileValue);
    network->verify(onVerifyNetwork, networkFile, file);

    auto statuses = network.get_status_and_errors();
    for (usize i = 0; i < statuses.size(); ++i)
    {
        const auto [status, error] = statuses[i];
        std::string message        = "Network replica " + std::to_string(i + 1) + ": ";
        if (status == SystemWideSharedConstantAllocationStatus::NoAllocation)
            message += "No allocation.";
        else if (status == SystemWideSharedConstantAllocationStatus::LocalMemory)
            message += "Local memory.";
        else if (status == SystemWideSharedConstantAllocationStatus::SharedMemory)
            message += "Shared memory.";
        else
            message += "Unknown status.";

        if (error.has_value())
            message += " " + *error;

        onVerifyNetwork(message);
    }
}

LargePagePtr<Eval::NNUE::Network> Engine::get_default_network() {

    auto network_ = make_unique_large_page<NN::Network>();

    network_->load(binaryDirectory, std::filesystem::path{}, networkFile);

    return network_;
}

void Engine::load_network(const std::filesystem::path& file) {
    network.modify_and_replicate(
      [this, &file](NN::Network& network_) { network_.load(binaryDirectory, file, networkFile); });
    threads.clear();
    threads.ensure_network_replicated();
}

void Engine::save_network(const std::optional<std::filesystem::path>& file) {
    // upstream 5266764b10: export_net vuelca el binario EMBEBIDO tal cual
    // (la re-serializacion no reproducia el archivo original).
    NN::Network::export_embedded(file);
}

// utility functions

void Engine::trace_eval() const {
    std::unique_ptr<Position> p = std::make_unique<Position>();
    p->set(pos.fen(), options["UCI_Chess960"]);

    verify_network();

    sync_cout << "\n" << Eval::trace(*p, *network) << sync_endl;
}

const OptionsMap& Engine::get_options() const { return options; }
OptionsMap&       Engine::get_options() { return options; }

std::string Engine::fen() const { return pos.fen(); }

std::optional<PositionSetError> Engine::flip() { return pos.flip(); }

std::string Engine::visualize() const {
    std::stringstream ss;
    ss << pos;
    return ss.str();
}

int Engine::get_hashfull(int maxAge) const { return tt.hashfull(maxAge); }

std::vector<std::pair<usize, usize>> Engine::get_bound_thread_count_by_numa_node() const {
    auto                                 counts = threads.get_bound_thread_count_by_numa_node();
    const NumaConfig&                    cfg    = numaContext.get_numa_config();
    std::vector<std::pair<usize, usize>> ratios;
    NumaIndex                            n = 0;
    for (; n < counts.size(); ++n)
        ratios.emplace_back(counts[n], cfg.num_cpus_in_numa_node(n));
    if (!counts.empty())
        for (; n < cfg.num_numa_nodes(); ++n)
            ratios.emplace_back(0, cfg.num_cpus_in_numa_node(n));
    return ratios;
}

std::string Engine::get_numa_config_as_string() const {
    return numaContext.get_numa_config().to_string();
}

std::string Engine::numa_config_information_as_string() const {
    auto cfgStr = get_numa_config_as_string();
    return "Available processors: " + cfgStr;
}

std::string Engine::thread_binding_information_as_string() const {
    auto              boundThreadsByNode = get_bound_thread_count_by_numa_node();
    std::stringstream ss;
    if (boundThreadsByNode.empty())
        return ss.str();

    bool isFirst = true;

    for (auto&& [current, total] : boundThreadsByNode)
    {
        if (!isFirst)
            ss << ":";
        ss << current << "/" << total;
        isFirst = false;
    }

    return ss.str();
}

std::string Engine::thread_allocation_information_as_string() const {
    std::stringstream ss;

    usize threadsSize = threads.size();
    ss << "Using " << threadsSize << (threadsSize > 1 ? " threads" : " thread");

    auto boundThreadsByNodeStr = thread_binding_information_as_string();
    if (boundThreadsByNodeStr.empty())
        return ss.str();

    ss << " with NUMA node thread binding: ";
    ss << boundThreadsByNodeStr;

    return ss.str();
}
}
