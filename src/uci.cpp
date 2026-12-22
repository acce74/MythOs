/*
  Mythos chess engine, a UCI chess playing engine derived from Stockfish 19
  Copyright (C) 2026 Antonio Calzada.
*/

#include "uci.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <sstream>
#include <string_view>
#include <filesystem>
#include <utility>
#include <variant>
#include <vector>

#include "benchmark.h"
#include "engine.h"
#include "experience.h"
#include "memory.h"
#include "movegen.h"
#include "position.h"
#include "score.h"
#include "search.h"
#include "types.h"
#include "ucioption.h"

#if defined(MYTHOS_ZOBRIST)
#include "experience_compat.h"  // map 'Options' -> Experience::g_options
#include <mutex>
#endif

namespace Stockfish {

#if defined(MYTHOS_ZOBRIST)
// One-shot init of Zobrist/Experience with path normalization and without duplicate logs
namespace {
    std::once_flag exp_once;

    // Normalize the path: if it's relative -> use the working dir. Returns true if the value changed.
    static bool normalize_experience_path(Engine& engine) {
        auto& opts = engine.get_options();

        std::string current = std::string(opts["Experience File"]);
        if (current.empty())
            current = "Mythos.exp";

        std::filesystem::path p(current);
        if (!p.is_absolute())
        {
            // Relative EXPLICIT values keep the documented CWD contract. The
            // registered default is already absolute (engine.cpp resolves it
            // against the binary directory), so this branch only runs for
            // operator-provided relative paths and for the degenerate empty
            // fallback above.
            std::error_code ec;
            std::filesystem::path cwd = std::filesystem::current_path(ec);
            if (ec)
                cwd = std::filesystem::path(".");
            p = cwd / p;
        }

        const std::string resolved = p.string();
        if (resolved == std::string(opts["Experience File"]))
            return false;  // no changes -> no setoption() -> no extra logs

        // Update the option using setoption (triggers: reload + single print)
        std::ostringstream cmd;
        cmd << "name Experience File value " << resolved;
        auto ss = std::istringstream(cmd.str());
        engine.wait_for_search_finished();
        opts.setoption(ss);
        return true;
    }

