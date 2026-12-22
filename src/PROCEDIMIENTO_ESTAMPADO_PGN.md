# PROCEDIMIENTO FIJO: estampar partidas PGN en Mythos.exp con PIN #1 (Viewer headless)

> Si algo de este documento contradice una respuesta anterior del programador, manda este documento.
> Si algo contradice al código de `viewer.cpp` o a la ayuda del exe desplegado, manda el código: este documento se reescribió leyendo ambos.
> Si algo contradice a `pin_batch.py`, manda el código real: este documento se reescribió leyéndolo por completo.

Última actualización: 2026-12-20 (pin_batch.py como orquestador recomendado; autoaprendizaje espurio; cierre del lote blancas.pgn/negras.pgn)

## 0. Alcance y fuente de verdad

Este documento describe el flujo **actual** de pineo de jugadas ganadoras extraídas de un PGN. El **único escritor del libro sigue siendo el subcomando headless `stamp-batch` de `Mythos_viewer.exe`**, implementado en `run_stamp_batch()` (`src/native/viewer/viewer.cpp`); la GUI y el headless llaman a la misma función. La novedad es que ese subcomando **ya no se invoca a mano en el flujo recomendado**: lo orquesta `pin_batch.py` (`src/pin_batch/pin_batch.py`), que hace preflight, registro por GameId, caché, backups dobles, plan y cierre, y solo en el paso aprobado llama al Viewer con `--apply`.

Quedan, por tanto, dos caminos:

- **Recomendado:** `pin_batch.py --pgn <file> --game-id <GameId>` → plan → **aprobación del usuario** → `pin_batch.py ... --apply`. El script nunca escribe `Mythos.exp` directamente.
- **Directo (solo si se decide expresamente):** `Mythos_viewer.exe stamp-batch ... --apply` invocado por el operador, con backup doble y cierre **manuales** (regla 4).

Todo lo que aquí se afirma como comportamiento del Viewer está verificado en `viewer.cpp` y/o en la ayuda del exe real desplegado. Todo lo que se afirma sobre el orquestador está verificado en `pin_batch.py`. Lo que no hacen está marcado como tal. No se inventan cifras ni comandos.

---

## 1. Reglas inmutables

1. **Estampado = PIN #1 (rank manual 1), SIEMPRE.** No existe modo de estampado "Natural" en `stamp-batch`: cada jugada nueva se graba con `inject_offline_move(jugada, cp, 25, 1)`, es decir `exp_addmove <uci> <cp> 25 1` (`manual-rank 1`). La GUI conserva una opción visual llamada *"Natural order (no PIN)"* que solo cambia el orden de visualización; **no es un modo de estampado**. Si la posición ya tiene algún PIN, la jugada nueva **no se salta**: se une al grupo PIN #1; el motor elige el grupo de menor rank y sortea uniformemente dentro de él (`search.cpp`: `bestRank` + `bookRng.rand() % group.size()`), de modo que dos jugadas en #1 se reparten 50/50, cuatro 25% cada una, etc. **Nunca se modifica ni se renumera el rank de un PIN existente**: antes de escribir se toma un snapshot `(clave, jugada) → rank` de todos los PINs y después se comprueba que siguen igual; si alguno cambia, falla el lote.

2. **Las jugadas de MATE NO se estampan.** Decisión del usuario: ganan solas, no aportan. El Viewer las detecta en la búsqueda (`mate N`), las cuenta en `rejectedMate` y las incluye en la lista de rechazadas; con `--rejected-tsv` quedan registradas con `reason=mate` y `detail=mate N`.

3. **Un solo escritor sobre `Mythos.exp` en todo momento.** El Viewer comprueba `<book>.lock` antes de escribir (`book_lock_is_held`) y se niega si otro proceso Mythos lo tiene abierto. Cada acción se ejecuta en su propia sesión de escritor (`MythosEngine writer`, una por jugada), en serie. No se abre la GUI del Viewer ni se lanzan partidas con ese libro mientras corre un lote. La cancelación envía `stop` a la búsqueda en curso; **lo ya escrito se conserva** y se hace el read-back de lo escrito. `pin_batch.py` refuerza esto con su propio `pin_batch.lock` y comprueba procesos Mythos y el lock del Viewer en el preflight; **no crea ni abre sesiones de escritura propias**.

