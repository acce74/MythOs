# Mythos — código fuente

Motor de ajedrez UCI derivado de Stockfish 19. Este repositorio contiene la carpeta `src/` del proyecto, sin la carcasa `native/` ni `BUILD/`.

## Contenido

- `src/` — código del motor: búsqueda (`search.cpp`), evaluación (`evaluate.cpp`), posición, generación de jugadas, tabla de transposición, UCI, red NNUE (`nnue/`), sondeo Syzygy (`syzygy/`), `sparsehash`, `incbin` y `universal`.
- `src/Makefile` — construcción con `make` (MinGW64 GCC en Windows, o el toolchain que corresponda).

## Excluido a propósito

- `src/native/` — suites de herramientas nativas (viewer, bot, monitor, tests).
- `src/BUILD/` — artefactos de compilación.
- `experience.cpp`, `experience.h`, `experience_backup.*`, `experience_compat.h`, `exp_io.*` — el subsistema de libro de experiencia no está incluido en esta copia.
- Binarios y artefactos de ejecución: `*.nnue`, `Mythos.exp*`, `*.bak`, sellos `.build_*.txt`.

## Compilación

```bash
cd src
make -j
```

Nota: al faltar los archivos `experience.*` / `exp_io.*`, `Makefile` y el código que los referencia en `search.cpp`/`engine.cpp`/`uci.cpp` necesitarán adaptarse antes de que el enlace complete.
