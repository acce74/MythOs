/*
  Mythos chess engine, a UCI chess playing engine derived from Stockfish 19
  Copyright (C) 2026 Antonio Calzada.
*/

#include <iostream>
#include <memory>
#include <utility>

#if defined(_WIN32)
    #include <windows.h>
#endif

#include "misc.h"
#include "tune.h"
#include "uci.h"

// --- Mythos ASCII logo ---
void showLogo();
void enableAnsiColors();

// Enable ANSI escape code processing on the Windows console so the
// colored logo is rendered instead of the raw escape sequences.
void enableAnsiColors() {
#if defined(_WIN32)
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD  mode = 0;
    if (hOut != INVALID_HANDLE_VALUE && GetConsoleMode(hOut, &mode))
        SetConsoleMode(hOut, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
#endif
}

void showLogo() {
    constexpr const char* PURPLE = "\033[35m";
    constexpr const char* RESET  = "\033[0m";

    std::cerr << PURPLE << R"(

 _____     _   _   _____ _____
|     |_ _| |_| |_|     |   __|
| | | | | |  _|   |  |  |__   |
|_|_|_|_  | | |_|_|_____|_____|
      |___|__|

)" << RESET << std::endl;
}

using namespace Stockfish;

#ifdef UNIVERSAL_BINARY
namespace Stockfish {

int main(int argc, char* argv[]);  // silence 'no previous declaration'

__attribute__((used)) // keep main alive
#endif

int main(int argc, char* argv[]) {
    enableAnsiColors();
    showLogo();

    std::cerr << engine_info() << std::endl;
    std::cerr << compiler_info();

    std::cerr << "\nBuild date/time       : " << __DATE__ << " " << __TIME__ << std::endl;

    auto cli = CommandLine(argc, argv);
    auto uci = std::make_unique<UCIEngine>(std::move(cli));

    Tune::init(uci->engine_options());

    uci->loop();

    return 0;
}

#ifdef UNIVERSAL_BINARY
}  // namespace Stockfish

    #ifdef UNIVERSAL_NEEDS_MAIN_SHIM
int main(int argc, char* argv[]) { return Stockfish::main(argc, argv); }
    #endif
#endif