4. **Backup verificado NUEVO antes de cada tramo, en DOS sitios.** Con `pin_batch.py`, esto lo hace **automáticamente** su preflight (`double_backup()`): copia `Mythos.exp` y `Mythos.exp.errors` a
   - `C:\Cutechess\Engines\MYTHOS_SPHERE\Mythos.exp.bak_pre_lote_<AAAAMMDD_HHMMSS>` (+ `.errors` con la misma marca), y
   - una copia byte-idéntica en `C:\msys64\home\Antonio Calzada\MYTHOS\backups_exp\` con la **misma marca de tiempo**.

   Verifica el sha256 de ambas copias contra el original, se niega a sobrescribir si ya existen, y guarda rutas y sha en `game_registry.json`. En el `--apply` vuelve a comprobar que siguen existiendo y que su sha no cambió. **El operador no hace estas copias a mano cuando usa el orquestador.**
   Si se ejecuta `stamp-batch` **directamente sin `pin_batch.py`**, el backup doble sigue siendo **manual y obligatorio**: el operador copia ambos archivos a los dos sitios con marca nueva, verifica los sha y los informa antes de escribir. **Nunca reutilizar un backup de un tramo anterior.** Motivo: el sphere ha perdido archivos sin explicación en varias ocasiones (`backup_pre_nugget_sr`, `viewer_prev.exe`, `viewer_prev2.exe` y el `Mythos_viewer.exe` anterior).
   > **Discrepancia verificada:** el Viewer **no** crea esos dos backups `bak_pre_lote_<AAAAMMDD_HHMMSS>`. Su backup automático es uno solo, en `C:\Cutechess\Engines\MYTHOS_SPHERE\kt_backups\`, con nombre `Mythos.exp.viewer_batch_<tick>.bak` (+ `.errors...bak`), verificado por sha256 (`backup_book()` en `native/common/backup.cpp`). Las dos copias `bak_pre_lote_...` son obra de `pin_batch.py` (o del operador en el camino directo) y existen **además** del backup automático del Viewer; no se confunden.

5. **No compilar. No tocar, sobrescribir ni borrar ningún `.exe` del usuario.** Antes de desplegar un Viewer nuevo, guardar el `Mythos_viewer.exe` actual del sphere en `C:\msys64\home\Antonio Calzada\MYTHOS\backups_exp\` con marca de tiempo (regla nueva, por las pérdidas repetidas). El procedimiento de compilación del Viewer es una excepción puntual solo si el usuario lo autoriza expresamente; en el flujo normal de estampado **no se compila**. `pin_batch.py` tampoco compila ni modifica ejecutables: solo los invoca y registra sus sha.

6. **Si falla el read-back, el invariante o los contracts: parar.** Se da el error completo, **sin arreglar ni relanzar** y sin continuar con la siguiente partida. Lo mismo si cambia el rank de algún PIN del snapshot. `pin_batch.py` aplica esto con excepciones: `verify_summary()` falla si hay `unexpected record change(s)`, `read-back failed`, `error:`, read-back incompleto o PINs no unchanged; `session_probe()` exige `invariant=OK` y `contract_violations=0`; `contracts_probe()` exige literalmente `30/30 checks passed`.

7. **Claves y deduplicado: siempre por CLAVE DEL MOTOR + JUGADA.** La identidad es `(key_with_disk(disk, sh.key), uci)`, la misma clave que se usa para decidir "ya en libro". **Nunca por FEN ni por `Board.key()` de Python**: el FEN incluye contadores de jugada y media posición repetida aparece como distinta, lo que duplica búsquedas y escrituras. Eso provocó un fallo real de read-back `engine 49/55` en el lote `blancas.pgn`, partida 1 (el motor fusionaba las dos escrituras de una misma clave promediando el valor: p. ej. 368 y 353 → 360, cp 118, mientras el Viewer comparaba contra los cp de cada búsqueda, 121 y 116). **Ya corregido en el Viewer**: se conserva la primera aparición y las demás se cuentan como `duplicatePlies`. `pin_batch.py` replica el mismo criterio en `build_plan()` con `pair = (key_hex, uci)`.

8. **Toda sesión que solo evalúa lleva `Experience Readonly=true`; se restaura a `false` antes de escribir.** El motor tiene **autoaprendizaje independiente de `Experience Book`** (`learn_step`, `add_pv_experience` en `search.cpp`): tras cada búsqueda, si no está activo `Experience Readonly`, puede escribir espontáneamente un registro **rank 0, `origin Played`**, aunque la búsqueda se pretendiera de solo lectura. `Experience Book=false` deshabilita **solo** el uso del libro para elegir jugada; **no** deshabilita esa escritura. El caso real ocurrió en `blancas 43`, ply 1, jugado desde la posición inicial estándar (el handler de `go` reanuda el aprendizaje ahí): apareció `d2d3` y el read-back falló con `unexpected record change(s)`. **Ya corregido en el Viewer**: `batch_search_move` activa `setoption name Experience Readonly value true` antes del `go depth 25 searchmoves <uci>` de evaluación y lo restaura a `false` justo antes de `exp_addmove`/`exp_setrank`, también en la rama de cancelación, porque el motor rechaza esas escrituras en modo readonly. `begin_read()`/`probe()` **no tienen gate de Readonly**: el cp devuelto no se ve afectado; el gate cubre solo las rutas de escritura (`learn_step`, `add_pv_experience`, `inject_move`, `set_move_rank`, `save`). Esta regla aplica a **cualquier cambio futuro del Viewer** que añada sesiones de búsqueda: mientras solo evalúan, `Experience Readonly=true`; antes de escribir en esa misma sesión, `false`.
   > **Verificado en `pin_batch.py`:** sus tres sesiones de motor propias (`engine_identity()`, `engine_showall()` y `session_probe()`) activan `setoption name Experience Readonly value true` al abrir el libro, sobre **copias scratch**, y **no emiten ningún `go`**: solo `uci`/`isready`/`showall`/`exp-phase`. No hay búsquedas de evaluación fuera del Viewer; por eso no hay segunda ruta de autoaprendizaje que corregir en el orquestador.

9. **Limpieza:** borrar solo los archivos temporales creados por quien ejecuta el lote. Nunca borrar backups, la skip-list, `viewer_scratch.*` ni archivos del sphere que no sean propios. Se conservan como entregables `game_registry.json`, `eval_cache.sqlite`, `pin_ledger.tsv` y `batch_report.md`.

---

## 2. Herramienta: Viewer headless `stamp-batch`

Sintaxis exacta, tomada de la ayuda del exe desplegado:

```
Mythos_viewer.exe stamp-batch --book <exp> --engine <exe> --pgn <file> --game <index> [--apply] [--promote-existing] [--rejected-tsv <file>] [--cancel-after-ms <ms>]

  Dry-run by default: prints the preview and writes nothing.
  --game is a 0-based index into the games of the PGN file.
  --apply writes with one verified backup of the .exp and its .errors.
  --promote-existing also sets PIN #1 on existing rank-0 winner moves.
  Winner plies repeated with the same engine key + move are stamped once (first kept).
  --rejected-tsv writes, only with --apply, a TSV of rejected moves (mate, eval<0,
    sin_score) with the skip-list columns: key_hex, uci, reason, game_id, ply, san,
    detail, batch. It never writes skip_list_estampado.tsv.
  In a dry-run --rejected-tsv is not written: rejections are known only after searching.