    void ensure_exp_initialized(Engine& engine) {
        // A deferred 'Experience File' change (it arrived during a search) is
        // applied here, at a boundary, before anything reads the book.
        ::Experience::init_pending();

        std::call_once(exp_once, [&]{
            // Expose the engine options to the Experience layer.
            if (!::Experience::bind_options(engine.get_options()))
            {
                sync_cout << "info string Experience requires a single Engine instance per process"
                          << sync_endl;
                return;
            }

            // Normalize path; if changed, setoption() will already handle reload and print
            const bool changed = normalize_experience_path(engine);

            // Initialize only if the option change hasn't already done it
            if (!changed)
                Experience::init();

            // Always wait for loading to finish
            Experience::wait_for_loading_finished();
        });
    }
}
#endif

using Time = std::chrono::steady_clock;
using ms   = std::chrono::milliseconds;

constexpr auto BenchmarkCommand = "speedtest";

// Forward declaration: inverse of UCIEngine::to_cp(), defined next to to_cp()
// below. Needed because the 'exp_addmove' command in loop() converts a
// centipawn argument back into a Value before that definition point.
static Value from_cp(int cp, const Position& pos);

template<typename... Ts>
struct overload: Ts... {
    using Ts::operator()...;
};

template<typename... Ts>
overload(Ts...) -> overload<Ts...>;

void UCIEngine::print_info_string(std::string_view str) {
    sync_cout_start();
    for (auto& line : split(str, "\n"))
        if (!is_whitespace(line))
            std::cout << "info string " << line << '\n';
    sync_cout_end();
}

UCIEngine::UCIEngine(CommandLine cli_) :
    engine(cli_.argc > 0 ? std::optional{path_from_utf8(cli_.argv[0])} : std::nullopt),
    cli(std::move(cli_)) {

    engine.get_options().add_info_listener([](const std::optional<std::string>& str) {
        if (str.has_value())
            print_info_string(*str);
    });

    init_search_update_listeners();

#if defined(MYTHOS_ZOBRIST)
    ensure_exp_initialized(engine);
    Experience::wait_for_loading_finished();
#endif
}

void UCIEngine::init_search_update_listeners() {
    engine.set_on_iter([](const auto& i) { on_iter(i); });
    engine.set_on_update_no_moves([](const auto& i) { on_update_no_moves(i); });
    engine.set_on_update_full(
      [this](const auto& i) { on_update_full(i, engine.get_options()["UCI_ShowWDL"]); });
    engine.set_on_start([]() {});
    engine.set_on_bestmove([](const auto& bm, const auto& p) { on_bestmove(bm, p); });
    engine.set_on_verify_network([](const auto& s) { print_info_string(s); });
}

void UCIEngine::loop() {
    set_console_utf8();
    std::string token, cmd;

    for (int i = 1; i < cli.argc; ++i)
        cmd += std::string(cli.argv[i]) + " ";

    do
    {
        if (cli.argc == 1
            && !getline(std::cin, cmd))  // Wait for an input or an end-of-file (EOF) indication
            cmd = "quit";

        currentCmd = cmd;
        std::istringstream is(cmd);

        token.clear();  // Avoid a stale if getline() returns nothing or a blank line
        is >> token;

        if (token == "quit" || token == "stop")
            engine.stop();

        // The GUI sends 'ponderhit' to tell that the user has played the expected move.
        // So, 'ponderhit' is sent if pondering was done on the same move that the user
        // has played. The search should continue, but should also switch from pondering
        // to the normal search.
        else if (token == "ponderhit")
            engine.set_ponderhit(false);

        else if (token == "uci")
        {
            sync_cout << "id name " << engine_info(true) << "\n"
                      << engine.get_options() << sync_endl;

            sync_cout << "uciok" << sync_endl;
        }

        else if (token == "setoption")
        {
            setoption(is);
#if defined(MYTHOS_ZOBRIST)
            ensure_exp_initialized(engine);
            // Make sure Experience has finished any pending loading
            Experience::wait_for_loading_finished();
#endif
        }
        else if (token == "go")
        {
            const std::string firstFEN = engine.fen();
#if defined(MYTHOS_ZOBRIST)
            ensure_exp_initialized(engine);
            if (firstFEN == "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1")
                Experience::resume_learning();
#endif
            // send info strings after the go command is sent for old GUIs and python-chess
            print_info_string(engine.numa_config_information_as_string());
            print_info_string(engine.thread_allocation_information_as_string());
            go(is);
        }
        else if (token == "position")
        {
#if defined(MYTHOS_ZOBRIST)
            // Deferred learning: flush pending entries between moves so the
            // experience reaches disk without paying I/O on the per-move search path
            Experience::save();

            // Learning belongs to real games from the standard start position.
            // Custom analysis positions ("position fen ...") pause it; it is
            // resumed by 'ucinewgame' and by 'go' from the start position.
            // A client that plays a real game one FEN at a time (the tablet
            // bot) cannot send a move history, so 'Experience Learn From Fen'
            // lets it declare those FENs as game positions; default false
            // keeps the analysis pause untouched.
            {
                const auto g = is.tellg();  // Points just past the 'position' token

                if (g != std::istringstream::pos_type(-1))
                {
                    std::istringstream peek(is.str().substr(size_t(g)));
                    std::string        posToken;
                    peek >> posToken;

                    if (posToken == "fen")
                    {
                        if (bool(Experience::options()["Experience Learn From Fen"]))
                            Experience::resume_learning();
                        else
                            Experience::pause_learning();
                    }
                    else if (posToken == "startpos")
                        Experience::resume_learning();
                }
            }
#endif
            position(is);
        }
        else if (token == "ucinewgame")
        {
#if defined(MYTHOS_ZOBRIST)
            ensure_exp_initialized(engine);

            // Verdict first, then the write: reset_game() turns the finished
            // game's trail into adjustments in RAM, so saving before it leaves
            // those adjustments to be flushed by some later, unrelated save and
            // loses them outright if the process dies first.
            //
            // 16-nov-2026: NO drain here on purpose. 'ucinewgame' must be sent
            // while the engine is idle (UCI), and waiting for a search from this
            // thread would deadlock: the search only stops when this same thread
            // reads 'stop'. A pipelined boundary is therefore refused by the
            // read epoch and counted (epoch_refusals), never waited on.
            Experience::reset_game();
            Experience::save();
#endif
            engine.search_clear();
#if defined(MYTHOS_ZOBRIST)
            Experience::resume_learning();

            // Fase 1.4 (optional half): print the compact session veto line on a
            // boundary that saw actual veto activity (checked after reset_game(),
            // which is where an inferred loss lands). Silent boundaries stay silent.
            if (Experience::session_veto_activity())
                Experience::report_session_veto_summary("ucinewgame");

            // Endurecimiento de persistencia (24-oct-2026): una sesion que no
            // tiene el lock del libro (otra proceso lo tiene) lo dice en cada
            // frontera de juego, no solo al cargar. Una linea por juego: el
            // aviso al cargar se pierde en el ruido del log.
            Experience::report_readonly_notice();
#endif
        }
        else if (token == "isready")
        {
#if defined(MYTHOS_ZOBRIST)
            ensure_exp_initialized(engine);
            Experience::wait_for_loading_finished();
#endif
            sync_cout << "readyok" << sync_endl;
        }
        else if (token == "result")
        {
#if defined(MYTHOS_ZOBRIST)
            std::string result;
            is >> result;
            if (result == "win")
                Experience::set_game_result(Experience::GameResult::Win);
            else if (result == "loss")
                Experience::set_game_result(Experience::GameResult::Loss);
            else if (result == "draw")
                Experience::set_game_result(Experience::GameResult::Draw);
            // 26-oct-2026: a clock result carries no chess evidence. 'timeout'
            // (and its alias 'none') asks reset_game() for NO verdict at all:
            // no win/loss inference, no mark_forbidden(), no
            // DrawBlownLeadPenalty. Never a Loss. Same effect the engine derives
            // by itself from the clock when the controller says nothing (see
            // Experience::note_search_budget).
            else if (result == "timeout" || result == "none")
                Experience::set_game_result(Experience::GameResult::NoVerdict);
            else
                sync_cout << "info string [EXP] result expects win, loss, draw or timeout"
                          << sync_endl;
#endif
        }

        // Explicit post-mortem injection (backlog 3). Writes ONE book entry into
        // the current position from an idle UCI command, so an offline harness
        // that re-searched a defeat can bank the deep best alternative as a
        // high-depth entry. Runs while the engine is Idle: it neither starts a
        // search nor bypasses the writer guards - Experience::inject_move()
        // inherits the floor/decisive/merge guards, and the flush is an explicit
        // save() so the entry reaches disk before the next command.
        else if (token == "exp_addmove")
        {
#if defined(MYTHOS_ZOBRIST)
            ensure_exp_initialized(engine);
            Experience::wait_for_loading_finished();

            std::string moveUci;
            int         cp = 0, depth = 0, manualRank = -1;
            // depth > MAX_PLY would be serialized (u8) as a record the loader
            // rejects, cutting the rest of the book on the next load; |cp| is
            // bounded so from_cp()'s double->int conversion cannot overflow.
            if (!(is >> moveUci >> cp >> depth) || depth <= 0 || depth > MAX_PLY
                || cp < -100000 || cp > 100000)
            {
                sync_cout << "info string [EXP] usage: exp_addmove <uci-move> <cp> <depth> [rank 0..4]"
                             " (depth 1.." << MAX_PLY << ", |cp| <= 100000)"
                          << sync_endl;
            }
            else
            {
                if (is >> manualRank) {
                    if (manualRank < 0 || manualRank > ::MythosV5::kMaxManualRank) {
                        sync_cout << "info string [EXP] exp_addmove: rank must be 0..4"
                                  << sync_endl;
                        continue;
                    }
                } else {
                    is.clear(); // no optional rank: retain the record's current priority
                    manualRank = -1;
                }
                Position pos;
                pos.set(engine.fen(), false); // non-Chess960, like 'show'

                const Move m = to_move(pos, moveUci);
                if (m == Move::none())
                    sync_cout << "info string [EXP] exp_addmove: illegal or unknown move '"
                              << moveUci << "' in the current position" << sync_endl;
                else
                {
                    const Value v = from_cp(cp, pos);
                    if (Experience::inject_move(pos.key(), m, v, Depth(depth),
                                                Experience::V5::OriginDeclaration, manualRank))
                    {
                        Experience::save();
                        sync_cout << "info string [EXP] exp_addmove: stored " << moveUci
                                  << " value " << int(v) << " (cp " << cp
                                  << ") depth " << depth
                                  << (manualRank >= 0 ? " manual-rank " + std::to_string(manualRank) : "")
                                  << sync_endl;
                    }
                    else
                        sync_cout << "info string [EXP] exp_addmove: write refused"
                                  << " (experience off/readonly/bench, search in progress,"
                                  << " or value below floor / decisive)" << sync_endl;
                }
            }
#endif
        }

        // Explicit operator hierarchy for an already-recorded move. Unlike
        // exp_addmove this changes only the rank flag: score, depth and count
        // stay byte-for-byte semantically intact.
        else if (token == "exp_setrank")
        {
#if defined(MYTHOS_ZOBRIST)
            ensure_exp_initialized(engine);
            Experience::wait_for_loading_finished();
            std::string moveUci;
            int rank = -1;
            if (!(is >> moveUci >> rank) || rank < 0 || rank > ::MythosV5::kMaxManualRank)
                sync_cout << "info string [EXP] usage: exp_setrank <uci-move> <rank 0..4>"
                          << sync_endl;
            else
            {
                Position pos;
                pos.set(engine.fen(), false);
                const Move m = to_move(pos, moveUci);
                if (m == Move::none())
                    sync_cout << "info string [EXP] exp_setrank: illegal or unknown move '"
                              << moveUci << "' in the current position" << sync_endl;
                else if (Experience::set_move_rank(pos.key(), m, static_cast<u8>(rank)))
                {
                    Experience::save();
                    sync_cout << "info string [EXP] exp_setrank: stored " << moveUci
                              << " manual-rank " << rank << sync_endl;
                }
                else
                    sync_cout << "info string [EXP] exp_setrank: refused (move missing, readonly, search active, or Experience disabled)"
                              << sync_endl;
            }
#endif
        }

        else if (token == "exp_forbid")
        {
#if defined(MYTHOS_ZOBRIST)
            ensure_exp_initialized(engine);
            Experience::wait_for_loading_finished();
            std::string moveUci;
            int on = 1;
            is >> moveUci;
            if (!(is >> on)) on = 1;   // 'exp_forbid <move>' blocks; '... 0' clears
            if (moveUci.empty())
                sync_cout << "info string [EXP] usage: exp_forbid <uci-move> [1|0]"
                          << sync_endl;
            else
            {
                Position pos;
                pos.set(engine.fen(), false);
                const Move m = to_move(pos, moveUci);
                if (m == Move::none())
                    sync_cout << "info string [EXP] exp_forbid: illegal or unknown move '"
                              << moveUci << "' in the current position" << sync_endl;
                else if (Experience::forbid_move(pos.key(), m, on != 0))
                {
                    Experience::save();
                    sync_cout << "info string [EXP] exp_forbid: "
                              << (on != 0 ? "blocked " : "unblocked ") << moveUci
                              << sync_endl;
                }
                else
                    sync_cout << "info string [EXP] exp_forbid: refused (readonly, search active, or Experience disabled)"
                              << sync_endl;
            }
#endif
        }

        // Verified-depth write. Idle-phase command:
        //   exp_search <depth>
        // THIS engine searches the current position to the requested depth and
        // banks the root best move with the depth it ACTUALLY completed (the
        // measured completedDepth, never a declared number), so legitimate book
        // entries stop depending on external depth claims. The entry carries
        // searched provenance (injected=false): unlike 'exp_addmove', whose
        // externally declared depth Fase 3.1 caps through effective_depth(), an
        // 'exp_search' record ranks at its true depth. Runs even while game
        // learning is paused (analysis positions): an explicit operator command
        // is a deliberate write, the same rationale that lets 'exp_addmove'
        // ignore learningPaused. The UCI thread blocks until the search ends, so
        // no 'stop' can race it; a book-move short-circuit leaves the root score
        // at -VALUE_INFINITE and is rejected below instead of banking stale data.
        else if (token == "exp_search")
        {
#if defined(MYTHOS_ZOBRIST)
            ensure_exp_initialized(engine);
            Experience::wait_for_loading_finished();

            int targetDepth = 0;
            if (!(is >> targetDepth) || targetDepth < 1 || targetDepth > MAX_PLY - 1)
                sync_cout << "info string [EXP] usage: exp_search <depth 1.."
                          << MAX_PLY - 1 << ">" << sync_endl;
            else
            {
                Search::LimitsType limits;
                limits.depth     = targetDepth;
                limits.startTime = now(); // same convention as parse_limits()

                engine.go(limits);
                engine.wait_for_search_finished();

                // Main-thread root result: with limits.depth set, the learning
                // block in search.cpp treats the main thread as the reference
                // worker, so reading the same one keeps command and learner in
                // agreement about what "the reached depth" is.
                const auto& rm      = engine.root_moves();
                const Depth reached = Depth(engine.completed_depth());

                if (rm.empty() || rm[0].pv.empty() || reached <= 0
                    || rm[0].score <= -VALUE_INFINITE || rm[0].score >= VALUE_INFINITE)
                    sync_cout << "info string [EXP] exp_search: nothing to bank"
                              << " (no completed search: book move, stop, or empty root)"
                              << sync_endl;
                else
                {
                    Position pos;
                    pos.set(engine.fen(), false); // same convention as 'exp_addmove'

                    const Move best = rm[0].pv[0];
                    if (Experience::inject_move(pos.key(), best, rm[0].score, reached,
                                                Experience::V5::OriginOfflineSearch))
                    {
                        Experience::save();
                        sync_cout << "info string [EXP] exp_search: stored " << move(best)
                                  << " value " << int(rm[0].score) << " (cp "
                                  << to_cp(rm[0].score, pos) << ") verified depth "
                                  << int(reached) << " (requested " << targetDepth << ")"
                                  << sync_endl;
                    }
                    else
                        sync_cout << "info string [EXP] exp_search: write refused"
                                  << " (experience off/readonly/bench, search in progress,"
                                  << " or value below floor / decisive)" << sync_endl;
                }
            }
#endif
        }

        // Experience phase diagnostic (Commit 2): shows which phase the module
        // is in, so a script can check that the guards were released (Idle at
        // every boundary) without a debugger. Pinned by
        // tests/exp_contracts.py::phase_contract.
        else if (token == "exp-phase")
        {
#if defined(MYTHOS_ZOBRIST)
            Experience::report_phase();
#endif
        }

        // Add custom non-UCI commands, mainly for debugging purposes.
        else if (token == "flip")
        {
            if (auto err = engine.flip())
                terminate_on_critical_error(err->what());
        }
        else if (token == "bench")
        {
#if defined(MYTHOS_ZOBRIST)
            ensure_exp_initialized(engine);
            Experience::wait_for_loading_finished();

            // Bench mode: create the experience file but let the bench generate the first entry
            Experience::g_benchMode = true;
            Experience::g_benchSingleShot = true;   // Allow ONE single entry generated by the bench
            Experience::touch();
#endif
            bench(is);
#if defined(MYTHOS_ZOBRIST)
            Experience::g_benchMode = false;
#endif
        }
        else if (token == BenchmarkCommand)
            benchmark(is);
        else if (token == "d")
            sync_cout << engine.visualize() << sync_endl;
        else if (token == "eval")
            engine.trace_eval();
        else if (token == "compiler")
            sync_cout << compiler_info() << sync_endl;
        else if (token == "export_net")
        {
            std::optional<std::filesystem::path> file;
            std::string                          filename;

            if (is >> filename)
                file = path_from_utf8(filename);

            // Upstream (21-nov): mutating commands run only when idle.
            // upstream 5266764b10: export_net ya no muta la red (solo vuelca
            // los bytes embebidos), no necesita apply_idle.
            engine.save_network(file);
        }
        else if (token == "--help" || token == "help" || token == "--license" || token == "license")
            sync_cout
              << "\nStockfish is a powerful chess engine for playing and analyzing."
                 "\nIt is released as free software licensed under the GNU GPLv3 License."
                 "\nStockfish is normally used with a graphical user interface (GUI) and implements"
                 "\nthe Universal Chess Interface (UCI) protocol to communicate with a GUI, an API, etc."
                 "\nFor any further information, visit https://github.com/official-stockfish/Stockfish#readme"
                 "\nor read the corresponding README.md and Copying.txt files distributed along with this program.\n"
              << sync_endl;
#if defined(MYTHOS_ZOBRIST)
        else if (token == "show" || token == "exp") {
            // Show Experience for the current position (synthetic view).
            // 'exp' is the HypnoS Experience Viewer vocabulary and is the
            // canonical name; 'show' stays as the legacy alias used by the
            // Mythos test suite and by the native tools.
            ensure_exp_initialized(engine);
            Experience::wait_for_loading_finished();

            Position pos;
            pos.set(engine.fen(), false); // 'false' if not using Chess960
            Experience::show_exp(pos, false);
        }
        else if (token == "showall" || token == "expex") {
            // Show Experience for the current position (extended view).
            // 'expex' is the HypnoS Experience Viewer vocabulary and is the
            // canonical name; 'showall' stays as the legacy alias.
            ensure_exp_initialized(engine);
            Experience::wait_for_loading_finished();

            Position pos;
            pos.set(engine.fen(), false); // 'false' if you are not using Chess960
            Experience::show_exp(pos, true);
        }
        else if (token == "defrag")
        {
            ensure_exp_initialized(engine);
            Experience::wait_for_loading_finished();

            std::vector<std::string> args;
            for (std::string a; is >> std::skipws >> a; )
                args.emplace_back(std::move(a));

            // If no filename is provided, use the "Experience File" Option
            if (args.empty()) {
                args.emplace_back(std::string(engine.get_options()["Experience File"]));
            }

            std::vector<char*> cargs;
            cargs.reserve(args.size());
            for (auto& s : args)
                cargs.push_back(const_cast<char*>(s.c_str()));

            Experience::defrag((int)cargs.size(), cargs.data());
        }
        else if (token == "clean")
        {
            ensure_exp_initialized(engine);
            Experience::wait_for_loading_finished();

            std::vector<std::string> args;
            for (std::string a; is >> std::skipws >> a; )
                args.emplace_back(std::move(a));

            std::vector<char*> cargs;
            cargs.reserve(args.size());
            for (auto& s : args)
                cargs.push_back(const_cast<char*>(s.c_str()));

            Experience::clean((int)cargs.size(), cargs.data());
        }
        // 'merge' REMOVED (17-nov-2026, owner order): merging two books written for
        // different NNUE networks produced a file with ONE header fingerprint and
        // values from TWO networks, and the per-record provenance (staleNet) exists
        // only in RAM - after the save nothing could tell those values apart. One
        // file, one net: the command is gone from the engine. 'defrag' and 'clean'
        // stay (single file, single net, pure reorganisation). The library entry
        // point in the library is left compiled: this is a command-surface
        // decision, not a code deletion.
#endif

        else if (token == "legal" || token == "moves") {
            // Print every LEGAL move in the current engine position.
            // Format: "legal <m1> <m2> ..." (HypnoS Experience Viewer vocabulary:
            // the viewer asks the engine which moves are legal before it offers
            // them for recording, and 'moves' is the alias it may use).
            Position pos;
            const bool chess960 = engine.get_options()["UCI_Chess960"];
            pos.set(engine.fen(), chess960);
            sync_cout_start();
            std::cout << token;
            for (Move m : MoveList<LEGAL>(pos))
                std::cout << ' ' << UCIEngine::move(m, chess960);
            std::cout << std::endl;
            sync_cout_end();
        }

        else if (!token.empty() && token[0] != '#')
            sync_cout << "Unknown command: '" << cmd << "'. Type help for more information."
                      << sync_endl;

    } while (token != "quit" && cli.argc <= 1);  // The command-line arguments are one-shot

#if defined(MYTHOS_ZOBRIST)
    // Apply the pending verdict BEFORE writing to disk. reset_game() is what
    // turns the finished game's trail into adjustments, and a GUI normally
    // sends 'quit' with no trailing 'ucinewgame', so without this the last game
    // of a batch is collected in RAM and then thrown away. No-op when the trail
    // is empty.
    //
    // 16-nov-2026: 'quit' also arrives with the search still unwinding (the
    // token calls engine.stop(), it does not join). reset_game() mutates the
    // book, so the read epoch refused it and the last game's verdict was lost
    // (measured: epoch_refusals=1, phase=Searching). Drain the search first: it
    // is already stopping, so this is bounded.
    engine.wait_for_search_finished();
    Experience::wait_for_loading_finished();
    Experience::reset_game();

    // Writes to disk what has been collected in RAM unless the file is readonly.
    if (static_cast<bool>(Experience::options()["Experience Readonly"]))
        sync_cout << "info string [EXP] readonly: changes not saved on quit" << sync_endl;
    else
    {
        // B1 (mandate 03-oct-2026): quit must also reach Experience::unload(),
        // the only writer that uses the FINAL sidecar retry budget and prints
        // the '[EXP] error sidecar NOT persisted' line when a foreign holder
        // outlives every attempt. Without it the long ladder existed only on
        // the file-switch/disable paths and a veto lost at quit went unreported.
        //
        // Endurecimiento de persistencia (24-oct-2026): la escritura que
        // cierra la sesion es la de unload() (la ultima oportunidad de
        // persistir lo aprendido), asi que la linea de cierre se imprime
        // DESPUES y SOLO si esa escritura llego al disco. Una sesion que no
        // guardo no puede decir 'saved on quit': unload() ya imprimio su
        // '[EXP] ERROR: final save failed ...' con el contador save_failures.
        Experience::save();
        // El booleano de unload() significa 'no se perdio nada', no 'se
        // escribieron bytes': una sesion que no tenia nada que guardar
        // tambien devuelve true, y en ese caso 'saved on quit' sigue siendo
        // cierto (no se perdio nada). Lo unico que NO puede decir es una
        // sesion con trabajo pendiente que no llego al disco.
        if (Experience::unload())
            sync_cout << "info string [EXP] saved on quit" << sync_endl;
    }
    // Fase 1.4: one compact veto line for the whole process, printed before the
    // verbose per-counter dump so a batch log always carries a single auditable
    // '[EXP] session(...)' line even if the detail block below is truncated.
    Experience::report_session_veto_summary("quit");
    Experience::report_learning_stats();
#endif
}

Search::LimitsType UCIEngine::parse_limits(std::istream& is) {
    Search::LimitsType limits;
    std::string        token;

    limits.startTime = now();  // The search starts as early as possible

    while (is >> token)
    {
        if (token == "searchmoves")  // Needs to be the last command on the line
        {
            while (is >> token)
                limits.searchmoves.push_back(to_lower(token));
            break;
        }

        else if (token == "wtime")
            is >> limits.time[WHITE];
        else if (token == "btime")
            is >> limits.time[BLACK];
        else if (token == "winc")
            is >> limits.inc[WHITE];
        else if (token == "binc")
            is >> limits.inc[BLACK];
        else if (token == "movestogo")
            is >> limits.movestogo;
        else if (token == "depth")
            is >> limits.depth;
        else if (token == "nodes")
            is >> limits.nodes;
        else if (token == "movetime")
            is >> limits.movetime;
        else if (token == "mate")
            is >> limits.mate;
        else if (token == "perft")
            is >> limits.perft;
        else if (token == "infinite")
            limits.infinite = 1;
        else if (token == "ponder")
            limits.ponderMode = true;

        if (is.fail())
            terminate_on_critical_error("Invalid argument for '" + token + "'");
    }

    // Sanitize negative time values, zero for stm means no TM
    for (auto* t : {&limits.time[WHITE], &limits.time[BLACK], &limits.movetime})
        if (*t < 0)
            *t = 1;

    return limits;
}

void UCIEngine::go(std::istringstream& is) {

    Search::LimitsType limits = parse_limits(is);

    if (limits.perft)
        perft(limits);
    else
        engine.go(limits);
}

void UCIEngine::bench(std::istream& args) {
#if defined(MYTHOS_ZOBRIST)
    // Bench mode ON: create .exp header only, suppress entry writes
    Experience::g_benchMode.store(true, std::memory_order_relaxed);
    Experience::touch();
#endif
    std::string token;
    u64         num, nodes = 0, cnt = 1;
    u64         nodesSearched = 0;
    const auto& options       = engine.get_options();

    engine.set_on_update_full([&](const auto& i) {
        nodesSearched = i.nodes;
        on_update_full(i, options["UCI_ShowWDL"]);
    });

    std::vector<std::string> list = Benchmark::setup_bench(engine.fen(), args);

    num = count_if(list.begin(), list.end(),
                   [](const std::string& s) { return s.find("go ") == 0 || s.find("eval") == 0; });

    TimePoint elapsed = now();

    for (const auto& cmd : list)
    {
        std::istringstream is(cmd);
        is >> token;

        if (token == "go" || token == "eval")
        {
            std::cerr << "\nPosition: " << cnt++ << '/' << num << " (" << engine.fen() << ")"
                      << std::endl;
            if (token == "go")
            {
                Search::LimitsType limits = parse_limits(is);

                if (limits.perft)
                    nodesSearched = perft(limits);
                else
                {
                    engine.go(limits);
                    engine.wait_for_search_finished();
                }

                nodes += nodesSearched;
                nodesSearched = 0;
            }
            else
                engine.trace_eval();
        }
        else if (token == "setoption")
            setoption(is);
        else if (token == "position")
            position(is);
        else if (token == "ucinewgame")
        {
            engine.search_clear();  // search_clear may take a while
            elapsed = now();
        }
    }

    elapsed = now() - elapsed + 1;  // Ensure positivity to avoid a 'divide by zero'

    dbg_print();

    std::cerr << "\n==========================="    //
              << "\nTotal time (ms) : " << elapsed  //
              << "\nNodes searched  : " << nodes    //
              << "\nNodes/second    : " << 1000 * nodes / elapsed << std::endl;

#if defined(MYTHOS_ZOBRIST)
    // Bench mode OFF
    Experience::g_benchMode.store(false, std::memory_order_relaxed);
#endif

    // reset callback, to not capture a dangling reference to nodesSearched
    engine.set_on_update_full([&](const auto& i) { on_update_full(i, options["UCI_ShowWDL"]); });
}

void UCIEngine::benchmark(std::istream& args) {
#if defined(MYTHOS_ZOBRIST)
    // Bench mode ON: create .exp header only, suppress entry writes
    Experience::g_benchMode.store(true, std::memory_order_relaxed);
    Experience::touch();
#endif
    // Probably not very important for a test this long, but include for completeness and sanity.
    static constexpr int NUM_WARMUP_POSITIONS = 3;

    std::string token;
    u64         cnt = 1;

    engine.set_on_update_full([](const auto&) {});
    engine.set_on_iter([](const auto&) {});
    engine.set_on_update_no_moves([](const auto&) {});
    engine.set_on_bestmove([](const auto&, const auto&) {});
    engine.set_on_verify_network([](const auto&) {});

    Benchmark::BenchmarkSetup setup = Benchmark::setup_benchmark(args);

    const auto numGoCommands = count_if(setup.commands.begin(), setup.commands.end(),
                                        [](const std::string& s) { return s.find("go ") == 0; });


    // Set options once at the start.
    auto ss = std::istringstream("name Threads value " + std::to_string(setup.threads));
    setoption(ss);
    ss = std::istringstream("name Hash value " + std::to_string(setup.ttSize));
    setoption(ss);
    ss = std::istringstream("name UCI_Chess960 value false");
    setoption(ss);

    // Warmup
    for (const auto& cmd : setup.commands)
    {
        std::istringstream is(cmd);
        is >> token;

        if (token == "go")
        {
            // One new line is produced by the search, so omit it here
            std::cerr << "\rWarmup position " << cnt++ << '/' << NUM_WARMUP_POSITIONS;

            Search::LimitsType limits = parse_limits(is);

            // Run with silenced network verification
            engine.go(limits);
            engine.wait_for_search_finished();
        }
        else if (token == "position")
            position(is);
        else if (token == "ucinewgame")
            engine.search_clear();  // search_clear may take a while

        if (cnt > NUM_WARMUP_POSITIONS)
            break;
    }

    std::cerr << "\n";

    cnt = 1;

    int           numHashfullReadings = 0;
    constexpr int hashfullAges[]      = {0, 999};  // Only normal hashfull and touched hash.
    constexpr int hashfullAgeCount    = std::size(hashfullAges);
    int           totalHashfull[hashfullAgeCount] = {0};
    int           maxHashfull[hashfullAgeCount]   = {0};

    auto updateHashfullReadings = [&]() {
        numHashfullReadings += 1;

        for (int i = 0; i < hashfullAgeCount; ++i)
        {
            const int hashfull = engine.get_hashfull(hashfullAges[i]);
            maxHashfull[i]     = std::max(maxHashfull[i], hashfull);
            totalHashfull[i] += hashfull;
        }
    };

    engine.search_clear();  // search_clear may take a while

    Time::time_point elapsed;
    Time::duration   totalTime(0);

    u64 nodes = 0, nodesSearched = 0;

    engine.set_on_update_full([&](const Engine::InfoFull& i) { nodesSearched = i.nodes; });

    engine.set_on_start([&elapsed, &nodesSearched]() {
        elapsed       = Time::now();
        nodesSearched = 0;
    });

    engine.set_on_bestmove(
      [&totalTime, &elapsed, &nodes, &nodesSearched](const auto&, const auto&) {
          totalTime += Time::now() - elapsed;
          nodes += nodesSearched;
      });

    for (const auto& cmd : setup.commands)
    {
        std::istringstream is(cmd);
        is >> token;

        if (token == "go")
        {
            // One new line is produced by the search, so omit it here
            std::cerr << "\rPosition " << cnt++ << '/' << numGoCommands;

            Search::LimitsType limits = parse_limits(is);

            // Run with silenced network verification
            engine.go(limits);
            engine.wait_for_search_finished();

            updateHashfullReadings();
        }
        else if (token == "position")
            position(is);
        else if (token == "ucinewgame")
            engine.search_clear();  // search_clear may take a while
    }

    // Ensure positivity to avoid a 'divide by zero'
    const auto totalTimeMs = std::max<i64>(std::chrono::duration_cast<ms>(totalTime).count(), 1LL);

    dbg_print();

    std::cerr << "\n";

    static_assert(
      std::size(hashfullAges) == 2 && hashfullAges[0] == 0 && hashfullAges[1] == 999,
      "Hardcoded for display. Would complicate the code needlessly in the current state.");

    std::string threadBinding = engine.thread_binding_information_as_string();
    if (threadBinding.empty())
        threadBinding = "none";

    // clang-format off

    std::cerr << "==========================="
              << "\nVersion                    : "
              << engine_version_info()
              // "\nCompiled by                : "
              << compiler_info()
              << "Large pages                : " << (has_large_pages() ? "yes" : "no")
              << "\nUser invocation            : " << BenchmarkCommand << " "
              << setup.originalInvocation << "\nFilled invocation          : " << BenchmarkCommand
              << " " << setup.filledInvocation
              << "\nAvailable processors       : " << engine.get_numa_config_as_string()
              << "\nThread count               : " << setup.threads
              << "\nThread binding             : " << threadBinding
              << "\nTT size [MiB]              : " << setup.ttSize
              << "\nHash max, avg [per mille]  : "
              << "\n    single search          : " << maxHashfull[0] << ", "
              << totalHashfull[0] / numHashfullReadings
              << "\n    single game            : " << maxHashfull[1] << ", "
              << totalHashfull[1] / numHashfullReadings
              << "\nTotal nodes searched       : " << nodes
              << "\nTotal search time [s]      : " << totalTimeMs / 1000.0
              << "\nNodes/second               : " << 1000 * nodes / totalTimeMs << std::endl;

    // clang-format on

#if defined(MYTHOS_ZOBRIST)
    // Bench mode OFF
    Experience::g_benchMode.store(false, std::memory_order_relaxed);
#endif

    init_search_update_listeners();

#if defined(MYTHOS_ZOBRIST)
    // Ensures normalized path and EXP loading (idempotent)
    ensure_exp_initialized(engine);
    Experience::wait_for_loading_finished();
#endif
}

void UCIEngine::apply_idle(const std::function<void()>& mutate) {
    // Upstream (21-nov): a non-conforming GUI could send mutating UCI commands
    // while searching and deadlock or crash the engine. Stop, wait, only then
    // mutate. setoption() below keeps MYTHOS's bounded drain, which was measured
    // to deadlock with the naive unbounded wait and refuses instead.
    engine.stop();
    engine.wait_for_search_finished();
    mutate();
}

void UCIEngine::setoption(std::istringstream& is) {
    // UCI forbids changing options while searching, and an unbounded wait here
    // DEADLOCKS when one is running: this thread is the only one that can read
    // 'stop', so the search never ends while we wait for it (measured on the
    // deployed binary with 'go infinite' + any 'setoption' + 'stop').
    //
    // The wait still happens, because the legitimate case is a GUI setting
    // options right after 'stop': the search is already unwinding and finishes
    // in milliseconds. Only a genuinely active search hits the bound, and then
    // the option is refused with a message instead of hanging the engine.
    constexpr auto SetOptionDrainLimit = std::chrono::milliseconds(300);

    if (!engine.wait_for_search_finished_for(SetOptionDrainLimit))
    {
        sync_cout << "info string setoption ignored: a search is running (send 'stop' "
                     "before changing options)"
                  << sync_endl;
        return;
    }

    engine.get_options().setoption(is);
}

u64 UCIEngine::perft(const Search::LimitsType& limits) {

    // perft<>() recurses once per ply with a full StateInfo + MoveList on the
    // stack: a depth straight from 'go perft <N>' must not reach it unchecked.
    if (limits.perft < 1 || limits.perft > MAX_PLY - 1)
    {
        sync_cout << "info string perft depth must be between 1 and " << MAX_PLY - 1
                  << sync_endl;
        return 0;
    }

    auto result = engine.perft(engine.fen(), limits.perft, engine.get_options()["UCI_Chess960"]);
    if (auto err = std::get_if<PositionSetError>(&result))
        terminate_on_critical_error(err->what());

    auto nodes = std::get<u64>(result);
    sync_cout << "\nNodes searched: " << nodes << "\n" << sync_endl;
    return nodes;
}

void UCIEngine::position(std::istringstream& is) {
    std::string token, fen;

    is >> token;

    if (token == "startpos")
    {
        fen = StartFEN;
        is >> token;  // Consume the "moves" token, if any
    }
    else if (token == "fen")
        while (is >> token && token != "moves")
            fen += token + " ";
    else
        return;

    std::vector<std::string> moves;

    while (is >> token)
        moves.push_back(token);

    auto err = engine.set_position(fen, moves);
    if (err.has_value())
        terminate_on_critical_error(err->what());
}

namespace {

struct WinRateParams {
    double a;
    double b;
};

WinRateParams win_rate_params(const Position& pos) {

    int material = pos.count<PAWN>() + 3 * pos.count<KNIGHT>() + 3 * pos.count<BISHOP>()
                 + 5 * pos.count<ROOK>() + 9 * pos.count<QUEEN>();

    // The fitted model only uses data for material counts in [17, 78], and is anchored at count 58.
    double m = std::clamp(material, 17, 78) / 58.0;

    // Return a = p_a(material) and b = p_b(material), see github.com/official-stockfish/WDL_model
    constexpr double as[] = {-142.72052667, 372.35176398, -340.71073572, 415.23490212};
    constexpr double bs[] = {5.93832785, 15.61267078, -30.57816876, 69.63866711};

    double a = ((as[0] * m + as[1]) * m + as[2]) * m + as[3];
    double b = ((bs[0] * m + bs[1]) * m + bs[2]) * m + bs[3];

    return {a, b};
}

// The win rate model is 1 / (1 + exp((a - eval) / b)), where a = p_a(material) and b = p_b(material).
// It fits the LTC fishtest statistics rather accurately.
int win_rate_model(Value v, const Position& pos) {

    auto [a, b] = win_rate_params(pos);

    // Return the win rate in per mille units, rounded to the nearest integer.
    return int(0.5 + 1000 / (1 + std::exp((a - double(v)) / b)));
}
}

std::string UCIEngine::format_score(const Score& s) {
    constexpr int TB_CP = 20000;
    const auto    format =
      overload{[](Score::Mate mate) -> std::string {
                   auto m = (mate.plies > 0 ? (mate.plies + 1) : mate.plies) / 2;
                   return std::string("mate ") + std::to_string(m);
               },
               [](Score::Tablebase tb) -> std::string {
                   return std::string("cp ") + std::to_string((tb.win ? TB_CP : -TB_CP) - tb.plies);
               },
               [](Score::InternalUnits units) -> std::string {
                   return std::string("cp ") + std::to_string(units.value);
               }};

    return s.visit(format);
}

// Turns a Value to an integer centipawn number,
// without treatment of mate and similar special scores.
int UCIEngine::to_cp(Value v, const Position& pos) {

    // In general, the score can be defined via the WDL as
    // (log(1/L - 1) - log(1/W - 1)) / (log(1/L - 1) + log(1/W - 1)).
    // Based on our win_rate_model, this simply yields v / a.

    auto [a, b] = win_rate_params(pos);

    return int(std::round(100 * int(v) / a));
}

// Inverse of to_cp(): turns an integer centipawn number back into a Value with
// the same material-anchored scale, so a value that round-trips through
// 'exp_addmove' lands within one internal unit of the original score. Kept next
// to to_cp() and sharing win_rate_params() so the two stay mirror images.
static Value from_cp(int cp, const Position& pos) {

    auto [a, b] = win_rate_params(pos);

    return Value(std::round(cp * a / 100));
}

std::string UCIEngine::wdl(Value v, const Position& pos) {
    std::stringstream ss;

    int wdl_w = win_rate_model(v, pos);
    int wdl_l = win_rate_model(-v, pos);
    int wdl_d = 1000 - wdl_w - wdl_l;
    ss << wdl_w << " " << wdl_d << " " << wdl_l;

    return ss.str();
}

std::string UCIEngine::square(Square s) {
    return std::string{char('a' + file_of(s)), char('1' + rank_of(s))};
}

std::string UCIEngine::move(Move m, bool chess960) {
    if (m == Move::none())
        return "(none)";

    if (m == Move::null())
        return "0000";

    Square from = m.from_sq();
    Square to   = m.to_sq();

    if (m.type_of() == CASTLING && !chess960)
        to = make_square(to > from ? FILE_G : FILE_C, rank_of(from));

    std::string move = square(from) + square(to);

    if (m.type_of() == PROMOTION)
        move += " pnbrqk"[m.promotion_type()];

    return move;
}


std::string UCIEngine::to_lower(std::string str) {
    std::transform(str.begin(), str.end(), str.begin(),
                   [](unsigned char c) { return std::tolower(c); });

    return str;
}

Move UCIEngine::to_move(const Position& pos, std::string str) {
    str = to_lower(str);

    for (const auto& m : MoveList<LEGAL>(pos))
        if (str == move(m, pos.is_chess960()))
            return m;

    return Move::none();
}

void UCIEngine::on_update_no_moves(const Engine::InfoShort& info) {
    sync_cout << "info depth " << info.depth << " score " << format_score(info.score) << sync_endl;
}

void UCIEngine::on_update_full(const Engine::InfoFull& info, bool showWDL) {
    std::stringstream ss;

    ss << "info";
    ss << " depth " << info.depth                 //
       << " seldepth " << info.selDepth           //
       << " multipv " << info.multiPV             //
       << " score " << format_score(info.score);  //

    if (!info.bound.empty())
        ss << " " << info.bound;

    if (showWDL)
        ss << " wdl " << info.wdl;

    ss << " nodes " << info.nodes        //
       << " nps " << info.nps            //
       << " hashfull " << info.hashfull  //
       << " tbhits " << info.tbHits      //
       << " time " << info.timeMs        //
       << " pv " << info.pv;             //

    sync_cout << ss.str() << sync_endl;
}

void UCIEngine::on_iter(const Engine::InfoIter& info) {
    std::stringstream ss;

    ss << "info";
    ss << " depth " << info.depth                     //
       << " currmove " << info.currmove               //
       << " currmovenumber " << info.currmovenumber;  //

    sync_cout << ss.str() << sync_endl;
}

void UCIEngine::on_bestmove(std::string_view bestmove, std::string_view ponder) {
    sync_cout << "bestmove " << bestmove;
    if (!ponder.empty())
        std::cout << " ponder " << ponder;
    std::cout << sync_endl;

#if defined(MYTHOS_ZOBRIST)
    Experience::save();
#endif
}

void UCIEngine::terminate_on_critical_error(const std::string& message) {
    sync_cout << "info string CRITICAL ERROR: Command `" << currentCmd
              << "` failed. Reason: " << message << '\n'
              << sync_endl;
    std::exit(1);
}

}  // namespace Stockfish
