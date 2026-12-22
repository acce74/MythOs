/*
  Mythos chess engine, a UCI chess playing engine derived from Stockfish 19
  Copyright (C) 2026 Antonio Calzada.
*/

// Standalone NNUE embedding for universal binary builds

#include "../evaluate.h"

#ifdef UNIVERSAL_BINARY_MACOS_X86_SLICE

// In a macOS universal binary the network is embedded only in the arm64 slice,
// and the x86-64 slice mmaps it from the arm64 slice.

    #include <climits>
    #include <cstdint>
    #include <fcntl.h>
    #include <mach-o/dyld.h>
    #include <stdlib.h>
    #include <sys/mman.h>
    #include <unistd.h>

// Must be kept in sync with patch_x86_slice.sh
extern const volatile Stockfish::u64 gUniversalNNUEOffset = 0xCAFE0FF5E70FF5E7ULL;
extern const volatile Stockfish::u64 gUniversalNNUESize   = 0xCAFE512ECAFE512EULL;

static const unsigned char* map_embedded_nnue() {
    char           path[PATH_MAX];
    Stockfish::u32 len = sizeof(path);
    if (_NSGetExecutablePath(path, &len) != 0)
        return nullptr;

    char        resolved[PATH_MAX];
    const char* file = realpath(path, resolved) ? resolved : path;

    int fd = open(file, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return nullptr;

    // Align down to page size for mmap
    const Stockfish::u64 pageSize = Stockfish::u64(sysconf(_SC_PAGESIZE));
    const Stockfish::u64 base     = gUniversalNNUEOffset & ~(pageSize - 1);
    const Stockfish::u64 pad      = gUniversalNNUEOffset - base;

    void* p =
      mmap(nullptr, size_t(gUniversalNNUESize + pad), PROT_READ, MAP_PRIVATE, fd, off_t(base));
    close(fd);
    if (p == MAP_FAILED)
        return nullptr;

    return reinterpret_cast<const unsigned char*>(p) + pad;
}

extern const unsigned char* const gEmbeddedNNUEData = map_embedded_nnue();
extern const unsigned int         gEmbeddedNNUESize =
  gEmbeddedNNUEData ? static_cast<unsigned int>(gUniversalNNUESize) : 0;

#else

extern const unsigned char gEmbeddedNNUEData[] =
    #ifdef __has_embed
  {
        #embed EvalFileDefaultName
};
const unsigned int padding = 0;
    #else
        #include "network_dump.inc"
  ;
const unsigned int padding = 1;  // trailing NUL byte
    #endif
extern const unsigned int gEmbeddedNNUESize = sizeof(gEmbeddedNNUEData) - padding;

#endif