```

- **Sin `--apply`:** dry-run. Solo imprime la vista previa (`batch_preview_text`) y no escribe nada: ni libro, ni TSV, ni backup.
- **`--apply`:** Crea **un** backup verificado automático en `kt_backups`, busca, escribe y hace read-back. No se usa `--promote-existing` salvo decisión explícita del usuario en ese lote.
- **`--promote-existing`:** además, las jugadas ganadoras que **ya existen en el libro con rank 0** reciben PIN #1 mediante `set_move_rank(move, 1)`, **conservando `value`, `depth` y `count`**. Las que ya tienen `rank > 0` no se tocan. Apagado por defecto; la vista previa muestra `Option "Also set PIN #1 on winner moves already in book": ON/OFF`.
- **`--rejected-tsv <ruta>`:** solo con `--apply`. Escribe cabecera y columnas `key_hex`, `uci`, `reason`, `game_id`, `ply`, `san`, `detail`, `batch`, con `reason = mate | eval<0 | sin_score`, `detail = "mate N"` o el cp, y `batch = AAAAMMDD` (fecha local de la ejecución). El Viewer **rechaza con rc=2** una ruta cuyo nombre sea `skip_list_estampado.tsv`; **nunca modifica la skip-list persistente**. La fusión de ese TSV en `C:\msys64\home\Antonio Calzada\MYTHOS\src\skip_list_estampado.tsv` es **un paso manual** (o de una herramienta aparte): el Viewer no fusiona automáticamente. Si no se pasa `--rejected-tsv`, no se escribe ningún TSV (pero `BatchResult::rejectedList` sigue existiendo en memoria y el resumen muestra `rejected-list N rows`).
- **`--cancel-after-ms <ms>`:** cancela tras esos milisegundos; es opcional y está pensado para pruebas sobre copias.

Códigos de salida verificados en el CLI: `0` = correcto; `1` = fallo del lote (incluye read-back); `2` = argumentos inválidos / índice de partida fuera de rango / ruta TSV igual a la skip-list; `3` = sospecha de ruta con espacios mal citada.

### 2.1 Lo que el Viewer **no** hace (verificado; no darlo por hecho)

- **No filtra por `Termination`, `Annotator`, `WhiteClock` ni `BlackClock`.** `run_stamp_batch` solo mira `Result`: si es `1-0` o `0-1` procesa la partida; si no, devuelve error `Batch stamps decisive games only`. El prefiltro de Fase 0 es **manual y obligatorio** (o lo hace `build_registry()` en el orquestador).
- **No consulta la skip-list.** El plan del Viewer no lee `skip_list_estampado.tsv`; solo evita repetir claves dentro de la partida y lo que ya está en el libro. Cualquier exclusión por skip-list la decide el operador en Fase 0.
- **No imprime sha256 ni número total de PINs en la vista previa.** El resumen posterior da `PINs snapshot N, unchanged M`; el sha y el total final se miden aparte.
- **No imprime `invariant=OK`, `contract_violations=0` ni `contracts 30/30`.** Esas líneas salen de una sesión de verificación del motor y de `tests/exp_contracts.py`, respectivamente (ver Fase 3). `pin_batch.py` las mide en su cierre.
- **No calcula la distribución de cp por franjas** ni el número de posiciones que comparten grupo #1. Se obtienen con inspección externa del libro.
- **`diff` no detecta registros modificados.** `viewer_cli("diff")` imprime `only_in_b(added)` y `only_in_a(removed)` sobre pares `(clave, jugada)`; `book::diff` no compara valores. Si se necesita "modificados", **pendiente de verificar** con otra herramienta.
- **La vista previa no da rechazadas por tipo.** Los mates, `eval<0` y `sin_score` solo se conocen al buscar, y la búsqueda ocurre en `--apply`. Por eso en dry-run no hay TSV ni desglose de rechazos; esos datos se informan en Fase 3. Si se necesitan en Fase 0, **pendiente de verificar** (el Viewer actual no los ofrece).
- **No hay opción de suelo/techo de cp configurable.** El umbral está fijado en el código: `kBatchMinCp = 0`; se rechaza `cp < 0`. Depth también está fijado: `kManualChoiceDepth = 25`.
- **Antes de la corrección del autoaprendizaje, un `unexpected record change(s)` podía no significar corrupción del libro**, sino un registro espurio de autoaprendizaje (rank 0, `origin Played`, `value` negativo) coincidiendo con el ply 1 de una partida que empieza en la posición inicial estándar (caso real: `blancas 43`, `d2d3`). Con el Viewer corregido esto ya no debería ocurrir, pero si reaparece `unexpected record change(s)` en cualquier posición que **NO** sea el ply 1 desde la posición inicial, es una señal distinta y no debe asumirse la misma causa: investigar antes de continuar.

---

## 3. `pin_batch.py` — orquestador recomendado

Ubicación: `C:\msys64\home\Antonio Calzada\MYTHOS\src\pin_batch\pin_batch.py`. No modifica el Viewer, el motor ni ningún `.exe`; usa el `stamp-batch` actual tal cual. Modos:

```
python pin_batch.py --pgn <file> --game-id <GameId>            # plan + dry-run, sin escribir el libro
python pin_batch.py --pgn <file> --game-id <GameId> --apply    # solo tras aprobación explícita
```

### 3.1 Qué hace (verificado en el código)

- **Identidad por GameId, nunca por índice.** `build_registry()` parsea **todas** las partidas del PGN, guarda `index`, `game_id`, `result`, `termination`, `annotator`, clocks, última jugada y bando ganador, exige que el GameId elegido aparezca **una sola vez** y que la partida sea decisiva y coherente (`time|resign|abandon` en Termination/Annotator, o reloj del ganador a `0` → excluida). Congela todo en `game_registry.json` junto con el sha/tamaño/mtime del PGN, el estado del libro, la identidad del motor y del Viewer, el estado del lock y los backups.
- **Preflight.** `running_mythos()` (tasklist), `viewer_lock_state()` (intenta bloquear `<book>.lock`), `file_meta()` del libro y de `.errors`, `double_backup()` y `pin_snapshot()` (parser V5 propio: `(flags >> 1) & 7` para rank). Adquiere su propio `pin_batch.lock` y lo libera al terminar.
- **Identidad del motor para la caché.** `engine_identity()` calcula `engine_build_hash` = sha256 de `MythOs 1.0.exe`, `viewer_sha256` = sha256 del Viewer, y `net_hash` = sha256 del `.nnue` si hay archivo, o `embedded:<net_name>` si no. Abre el libro en una copia scratch con `Experience Readonly=true` y verifica que la copia no cambió.
- **Plan / dry-run.** `viewer_dry()` llama al Viewer sin `--apply` y guarda la vista previa literal. `build_plan()` replaya el PGN con `pgn_fen.py`, obtiene claves y cp reales con `engine_showall()` sobre una copia scratch, dedupe por `(key_hex, uci)`, clasifica en `new / already_pin / rank0`, y cuenta los **hits reales** de caché sobre las candidatas nuevas. Todo se congela en `game_registry.json` (`selected.plan`), incluidas las filas y la salida literal.
- **Aplicación.** `main()` en modo `--apply` recupera el plan congelado del registry anterior, valida GameId, sha del PGN, sha del libro y existencia/sha de los backups, y ejecuta **una sola llamada** al Viewer:

  ```
  Mythos_viewer.exe stamp-batch --book <exp> --engine <exe> --pgn <pgn> --game <índice> --apply --rejected-tsv <ruta>
  ```

  El script **no escribe `Mythos.exp` ni `Mythos.exp.errors`**; solo invoca al Viewer, y escribe sus propios entregables, logs y copias de backup. **`--promote-existing` no se pasa nunca** salvo decisión explícita posterior.
- **Cierre.** `verify_summary()` valida el resumen literal del Viewer (rc, read-back completo, PINs unchanged, sin `unexpected record change(s)`); `session_probe()` exige `invariant=OK` y `contract_violations=0` sobre una copia scratch; `contracts_probe()` exige `30/30 checks passed`; `viewer_diff()` parsea añadidos/eliminados; `pin_snapshot()` da los PINs antes/después; `engine_showall()` vuelve a leer cp reales para alimentar la caché y el ledger.
- **Entregables.** `pin_ledger.tsv` (acumulativo, una fila por par con `batch_id`, GameId, sha del PGN, ply, clave, uci, cp, depth, rank, status, reason, detail, shas antes/después), `eval_cache.sqlite`, `batch_report.md`, `game_registry.json` y los logs/TSV en `_work/logs/`.

### 3.2 Puerta de aprobación (obligatoria, no opcional)

El modo plan **no escribe nada en el libro** y termina con `APROBACION PENDIENTE: no se ha escrito nada en Mythos.exp`. El modo `--apply` se niega si no hay un registry previo con el mismo GameId, si no hay plan congelado, si cambió el sha del PGN o del libro, o si falta algún backup. **El script no tiene un flag `--approved`**: la aprobación es humana. El operador debe mostrar el plan y esperar el OK explícito del usuario antes de lanzar `--apply`.

> **Discrepancia verificada:** la clave real de `eval_cache.sqlite` es `PRIMARY KEY (build_hash, net_hash, engine_key, uci, depth)`. No existe una columna llamada `engine_build_hash` en la tabla: el sha del ejecutable se guarda en `build_hash` y provenía de la variable `engine_identity()["engine_build_hash"]`. Conceptualmente es la clave pedida, con otros nombres de columna.

> **Discrepancia verificada:** `write_report()` **sobrescribe** `batch_report.md` con los datos de la partida aplicada en esa ejecución; no acumula partidas ni calcula una tasa global. El informe de dos partidas con totales acumulados se regeneró como **paso manual de cierre**, no lo produce el script. Para un lote grande, consolidar a mano o modificar el script (decisión pendiente).

### 3.3 Qué NO hace

- No toca la skip-list persistente (`skip_list_estampado.tsv` sigue ausente y sin recrear).
- No compila y no modifica ningún `.exe`.
- No usa `--promote-existing` salvo que se indique explícitamente.
- No escribe el libro directamente: el único escritor es el Viewer.
- No conoce rechazos reales en el plan: `PLAN rechazadas_por_tipo=NO_DISPONIBLE_EN_DRY_RUN`.

### 3.4 Historial de limitaciones ya corregidas (no son bugs abiertos)

- El preflight de `--apply` descartaba el plan congelado al regenerar el registry: se corrigió recuperando `prior` antes de `preflight()` y restaurando `reg["selected"]["plan"]` tras validar sha.
- El ledger etiquetaba mal las filas `rank0_untouched` como `new_pin`, y el reporte usaba candidatas de dry-run como si fueran estampadas: se corrigió la clasificación y el reporte pasó a basarse en `effective_new`.
- El parser de `showall` perdía el cp de promociones como `e7e8q` porque la regex capturaba la coma final: se corrigió a `\s*\d+\s*:\s*([^\s,]+)` y se backfilleó la entrada en la caché.

### 3.5 La tasa de aceptación no es predecible en el plan

El dry-run solo conoce candidatas; los rechazos (`mate`, `eval<0`, `sin_score`) aparecen **durante `--apply`**. En las dos partidas reales validadas del mismo PGN la aceptación fue **64,7%** y **97,5%**. **No se use una tasa fija** para estimar cuántas candidatas de un lote se convertirán en PINs: la conciliación se hace al cierre, con el TSV de rechazadas y el ledger.

---

## 4. Fase 0 — prefiltro y plan (por partida, con el PGN completo)

1. Leer el PGN y **listar TODAS las partidas** con su índice 0-based, `GameId`, `Result`, `Termination`, `Annotator`, `WhiteClock`, `BlackClock` y última jugada (SAN). Con `pin_batch.py` lo hace `build_registry()`; en el camino directo, el parser del PGN o el subcomando `game` del Viewer. No saltarse ninguna.
2. **Excluir** y dejar constancia explícita del motivo: tablas, ganadas por **tiempo**, **abandono** o desconexión, y resultados incoherentes (casos reales: `Annotator "time: winner X"` con `Result` contrario; reloj del ganador a `0.000`). El Viewer **no** hace esta comprobación (ver §2.1).
3. Elegir el **GameId** (nunca fiarse solo del índice `--game`). Con `pin_batch.py`, ejecutar el modo plan y pegar el bloque `PLAN nuevas=... ya_con_PIN=... rank0=... duplicadas=... pares_unicos=... cache_hits=... cache_misses=...` y la salida literal del dry-run guardada en el registry. En el camino directo, lanzar el dry-run a mano:

   ```
   Mythos_viewer.exe stamp-batch --book <exp> --engine <exe> --pgn <pgn> --game <n>
   ```

4. Mostrar además, **medido antes de escribir**: sha256 del libro, tamaño y número de PINs. Con `pin_batch.py` salen en `PREFLIGHT ...` y en `game_registry.json`.
5. Aperturas: el filtro de las primeras N plies **no se aplica** hasta que el usuario decida N (ver §7).
6. **Esperar la aprobación del usuario UNA VEZ** para el tramo antes de aplicar ninguna partida. Sin aprobación, no hay `--apply`.

### Plantilla de vista previa / Fase 0

```
Partidas: <total> | Decisivas: <n> | Tablas: <n>
Decisivas verificadas:
- <GameId> | Result <...> | Termination <...> | Annotator <...> | WhiteClock <...> | BlackClock <...> | última jugada <SAN> | <incluida | excluida: <motivo>>
Libro antes: sha256 <...> | <tamaño> B | PINs <n>
PREFLIGHT lock=<estado> book_sha=<...> size=<...> mtime=<...>
BACKUP sphere <ruta> sha=<...> | backups_exp <ruta> sha=<...>
--- salida literal del dry-run de la partida incluida ---
New winner moves to stamp as PIN #1: <n>
Existing winner moves already in book: <n> (rank 0: <n>, with PIN (rank > 0): <n>)
Option "Also set PIN #1 on winner moves already in book": ON/OFF
Skipped: <n> loser plies; already in book (left unchanged): <n>
Duplicate winner plies (same engine key + move, kept once): <n>
(... resto de la salida literal ...)
PLAN nuevas=<n> ya_con_PIN=<n> rank0=<n> duplicadas=<n> pares_unicos=<n> cache_hits=<n> cache_misses=<n>
Rechazadas por tipo en Fase 0: no disponible (el Viewer solo busca con --apply)
N de aperturas: no aplicado (pendiente de decisión del usuario)
Aprobación del tramo: PENDIENTE / RECIBIDA
```

---

## 5. Fase 1-2 — aplicar (una partida por tramo, en serie)

Antes de la primera llamada: backups `bak_pre_lote_<AAAAMMDD_HHMMSS>` en los dos sitios, con sha verificado (automáticos con `pin_batch.py`, manuales en el camino directo).

**Recomendado:**

```
python pin_batch.py --pgn <pgn> --game-id <GameId> --apply
```

El script revalida el plan congelado y delega la escritura al Viewer con `--apply --rejected-tsv`. **Directo:**

```
Mythos_viewer.exe stamp-batch --book <exp> --engine <exe> --pgn <pgn> --game <n> --apply --rejected-tsv <ruta>
```

Qué hace el Viewer, en este orden (verificado en `run_stamp_batch`):

1. Carga la partida por índice 0-based; exige `Result` decisivo.
2. Lee el libro, cuenta posiciones/registros y toma el **snapshot de todos los PINs** `(clave, jugada) → rank`.
3. Abre un inspector **solo de lectura** sobre una copia del libro en un directorio scratch temporal (opciones: `Experience Book=true`, Min Depth 4, Max Moves 50, Zero Nodes false, Contempt 0). Con él obtiene la clave de cada FEN y construye el plan.
4. Dedupe por `(clave del motor, jugada)`: primera aparición, resto contadas como duplicadas. Máximo **200** jugadas nuevas por partida (`kCap`); las demás se cuentan en `skippedCap`.
5. Clasifica: ya con PIN (nunca tocadas), ya en libro con rank 0 (solo se asciende con `--promote-existing`), nuevas.
6. Con `--apply`: comprueba el bloqueo del libro, crea el backup verificado en `kt_backups`, ordena las acciones por ply y, para cada una, abre **un escritor nuevo**.
7. Búsqueda honesta de la jugada: `Experience Book=false`, **`Experience Readonly=true`**, `MultiPV 1`, `position fen <fen>`, `go depth 25 searchmoves <uci>`; se restaura `Readonly=false` antes de escribir y en la rama de cancelación.
8. Rechazos: `mate N` → `rejectedMate`; `sin_score` (incluye error de búsqueda) → `rejectedNoScore`; `cp < 0` → `rejectedEval`. Ninguno se estampa. Todos se anotan en `rejectedList` y, si se pidió, en el TSV.
9. Escritura: `exp_addmove <uci> <cp> 25 1` (PIN #1), verificando que la respuesta contiene `manual-rank 1`. Para promociones: `set_move_rank <uci> 1`, verificando lo mismo y conservando value/depth/count.
10. Read-back (ver Fase 3). Si falla: **parar sin continuar con la siguiente partida** y sin arreglar ni relanzar.

Después de **cada** tramo: comprobar que los PINs del snapshot conservan su rank y que las nuevas tienen rank 1 (el resumen del Viewer lo informa como `PINs snapshot N, unchanged M` y `read-back X/Y (rank 1 X, engine X/Y)`). Pegar el resumen literal.

---

## 6. Fase 3 — cierre

1. **Read-back del motor, no solo disco.** El Viewer relee el libro y, para cada par `(clave, jugada)` distinto, comprueba: registro presente, `rank == 1`, `depth == 25` (o, si es promoción, que `value`, `depth` y `count` se conservaron). Comprueba que los PINs del snapshot siguen iguales y que **no hay cambios inesperados** en otros registros. Después abre un segundo inspector sobre otra copia scratch del libro final y comprueba con `exp` que el motor devuelve la jugada con esa profundidad y el cp esperado. La comparación de cp es **estricta** si el par se escribió una sola vez; si se escribió dos veces, se compara contra el valor fusionado que devuelve el motor y el resumen lo avisa con `WARNING: N duplicate (key,uci) pair(s) written twice: cp compared against the engine merged value, not against each search`. `readbackOk` exige que todo cuadre: `verified == pares únicos`, PINs intactos, `unexpectedChanges == 0` y `engineVerified == pares únicos`.
2. **Invariante y contracts.** En una sesión de verificación del motor sobre una copia del libro final: `invariant=OK` y `contract_violations=0`; `python tests/exp_contracts.py` → **30/30 checks passed**. El Viewer headless **no imprime estas líneas**; con `pin_batch.py` las mide `session_probe()` y `contracts_probe()`, que fallan el tramo si no cuadran. Si no se miden, escribir **no probado**.
3. **Diff del Viewer contra el backup:**

   ```
   Mythos_viewer.exe diff --a <backup_pre_lote> --b <Mythos.exp>
   ```

   Imprime `only_in_b(added)` y `only_in_a(removed)` (y hasta 50 ejemplos de añadidos). **No informa de modificados** (ver §2.1). `pin_batch.py` lo parsea y lo incluye en el reporte.
4. **PINs antes → después** y cuántas posiciones comparten grupo #1: el total antes sale del snapshot del Viewer/registry; el total después y el reparto por grupo se obtienen por inspección externa (`exp`/`expex` sobre cada posición compartida) o de `pin_snapshot()`. El motor sortea dentro del grupo de menor rank, así que un grupo #1 con dos jugadas reparte 50/50.
5. **Distribución de cp por franjas:** `< 0`, `0-50`, `50-300`, `300-1000`, `> 1000`. Clasificar los **cp que muestra el motor**; si se lee el `value` interno del libro, convertir con `to_cp` (depende de `win_rate_params(material)`), no comparar directamente.
6. **Tamaño y sha256 finales del libro**, rutas de los backups (los dos `bak_pre_lote_<AAAAMMDD_HHMMSS>` y el `viewer_batch_<tick>` de `kt_backups`) y **confirmación de que siguen existiendo** tras escribir.
7. **Conciliación exacta:** candidatas = presentes + rechazadas + pendientes (pendientes = 0 al cierre); total deduplicado = ya en libro + escritas + rechazadas. Sin cuadrar a ojo.

### Plantilla de informe final

```
Resumen literal del Viewer por partida: <...>
Ruta de game_registry.json: <...> (GameId <...>, índice congelado <n>, sha PGN <...>)
[cuando se use pin_batch.py]
pin_ledger.tsv: filas nuevas <n> | total acumulado <m> | por GameId: <...>
eval_cache.sqlite: hits de caché sobre candidatas <n> | sin caché sobre candidatas <m> (búsquedas diferidas al --apply del Viewer)
Tasa de aceptación: partida <x>% | acumulada <y>% (nuevas efectivas <n>, rechazadas <r>)
Backup manual/doble: <ruta sphere> sha <...> | <ruta backups_exp> sha <...>
Backup Viewer: <ruta kt_backups/Mythos.exp.viewer_batch_<tick>.bak> | aún presente: <sí/no>
Nuevas <n>, ascendidas <n>, ya con PIN <n>, ya en libro sin PIN <n>, rechazadas <n> (eval <n>, mate <n>, sin score <n>, fallos <n>), duplicadas en la partida <n>
Read-back: <verificadas>/<pares únicos> (rank 1 <n>, engine <n>/<n>); PINs snapshot <a>, unchanged <b>
Invariante: <invariant=OK / contract_violations=0> | contracts: <n>/30 (o "no probado")
Diff Viewer: añadidos <n>, eliminados <n>, modificados <no disponible en el Viewer>
PINs: antes <a> → después <b> | grupos PIN #1 compartidos: <clave> → <n> jugadas
Distribución cp: <0: n> | 0-50: <n> | 50-300: <n> | 300-1000: <n> | >1000: <n>
Libro final: <tamaño> B, sha256 <...>
TSV rechazadas: <ruta> (<n> filas); skip-list persistente: <sin tocar / fusionada manualmente>
Limpieza: <archivos propios borrados>
No probado: <...>
```

---

## 7. Decisiones pendientes del usuario (sin resolver aquí)

- Valor de **N** para el filtro de aperturas (primeras N plies). Hoy no se aplica.
- **Suelo y techo de cp** a estampar. Hoy el Viewer rechaza `cp < 0` (`kBatchMinCp = 0`) y no tiene techo; cualquier cambio requiere decisión y código/parámetro nuevo.
- Si usar **`--promote-existing`** en un lote concreto. Por defecto NO.
- Si incluir partidas ganadas por **abandono** como regla general. Hoy se decide caso por caso (en el lote `blancas.pgn` se excluyó la partida 2 por abandono y la 3 por tiempo).
- Tratamiento de los mates: hoy no se estampan (decisión ya tomada; se documenta aquí solo para trazabilidad).
- **Cambios de Viewer del "plan maestro" original** (`--plan-json`, `--book-sha-expect`, `--lock-file`, `--batch-id`, `--skip-list-out`): **sin decidir**. `pin_batch.py` ya funciona sin ellos y no los necesita para el flujo validado. No implementar sin decisión explícita.
- Si se quiere que `write_report()` acumule partidas/totales por sí mismo (hoy el informe acumulado se consolida a mano, ver §3.2).

---

## 8. Historial de cambios

- **2026-12-19 (reescritura completa):** el documento pasa de "Natural" a **PIN #1 como método único** y de pasos manuales UCI a **`stamp-batch`**. Se documentan el deduplicado por clave del motor + jugada (fallo real `engine 49/55` en `blancas.pgn` partida 1, ya corregido), `--rejected-tsv` (sin tocar la skip-list), el backup doble manual frente al backup automático del Viewer, el read-back por pares únicos con excepción de pares fusionados, y todo lo que el Viewer **no** hace. Se conserva el historial anterior resumido abajo.

- **2026-12-20 (autoaprendizaje espurio y cierre del lote `blancas.pgn`/`negras.pgn`):** se documenta el hallazgo y la corrección del autoaprendizaje del motor independiente de `Experience Book` (`learn_step` / `add_pv_experience`): en `blancas 43`, ply 1 desde la posición inicial estándar, el handler de `go` reanudó el aprendizaje y escribió un registro espurio rank 0 `origin Played` (`d2d3`) que rompió el read-back con `unexpected record change(s)`; **31 PINs ya estaban escritos antes del fallo y el libro no se restauró**. El Viewer se corrigió activando `Experience Readonly=true` en la sesión de búsqueda y restaurando `false` antes de `exp_addmove`/`exp_setrank` (regla 8). El lote se cerró por completo: **39 partidas en la tanda inicial + 35 reanudadas tras la corrección = 74 partidas procesadas** desde ese PGN; las reanudadas se identificaron por **GameId, no por índice**, porque el índice numérico no garantiza identidad entre ejecuciones. En la reanudación: **1.982 PINs nuevos**, **91 jugadas compartidas con PIN previo** (0 ascendidas desde rank 0), **513 rechazadas** (222 `eval`, 291 `mate`), libro final con **5.336 PINs**, **2.561.903 B**, sha256 **`fb58f7a0de134b4c790af2cb4dd970578b626c1968923a7cb0adebf87c09a98c`**. Nota: la skip-list persistente (`skip_list_estampado.tsv`) fue eliminada por el usuario y **no se ha recreado**; las jugadas rechazadas de este lote solo constan en los **35 TSVs individuales** generados con `--rejected-tsv`, conservados en el workspace temporal del lote, no en un archivo persistente del proyecto. Nota operativa: verificar siempre el **GameId** de cada partida contra el PGN actual antes de aplicar un lote reanudado, nunca confiar solo en el índice `--game` numérico, porque el conteo de partidas "pendientes" puede diferir de lo esperado (pasó con **34 vs 35** en este lote).

- **2026-12-20 (reescritura completa: `pin_batch.py` como orquestador recomendado):** se reescribió el documento leyendo íntegramente `PROCEDIMIENTO_ESTAMPADO_PGN.md`, `pin_batch.py` (739 líneas) y `viewer.cpp` (5.008 líneas). La regla 4 pasa a describir el **backup doble automático** del orquestador frente al backup manual del camino directo; se añade la sección 3 (`pin_batch.py — orquestador recomendado`) con la puerta de aprobación obligatoria, la clave real de `eval_cache.sqlite` (`build_hash, net_hash, engine_key, uci, depth`), lo que el script no hace, las tres limitaciones ya corregidas y la variabilidad de la aceptación; se actualiza la plantilla de informe final con registry, ledger, caché y tasas; se añaden las decisiones pendientes sobre las opciones del "plan maestro". **Validación con dos partidas reales** del `blancas.pgn` actual (sha `c9c7935a8da6e4e77756468dc6766732271f2f9af7ecb3cfda6e3279237797fd`): GameId `1a063924aee74779b5f6543e1a72bcaa` → **22 PINs nuevos**, 12 rechazadas, **64,7%** de aceptación; GameId `670027d107774e399ff29ff338adcafb` → **78 PINs nuevos**, 2 rechazadas, **97,5%**; acumulado **100 PINs nuevos sobre 114 candidatas, 87,7%**. Tercera partida (`231ab20505174c6d9658c56d6c40eafd`) **sin aplicar**. Estado real del libro verificado al escribir este documento: sha256 **`241b2d7f477a33c0d87e33fe7c8a2f5f3bead16a4ee0ecd695695dffbd1b785c`**, **2.590.651 B**, **5.436 PINs**, 68.778 grupos, 82.786 registros, 73 grupos PIN compartidos. **Discrepancias verificadas** documentadas en §3.2: nombre real de la clave de caché y `write_report()` no acumulativo. Las sesiones de motor de `pin_batch.py` activan `Experience Readonly=true` y no emiten `go` (§1 regla 8). Backup previo conservado: `PROCEDIMIENTO_ESTAMPADO_PGN.md.bak_20261220_192730` (sha `729ef4341f4f1d3b7d78e7ca331266a7f3ac90565e45d9ba1a662a302ccd0abb`).

### Historial previo (resumen)

- **2026-12-18 (lote engine_room):** regla de terminación en Fase 0; evaluaciones de comentarios solo informativas; N de aperturas pendiente; skip-list persistente con ruta y formato; backup en `MYTHOS_SPHERE` con nombre fijo y sha verificado; escritura en el libro real; tiempos medidos (búsqueda 431,8 s / 84 jugadas, escritura 173,8 s / 79 jugadas); criterio de método para ≤ ~300 candidatas; cierre ampliado de Fase 3; plantillas de vista previa e informe final.
- **2026-12-18 (retoques):** aclaración de que las 183 candidatas de referencia incluían las 99 jugadas de la partida excluida `d321cf65…` y que las estampadas fueron 79 de la otra partida; validez de la skip-list (entradas `eval<0` y `sin_score` se revisan o invalidan si cambian red o motor; los mates se mantienen); recomendación de conservar copias del libro fuera del sphere.
- **2026-12-18 (PIN #1):** cambio de Natural a PIN #1 (`exp_addmove <jugada> <cp> 25 1`); las posiciones con PIN existente no se saltan, se comparte grupo #1 y el motor reparte por igual; snapshot de PINs antes y verificación después. Nota histórica: las 79 jugadas del lote engine_room quedaron en Natural y no son PIN.
- **2026-12-19 (lote blancas.pgn):** estampado de las partidas 0 y 1 con PIN #1; partida 0 correcta (74 PINs nuevos); partida 1 falló el read-back del motor `49/55` por duplicados de clave con FEN distinta; el libro quedó en 652 PINs y **no se restauró**. El Viewer se corrigió después (dedupe por clave + jugada, read-back por pares únicos) y se verificó sobre copias.
