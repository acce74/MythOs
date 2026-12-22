# MYTHOS — Bitacora V5 (base de conocimiento operativa) — Version condensada

> **Reescrita el 16-nov-2026 por orden del dueno:** condensar la bitacora y
> actualizarla contra el codigo, dejando constancia de los commits
> integrados de Stockfish (**seccion obligatoria, ver 2**).
>
> Fuente de verdad: revision a profundidad de `experience.cpp` (7.323 lineas)
> y de todos los puntos de integracion en `search.cpp`, `engine.cpp` y
> `uci.cpp`, cerrada el 15-nov-2026. Lo que es inferencia se marca
> `[INFERIDO]`; todo lo demas esta medido sobre el arbol o sobre binarios
> del dueno. Los comentarios obsoletos detectados en esa revision se
> corrigieron el 16-nov-2026 (solo comentarios, NFC, sin compilar).
>
> El historial completo (1.951 lineas, 388.261 B) vive en `walkthrough.md.bak`,
> verificado **byte-identico** al original con `cmp` antes de esta reescritura.
> Esta version condensa solo lo VIGENTE; lo marcado SUPERADO queda como
> historia en el `.bak` (ese `.bak` NO esta en este arbol, ver 4.4).
>
> **Ampliacion el 16-nov-2026 (noche):** sobre esa revision se hicieron tres
> cambios FUNCIONALES por orden del dueno — estado probado del trailer CRC
> (3.4), agrupacion del estado de sesion (3.4) y skip de escritura del sidecar
> de vetos (3.5) — mas `tests/exp_contracts.py` (3.6) y esta puesta al dia.
> Esa tanda SI se compilo y se midio: bench 1.328.961, perft
> 4.865.609/4.085.603, y se desplego en `MYTHOS_SPHERE` (5, 1).
>
> **Puesta al dia el 14-dic-2026:** se refrescan 1, 2, 3.6 y 3.9 contra el
> arbol y el registro de 5 (ancla 2.027.863, red `nn-f12a5c2e781c`, contratos
> 30/30, lineas de codigo sustituidas por nombres de simbolo).

## Indice

1. Estado actual
2. Constancia de commits integrados de Stockfish (obligatoria)
3. Subsistema Experience verificado contra codigo
4. Recetas operacionales
5. Registro de cifras vigentes (condensado)
6. Limites declarados

Cortes por `---`.

---

## 1. Estado actual (binario verificado 22-dic-2026; fuente al 21-dic-2026 con red `nn-c4ea7c94357a`)

El binario no se versiona y lo regenera solo el dueno con la receta de la
seccion 4. El binario vigente se verifico el 22-dic-2026 (sha256 `63f94dc9b5fda410...`);
los `.o` y el `.exe` de `src/` no se versionan y se limpian con `make clean`.

| Concepto | Valor | Detalle |
|---|---|---|
| Fuente del motor | fuente al 21-dic (sync upstream 21-dic), COMPILADA 22-dic | lotes upstream 12-dic (14/14), 13-dic (10/10), 18-dic (14/14), 19-dic (5/5), 20-dic (8/8) y 21-dic (3/3) integrados; el 18-dic es 13 NFC + `7021e3fc` funcional, los 13 commits del 19/20-dic son NFC upstream y el 21-dic tiene 1 funcional (`468ae11e40`, Bench upstream 2363272) + 2 NFC; compilado por el dueno el 22-dic 01:50:35 con clang++ 23.1.7 MinGW64, arquitectura `x86-64-avx2` (incluye red `nn-c4ea7c94357a` del commit `f8cf6c0d`); detalle en 5 |
| Red embebida | **`nn-c4ea7c94357a`** (21-dic, commit `f8cf6c0d` de JackYBT, red C4 fine-tune, Bench upstream 2.506.435) | no versionada: `make build` la descarga via `scripts/net.sh` leyendo `evaluate.h`; ya descargada y validada en `src/` (138.360.528 B, sha `c4ea7c94357a467...`); `kDefaultNet` de `native/common/book.cpp` actualizado a juego (`native_net_identity` 30/30); el binario vigente del 22-dic 01:50 YA lleva embebida `nn-c4ea7c94357a` (1 ocurrencia del string en el `.exe`, 0 de `nn-f12a5c2e781c`); FNV-1a 64 `0x82156ad4c2eca6e6`; el libro sirve cross-net por politica `serve` (exp_integration `net_serve_across_nets` OK) |
| Bench vigente | **2.237.054** (binario 22-dic, `Experience Enabled=false`) | medido 22-dic sobre `63f94dc9...`: dos ejecuciones identicas con Experience desactivada (-220.673 / -8,98% vs el ancla 2.457.727 del binario 21-dic, ambos en CWD esteril; el cambio lo mueve la red nueva `nn-c4ea7c94357a` del commit `f8cf6c0d` sobre el tuning propio de MYTHOS; el bench mide nodos hasta profundidad fija, no fuerza, y la red nueva reordena podas). Upstream puro salio de 2.253.975 a 2.363.272 (+109.297 / +4,85%) en el lote 21-dic y a 2.506.435 con la red C4. Como siempre, con `Experience Enabled=true` (defecto) el bench NO es estable porque la intervencion del libro depende del tiempo; solo sirve de ancla la medida con Experience off. El 2.457.727 (21-dic), 2.267.846 (20-dic), 2.027.863 (14-dic), 2.469.520 (12-dic) y 1.328.961 (16-nov) quedan SUPERADOS |
| Perft | **4.865.609** startpos / **4.085.603** kiwipete | nunca se han movido |
| Zobrist | `8F8F01D4562F59FB` startpos / `BA0586148EFA180B` kiwipete | cambiado por `54a85ce8` (14-nov); claves viejas obsoletas; ver 2.4 |
| Libro de experiencia | produccion (estado medido 22-dic 01:52, tras el lote de estampado 20-dic): **2.909.543 B, 92.936 movimientos / 77.290 posiciones, 8.495 PINs**, sha `8e4b2325aac09fb87ac711fb10af476431fc9a835fab23e8bfeacb9d303a1790` | sidecar `.errors` 89 B sha `76422eb51604aba6a0bab91a0b6fc34e49a16b84b70e39498fe798244b9616f4`; `Mythos.exp.evidence` 59 B sha `28e2910871e28c524b405cde141923c8a68861867b207c40f387f57d8c669bd7`; `uci` carga limpio (0 duplicados, 0 fragmentacion, `invariant=OK`, `contract_violations=0`); la verificacion del binario del 22-dic se hizo sobre COPIA en CWD esteril y NO escribio el libro de produccion (mismo sha antes/despues) |
| Capas del modelo | A (swing), B (verdictos), C (compuerta del libro) | la **Capa D (dream/MoE/PER) esta RETIRADA desde el 19-oct-2026**: verificada ausente en codigo |
| Visor (20-dic) | `Mythos_viewer.exe` 4.250.753 B, sha256 `f99528e76c77999cb816aaad31e3cdd1be177622ceb4ce2ddd8b49a3c3f45332`; monitor 1.791.488 B, sha256 `0c7f4c5048fa85167aa80db7e46f7296a99b7d810d65cb539f9edf26326976cc` | Viewer corregido el 20-dic (regla 8: `Experience Readonly` en la busqueda de evaluacion) y desplegado en `MYTHOS_SPHERE`; el monitor sigue siendo el del 09-dic; `kDefaultNet` ya en `nn-c4ea7c94357a.nnue` |
| Binario de trabajo (22-dic 01:50) | 140.373.504 B, sha256 `63f94dc9b5fda410fa1793c764fd7c8e58579cf266098b3ad603fd26849f064e`, en `MYTHOS_SPHERE` | compilado 01:50:35 con clang++ 23.1.7 MinGW64 `x86-64-avx2` con red `nn-c4ea7c94357a` (FNV `0x82156ad4c2eca6e6`); `uci` carga red y libro con `invariant=OK`, `contract_violations=0`, 0 dup/0 frag; bench **2.237.054** con Experience off (x2 determinista); perft **4.865.609 / 4.085.603** OK; exp_integration **4/4** (incluye `net_serve_across_nets`); contracts **30/30**. `BUILD/` tiene el mismo binario (ya no conserva el del 20-dic) |
| Binario anterior (21-dic 18:04) | 140.376.576 B, sha256 `c8b07dc47caaa84b2493efabceacc8cfc8e76770db3c4220d5fd362e38f53fb2`, en `MYTHOS_SPHERE` | compilado 18:04:04 con clang++ 23.1.7 MinGW64 `x86-64-avx2`; `uci` carga red y libro con `invariant=OK`, `contract_violations=0`; bench **2.457.727** con Experience off (x2 determinista); perft **4.865.609 / 4.085.603** OK; exp_integration **4/4**; contracts **30/30**. red anterior `nn-f12a5c2e781c`; bench **2.457.727** con Experience off |
| Binario anterior (20-dic 16:40) | 140.374.016 B, sha256 `08ed8360ea1617a72bc8ddaefd9a64d417259d0baeeeef5d345e5180964712ed`, byte-idéntico al de `BUILD/` | compilado 16:39:47 con clang++ 23.1.7 MinGW64 `x86-64-avx2`; `uci` carga la red y el libro y reporta `invariant=OK`, `contract_violations=0`; bench **2.267.846** con Experience off; perft/exp_integration NO probados en este binario |
| Binario anterior (14-dic 13:41) | sha256 `33aba8e1812e3b77...`, verificado tras cierre a medias del dueno | exp_integration 4/4, bench x3 **2.027.863**, perft 4.865.609, contracts 30/30; libro 43.316 pos / 52.618 rec |
| Binario anterior (13-dic 11:43) | 140.377.088 B, sha256 `cdf30815db232d9b...` | exp_integration 4/4, ancla **2.027.863**, perft 4.865.609, contracts 30/30 |
| Pendientes del dueno | `games.pgn` del sphere pendiente de revisar; el lote 21-dic y la red `nn-c4ea7c94357a` ya estan compilados y verificados (bench re-anclado en 2.237.054, perft y exp_integration medidos en este binario) | solo el dueno compila |

---

## 2. Constancia de commits integrados de Stockfish (SECCION OBLIGATORIA)

### 2.1 Procedencia del fork

Mythos parte de `hpoiters/Stockfish19plus`, tag `v19plus-2026-09-25`
(commit `d7ad8dc2`), que a su vez parte del tag oficial `sf_19` de
`official-stockfish/Stockfish`. La disciplina de sync es **tres vias**:
(1) la rama local del dueno, (2) `master` de `official-stockfish/Stockfish`,
(3) el arbol de Mythos. Cada tanda se integra con **delta de tres vias**, se
registra aqui por commits, se clasifica en **funcional** (mueve el bench) o
**NFC** (bench neutral), y se re-ancla el bench cuando corresponde.

### 2.2 Registro por tandas

| Fecha | Commits | Clasificacion | Bench resultante |
|---|---|---|---|
| 10-oct | `885813b`, `2d54ef3` (funcionales); `04e0819`, `a43f368`, `186d6a4`, `dcf1cd5` (NFC) | 6 commits | 1.629.329 (pre-10-oct, obsoleto) |
| 17-oct | `e08dfa80`, `6a9ec5c3`, `b877fbde`, `effdc3fd` | 4 puertos de SF19, bench neutrales | sin cambio |
| 24-oct | `8875da57`, `6706f98a`, `dbe600b7`, `a1e94f95`, `17a0e664`, `ed2f9bdc`, `7316ef4e`, `f5940894`, `4265c149`, `90fbc48c`, `e46d2249` | 11 commits NFC | **2.808.447** |
| 25-oct | `72d52bb`, `23df829`, `7347cc2` (optimism), `ff3a6c5` (claves TT de 21 bits), `20eab0b` | 2 funcionales por diseno | **2.341.233** (con Contempt 0; sin el: 2.359.280) |
| 06-nov | `92c6666`, `81a0294`, `6564679`, `3d5369e`, `4d829bf`, `af63a84`, `3bed74c`, `054b0da`, `7cdd5e8` | 9 commits; delta sobre base `ff7cee4`; 2 conflictos resueltos (`bitboard.h`, `search.cpp`) | **1.433.454** (ancla SFNNv19) |
| 08-nov | `8901c6366d87` (PR #7263, mstembera) | port aislado, no esta en master (padre `7cdd5e89`); `nnue_accumulator.cpp`, NFC | sin cambio |
| 09-nov | `428d7c76`, `26647279` (SFNNv20 + red `nn-18cd32e11a9c`, PR #7296), `01736670` (revert de rootNode), `7feac571` (UNROLLED_FOR), `43e01e07` | rebase con force-push; delta `7cdd5e89..43e01e07` | **1.433.454** |
| 10-nov | `ce219b0b` (PR #7299), `def601cc` (red `nn-68752b755c93`, PR #7301) | delta `43e01e07..def601cc` | **1.785.842** (medido 2 veces, CWD virgen) |
| 14-nov | `9d24e938`, `54a85ce8` (Zobrist constexpr, FUNCIONAL), `e7ab6d44` (FUNCIONAL), `348c5ed7`, `1e7e6bde` | delta `def601cc..1e7e6bde` | **1.442.545** (medido 2 veces; -19,2% vs 1.785.842) |
| 15-nov | `c1bca289` (PR #7310, punteros de historial en MovePicker, cherry-pick), `6572ff80` (PR #7315, movegen), `5d03b6e5` (red `nn-bddd9d57eb87`, PR #7317) | delta `1e7e6bde..5d03b6e5` | **1.328.961** (16-nov, compilado y desplegado) |
| 12-dic | lote 12-dic: 14/14 integrados (7 de codigo + 7 CI; detalle en 5) | mixto; nuevo binario 12-dic | **2.469.520** |
| 13-dic | lote 13-dic: 10/10 integrados (2 tardios `84eda06414`, `c256bd0873`; detalle en 5) | funcionales (red `nn-f12a5c2e781c` + fix staticEval) + NFC | **2.027.863** (ancla vigente) |
| 18-dic | lote 18-dic: 14/14 integrados (13 NFC + `7021e3fc` funcional; detalle en 5) | base `84eda064` -> `84420a41`; solo `7021e3fc` funcional | pendiente de compilar; upstream Bench 2253975 |
| 19-dic | lote 19-dic: 5/5 integrados (detalle en 5) | base `84420a41` -> `a7af0dc9`; 5 NFC upstream (`fc004657`, `4931c71d`, `5ba75d65a`, `fe7fd5b1`, `a7af0dc9`) | upstream Bench 2253975; ancla MYTHOS 2.267.846 (Experience off, 20-dic) |
| 20-dic | lote 20-dic: 8/8 integrados (detalle en 5) | base `a7af0dc9` -> `10aa82cd`; 8 NFC upstream (`7e90d708`, `d3d96775`, `1dcf318b`, `b1663e8c`, `6b78dea3`, `3ce968fa`, `83a8f8c6`, `10aa82cd`) | upstream Bench 2253975; ancla MYTHOS 2.267.846 (Experience off, 20-dic) |
| 21-dic | lote 21-dic: 3/3 integrados (detalle en 5) | base `10aa82cd` -> `358d194869`; 1 funcional (`468ae11e40`) + 2 NFC (`7323f328d1`, `358d194869`) | upstream Bench 2363272; ancla MYTHOS **2.457.727** (Experience off, binario 21-dic 18:04) |
| 21-dic | red `nn-c4ea7c94357a`: 1/1 commit integrado (detalle en 5) | `f8cf6c0d` (JackYBT, sobre `a7af0dc9`, PR nettest #700 receta C4 fine-tune) | **FUNCIONAL** (cambia la red embebida); upstream Bench 2506435; ancla MYTHOS **2.237.054** (Experience off, binario 22-dic 01:50) |

La consulta del 13-dic conto 8 commits; el 14-dic se corrigio a **10/10**
(los 2 ultimos entraron tras las 17:43).

El lote del 18-dic se reviso el 19-dic: la primera pasada del 18-dic solo habia dejado comentarios y `shm_unix.h` roto. Se completo con delta de tres vias real (14/14) y queda pendiente de compilar por el dueno.

### 2.3 Cadena de anclas de bench

1.629.329 (pre-10-oct, obsoleto)
-> 2.808.447 (24-oct)
-> 2.359.280 -> **2.341.233** (25-oct, con Contempt 0)
-> **1.433.454** (06/08/09-nov, SFNNv19)
-> **1.785.842** (10-nov, red `nn-68752b755c93`)
-> **1.442.545** (14-nov, misma red; el salto lo explica `e7ab6d44` [INFERIDO: atribucion por eliminacion, el resto del delta es NFC o zobrist])
-> **1.328.961** (16-nov, red `nn-bddd9d57eb87`)
-> **1.336.179** (20-nov, bit-stm: +0,54% nodos)
-> **2.469.520** (12-dic)
-> **2.027.863** (13-dic, red `nn-f12a5c2e781c` + fix staticEval; vigente en el binario 14-dic)
-> **2.267.846** (20-dic, binario `08ed8360...`, Experience off; lotes 18/19/20-dic ya compilados)
-> **2.457.727** (21-dic, binario `c8b07dc4...`, Experience off; unico funcional `468ae11e40`, upstream Bench 2363272)
-> **2.237.054** (22-dic, binario `63f94dc9...`, Experience off; red `nn-c4ea7c94357a` del commit `f8cf6c0d`, upstream Bench 2506435)

El bench no mide fuerza: es la **huella de la busqueda**, y por eso cambia
cuando cambia el motor. Perft: 4.865.609 / 4.085.603, nunca se ha movido.

### 2.4 El cambio de Zobrist del 14-nov (medido)

`54a85ce8` hace constexpr la generacion de claves Zobrist. Conflicto en
`position.cpp`. Orden textual del dueno: "no importa que invalide el libro
de experiencia, comienzo de cero otra vez" -> se integro **el upstream
entero**.

- Claves nuevas (medidas): startpos `8F8F01D4562F59FB`, kiwipete `BA0586148EFA180B`.
- Claves viejas (obsoletas): startpos `B4D30CD15A43432D`, kiwipete `81598B11829602DD`.
- Consecuencia: un libro anterior a ese cambio y su `.errors` quedan
  **inalcanzables**, no corruptos (el CRC sigue siendo valido).
- Verificacion numerica: cuckoo=3668, cancellations=0.

### 2.5 Redes (cadena completa)

`nn-c9e480e92425` (SFNNv18) -> `nn-18cd32e11a9c` (SFNNv20, 09-nov) ->
`nn-68752b755c93` (10-nov) -> `nn-bddd9d57eb87` (15-nov, compilada el 16-nov)
-> `nn-6abd563d6cfa` (09-dic) -> `nn-f12a5c2e781c` (13-dic) -> **`nn-c4ea7c94357a`** (21-dic, commit `f8cf6c0d` de JackYBT, receta C4 fine-tune, red vigente en fuente y compilada en el binario 22-dic 01:50).
Las redes intermedias `684d` y `cffaa` citadas el 08-dic quedan en el registro
de 5.

La red **no se versiona**: el build la descarga via `scripts/net.sh` (lee
`evaluate.h`) y queda embebida en el binario. La huella del libro
(`netFingerprint`) es `fnv1a64` del **nombre** del fichero de red, nunca del
sello de compilacion.

### 2.6 Notas de procedencia cruzada (medido)

`AUTHORS` contiene a `Michael Stembera (mstembera)` (linea 191) y a
`Robert Hanson (rjhanson)` (linea 240), consistente con los PR #7263 y
#7310 integrados el 08-nov y el 15-nov.

---

## 3. Subsistema Experience verificado contra codigo

Primera revision cerrada el 15-nov-2026 sobre `experience.cpp` (7.323 lineas)
y los puntos de integracion de `search.cpp`, `engine.cpp`, `uci.cpp`.
Segunda pasada el 16-nov-2026 (7.526 lineas) que anadio los tres cambios
funcionales de 3.4/3.5 y el arnes `tests/exp_contracts.py` de 3.6.
Tercera pasada el 14-dic-2026 (7.535 lineas; puntos de integracion en 3.9 con
nombres de simbolo en vez de numeros de linea).
`ucioption.cpp` no tiene ninguna referencia a experience (verificado).

### 3.1 Formato de libro V5

- Firma: `"Mythos Experience version 5"` (27 B).
- Cabecera (24 B): version u16, featureFlags u16, recordSize u16,
  netFingerprint u64 = `fnv1a64(EvalFileDefaultName)`, reserved[6],
  headerCrc32 sobre los primeros 20 B.
- Grupo (12 B): key u64 + numMoves u16 + magic `0xCD5E`.
- Registro de jugada: 18 B.
- CRC32 por grupo; CRC32 de fichero completo al final (solo en saves
  completos; los appends lo retiran via `remove_valid_crc` ->
  **H-V5-1: nunca confiar en `_fileHasCRC` cacheado**). El trailer se gestiona
  con `TrailerState` desde el 16-nov (ver 3.4); el formato no cambia.
- Sidecars: `<libro>.errors` (firma `"Mythos Experience errors version 1"`,
  filas `hexkey hexmove failures depth`) y `<libro>.evidence` (procedencia
  de la densificacion para vetos: kind 1=mate, 2=tactico).
- Lock consultivo del SO: `_locking`/`_LK_NBLCK` de todo el tramo en Windows,
  `fcntl` en POSIX; fallback `%TEMP%\mythos-exp-<fnv1a64>.lock`.

### 3.2 Capas A, B y C (y la D retirada)

| Capa | Que hace | Constantes clave |
|---|---|---|
| A (swing) | TD de swing >= `TdThreshold` = 150 (crudo) | la escalera se retiro el 26-oct (rama `quitar-importacion-pgn`) |
| B (verdictos) | veredicto en `reset_game`, media incremental ponderada: prior = min(count,16), evidencia = 1 + min(depth,40)/10 | refuerzo conserva el maximo; drift cap 60 NO se aplica a Loss explicito; halving de count (opcion 1 = solo Loss explicito); quorum de veto 2; decaimiento 10 partidas; Veto Book Redirect opt-in (false); Win/LossThreshold +/-400 crudo; TrailGamma 0.98; DrawBlownLeadPenalty -120; DrawSavedGameReward +120; Soft Verdict Floor 60 |
| C (compuerta del libro) | un solo predicado `layerC_accepts`, evaluado de lo mas barato a lo mas caro: `g_netDegrade` -> `is_ok` -> suelo -100 -> prohibidas -> legalidad -> margen blanco solo-para-libro | margen: rechaza si `entryCp < -whiteMarginCp`; default 20 (opcion `Experience Book White Margin`) |
| D | **RETIRADA el 19-oct-2026** | dream / nudge_entry / MoE / PER: verificada AUSENTE en codigo |

### 3.3 Densificacion (offline, al cerrar partida, hilo UCI)

- N1 probador de mate: solo jugadas de jaque, 2 pasadas en orden inverso,
  profundidades 4/6, deben coincidir +/-2 plies.
- N2 qsearch de capturas/promociones: profundidad 4, tope de alternativas 8,
  residual >= `DensifyTacticalError` = 312.
- N3: no existe.
- Limites: `DensifyMateMagnitude` 2400, `DensifyMaxNodes` 64,
  `DensifyTimeBudgetMs` 80, `DensifyNodeBudget` 150000 (limitador primario
  determinista).
- La Capa A se aplica como add-on con factor 0.3/0.5.

### 3.4 Persistencia y endurecimiento

- `persistable()` = depth >= MinDepthSave(14) && value >= BookSafetyFloor(-100)
  && !is_decisive -> el MISMO predicado en ambas vias de escritura (T2).
- `_poisoned`: una carga fallida bloquea las escrituras.
- `_noDestructiveRewrite` (H-6/H-9): si la memoria no cubre el fichero, se
  prohiben las reescrituras completas; los appends siguen funcionando.
- `_readOnlySession` (contrato 4.1): lock de alcance de sesion tomado en la
  carga; una sesion de solo lectura **nunca escribe, ni en quit**.
- Save atomico: ruta `.tmp` exclusiva con nonce (`_O_EXCL`) -> `_save` ->
  `fsync_file` -> compuerta de cambio de contenido (FileFingerprint) ->
  `rotate_book_copies` -> `replace_file_atomic` (B1: MoveFileExW
  REPLACE_EXISTING|WRITE_THROUGH, reintentos 25 ms con doblado, frontera 5,
  final 8).
- Estado del trailer CRC (16-nov): `TrailerState` {Unknown, Absent, Present}.
  El append ya no re-escanea el libro entero con `remove_valid_crc()`: si la
  sesion tiene el lock de escritura (4.1) y el estado esta probado, `Present`
  trunca exactamente `CRCLength` bytes y `Absent` no toca nada. Solo se paga el
  rescan verificado con carga ambigua (CRC mismatch) o escritor sin lock. El
  full save deja `Present`; un fallo de replace restaura el estado previo
  (y su tamano). Antes de truncar se comprueba el tamano esperado con un
  `file_size_matches` (fstat, no lectura): si el fichero cambio fuera del
  lock, se cae al rescan verificado. H-V5-1 intacto: nunca se decide por el
  flag cacheado.
- Estado de fichero agrupado (3.2, completado el 16-nov): `_poisoned`,
  `_readOnlySession`, `_readOnlySaveLogged`, `_sessionLockPaths`,
  `_fileHasCRC`, `trailer`, `_noDestructiveRewrite*` y `_crossNetBook` viven en
  el struct `_file` con alias de referencia (sin cambio de call sites).
- Bytes canonicos (W3): claves ordenadas + registros ordenados por
  `move.raw()`.
- Limites: `countScale` si maxCount > 4096, MaxEntriesPerKey 256 (tope de
  libro hostil), MaxExperienceFileBytes 2 GB, MaxExperienceEntryCount 50 M,
  MaxPendingMoves 256 (append autosave), MaxDirtyMoves 2048 (full autosave),
  WriteBufferSize 1024 debug / 16 MB release.
- H-11: un solo `.tmp` conservado por sesion.
- `ensure_purge_backup` (24-oct): la purga de registros clavados bajo el
  suelo toma UNA copia verificada via `MythosBackup::backup_book` por sesion
  (`g_pinned_purged`).

### 3.5 Subsistema de vetos

- `ForbiddenRecord` {failures u32, depth u16, age u8, touched bool}.
- `VetoLoadStatus` {Missing, IoError, BadSignature, PartialParse, EmptyValid,
  Loaded, NotAttempted} -> clasificacion F-01.
- H-10: las filas con failures==0 se conservan (fix de round-trip).
- `vetoWritesFrozen` cuando el sidecar es ilegible y `Experience Require
  Sidecar` esta activo (default true).
- Snapshots (`forbiddenSnapshot` + `forbiddenKeysSnapshot`) para el gate
  por-nodo en el camino caliente de NPS (`position_has_forbidden`).
- Skip de escritura del sidecar (16-nov): `vetoSidecarSynced`/`vetoSidecarDirty`
  evitan reescribir `<libro>.errors` cuando el contenido serializado no cambio.
  Antes se reescribia en CADA frontera UCI aunque nada hubiera cambiado: un
  temp + `fsync` + replace medido en ~9 ms, o sea ~450 ms por `bench` (51
  posiciones, 33% del NPS reportado) y un fsync por jugada en partida. La
  primera frontera de la sesion sigue escribiendo (semantica de existencia
  intacta); un replace fallido deja `sidecarPending` y fuerza el reintento.
- `decay_forbidden_locked` corre por partida completada.

### 3.6 Maquina de fases y contratos

- `ExperiencePhase` {Idle, Searching, Learning, Saving}; `PhaseScope`;
  `g_searching`.
- `g_uciThread` se captura en la inicializacion estatica (NO lazy: bug de
  auto-nominacion del worker).
- `exp_check_phase` / `exp_check_thread` siempre activos en release
  (contadores P1-1.2 `g_contract_violations_phase/thread`).
- Contrato de `save_locked`: quien llama tiene `experienceMutex` Y el loader
  drenado (nunca espera; assert en `save_locked_impl`).
- Estados derivados (17-nov-2026): dos pares de booleanos que habia que mover a
  mano se sustituyen por **un solo estado** cuyo valor extra ES el aviso.
  `VetoPolicy {Writable, Frozen, FrozenNotified}` (antes el par
  congelado/avisado) y `RewriteMode {Allowed, AppendOnly, AppendOnlyNotified}`
  (antes el par de reescritura, con 11 asignaciones a mano en cuatro funciones).
  `veto_writes_frozen()` se deriva del unico atomico y el aviso es la
  transicion, no un flag aparte: ya no se puede representar "congelado pero sin
  avisar" ni "avisado sin congelar".
- Herramientas nativas (`src/native`): **no envian `merge`** (su `show_merged`
  es mezclar filas de disco con las del motor en pantalla, no el comando), asi
  que retirarlo no las rompe. Deriva corregida (17-nov-2026):
  `native/common/book.cpp` estampaba `nn-68752b755c93.nnue` mientras el motor
  embebia `nn-bddd9d57eb87.nnue`: todo libro construido con ese codec llevaba
  una identidad de red falsa. Ahora `kDefaultNet` y `EvalFileDefaultName`
  coinciden en `nn-f12a5c2e781c.nnue` (13-dic) y lo fija `native_net_identity`.
- Invariantes de codigo fijados por `tests/exp_contracts.py` (**30 checks**
  estaticos, sin binario; 09-dic: `net_policy_serve` y
  `historial_doc_sections` anadidos, `net_book_split` retirado con el retroceso
  del mismo dia): hv51_trailer, trailer_state_machine, persistable_single,
  readonly_contract, veto_snapshot, veto_invariant, funnel_sums, atomic_save,
  content_gate, lock_fallback, net_fingerprint, veto_load_status,
  phase_contract, veto_sidecar_skip, densify_budget, veto_book_redirect,
  documented_option_table, read_epoch, read_session_no_lock_in_search,
  epoch_writer_nonblocking, concurrency_doc, deferred_boundaries,
  setoption_no_deadlock, derived_states, no_merge_command, native_net_identity,
  evidence_outside_lock, durable_replace, net_policy_serve,
  historial_doc_sections
  (falla si opciones, visibilidad o defaults de la tabla se desincronizan de
  `engine.cpp`, si alguien quita el epoch de lectura o lo vuelve bloqueante, si
  el lector por nodo vuelve a tomar `experienceMutex`, si un escritor del epoch
  vuelve a esperar, si 3.6.2 deja de explicar el modelo, o si una frontera
  vuelve a perder un cambio de libro o un veredicto, si `setoption` vuelve a
  esperar a una busqueda sin limite, si reaparece un segundo booleano
  codificando el mismo hecho que un estado, si la evidencia se escribe dentro
  del cerrojo, si el replace deja de ser durable, si la politica `serve` deja
  de ser el default o si falta un titulo de `docs/registro-historial.md`).
  El stress de deadlock es conductual y vive fuera del arbol.

#### 3.6.0 Fronteras que no pierden trabajo (16-nov-2026)

Tres perdidas silenciosas, medidas con el banco de fuzzing y con el binario
desplegado, y su arreglo:

- **`quit` con la busqueda sin desenrollar**. El token `quit` llama a
  `engine.stop()`, no a un join; el epilogo aplicaba `reset_game()` y el epoch
  lo rechazaba: la ultima partida del lote se perdia. Medido: `epoch_refusals=1`,
  `phase=Searching`. Ahora el epilogo hace `engine.wait_for_search_finished()`
  antes (ya esta parando, asi que es acotado). Medido despues: `epoch_refusals=0`,
  `phase=Idle searching=0`, `saved on quit`.
- **`ucinewgame` en la cola del post-search**. Una GUI lo envia al recibir
  `bestmove`, dentro de la cola de Learning. Aqui NO se puede esperar (el
  buscador solo para cuando este mismo hilo lee `stop`: esperar seria
  deadlock, comprobado). El reset se **aparca** (`g_resetPending`) y se aplica
  en la siguiente frontera (`init_pending()`, llamada desde
  `ensure_exp_initialized`), antes de que exista rastro de la partida nueva.
- **`setoption name Experience File` diferido**. `init()` no puede cambiar el
  libro con una busqueda en curso; antes lo tiraba en silencio. Ahora lo anota
  (`g_initPending`), avisa al operador con una linea no filtrada por
  `Experience Verbose`, y lo aplica en la siguiente frontera.

**`setoption` durante una busqueda** (preexistente, tambien en el binario
desplegado y arreglado en la misma tanda): `UCIEngine::setoption()` empezaba
con `engine.wait_for_search_finished()`, y el hilo UCI es el unico que puede
leer el `stop` que falta, asi que cualquier `setoption` con busqueda activa
colgaba el motor (reproducido: `go infinite` + `setoption` + `stop` -> sin
`bestmove` ni `readyok`; igual con `Clear Hash` o `UCI_ShowWDL`, luego era el
camino generico y no Experience). Ahora la espera es **acotada a 300 ms**
(`Thread::wait_for_search_finished_for`, `ThreadPool::..._for`,
`Engine::..._for`):

- una GUI que manda `setoption` justo despues de `stop` (caso legitimo) entra
  dentro del plazo y la opcion se aplica como siempre;
- una busqueda de verdad en marcha recibe
  `info string setoption ignored: a search is running (send 'stop' before
  changing options)` y el motor sigue vivo, listo para el `stop`.

Medido: `go infinite` + `setoption` + `stop` -> `bestmove` en 1,6 s (antes:
cuelgue permanente); `stop` + `setoption` -> aplicado sin aviso. `ucinewgame`
en plena busqueda sigue siendo fuera de contrato y no se espera (seria el
mismo deadlock): su reset se aparca (3.6.0).

#### 3.6.1 Epoch de lectura (16-nov-2026)

El codigo leia los mapas del libro **sin** `experienceMutex` durante la
busqueda, apoyado solo en la promesa escrita "ningun escritor corre mientras
se busca". Eso convertia cualquier bypass en una carrera silenciosa. Ahora la
promesa es un lock, y sin anadirle al buscador ninguna arista bloqueante:

- `Experience::BookReadEpoch` (en `experience.h`) toma
  `book_epoch()` **compartido** durante todo el recorrido del arbol en
  `Search::Worker::start_searching()` (variable local del camino del hilo
  principal), y se cierra con `close()` despues de
  `threads.wait_for_search_finished()` y antes de la fase Learning (que escribe
  sobre los mismos mapas en ese mismo hilo). Quien
  lee y quien escribe, con el coste de cada camino: **3.6.2**.
- Los escritores globales que mutan los mapas (`learn_step`,
  `add_pv_experience`, `add_multipv_experience`, `reset_game`, `inject_move`)
  y `_load` toman la mitad **exclusiva con `try_lock`** y, si fallan, **abortan
  la mutacion** y suman `g_epoch_refusals` (telemetria `epoch_refusals=`).
  Nunca esperan: un escritor de frontera no puede colgar un ponder ni una
  busqueda infinita, y la busqueda no puede ver un cambio a medias.
- Orden de cerrojo unico: `experienceMutex` -> `book_epoch`. Como los
  escritores no esperan el epoch, `note_book_choice()` (que corre dentro del
  epoch y toma `experienceMutex`) no puede cerrar un ciclo.
- `Experience Book Zero Nodes` conserva su ruta instantanea y su
  `note_book_choice()`; el resto de jugadas de libro siguen buscando y
  aprendiendo (22-oct).
- Fuzzing (16-nov, binario desplegado y build con los arreglos): **246 ficheros
  hostiles** (vacios, truncados al 1/5/10/25/50/75/90/99 %, cabecera corrupta,
  140 con 1-8 bytes volteados, cola con basura, contadores a 0xFF, aleatorios,
  sidecar hostil) -> **0 caidas, 0 cuelgues**. El cargador valida **CRC32 por
  grupo**: descarta el grupo danado con aviso ("N group(s) failed their own
  CRC32") y compacta en el siguiente guardado completo.
- Medido (16-nov, copia esteril): bench 1.328.961 identico (nodos deterministas);
  NPS en el ruido (mediana 866.902 con el binario previo vs 876.045 con el
  epoch); 30 busquedas con `Threads=8` y `ucinewgame` en cada iteracion:
  `epoch_refusals=0`, sin cuelgues; 10 `ucinewgame` deliberadamente en mitad de
  busqueda: 9 rechazos contados, sin cuelgue ni corrupcion
  (`contract_violations_phase/thread=0`).

#### 3.6.2 Modelo de concurrencia: un escritor, N lectores (17-nov-2026)

En una linea: **se escribe una vez por jugada, en un solo hilo; se lee en todos
los hilos de busqueda a la vez**. No hay paralelismo de escritura en ningun
punto, y la lectura paralela no paga un cerrojo por nodo.

| Camino | Hilo | Cerrojo | Coste |
|---|---|---|---|
| Lectura de busqueda (`ReadSession`, uno por nodo y por hilo, en `Search::Worker::start_searching`) | cualquiera del pool | **ninguno** mientras `g_searching`; solo un `load(acquire)` de `g_searching` por nodo (constructor de `ReadSession`) | una carga de solo lectura, sin contencion |
| Eleccion de libro (`begin_read()`, en `Search::Worker::start_searching`) | hilo principal, dentro de la ventana | **ninguno**: `g_searching` ya es true, asi que `ReadSession` no toma `experienceMutex` | 1 sonda por jugada |
| Vista UCI (`exp` / `showall` -> `show_exp`) | UCI | `lock_guard(experienceMutex)` | un mutex por comando, no por nodo |
| Ventana del arbol (epoch compartido) | **solo el hilo principal**, en `Search::Worker::start_searching` | `std::shared_lock` sobre `book_epoch()`, cerrado con `close()` antes de la fase Learning | 1 acquire + 1 release por jugada |
| Escritura de aprendizaje: `learn_step`, `add_pv_experience`, `add_multipv_experience` | hilo de busqueda, fase Learning | `experienceMutex` + mitad **exclusiva** del epoch con `try_lock` | 1 `try_lock` por jugada |
| Escritores de frontera: `_load`, `inject_move`, `reset_game` | UCI / loader | igual: `try_lock`; si falla, **aborta y suma** `g_epoch_refusals` | nunca espera |
| Offline `defrag`/`clean` (`merge` retirado) | UCI, libro no en uso | `experienceMutex` | irrelevante para la busqueda |

(simbolos de `experience.cpp` salvo donde se indique `search.cpp`; los
numeros de linea se sustituyeron por nombres el 14-dic-2026.)

Por que el epoch de un solo hilo cubre a los N lectores: lo toma el hilo
principal antes de repartir trabajo y lo cierra con `close()` cuando ya paso
`threads.wait_for_search_finished()`. Entre esos dos puntos ningun trabajador
puede estar leyendo, asi que **un unico `shared_lock` protege a todo el pool**
sin que los trabajadores lo toquen.

Orden de cerrojo: `experienceMutex` -> `book_epoch`. En el hilo de busqueda el
`BookReadEpoch` va primero y `note_book_choice()` toma `experienceMutex` dentro
del epoch; como los escritores nunca esperan el epoch, no se cierra ciclo.

Lo que esta seccion NO puede decir (lo fijan `read_session_no_lock_in_search`,
`epoch_writer_nonblocking` y `concurrency_doc` en `tests/exp_contracts.py`):

1. **"los lectores no tocan ni un atomico"**: hay **un** `load(acquire)` de
   `g_searching` por nodo. Es gratis, pero existe, y es lo que decide si hay que
   tomar `experienceMutex`.
2. **"ningun lector toca cerrojo"**: cierto para los `ReadSession` de la
   busqueda y de la eleccion de libro (los dos unicos llamantes de
   `begin_read()`, ambos dentro de la ventana). `show_exp` si toma
   `experienceMutex`, y la rama `!g_searching` del constructor es **defensiva**:
   hoy ningun llamante construye un `ReadSession` fuera de una busqueda, y si
   alguno lo hiciera, tomaria el mutex (que es lo correcto, no lo barato).
3. **"el escritor espera al epoch"**: no. `book_write_epoch_begin()` es
   `try_lock()` a secas, y esperar (aunque sea acotado) es el deadlock de 3.6.0.

Medido sobre el binario desplegado (`625832382d4d30b3...`, 140.249.088 B,
17-nov 01:11), DIRECTORIOS ESTERILES y `bench 16 N 13` (mediana de 3 corridas,
rango entre parentesis), Ryzen 5 5500U 6c/12t. **Sonda de escalado, no bench
ancla**: la columna con libro no es comparable nodo a nodo ni entre corridas.

| Hilos | LIBRO VACIO (nodos / NPS) | LIBRO CARGADO, `Readonly` (nodos / NPS) |
|---|---|---|
| 1 | 1.328.961 / 901.601 (897.340-915.893) | 1.222.446-1.352.862 / 899.509 (883.908-911.421) |
| 8 | 10.480.685-11.416.378 / **4.317.843** (4.198.992-4.905.229) | 10.012.065-11.092.839 / **4.244.198** (4.082.752-4.287.248) |
| 16 | 19.083.328-20.478.345 / **4.775.703** (4.686.120-4.863.233) | 19.225.348-22.474.816 / **4.652.794** (4.430.281-4.767.822) |

Escalado 4,8x a 8 hilos y 5,3x a 16 (SMT en 6 nucleos); con el libro cargado,
4,7x y 5,2x. **No hay meseta por cerrojo en ese rango.** Por encima de 16 hilos
no hay medida, asi que no se afirma nada de 64 hilos ni de maquinas NUMA
(`numa.h` existe en el arbol, sin medir).

Dos avisos de metodo, medidos:

- **`bench` sin argumentos ignora `setoption name Threads`**: usa 1 hilo interno
y da SIEMPRE 1.328.961 nodos y ~905k NPS con Threads=1, 8 o 16 (verificado con
el binario desplegado). Para medir escalado hay que usar la forma con
argumentos, `bench 16 N 13`, y las cifras de nodos de esta tabla son las de esa
forma (a 8/16 hilos cada trabajador repite el bench, de ahi los millones).
- **El NPS de 1 hilo con el libro cargado no es reproducible nodo a nodo**
  (1,22-1,35 M): `layerC_tree_injections` varia entre corridas (113-217 a 1
  hilo, 1.543-1.963 a 16), asi que esa columna solo sirve para comparar
  escalado, nunca como ancla.

Reconciliacion del 563.529 de la medicion previa: **era un valor atipico, no un
coste de cerrojo**. Mismo numero de nodos que el ancla (1.328.961), pero ~+1,1 s
de reloj dentro de la ventana medida (2,55 s en vez de 1,45 s): a 1 hilo eso da
515.700-521.570 NPS con el MISMO trabajo. Se reprodujo dos veces y no se pudo
forzar a voluntad; no correlaciona con el libro, ni con Experience on/off, ni
con la forma del comando. Regla: el NPS de un solo `bench` puede leerse ~40%
por debajo si ~1 s de tiempo no-busqueda cae dentro de la ventana; la tabla de
escalado se reporta como mediana de >= 3 corridas (coherente con 4.2).

Sin TSan en este target (seccion 6), la correccion del modelo es por
construccion (epoch + `try_lock`) y por fuzzing, no por detector de carreras.

### 3.7 Telemetria [EXP]

- Linea grande de `report_learning_stats`: los campos se anaden SOLO al final
  (regla estable para parsers): session_readonly, save_failures, pinned_purged,
  writes_disabled, net_refreshed, epoch_refusals (16-nov: escritor rechazado por
  el epoch de lectura de 3.6.1; distinto de cero = contrato de fase violado).
  Un rechazo en las tres rutas de Learning (`learn_step`, `add_pv`,
  `add_multipv`) es **imposible por construccion** — el epoch se cierra con
  `close()` antes de esa fase — asi que si aparece, viene de un
  `ucinewgame`/`quit`/cambio de libro en vuelo, nunca de una jugada perdida
  (3.6.2).
- Linea `funnel`: bandas 101_146 / 147_250 / 251_500 / 501_1000 / 1000plus;
  sitios merge_net / load / add_pv / add_multipv; **band_sum y site_sum deben
  igualar raw_entries_below_floor** (contrato IMPRESO: se compara a ojo o por
  parser; el unico veredicto automatico OK|BROKEN es el de vetos).
- Linea `gateC`; linea de libro (probes/no_entry/rejected/served/served_pct);
  `merge_value_swallowed`, `adjust_false`, `densify`; sidecar
  entries/cumulative_failures.
- Invariante de sesion de vetos: `vetoes_fired == penalties_loss +
  inferred_losses` (OK|BROKEN).

### 3.8 Opciones (defaults exactos del codigo, `engine.cpp`)

27 opciones registradas: 25 con prefijo `Experience` + `Contempt` + `Ambition`;
6 visibles y 21 ocultas. Contadas sobre `engine.cpp` el 16-nov-2026.

| Opcion | Visible | Default | Rango | Notas |
|---|---|---|---|---|
| Experience Enabled | si | true | — | |
| Experience File | si | `binaryDirectory/Mythos.exp` | — | normalizado por `normalize_experience_path` |
| Experience Readonly | si | false | — | |
| Experience Book | OCULTA | true | — | default true desde el 29-oct |
| Experience Book Zero Nodes | si | false | — | |
| Experience Book Seed | oculta | 0 | 0..2147483647 | |
| Experience Book Eval Importance | oculta | 5 | 0..10 | |
| Experience Book Min Depth | si | **20** | MinDepth..64 | default 20 (regla del dueno 10-nov: el minimo a aprender es profundidad 20) |
| Experience Book White Margin | oculta | **20** | 0..50 | jugabilidad medida 47,0% -> 72,6% |
| Experience Book Max Moves | si | 50 | 1..100 | |
| Experience Opening Protection Moves | oculta | 8 | 0..50 | |
| Experience Infer Verdicts | oculta | true | — | |
| Experience Learn From Fen | oculta | false | — | Fase 1.5 |
| Experience AutoClean | oculta | true | — | |
| AutoClean Threshold | oculta | 10 | 1..50 | |
| Experience Require Sidecar | oculta | true | — | congela escrituras de veto si el sidecar es ilegible |
| Experience Net Mismatch Policy | oculta | "serve" | serve/log/strict/degrade (09-dic: serve es el nuevo default — el libro UNICO serve todas sus entradas con cualquier sello de red, reglas de fusion clasicas, sin marcado crossNet; el save siguiente re-sella la cabecera con la red vigente; log conserva ademas modernizacion staleNet, degrade bloquea el steer, strict rechaza la carga) | |
| Experience Verbose | oculta | false | — | |
| Experience Rotations | oculta | 0 | 0..3 | |
| Contempt | oculta | 0 | 0..100 | default 0 desde el 25-oct |
| Ambition | oculta | 50 | 0..400 | |
| Experience Soft Verdict Floor | oculta | 60 | 0..400 | |
| Experience Drift Cap | oculta | 60 | 0..400 | |
| Experience Penalty Count Halving | oculta | 1 | 0..2 | 1 = solo Loss explicito |
| Experience Veto Quorum | oculta | 2 | 1..8 | callback `refresh_veto_policy` |
| Experience Veto Decay Games | oculta | 10 | 0..255 | |
| Experience Veto Book Redirect | oculta | false | — | opt-in |

Retiradas del arbol: `Experience Book Width` (21-oct) y la **escalera** de
la Capa A (26-oct, rama `quitar-importacion-pgn`).

### 3.9 Puntos de integracion verificados

`search.cpp`: `SearchingGuard` (PhaseScope Searching + re-store de
`g_searching` H-3); compuerta del libro (`Experience Book` &&
`game_ply()/2 < Book Max Moves`); `layerC_accepts` con
`LayerCPolicy::for_book(Book White Margin)`; grupos de rango manual + Book
Seed; contadores `g_book_probes/rejected/no_entry/served`; Book Zero Nodes ->
`note_book_choice`; PhaseScope Learning; `learn_step`, `add_pv_experience`,
save; `add_multipv_experience`; `note_search_budget`; inyeccion en arbol
(`ReadSession`, `ExpTreeInjectFloor` via `effective_depth()`,
`g_layerC_tree_injections`, `g_layerC_tree_belowfloor`);
`position_has_forbidden` e `is_forbidden`.

`uci.cpp`: `normalize_experience_path`; `exp_addmove` (OriginDeclaration,
rank 0..4); `exp_rank`; `exp_forbid` (block/clear, publica inmediatamente al
alcanzar quorum); `exp_search` (OriginOfflineSearch, injected=false);
`exp-phase`; bench single-shot (`g_benchMode` + `g_benchSingleShot` +
`touch`); `exp`/`showall` -> `show_exp`; `reset_game` + save en `ucinewgame`;
`report_session_veto_summary`; `report_readonly_notice`; `set_game_result`
Win/Loss/Draw/NoVerdict.

(los numeros de linea se sustituyeron por nombres de simbolo el 14-dic-2026;
las citas con linea solo se conservan en el registro historico de 5.)

Comandos offline locales de ExperienceData: `defrag`, `clean`. **`merge` ya no
existe** (17-nov-2026, orden del dueno): unir dos libros escritos con redes NNUE
distintas producia un fichero con **una** huella de red en la cabecera y valores
de **dos** redes, y la procedencia por registro (`staleNet`) vive solo en RAM,
asi que tras el guardado nada distinguia esos valores. Regla: un fichero, una
red. `defrag` y `clean` se quedan: mismo fichero, misma red, pura
reorganizacion. La funcion de libreria sigue compilada; lo retirado es el
comando UCI.

---

## 4. Recetas operacionales

### 4.1 Compilar (SOLO el dueno)

El motor lo compila unicamente el dueno. Receta exacta usada el 16-nov:
```
cd /c/msys64/home/Antonio\ Calzada/MYTHOS/src
export PATH="/c/msys64/clang64/bin:$PATH"
make profile-build ARCH=x86-64-avx2 COMP=clang
```
(`-jN` es opcional; la validacion del mismo arbol se hizo con `-j6`.)
profile-build de 4 etapas + strip, clang++ (MinGW64), `x86-64-avx2`.
La red se descarga sola (`scripts/net.sh` lee `evaluate.h`). Tras compilar:
medir bench en CWD virgen (sin libro) y re-anclar aqui (seccion 2.3).

### 4.2 Medir sin tocar produccion

Todo experimento se hace sobre COPIA del binario y del libro en un CWD
esteril (ejemplo historico: `C:\tmp\mythos_v14`). Nunca sobre
`MYTHOS_SPHERE` (esfera de produccion). Comprobaciones rapidas:
`printf 'uci\nisready\nquit\n' | <copia>\MythOs.exe`.
Antes de tocar codigo de Experience: `python tests/exp_contracts.py`
(estatico, sin binario, 30 checks).

**Comparar NPS exige cuidado:** un `bench` con libro escribible incluye la
E/S del libro; hasta el 16-nov incluia ademas un `fsync` del sidecar de vetos
por frontera (~450 ms por bench, 33% del NPS). Para comparar motores o builds:
mismo CWD limpio, y si el libro esta en el CWD, usar
`setoption name Experience Readonly value true` en ambos. Un `bench` contra
otro motor (p.ej. Stockfish "Universal", que no lleva Experience) no es una
comparacion de builds: es otro programa. En Zen 2 (Ryzen 5 5500U) "Universal"
resuelve a AVX2, la misma ISA que `ARCH=x86-64-avx2`.

**`bench` y el numero de hilos (medido 17-nov):** `bench` sin argumentos usa
**1 hilo interno** y `setoption name Threads` NO lo cambia: con Threads=1, 8 o
16 devuelve exactamente 1.328.961 nodos y ~905k NPS. Para medir escalado hay
que dar los argumentos: `bench 16 N 13` (TT MB, hilos, profundidad). Y un solo
`bench` puede leerse ~40% bajo (515k en vez de 905k a 1 hilo) cuando ~1 s de
tiempo no-busqueda cae dentro de la ventana: reportar **mediana de >= 3**
corridas, nunca una sola (ver 3.6.2).

### 4.3 Lote A/B con Cutechess (configuracion vigente)

- TC 60+1; Threads=5; Hash=2048; Move Overhead=200.
- Book Min Depth 25, Book Max Moves 100, Book false.
- Syzygy `D:\SYZYGY`; games_per_encounter=250; concurrency 1.
- Limpieza periodica de `MYTHOS_BACK`.
- Propuestas del proximo lote (pendientes de decision del dueno):
  Move Overhead 500-1000 ms; Threads=3; TC 60+2 o 120+1.
  **NO tocar `timeman.cpp`/`search.cpp` sin build aparte.**

### 4.4 Rollback

El historial completo **no esta en este arbol**: `walkthrough.md.bak` solo se
cito al reescribir; el rollback real es: copias rotadas del libro
(`rotate_book_copies`), `MYTHOS_BACK`, y recompilar desde fuente. El libro guarda copias
rotadas (`rotate_book_copies`); `MythosBackup::backup_book` conserva copia
verificada antes de purgas clavadas. Binarios viejos: se regeneran desde
fuente (el binario no se versiona).

---

## 5. Registro de cifras vigentes (condensado)

Fila mas reciente primero. El registro completo historico esta en el `.bak`.

| Fecha | Registro | Estado |
|---|---|---|
| 21-dic | **RED NNUE NUEVA `nn-c4ea7c94357a.nnue` (commit `f8cf6c0d1ee5ff5490a84a0d4e4b57742a190097`, JackYBT, sobre `a7af0dc9`; compare `a7af0dc9...f8cf6c0d`, 1 commit)**: `src/evaluate.h` `EvalFileDefaultName` `nn-f12a5c2e781c.nnue` -> `nn-c4ea7c94357a.nnue` (red del nettest #700 CI con receta C4 fine-tune: ancla L2 elastica a los pesos iniciales, mezcla con evaluaciones LTC profundas de Stockfish y group sparsity en el feature transformer). **FUNCIONAL, salto de fuerza significativo**; upstream Bench **2.506.435** (+143.163 / +6,06% vs el bench upstream 2.363.272 del lote 21-dic). Integracion MYTHOS: ademas se actualizo `kDefaultNet` en `native/common/book.cpp` a `nn-c4ea7c94357a.nnue` (FNV-1a 64 `0x82156ad4c2eca6e6`) para satisfacer `tests/exp_contracts.py::native_net_identity`; red descargada de `tests.stockfishchess.org/api/nn/` y validada por sha256 (`c4ea7c94357a467cbdf5b658634a7318b37dff6ff58c6cc2185e7e21199fb96f`, 138.360.528 B) en `src/`, lista para `make profile-build`. Backup previo de `evaluate.h` y `native/common/book.cpp` en `backups_src\20261221_1900\`. Verificado sin compilar: contracts **30/30**, `clang++ -std=c++17 -fsyntax-only` OK en `native/common/book.cpp`. COMPILADO Y VERIFICADO por el dueno el 22-dic 01:50:35 (`MythOs 1.0.exe` 140.373.504 B sha `63f94dc9b5fda410fa1793c764fd7c8e58579cf266098b3ad603fd26849f064e`, clang++ 23.1.7 MinGW64 `x86-64-avx2`, desplegado en `MYTHOS_SPHERE` y `BUILD/`): `nn-c4ea7c94357a` embebida confirmada (1 ocurrencia, 0 de la vieja); `uci` carga red y libro con `invariant=OK`, `contract_violations=0`, 92.936 mov / 77.290 pos, 0 dup/0 frag; bench **2.237.054 nodos** con `Experience Enabled=false` (x2 determinista, -220.673 / -8,98% vs 2.457.727 del binario 21-dic con red vieja); perft **4.865.609 / 4.085.603** OK; exp_integration **4/4** (incluye `net_serve_across_nets`); contracts **30/30**. Verificacion sobre copia en CWD esteril: libro de produccion intacto en `8e4b2325...`, 2.909.543 B | compilado, desplegado y bench re-anclado |
| 21-dic | **LOTE UPSTREAM STOCKFISH 21-dic: 3/3 COMMITS INTEGRADOS (delta de tres vias base `10aa82cd` -> `358d194869`, cadena lineal verificada por los padres de cada commit)**. `7323f328d1` Simplify Stockfish installation on Android (dav1312, Vondele; PR #7437; NFC): `.github/workflows/package_apk.yml` NUEVO (198 lineas, empaqueta el binario arm64-universal en APK Open Exchange con chessenginesupport-androidlib), `official_release.yml` y `stockfish.yml` (+`version_code`, `AndroidAPK`, `OfficialAndroidAPK`, `DevAndroidAPK`); los 3 workflows se pusieron al dia byte-a-byte con el contenido final upstream `358d194869` (incluye tambien el hardening NFC previo de workflows que el arbol local aun no tenia: `permissions: contents: read` y paso de expresiones `${{ ... }}` a variables de entorno). `468ae11e40` Hindsight depth increase for a record eval gain (AnvilFx, Vondele; PR #7481; **FUNCIONAL**, Bench upstream **2363272**, +109.297 / +4,85% vs 2253975): `src/search.cpp` +16 y `src/search.h` +1 (`Stack::evalRecord`), reinicio `ss->evalRecord = VALUE_NONE;` junto a `priorNMPFailHigh`, y bloque de hindsight tras el ajuste de reduction (`priorReduction >= 1 && !ss->inCheck && !(ss - 1)->inCheck && !(ss - 1)->excludedMove`; `gain = -staticEvalDiff`; record entre hermanos reducidos -> `depth++` al superarlo). `358d194869` Remove a redundant condition (FauziAkram, Vondele; PR #7484; NFC upstream): `src/search.cpp` +1 -1, `else if (nullValue < beta && nullValue >= beta - 57 && depth >= 2)` -> `else if (nullValue >= beta - 57 && depth >= 2)`. Sin resoluciones manuales: los 3 bloques de `search.cpp`/`search.h` coinciden textualmente con el contexto upstream (cero personalizaciones de MYTHOS en esas lineas). VERIFICACION SIN COMPILAR (solo el dueno compila): 0 `.rej`/`.orig`, 0 marcadores de conflicto, `clang++ -std=c++17 -fsyntax-only` OK en `search.cpp`, contracts **30/30**, CRLF conservado en `search.h` (439/439) y LF en `search.cpp`, tuning de MYTHOS intacto (Experience/Contempt/sqValue/priorNMPFailHigh), 3 workflows byte-idénticos a upstream `358d194869`. Backup previo de los 4 ficheros existentes en `backups_src\20261221_1800\` con `manifest.txt` (sha antes/despues). COMPILADO Y VERIFICADO por el dueno el 21-dic 18:04:04 (`MythOs 1.0.exe` 140.376.576 B sha `c8b07dc47caaa84b2493efabceacc8cfc8e76770db3c4220d5fd362e38f53fb2`, clang++ 23.1.7 MinGW64 `x86-64-avx2`, desplegado en `MYTHOS_SPHERE`; `BUILD/` conserva el binario anterior): `uci` carga red y libro con `invariant=OK`, `contract_violations=0`; bench **2.457.727 nodos** con `Experience Enabled=false` (x2 determinista, +189.881 / +8,37% vs 2.267.846 del binario 20-dic); perft **4.865.609 / 4.085.603** OK; exp_integration **4/4**; contracts **30/30**. Verificacion hecha sobre copia en CWD esteril: libro de produccion intacto en `9da55aae...`, 2.812.021 B | compilado, desplegado y bench re-anclado |
| 20-dic | **LOTE UPSTREAM STOCKFISH 19/20-dic: 13/13 COMMITS INTEGRADOS (delta de tres vias base `84420a41` -> `10aa82cd`, cadena lineal verificada por los padres de cada commit)**. 19-dic (5): `fc004657` optimizar evaluacion NNUE general ~240% (affine_transform.h/.sparse_input.h, sqr_clipped_relu.h, nnue_accumulator.cpp); `4931c71d` unificar logica comun main search/qsearch (search.cpp); `5ba75d65a` quitar enum y case inalcanzables (shm.h); `fe7fd5b1` acelerar TI calculando amenazas en rayspace, implementacion AVX512 (Makefile, geometry.h NUEVO, position.cpp/.h); `a7af0dc9` leer pesos de capas afines en bloque (affine_transform.h/.sparse_input.h). 20-dic (8): `7e90d708` evitar clears innecesarios de TT e historiales (engine.cpp/.h, search.cpp/.h, thread.cpp, tt.cpp/.h; flag `dirty`, `SearchManager::clear()`, `TranspositionTable::size()`); `d3d96775` buscar siempre todos los movimientos raiz ganadores/perdedores con raiz en TB (search.cpp; `same_tb_group`, `promote_best_tb_move`); `1dcf318b` paginas grandes para la copia temporal de la red (engine.cpp/.h, numa.h; `LargePagePtr`); `b1663e8c` fix WebAssembly en macOS (Makefile; `TARGET_KERNEL := Emscripten`); `6b78dea3` simplificar `route_quiets()` (movepick.cpp); `3ce968fa` AVX2 y busqueda variados (movepick.cpp, capas NNUE, network.cpp, nnue_architecture.h, position.cpp, search.cpp, tt.cpp; `lmr_history`); `83a8f8c6` quitar enmascarado 64-bit redundante en PRNG (zobrist.h); `10aa82cd` small AVX512ICL speedup (Makefile, geometry.h). 21 ficheros tocados (20 modificados + `geometry.h` nuevo). Seis resoluciones manuales por personalizaciones de MYTHOS: `HEADERS` del Makefile (anadir `geometry.h` conservando experience_*/zobrist), rama wasm del Makefile (anadir `TARGET_KERNEL` conservando `EXE = MythOs.js`), `<cstddef>` en position.h, firma `wait_for_search_finished() const` en engine.h (la definicion en engine.cpp ya era const), `assert(threads.size() == 0)` en thread.cpp y `probe()` de tt.cpp adaptado a `read(depth)` conservando el comentario de `1fc0bfe23d`. Verificado sin compilar: 0 `.rej`/`.orig`, 0 marcadores de conflicto, 0 referencias sobrantes a `lmr_divisor`/`read()` sin argumento, firma de TT y `LargePagePtr` coherentes; tuning de MYTHOS intacto (Experience/Contempt/sqValue), saltos de linea CRLF restaurados en los 10 ficheros que los tenian. Backup previo de los 21 ficheros en `backups_src\20261220_1635\` con `manifest.txt` (sha antes/despues). Los 13 commits son **NFC upstream** (Bench 2253975). Verificado ya compilado por el dueno el 20-dic 16:39:47 (`MythOs 1.0.exe` 140.374.016 B sha `08ed8360ea1617a72bc8ddaefd9a64d417259d0baeeeef5d345e5180964712ed`, clang++ 23.1.7 MinGW64 `x86-64-avx2`, byte-identico al de `BUILD/`): `uci` carga red y libro con `invariant=OK`/`contract_violations=0`; bench **2.267.846 nodos** con `Experience Enabled=false` (x2 determinista) y no estable con Experience activa (1.962.243 / 1.966.811 / 2.187.261), asi que la ancla valida es la primera; perft y exp_integration NO probados. La verificacion se hizo sobre copia del libro con `Experience Readonly=true`: el libro real quedo en `44c0278b...`, 2.587.315 B, mtime 16:26:09, sin cambios | compilado, desplegado y bench re-anclado; perft/exp_integration pendientes |
| 09-dic | **RETROCESO net-split-libro-r1 -> fichero unico** (decision del dueno, revert total del mismo dia): el dueno usa el VIEWER sobre `Mythos.exp` para curar movimiento a movimiento (modificar/priorizar) y quiere UN solo fichero de experiencia que siga usandose pase lo que pase con las redes — el split (hermanos por red) dividia su flujo de trabajo entre ficheros. REVERTIDO: exp_io.h/.cpp sin per_net_book_path/BookHeaderProbe/peek_book_header; experience.cpp sin resolve_experience_file y los 5 call-sites restaurados a la version previa (init, touch, note_evidence_locked, clean, defrag); native book.h/.cpp sin resolve_per_net_book y viewer/monitor sin la llamada; tests/exp_contracts.py sin net_book_split (**28/28**) y exp_integration.py sin net_file_split (vuelve a 3/4 casos a correr con el binario nuevo). Tools nativas recompiladas con clang64 y REDESPLEGADAS al sphere: Mythos_Training_Monitor.exe 1.791.488 B sha256 `0c7f4c5048fa85167aa80db7e46f7296a99b7d810d65cb539f9edf26326976cc`, Mythos_Experience_Viewer.exe 1.939.968 B sha256 `fa148b27b1b61c89408fbed725381e268d59db9e3bf6c381b1e06c675078caa1`, selftests 5/5. APRENDIZAJE DEL DIA PRESERVADO: el motor aun-split del sphere habia aprendido 113 registros bajo 6abd en el hermano `Mythos [nn-6abd563d6cfa.nnue].exp` — respaldados en `MYTHOS_SPHERE/_archivo_net_split_09dic/`; los tres ficheros del hermano quedan de momento en el sphere (borrarlos DESPUES de sustituir el motor por la compilacion revertida, si no el motor viejo los recrearia); NO se fusionaron al base (mezclaria calidad de red distinta). DECISION DE POLITICA RESUELTA (09-dic, "adelante" del dueno): nueva poliza **`serve` y DEFAULT** — `Experience Net Mismatch Policy` admite serve/log/strict/degrade; serve hace que el fichero único se comporte EXACTAMENTE como un libro de la red vigente sin importar su sello (sirve todo, fusion clasica, manualRank preservado, sin staleNet/crossNet, linea de auditoria solo con Verbose) y el primer save re-sella la cabecera con la red actual (identidad auto-sanada). log/degrade/strict conservan sus semanticas intactas. Pinneado por tests/exp_contracts.py::net_policy_serve y ejercido end-to-end por tests/exp_integration.py::net_serve_across_nets (sesion forzada con sello extrano: served>=1, ¡sin hermano!, base re-sellado + CRC validado tras el save) — correr tras compilar: `python tests/exp_integration.py src/mythos.exe` (4/4). NOTA DE HONESTIDAD: el codigo del 10-nov ya servia bajo `log` (el "freeze" del 26-nov era una prediccion sobredimensionada); serve elimina ademas el marcado staleNet para que el fichero unico sea transparente de red. PENDIENTE: dueno recompila el motor revertido+serve y sustituye `MythOs 1.0.exe` del sphere; despues borrar los tres ficheros del hermano (aprendizaje respaldado en _archivo_net_split_09dic) | revertido+serve (default); herramientas desplegadas; motor pendiente (dueno) |
| 10-dic | **inyeccion-engineroom-1114** (quinto ciclo, el mayor hasta ahora): PGN `engineroom_20261114.pgn` — torneo enorme de **3.402 juegos con 57 decisivas** (los matabores: EroeInrico/SF-dev-ctg, Spaghetti_Chess/SF-dev-ctg, hafaba/Hafaba SQL, Pizza_Margherita/SF-dev-ctg, Dovahkiin/SF-dev-ctg, Fritz/SF-dev, Purius 2.0...; sin juegos de MythOs). Corrida en SEGUNDO PLANO (nohup, ~75 min: extraccion 3.402 juegos + analisis honesto de 839 posiciones unicas a movetime 5000). RESULTADO: **497 estampadas**, 342 omitidas — 340 por suelo (sum cp -22.453) + 2 en la frontera exacta de redondeo (cp -35 -> interno ~-99.05): cero anomalias reales. LIBRO: 26.871/32.863 -> **27.325 posiciones / 33.336 registros**, declaraciones 238 -> **711** (+473 PINs; ACUMULADO TOTAL 769 jugadas de explotacion: 75 Sungur + 50 Broth/Yenilmez + 97 Enginewars + 51 decisivas-219 + 497 Engineroom); CRC cabecera OK, 27.325 grupos OK, trailer OK. DESPLIEGUE SUPERVISADO: produccion sustituida (**sha c3817625f0a891ea..., 1.037.303 B**), motor carga y sirve (served=1 tras 1.d4), temp eliminado, cero carpetas nuevas | desplegado y verificado |
| 10-dic | **inyeccion-219-decisivas** (cuarto ciclo, rutina metodologia): PGN `219 games 10 dec 2026.pgn` — otro torneo abierto (219 juegos, 214 tablas) con **5 decisivas**: Parmanu/Kayra TR 0.91 x2 sobre Great Ozzie (SF dev), Auryn/SF dev sobre Ygramul Le Molte (SF dev), Ultima/SF dev x2 sobre SOLIDOR/PREDATOR. Sin juegos de MythOs en el fichero. --winner ALL: 62 posiciones unicas, **51 estampadas**, 11 omitidas (todas bajo suelo, sum cp -867, cero anomalias). LIBRO: 26.823/32.815 -> **26.871 posiciones / 32.863 registros**, declaraciones 190 -> **238** (acumulado 273 PINs: 75 Sungur + 50 Broth/Yenilmez + 97 Enginewars + 51 estas); CRC cabecera OK, 26.871 grupos OK, trailer OK. DESPLIEGUE SUPERVISADO: produccion sustituida (**sha 576f4c70a3644a7e...**, 1.021.525 B), motor carga y sirve (served=1 tras 1.e4), temp eliminado, cero carpetas nuevas | desplegado y verificado |
| 10-dic | **inyeccion-enginewars-noviembre** (tercer ciclo, ahora con --winner ALL): PGN `Solista-Enginewars November 2026.pgn` — TORNEO ABIERTO de **2.421 juegos, 157 participantes** (operador+libro), solo **16 decisivas** (12-4): el operador **Solista gano 15 de 16** (Purius 2.0 x9, horizon PB x2, eddi x2, ShashChess 091126, Purius 1.0) y la restante fue Nimzokarla/GhotI' Chatlh sobre Purius 1.0. **MythOs termino INVICTO en sus 11 juegos** (todas tablas: 8 vs el asesino Purius 2.0, 2 vs SF_Shash 141126, 1 mas). HERRAMIENTA EXTENDIDA: `--winner ALL` en exp_inject.py (torneos: inyecta las lineas ganadoras de TODAS las decisivas, ganador de cada una). INYECCION: 243 posiciones unicas (plies 0-30), **115 estampadas**, 128 omitidas — TODAS bajo suelo (cp -36..-100+, media ~-41, cero anomalías: el torneo se gano por SUPERJUEGO desde posiciones peores; el formato solo guarda lo que el cargador respetaria). LIBRO FINAL: 26.731/32.718 -> **26.823 posiciones / 32.815 registros**, declaraciones 93 -> **190** (97 PINs nuevos; acumulado total 222 jugadas de explotacion: 75 Sungur + 50 Broth/Yenilmez + 97 Enginewars); CRC cabecera OK, 26.823 grupos OK, trailer OK. DESPLIEGUE SUPERVISADO: produccion sustituida (**sha c3a2ed214cc526d0...**), motor carga y sirve (served=1 tras 1.e4), temp eliminado, cero carpetas nuevas | desplegado y verificado |
| 10-dic | **inyeccion-lineas-broth-nugget** (segundo ciclo de la herramienta, sin cambios de codigo): dos matches nuevos en el sphere — `Mini Broth 031126 vs New Cubail-021126a.pgn` (700 juegos: 698 tablas, **Mini Broth-311026c gano 2-0**, ambas con blancas) y `Nugget SR vs Yenilmez-031226.pgn` (600 juegos: 593 tablas, **Nugget SR gano 6-1**). Dos pasadas ACUMULATIVAS de tests/exp_inject.py sobre copia (todo en temp, cero carpetas nuevas en el sphere): (1) --winner "Mini Broth": 2 partidas ganadoras, 32 posiciones unicas, 31 estampadas + 1 omitida; (2) --winner "Nugget SR" sobre el resultado: 6 partidas ganadoras, 41 posiciones unicas, 19 estampadas + 22 omitidas — TODAS por suelo de seguridad (evals honestos cp -51..-99 -> interno bajo -100: el cargador las descartaria; Nugget convirtio desde -1, fuera del alcance del formato). LIBRO FINAL: 26.702/32.685 -> **26.731 posiciones / 32.718 registros** (declaraciones 60 -> **93**); CRC cabecera OK, 26.731 grupos OK, trailer OK. DESPLIEGUE SUPERVISADO: sustituido el Mythos.exp de produccion (**1.016.675 B, sha 1e7566ad51b8920d...**), el motor carga y sirve (served=1 en tras-1.d4), temp eliminado; los PGN de los matches quedan en el sphere como material de referencia. ACUMULADO de inyecciones en produccion: 75 (Nugget-Sungur) + 50 (Broth+Nugget-Yenilmez) = 125 jugadas de explotacion con PIN | desplegado y verificado |
| 18-dic | **LOTE UPSTREAM STOCKFISH 18-dic: 14/14 COMMITS INTEGRADOS (revision 19-dic; delta de tres vias base `84eda064` -> `84420a41`)**. Unico funcional `7021e3fc` (quitar `followPV` de IIR; upstream Bench 2253975) + 13 NFC: `84420a41` `route_quiets` AVX512ICL (movepick.cpp); `e0d8682a` limpieza de busqueda (search.cpp/.h); `c1dc534f` no declarar variables por jugada en (q)search (search.cpp); `58531ebd` colapsar shm antes de escribir la red (shm_unix.h); `5898814f` fin del bucle en extension PV Syzygy con Syzygy50MoveRule=false (search.cpp, syzygy/tbprobe.cpp/.h, config.dtzRanked, tests/instrumented.py); `a5b0d449` originalTimeAdjust en ms en nodestime (timeman.cpp, AUTHORS); `97824b17` matar motores sobrantes (tests/testing.py); `64e2b0ce` tests UCI contrato MultiPV/sin jugadas/stop (tests/instrumented.py); `990f6b28` quitar descripcion de red (engine.cpp, nnue/network.cpp/.h, nnue_misc.h; conserva validacion MythOS MaxDescriptionBytes); `42688830` rechazar CPU inexistentes en NumaPolicy (numa.h, AUTHORS, tests/instrumented.py); `e3eb4662` retirar x86-64-modern/ssse3/sse3-popcnt (src/Makefile, scripts, .github/workflows/tests.yml); `217b9466` quitar name_/name() (shm_unix.h); `666af41f` fix assert TB MultiPV tras stop (search.cpp, tests/instrumented.py). Reparado: la integracion previa del 18-dic solo habia puesto comentarios bogus y roto shm_unix.h; se eliminaron comentarios y se restauro shm_unix.h desde upstream con cabecera Mythos. Revisado con diff/grep (sin marcadores, sin netDescription; tuning MythOS conservado: /10193, 47*delta/128, sqValue, contempt, Experience); sintaxis clang c++17 OK en search.cpp, movepick.cpp, nnue/network.cpp, timeman.cpp, syzygy/tbprobe.cpp, engine.cpp, evaluate.cpp, uci.cpp, experience.cpp y numa.h (shm_unix.h no verificable en Windows por cabeceras POSIX); `python -m py_compile` OK en tests; contracts 30/30. No se compilo el motor (solo el dueno compila): bench/perft/exp_integration NO probados en binario. | parchado, pendiente de compilar y re-anclar bench por el dueno |
| 16-dic | **LOTE ORO REAL: Nugget-Sungur PGN 4 decisivas — 51 JUGADAS DE GANADOR ESTAMPADAS** (replicado el contrato del viewer headless, a peticion del dueno): 600 partidas -> 594 tablas rechazadas por la regla decisiva + 4 decisivas (2 blancas/2 negras) -> 71 jugadas de ganador tras dedupe y descarte de ya-en-libro (via show headless del viewer, 130 ya cubiertas por el oro Sungur) -> **51 estampadas (d25, orden Natural), 20 skipped eval<0, 0 fallos, 242s**. Libro: **50.273 pos / 60.797 rec (sha 2089167acf62e65f)**, inyectados rank0 584->630, origen Declaration 694->737 (+5 fusiones por transposicion FEN-distinta/misma-clave), PINs intactos (189+185). Motor carga limpio: invariant=OK, 0 violaciones; contracts 30/30. Incluye la linea de conversion (promocion cp=1016->1241->1319, final 1513). NOTA: libro ya estaba en sha 9f7a0200 antes del lote (evidencia real de ~15 juegos de humo self-play d8-10 grabados el 16-dic — valida, superficial; backup pre-humo disponible: .bak-selfplay-16Dec2030). Nuevo backup: .backup_pre_nugget_sr | estampado y verificado |
| 16-dic | **VIEWER: CANCELACION Y TOPE VISIBLE EN Stamp batch (ronda 2)** (parchado y compilado por el asistente, clang64 estatico, sha 34d42a4eb7dd948d): correccion A — bombeo de mensajes PeekMessage/Translate/Dispatch entre jugadas (la ventana repinta, no sale No responde), ventana principal bloqueada (EnableWindow FALSE) durante el lote y re-habilitada en TODAS las salidas, Esc entre jugadas = cancelar SIN deshacer lo ya escrito (GetAsyncKeyState), WM_QUIT en el bombeo tratado como cancelacion y reenviado PostQuitMessage al final, nota de cancelacion con contadores y read-back de lo estampado; correccion B — kMaxPlanPlies ya no corta en silencio: skippedCap cuenta las jugadas del ganador fuera del tope 200 y se muestra en el preview (N winner plies beyond the 200 cap) y en el resumen; preview suma la linea Esc-cancel. Humo headless show/diff sobre copia: identico a viewer_prev2. GUI interactiva: no probada (requiere mano del dueno) | desplegado |
| 16-dic | **FILTRO EVAL DEL LOTE VERIFICADO EN PRIMERA PRUEBA REAL (negras.pgn)** — HypnoS vs MythOs 0-1, Ruy Lopez Berlin Open, 90 plies, victoria POR TIEMPO: replicado el contrato del viewer headless (45 plies de negras = bando ganador, d25 searchmoves por jugada, sesion writer por jugada): **0/45 estampadas, 45 skipped (eval < 0)**, 0 fallos, libro INTACTO (sha 9f7a020087e7e1c7 sin cambio). Por que: la partida se gano por bandera, no por posicion — con negras ligeramente peor todo el juego (evals d25 -6..-25 cp): el filtro eval RECHAZO estampar 45 registros ligeramente perdedores como si fueran oro. El lote eval funciona como escudo: sin el, el libro habria tragado 45 registros falsos. La maquina de estampado tambien quedo probada end-to-end (45 sesiones, sin locks, backup backup_pre_negras creado). EXCEPCION del dueno: el asistente compilo el Viewer (clang64 estatico, sha 5d3210871336ba76) y lo desplego con viewer_prev.exe de respaldo; humo show/diff identico a viewer_prev | probado y cerrado |
| 16-dic | **VIEWER: NUEVO BOTON Stamp batch (winner) EN viewer.cpp** (parchado por el asistente, pendiente de compilar por el dueno): estampado por LOTE desde la partida PGN cargada — la regla del dueno hecha explicita: una partida decisiva ensena SOLO por las jugadas del BANDO GANADOR (filtro por resultado 1-0/0-1 Y por bando; las del perdedor se omiten con contador). Solo anade registros naturales (rank 0, sin PIN — jamas toca existentes, asi el renumerado de PINs del estampado individual no puede ocurrir), cada jugada buscada a depth 25 (kManualChoiceDepth) con un writer session por jugada (contrato exp_addmove), UN backup verificado para todo el lote, aviso de purga bajo suelo en el preview, read-back final con contador verificado. Preview con N estampar / M ya en libro / K jugadas del perdedor omitidas. Boton bajo Record selected move; sintaxis y compilacion de objeto clang c++17 OK. Pendiente: compilar Mythos_Experience_Viewer.exe; luego audit d40 acotada (posiciones del PGN cargado o recien estampadas) como siguiente feature | parchado, pendiente de compilar |
| 15-dic | **ANALISIS POR QUE NO HAY VICTORIAS (solicitud del dueno)**: extraccion de evals de los comentarios de cutechess en las 612 partidas — **eval maximo absoluto < 50cp en 612/612**: nunca existio ventaja que convertir; medianas 157 plies, 120+1, solo 6 adjudicaciones. Diagnostico: paridad de fuerza (MythOs/SF-POLY/HypnoS = misma familia Stockfish, mismo TC) — motor vs motor igualado a 120+1 tabula por teoria; el libro SIRVE (40 aperturas distintas) y NO PIERDE (3 lotes seguidos); la victoria requiere error del rival y no hubo ninguno. Recetas registradas: (a) mini-lote de diagnostico a mitad de tiempo (60+0.5) — si gana 70%+ el sistema sabe ganar y es paridad; (b) listones de rival que pueda perder (engines distintos, menos tiempo) para que el oro siga aprendiendo; (c) mas teachback = servir mas profundo. Sin cambios de codigo | analisis cerrado |
| 15-dic | **LOTE-612 REVISADO: 0 VICTORIAS / 0 DERROTAS / 612 TABLAS** (HypnoS 312 + SF-POLY 300) — equilibrio perfecto: el libro ya no pierde y el techo lo pone el rival. LIBRO: **50.227 pos / 60.751 rec, 1.897.205 B, sha 8974537a5c87247e** (+6.911/+8.133 — el mayor crecimiento por juegos: 612 partidas de teachback). Integridad: el motor carga y guarda limpio (invariant=OK, contract_violations=0, sidecar ok); 6 dups benignos sin cambio; manual rank 374 intacto (PINs del dueno); origen Declaration 706→694 y flags 3→2 en ~14 rec — renormalizacion del save del motor en merges, sin perdida de curacion. Sin victorias este lote: el gold de Yenilmez no aparecio (el rival quizo evitar las lineas del libro) y las conversiones no llegaron | revisado y cerrado |
| 14-dic | **BINARIO 14-dic (13:41, sha completo 33aba8e1812e3b77...) VERIFICADO tras cierre a medias del dueno** (el primer hash de la manana pego el exe parcial — re-hashed tras el cierre): exp_integration 4/4, bench x3 = 2.027.863 (ancla intacta — los 2 commits tardios del 13-dic son no-functional), perft 4.865.609, contracts 30/30. LIBRO: **43.316 pos / 52.618 rec, 1.640.235 B, sha 8b350ad488ea1822** (guardada pequena post-lote: +5 pos/+10 rec por merges); origen Declaration 706 (+5), rank manual 374 (PINs del dueno crecieron); 6 dups benignos sin cambio; sidecar .errors LF correcto. games.pgn ausente en el sphere — lote pendiente o fuera de ruta | verificado |
| 14-dic | **CORRECCION LOTE 13-dic: eran 10 commits, no 8** (la consulta de ayer se hizo antes de las 17:43 — entraron 2 mas ese dia, integrados hoy): (9) 84eda06414 eliminar funcion muerta PP_3Wide::make_index (nnue/features/pp_3wide.cpp + declaracion en .h — solo la version de append_indices_impl la usa; sintaxis clang OK); (10) c256bd0873 compartir una cache Homebrew entre jobs de la misma arquitectura (tests.yml + universal_compilation.yml al estado final upstream 84eda06414). BALANCE LOTE 13-dic: **10/10 integrados sin excepcion**. Ademas: revision del lote de 282 del dueno (03:04): 1 victoria / 0 derrotas / 281 tablas (HypnoS 142 + SF-POLY 140) — dos lotes seguidos invicto; libro **43.311 pos / 52.608 rec, 1.639.975 B, sha 5b137baf5a882fa8**; victoria por Ruy Lopez con negras (el libro convierte); PINs del Viewer intactos (324 rank manual), 6 dups benignos sin cambio | corregido y cerrado |
| 13-dic | **NUEVO BINARIO (13-dic, 11:43, 140.377.088 B, sha cdf30815db232d9b) VERIFICADO + LOTE REVISADO**: exp_integration 4/4; **bench x3 = 2.027.863 = NUEVO ANCLA** (el 2.469.520 muere con el net f12a5c2e781c + fix staticEval — determinista en 3 corridas); perft 4.865.609 exacto; contracts 30/30. LIBRO: **39.391 posiciones / 47.772 registros, 1.490.207 B, sha a8d1fd7beeb8abac** (+5.781/+6.698 — crecimiento grande). Integridad: origen Played 47.071 / Declaration 701 (curacion del dueno); flags: 588 inyectados rank-0 (nuestro oro natural) + 195 con rank manual (176 rank1 inyectados + 19 rank1) — PINs del dueno en el Viewer, respetados; 6 entradas mismo (pos,move) con depth/cp distinto (candidatas a merge, inofensivas). **LOTE 250 partidas vs SF-POLY 071226: 4 victorias / 0 DERROTAS / 246 tablas** — primeras derrotas-cero del proyecto. Las 4: Viena C29 (negras, ~102 plies) y English A22 (negras, ~70 plies) = **EL ORO DE YENILMEZ APARECIO EN JUEGO Y GANO** — la apuesta de los 370 sellos se confirma en produccion; + 2 conversiones Petrov C42 con blancas. games.pgn contiene 250 (el lote de 300 anunciado: pendiente o en curso — verificar al cerrar). NOTA NET: el header del libro todavia lleva FNV del 6abd — el primer guardado con el binario nuevo re-estampa a f12a5c2e781c (serve policy lo cubre, manuales cruzan por diseno) | verificado y cerrado |
| 13-dic | **LOTE UPSTREAM STOCKFISH 13-dic: 8/8 COMMITS INTEGRADOS SIN EXCEPCION** (regla del dueno: TODOS). (1) 1fc0bfe23d simplificar is_pv tras la sonda TT: el probe devuelve TTData coherente sin hit (tt.cpp: move=none/value=NONE/DEPTH_NONE), search.cpp sin ttHit? en move/value/ttPv + asserts — no functional; (2) 4c7d9f26c7 quitar parentesis/llaves redundantes: 23 hunks en 11 archivos (misc.h, clipped_relu.h, sqr_clipped_relu.h, network.cpp, nnue_architecture.h, numa.h, position.cpp, search.cpp (followPV/inc/prevSq/mainHistory), thread.cpp, uci.cpp, ucioption.cpp) — no functional; (3) ccb6fc895c zizmor + (4) 24e2040f69 caches solo en master + (8) 80c02495b6 builds paralelos: los 8 workflows de CI puestos al dia al estado end-of-day (incluye sanitizers/tests/universal/wasm/arm); (5) db13f96310 **FUNCIONAL**: staticEvalDiff = suma de staticEval solo si AMBOS validos (si no 0) — opponentWorsening y la reduccion hindsight (>166) y evalDiff del ordenamiento quieto usan la variable; upstream bench 2447458; (6) dfdff79ee1 **NUEVO NET POR DEFECTO nn-f12a5c2e781c.nnue**: evaluate.h + kDefaultNet del viewer (native/common/book.cpp) actualizados; NET DESCARGADA y validada por scripts/net.sh (138.360.528 B, tests.stockfishchess.org) — OJO: el bench ancla 2.469.520 MUERE con este lote (net nueva + fix estatico): el nuevo ancla se mide al compilar; el libro de experiencia sirve cross-net por politica (el header re-estampa FNV al primera guardia, los manuales/PINs sirven cross-net); upstream bench con el net: 2372188; (7) 71f1a50c64 permutaciones de red simplificadas: permute() con Order como template param, WideningPairOrder ELIMINADO (con USE_PAIRED_WIDENING_ADD el unpack cancela el packus — no hay que permutar pesos), permute_weights con #if !defined(USE_PAIRED_WIDENING_ADD). VERIFICACION: sintaxis clang c++17 en los 16 archivos tocados — todo verde, cero errores. Pendiente: compilar + nuevo bench ancla + contracts 30/30 | parchado, pendiente de compilar por el dueno |
| 12-dic | **NUEVO BINARIO COMPILADO POR EL DUENO Y VERIFICADO** (MythOs 1.0.exe, 18:31, 140.376.064 B, sha 212a28a29681c4596bad84d2eb2844136796d3754cd23453dedde044b6f25433, con el lote upstream 12-dic completo 14/14): exp_integration 4/4 (incluye net_serve_across_nets), **bench x3 = 2.469.520 EXACTO** (ancla intacta — la integracion es limpia), perft exacto 4.865.609 / 4.085.603, contracts 30/30. El binario reemplaza al del 09-dic (7d11e895). LIBRO EN PRODUCCION sin cambios: 55bf224b, 33.610 posiciones / 41.074 registros | verificado y cerrado |
| 12-dic | **CORRECCION: el dueno exijo TODOS los commits — el lote 12-dic queda 14/14 INTEGRADOS**. Se descubrio que .github/workflows YA EXISTIA en el arbol (09-dic; el ls anterior no mostraba carpetas ocultas) — los 5 de CI puestos al dia con el contenido final upstream (end-of-day 702af649a8): tests.yml, sanitizers.yml, iwyu.yml (nuevo), stockfish.yml, avx2_compilers.yml. La parte de e48c704075 sobre tests/instrumented.py se aplico TAMBIEN por fidelidad (eliminados los 9 test_go_* humo: nodes/depth/perft/movetime/wtime/searchmoves — los keeps de CI; sintaxis OK) — nota: si algun dia se extrañan, vuelven con un git-revert logico (eran smokes utiles). BALANCE FINAL: 14/14 commits del 12-dic integrados sin excepcion | cerrado |
| 12-dic | **COMPLETADO EL LOTE 12-dic (14/14 contabilizados: 9 aplicados, 5 CI puros sin destino)** — el dueno pidio TODO: se corrigio el salto indebido. (8) fb49a3cb64 notas de accumulator splitting DENTRO de affine_transform_sparse_input.h (comentarios de fuente: NEON tarde-reenvio/Apple silicon; AVX2/SSSE3 cadena de 1 ciclo) — integrado; (9) 22586d22a9: los 3 tests de regresion stop-handling (7398/7399) portados a tests/instrumented.py (sintaxis OK; el framework MiniTestFramework/TimeoutException/readline(timeout) ya existia en el fork) + AUTHORS +aciokie; e48c704075 parte-tests: NO portada a proposito (elimina test_go_nodes/depth/perft del instrumented.py — es re-casa de CI upstream, aqui son utiles). Los 5 restantes (a8d7774c9f, e48c704075-workflows, a44bf26870, 08e3ce59c0, 69777bf724) son SOLO .github/workflows/*.yml del repo upstream: el arbol MythOs no tiene .github (no es git, no hay CI) y crearla viola la regla de no crear carpetas — no hay nada que integrar sin inventar infraestructura muerta | contabilizado 14/14 |
| 12-dic | **LOTE UPSTREAM STOCKFISH 12-dic (14 commits: 7 CI/notes saltados, 7 de codigo integrados)** — (1) 288f52c789 history prefetch: el flip de sideToMove ahora ocurre ANTES del prefetch de historial en do_move (set_extra_bitboards sigue corriendo con el lado ya volteado — semantica intacta); (2) 2c245709a2 renombrado de los historiales de correccion: PieceToCorrectionHistory / ContinuationCorrectionHistory directos (sin enum CorrHistType ni Detail::CorrHistTypedef; UnifiedCorrectionHistory se conserva — MythOs lo usa); (3) 99b07a0838+bd7666cf43 seekMate: forma ternaria y ademas root-in-TB (is_decisive(tbScore)); WDL_to_value y tbScore alineados a VALUE_TB; (4) 702af649a8 Syzygy: zobrist.h NUEVO (claves identicas, semilla 1070372, psq<<1 — el libro de experiencia no cambia), Zobrist::material() en compute_material_key/do_move, buckets TB con key>>1 (bit de lado reservado) + static_asserts de desborde, Makefile HEADERS + zobrist.h; (5) 88fe5abc36 MoveSorter rank-based para builds sin AVX512 (vector_size generico, hasta 32 movs, empates conservan orden); (6) 5266764b10 export_net: Network::export_embedded vuelca los bytes EMBEBIDOS tal cual (Network::save/write_header/write_parameters eliminados, machinery write_parameters de las capas fuera, uci.cpp export_net sin apply_idle, nnue_embed.cpp gEmbeddedNNUESize null-safe). VERIFICACION: sintaxis clang c++17 -std con banderas del Makefile en position/movepick/tbprobe/search/engine/uci/network/evaluate/experience/thread/benchmark/feature_transformer — todo verde. TONTO error mio durante el port: degradar std::optional<std::string> load a bool en network.h (corregido). BENCH ANCLA: todos los commits son no-functional salvo seekMate-TB (no aplica sin SyzygyPath) — se espera 2.469.520 | parchado, pendiente de compilar y bench por el dueno |
| 12-dic | **ORO PROPIO (Viena) + ORO YENILMEZ — doble import con el patron depurado**: (1) la victoria del lote-160 (round 1.1.90) recibio el mismo tratamiento que Nugget-Sungur: 38 huecos analizados con libro vacio, 37 pasan eval>=0; 28 estampas persistidas como FUSION (9 fusionaban el mismo valor) — HALLAZGO CLAVE: el criterio de exito correcto es el CAMBIO DE SHA (la fusion actualiza valores sin crecer: mismo tamano, contenido nuevo); el guardado se dispara con el estado de carga y el patron fiable es 1 add/sesion + sidecar LF + verificacion sha. (2) Nugget SR vs Yenilmez-031226.pgn (600 partidas, 6 victorias de Nugget): 377 posiciones analizadas — **370/370 pasan eval>=0 (0 territorio de conversion: mina de oro pura**, a diferencia del Sungur que tenia 53); checklist candidatas_viewer_nugget_yenilmez.txt en el sphere; **370/370 estampadas, 0 fallos**. LIBRO: 33.240/40.704 -> **33.610 posiciones / 41.074 registros**, manual=4 intacto, CRCs OK, 0 duplicados, 0 fragmentacion. DESPLIEGUE: **sha 55bf224bb47dde74..., 1.277.143 B**, motor carga limpio | desplegado y verificado |
| 12-dic | **LOTE-160 (12-dic 09:xx, SF-POLY 071226) — REVISA** : **159 tablas + 1 VICTORIA de MythOs con negras** (round 1.1.90, Vienna gambit, 145 plies, conversion propia — primeras: e4 e5 Nc3 Nf6 f4 d5 fxe5 Nxe4 d3 Nxc3...), **0 derrotas**; mythos_losses vacio. Las 264 de oro de Nugget-Sungur: **0 apariciones** en el lote (sus lineas viven en aperturas Bishop's/Berlin que MythOs-vs-SF-POLY no alcanza — quedan aparcadas para sparring futuro contra el libro Sungur; el lote NO las valido ni las desmiente). APRENDIZAJE del lote: libro 31.711/38.754 -> **33.227 posiciones / 40.690 registros** (+1.516/+1.936, 12.1 registros/partida, ritmo normal). Linea ganadora: cobertura 34/73 con mediana +282 (el resto aprendido en el lote mismo). INTEGRIDAD: header CRC OK, 33.227 grupos 0 malos, 0 duplicados, 0 fragmentacion, manual=4 intacto. LIBRO: **sha 0a54e001fea123b1..., 1.264.107 B** | revisado |
| 11-dic | **IMPORT ORO-NEGGET VIA VIEWER (politica del dueno: el Viewer es el tuneador, no se toca el motor)**: se abandona exp_importpgn (propuesta rechazada) y se adopta el flujo del Viewer — 'Record selected move' con Natural order (sin PIN). El asistente preparo la lista de candidatas del PGN Nugget-SR vs Sungur-V1.3-101226 (600 partidas, 6 decisivas: 323 posiciones del ganador analizadas con libro vacio a 4 s: 264 con eval >= 0 = oro copiable, 53 conversion, 6 sin analisis) -> candidatas_viewer_nugget_sungur.txt en el sphere. Las 264 se estamparon con el patron probado (1 add por sesion, sidecar fresco, verificacion por paso): **264/264 persistidas**, manual=4 intacto. HALLAZGO CRITICO: el .errors de produccion tenia CRLF ('version 1
') y el lector del motor (getline) lo leia bad-signature -> sesiones con escritura silenciosamente deshabilitadas ('NOT saved: writes disabled'); corregido con sidecar LF puro -> veto_load=empty-valid. BUG DEL ASISTENTE corregido de paso: enviar SAN ('d4') a 'position moves' (el motor espera UCI 'd2d4') y mata con terminate_on_critical_error (uci.cpp:1130). LIBRO: 31.451/38.492 -> **31.711 posiciones / 38.754 registros**, 0 duplicados, 0 fragmentacion, CRCs OK. DESPLIEGUE: **sha 7b6990ba473f9374..., 1.205.031 B**, backup previo en Mythos.exp.backup_pre_oro | desplegado y verificado |
| 11-dic | **exp_inject endurecido + juego ganado del lote-486** (primer ciclo bajo la politica corregida): la herramienta ahora trae guardas — (1) rank 0 por defecto (sin PIN; --rank > 0 exige --allow-pin y el helper lo rechaza sin el), (2) filtro de eval honesto --min-cp (default 0: no se inyecta lo que el motor ve peor — las victorias por conversion se quedan fuera), (3) deteccion de PIN del dueno en la posicion de destino (se omite: su curation manda y un registro sin PIN ahi jamas serviria). APLICACION al juego ganado del lote-486 (round 1.1.95, blancas, English, 164 plies): la linea YA estaba en el libro por el juego real (37/82 posiciones de MythOs al mover, valores reforzados por los veredictos de la victoria: 95% positivos, mediana +155, pico +4359) y el analisis honesto de las restantes mostro que 50/51 son territorio de conversion (cp < 0 -> correctamente fuera por el filtro); **1 posicion con eval >= 0 estampada** (sin PIN, valor honesto). LIBRO: 31.450/38.491 -> **31.451 posiciones / 38.492 registros**, 1 declaracion. Integridad OK (header CRC, 31.451 grupos, sin trailer en este save del escritor de exp_addmove: el proximo save canonico lo anade — el cargador lo acepta). DESPLIEGUE SUPERVISADO: produccion sustituida (**sha 60416c66a2bb2182..., 1.196.123 B**), motor carga (38.492 movimientos / 31.451 posiciones, 0 duplicados, 0 fragmentacion), temp eliminado, cero carpetas nuevas | desplegado y verificado |
| 11-dic | **DIAGNOSTICO DEL FALLO de las inyecciones con PIN** (RETIRADO por el dueno; experimento fallido): con el libro inyectado (769 PINs) MythOs perdio **6 de 20 juegos** (antes: 0 derrotas en 608). CAUSA RAIZ, con pruebas: (1) `experience.cpp:1357 quality()` — `if (manualRank) return { INT_MAX - rank, false }`: un registro con PIN tiene calidad casi infinita y APLASTA a todo registro natural; (2) `search.cpp` (~521/596): el servido filtra (veto/legalidad/compuerta/suelo), toma el GRUPO del mejor rank y reparte uniforme DENTRO de ese grupo — con un PIN rank-1 presente, la jugada inyectada se sirve DETERMINISTICAMENTE y la evidencia aprendida del motor nunca compite; (3) mis 769 PINs convirtieron "lineas que ganaron" en "caminos forzados": las lineas eran VICTORIAS POR CONVERSION (eval honesto -0.3..-1.0 para el que las recibe, Nugget las gano por superjuego a TC largo) — MythOs a 120+1 solo entraba PEOR partida tras partida; (4) el formato no puede acotar un PIN a UN rival: la linea que vencio a Sungur se servia contra Purius contra todos; (5) transposiciones entre lineas inyectadas = setups debiles repetibles, exactamente lo que los libros fuertes castigan. Restauracion del dueno: libro pre-PGN + lote nuevo de **486 juegos el 11-dic** vs SF-POLY 071226: **485 tablas + 1 victoria, 0 derrotas** — patron sano restaurado. LIBRO ACTUAL (post-lote): **1.196.093 B, sha d294c44ff1415f58..., 31.450 posiciones / 38.491 registros** (+4.801/+5.866 sobre el pre-inyeccion; 12,1 registros/juego, saturacion coherente), manual=4 intactos, injected=0, origin Declaration=0 (los 769 PINs desaparecieron con la restauracion, correcto), header CRC OK, 31.450 grupos OK, trailer OK | inyeccion con PIN retirada; metodo corregido |
| 10-dic | **inyeccion-lineas-nugget** (curation del operador via comandos nativos; SIN cambios de codigo): peticion del dueno — "incluir los movimientos que hicieron ganar a Nugget vs Sungur" (tuning de libro al estilo profesional de los .bin). MECANISMO NATIVO DESCUBIERTO Y USADO: `exp_addmove <uci> <cp> <depth> [rank 0..4]` (OriginDeclaration=1, el rank 1 es el PIN dominante en el orden de servido — experience.cpp ~1885: manualRank menor gana) y `exp_search <depth>` (OriginOfflineSearch=2, depth verificado) — la maquinaria de libro-tuneado ya vivia en el motor. LOTE: las 5 lineas donde Nugget vapuleo al libro Sungur (4 con la misma linea QGD-Eslava del round 120 + 1 del round 547), plies 0-30 = **75 posiciones unicas con la respuesta ganadora de Nugget**; cada una analizada con libro VACIO (eval honesto, movetime 5s, depth 26-33: la linea es ligeramente desfavorable para el que la recibe, cp -12..-28 — gano por conversion, no por eval) y estampada con `exp_addmove <respuesta_nugget> <cp> <depth> 1` (PIN rank 1: el servido la prefiere aunque el eval sea negativo). RESULTADO: 75/75 estampadas; la copia pasa de 26.649/32.625 a **26.702 posiciones / 32.685 registros** (+53/+60, 15 fusiones sin tocar counts — politica de origin respetada); CRC de cabecera OK, 26.702 CRC de grupo OK, trailer OK; el motor la carga (0 duplicados, 0 fragmentacion) y sirve en tras-1.d4. DESPLIEGUE SUPERVISADO (10-dic 22:41, sin carpetas nuevas y con limpieza inmediata): copia estampada verificada una ultima vez (header CRC OK, 0 grupos malos, 26.702 pos / 32.685 reg / 60 declaraciones) y sustituida por Mythos.exp de produccion (**1.015.617 B, sha 931eb9d2912d308e...**, sustituye a 80ddb81c...); el motor la carga en produccion: 32.685 movimientos / 26.702 posiciones, 0 duplicados, 0 fragmentacion, **served=1 en tras-1.d4 con el PIN de la linea Nugget**; sidecar .errors original intacto (36 B, viaja junto); carpeta _inyeccion_nugget ELIMINADA y ficheros de prueba temporales limpiados (nota: en `go depth 1` inmediato tras boot puede haber una carrera del cargador asincrono — con isready/sincronizacion normal no existe). TRAMPAS del camino (todas documentadas en el flujo): el escritor exige el sidecar `.errors` junto al libro (Require Sidecar: sin el, sesion solo-lectura y 'write refused'); un `go` ANTES del estampado deja la sesion en estado no-idle y bloquea exp_addmove (estampar directo tras position); la respuesta ganadora debe resolverse desde la posicion TRAS la jugada de Sungur (el primer intento la resolvio una jugada antes: 'd4d5' del peon equivocado). HERRAMIENTA PERMANENTE: **tests/exp_inject.py** (+ tests/sungur_check.py: replicador Zobrist + parser SAN) — parametrizada: `python tests/exp_inject.py --pgn match.pgn --winner <lado-ganador> --book <libro> --out <copia> [--max-ply 30 --movetime 5000 --rank 1]`; extrae las lineas ganadoras, analiza con libro vacio, estampa con PIN y verifica; los omitidos por suelo (-100 interno) quedan en el reporte (es el diseño del cargador, con mas movetime los evals se suavizan); validada de punta a punta con el mismo match | inyectado en copia; pendiente dueno: revisar con Viewer y desplegar |
| 10-dic | **sungur-errores-verificados** (diagnostico, sin cambios de codigo): el dueno pidio cruzar el match de libros `Nugget-SR vs Sungur-V1.3-101226.pgn` (600 partidas, 594 tablas, **Nugget 5 - 1 Sungur** en decisivas; Sungur perdio 4 con blancas todos por la MISMA linea y 1 con negras) contra Mythos.exp, porque las ~300 partidas de sparring finales fueron vs el bin-book Sungur. METODO: replicador Zobrist de MYTHOS en Python (position.cpp: PRNG semilla 1070372, psq<<1, LSB=side, ep solo si captura legal existe, castling[cr]) + parser SAN propio + decodificador de registros V5. VERIFICACION end-to-end: el motor sirvio (served=1) en tras-1.d4 con la clave del replicador — claves identicas. NOTA de codificacion: Move = (from<<6)+to (from en bits ALTOS), al reves de lo intuitivo; el decodificador inicial lo tenia invertido (daba jugadas retrogradas imposibles tipo Nf6-g8; corregido). RESULTADO: posiciones tras jugada de Sungur en el match: 34.210; **en el libro 1.260 unicas (30,5% del tramo plies 0-9, 7,8% del 10-19, ~0% tras ply 30 — coherente: la fase de libro es la apertura y el Experience solo guarda posiciones donde MYTHOS estaba al mover)**. ERRORES de Sungur (posiciones tras su jugada en las 5 partidas perdidas): **16/16 registradas** en Mythos.exp con depth 24-35 — Mythos recorrio esas lineas exactas en el sparring. Valores aprendidos ahi: 6 positivos / 10 negativos (mediana -46): las lineas donde Sungur cayo contra Nugget fueron localmente DURAS tambien para Mythos (que no perdio ninguna: 0 derrotas en 608) — el libro guarda la dificultad aprendida, no un castigo. Limitacion de diseño util de saber: los ERRORES del lado RIVAL en una linea que Mythos nunca enfrenta al mover (posiciones tras jugadas propias del rival... [posiciones donde el RIVAL esta al mover] no se registran jamas: el Experience es un libro de posiciones-propias) | diagnosticado y documentado |
| 10-dic | **felcity-egtb-evaluado-descartado** (sin cambios de codigo): revisado el hilo de TalkChess "Why Felicity EGTB?" (t=87080, phhnguyen/Nguyen Pham, autor de Banksia GUI) — tablebase DTM exacto de 3-5 piezas (2,78 GB recortada / 6,77 GB completa, sonda ~45 us vs 0,5-6 us de Syzygy). DECISION: **NO integrar en el motor**. Razones: (1) el propio hilo mide +0,3 Elo ±2 con NNUE y concluye que dentro de un motor Syzygy es la eleccion correcta (Mythos ya porta Syzygy upstream); (2) DTM es metrica para humanos ("mate en 19"), el DTZ50 de Syzygy es lo que una busqueda necesita para convertir bajo regla de 50; (3) colision filosofica con el Experience: inyectar conocimiento perfecto al libro contaminaria el aprendizaje desde juego real (los valores de mate ya bloqueados por H-02). Posibilidad futura NO comprometida: prober open source (github.com/nguyenpham/FelicityEgtb) como ayuda de curation en el Experience Viewer ("mate en N" junto a registros manuales de finales) — herramienta offline, sin tocar motor ni libro | evaluado y descartado para el motor |
| 10-dic | **lote-300-saturacion** (produccion real, sin cambios de codigo; motor SIN cambios: `MythOs 1.0.exe` 7d11e895..., mismo binario del 10:12). LOTES: 298 partidas el 09-dic (tras las 50 revisadas) + 310 el 10-dic = **608 desde el 18-nov** vs `SF-POLY 071226` a 120+1 — **605 tablas, 2 victorias (ambas con negras, rounds 1.1.15 y 1.1.76 del 10-dic), 0 derrotas, 1 inacabada (round 228)**; `mythos_losses` VACIO. CRECIMIENTO: 715.263 -> **1.013.689 B (+298.426, +41,7%)**; posiciones 18.749 -> **26.649** (+7.900); registros 23.068 -> **32.625** (+9.557; todos origin=0, injected=0). Rendimiento decreciente del aprendizaje: 31 registros/partida en el lote-50 vs **17,1/partida** en estos 558 nuevos — saturacion normal del libro. Los **4 registros manuales del viewer INTACTOS**; sello de cabecera sigue `6abd` (el serve re-sello UNA vez y ya no hizo falta mas); header CRC OK, 26.649 CRC de grupo OK, trailer OK (save canonico). Bandas de depth: 297 registros <20 (guardados, bajo el suelo de servicio 20 por diseño), 31.281 en 20-99, **1.047 en 100+** (era 218: el cluster de repeticiones a depth altisimo crecio x5 con las 605 tablas). El libro de Descargas fue REEMPLAZADO por el dueno con una copia del actual (18:31, byte-identico, sha 80ddb81c...) — la foto del 18-nov ya no existe en disco, solo quedan sus agregados en este fichero. Sidecar `.errors` del 17-nov sin cambios (36 B): cero vetos nuevos, coherente con 0 derrotas | desplegado y verificado en produccion (lote 608 acumulado) |
| 09-dic | **lote-50-serve-verificado** (produccion real, sin cambios de codigo): el dueno compilo el motor revertido+serve y lo desplego (`MythOs 1.0.exe` 10:12, **140.380.160 B**, sha256 `7d11e8953e70a25cf66584d9c9885bb31d36413e3ab5000fcc8de393777381b3`, contiene red 6abd y "serving all entries across networks", SIN "net file split" — los hermanos del split borrados correctamente del sphere). LOTE: 50 partidas (25 blancas/25 negras) vs `SF-POLY 071226` a 120+1 — **50/50 tablas** (patron de repeticiones triples a depth muy alto, p.ej. 0.00/245 en 35 jugadas; `mythos_losses` VACIO, 0 derrotas). CRECIMIENTO DEL LIBRO (Mythos.exp del sphere 12:49 vs el Mythos.exp previo de Descargas del 18-nov): **666.209 -> 715.263 B (+49.054)**; posiciones 17.426 -> **18.749** (+1.323, 0 borradas); registros 21.519 -> **23.068** (+1.549, todos origin=0 aprendidos por busqueda en juego; 0 eliminados, 0 modificados en pares pos+movimiento existentes); los 4 registros curados a mano con el viewer (manualRank) INTACTOS; injected=0; depth de los registros nuevos mediana 31 (piso MinDepthSave=14 respetado); cluster preexistente de depth 245 (210->218, posiciones de repeticion forzada a depth alto). INTEGRIDAD: header CRC OK, los 18.749 CRC de grupo OK, 0 magics malos, **trailer presente y verificado** = save canonico completo ocurrio. CORONA DEL SERVE: la cabecera paso de sello `bddd` (836EFCCE4FFA672F) a **`6abd` (A45D755AE9989C7F)** — la politica serve re-sello el fichero unico en el primer save SIN partir el libro, sin hermano y sin perder informacion: el flujo un-fichero-redes-rotantes queda demostrado en produccion real. Contratos vigentes **30/30** (net_policy_serve + historial_doc_sections NUEVO: extrae los 43 titulos 'Historia y cifras' de experience.cpp y exige que cada uno aparezca en docs/registro-historial.md — el documento de cifras ya no puede perderse silenciosamente; recreado 09-dic desde las anclas del codigo, sin cifras inventadas, con apendice cronologico de mediciones). CADENA CERRADA sobre el binario desplegado (copia esteril del 10:12, 7d11e895...): arnes behavioral **4/4** (protocol, accented_path, re_session, net_serve_across_nets end-to-end — bug del arnes corregido: bytearray para forjar la cabecera), perft **exacto** 4.865.609/4.085.603, **bench x3 2.469.520** ancla intacta. HALLAZGO DOCUMENTAL: experience.cpp referencia docs/registro-historial.md **43 veces** y el fichero NO EXISTE en el arbol (probable perdida con el arbol borrado del 17-nov) — recreacion o limpiar refs, pendiente dueno | desplegado y verificado en produccion (lote 50) + cadena cerrada sobre el binario desplegado |
| 08-dic | **net-split-libro-r1** (HISTORICO - aplicado y luego RETIRADO por el retroceso 09dic, ver fila anterior; funcionalidad MYTHOS propia, sin commit upstream; PENDIENTE de compilar por el dueno — soluciona el bloqueo del libro de produccion al cambiar la red). PROBLEMA: cuatro redes en 15 dias (bddd->684d->cffaa->6abd) y el diseño un-fichero-una-red del Experience (netFingerprint = fnv1a64(EvalFileDefaultName) en la cabecera V5) congela el libro de produccion en cada cambio: bajo `log` se conservan los registros pero nunca dirige/aprende; bajo `degrade` queda en solo-lectura. SOLUCION (opcion 2 elegida por el dueno): **fichero por red**. Cada apertura en runtime del `Experience File` configurado pasa por `resolve_experience_file()` (experience.cpp): sonda de solo-lectura `ExpIo::peek_book_header()` (exp_io.cpp/h — firma V5 + version + netFingerprint de la cabecera, SIN verificar CRC: una cabecera dañada no es "otra red") sobre la ruta pedida; si el sello coincide con la red de esta compilacion o el fichero no es legible/V5, se sigue igual; si esta sellado para OTRA red, el motor trabaja en el hermano "tallo [red]" ("libro [nn-6abd563d6cfa.nnue].exp", regla: sufijo " ["+net+"]" antes de la ULTIMA extension del nombre corto; hoja sin punto o con punto inicial no tiene extension; idempotente — pasar el hermano de vuelta no apila sufijos) y el fichero base QUEDA INTOCAO como archivo de su propia red: volver a esa red encuentra su libro tal como quedo. La linea de auditoria `[EXP] net file split: <base> holds a book stamped for another network (fingerprint 0x...); this session's net <net> keeps working in <hermano>` se imprime una vez por par (cache con mutex propio, segura desde cualquier fase; NO gated por Verbose — es un punto de decision del operador). CALL-SITES con resolucion: `init()` (resuelve ANTES del compare de dedupe y de load/load_forbidden_locked), `touch()` (crea/mantiene el fichero de ESTA red, no un sello nuevo sobre el base), `note_evidence_locked` (la evidencia sigue al libro activo), y los comandos admin `clean`/`defrag` SOLO cuando el objetivo ES el fichero configurado (un path explicito de un archivo de otra red conserva su significado literal). La politica `Experience Net Mismatch Policy` conserva su semantica para casos de cabecera corrupta/forged; con el split, `crossNetBook`/`staleNet` quedan como cinturon y tirantes. NATIVO (solo viewer y monitor, a peticion del dueno — el bot NO se toca): `book::resolve_per_net_book()` en common/book.cpp (misma regla byte a byte + sonda de cabecera con kDefaultNet) llamada en viewer.cpp (--book principal; --before y los diffs quedan literales) y monitor.cpp (--book; --before literal). VERIFICADO sin compilar: sintaxis limpia de exp_io.cpp/experience.cpp/book.cpp/viewer.cpp/monitor.cpp con las banderas reales del Makefile, make -n profile-build 0 errores, prueba funcional de la regla de derivacion (7 casos: extension normal, espacios, ruta con directorio, sin extension, punto inicial, idempotencia, vacia — todos ok, TU aislado con stubs), lectura real de las cabeceras V5 del arbol (BUILD/Mythos.exp sellada bddd = el caso de produccion; src/Mythos.exp sellada 6abd = se conserva tal cual). CONTRATOS: exp_contracts.py **29/29** con `net_book_split` nuevo (pin de la regla en ambos lados + los 5 call-sites + scope del bot) — sustituye al 28/28 en adelante; exp_integration.py gana el caso `net_file_split` (sesion 1 crea libro; se falsifica el fingerprint con CRC reparado; sesion 2 exige linea de split + hermano creado sellado con fnv1a64 de la red actual + base byte-identico; sesion 3 sirve del hermano sin nuevo split) — correr tras compilar: `python tests/exp_integration.py src/mythos.exe` (4/4). IMPACTO DESPLIEGUE: al pasar el binario nuevo a MYTHOS_SPHERE, el libro de produccion actual (netFingerprint de bddd) NO se toca; la primera sesion crea `... [nn-6abd563d6cfa.nnue].exp` al lado y aprende ahi — el fichero viejo queda como archivo de la era bddd. Opcional mas adelante: importar el archivo viejo con un sello nuevo NO automatico (el diseño lo prohibe a proposito: los veredictos de redes distintas no son comparables). COMPILACION NATIVA (09-dic, dueno pide compilar tools y enviarlas al sphere): viewer+monitor+selftests construidos con `mingw32-make CXX=clang++ RC=windres` sobre CLANG64 (NOTA: el g++ de mingw64 16.2.0 en esta maquina compila pero NO produce ejecutables — el Makefile declara g++/mingw64, queda CXX=clang++ como via de facto; monitor.cpp resuelve localtime_s de mingw64 time.h sin cambios de codigo). Selftests 5/5 (chess/book/parse/json_keys/units) + test_book codec 27/27 + sonda funcional de resolucion: libro sellado bddd -> hermano "... [nn-6abd563d6cfa.nnue].exp", libro sellado 6abd -> sin split. DESPLEGADAS en C:/Cutechess/Engines/MYTHOS_SPHERE como Mythos_Training_Monitor.exe (2.120.704 B, sha256 07ff89dd2e84a5abbc88e8f630ff8459ee329d469d23b14facb4028f980e5b84) y Mythos_Experience_Viewer.exe (2.268.672 B, sha256 ccc069d87488d4da3f43f569f911bb239517bdd414fa9a7af4ad4363f336cde2), estaticas, junto al libro de produccion (Mythos.exp, 666.209 B, sellado bddd, INTACTO). El sphere queda SIN motor: el despliegue del binario del motor (compilacion del dueno con el net-split) es lo que activa el hermano per-red en produccion. DESPLIEGUE Y VERIFICACION DEL MOTOR (09-dic 00:40, dueno compilo con clang 23.1.7 post-actualizacion de msys2): `MythOs 1.0.exe` en MYTHOS_SPHERE **140.384.768 B**, sha256 `8e3890822a5fe4d11fa1629fbe7fee278a0283b5352cb12fe86fdbd3767a6a1d`, estatico, contiene red `nn-6abd563d6cfa.nnue`, "evidence capped at" y "net file split"; contratos **29/29**, arnes behavioral **4/4** (protocol, accented_path, re_session y net_file_split de punta a punta contra el binario real), perft **exacto** 4.865.609 / 4.085.603 (KIWIPETE KQkq: con rights mal escritos en el comando salio 3.782.626 — error del comando, no del binario), **bench x3 2.469.520 IDENTICO al ancla vigente** (NPS 987.018-996.577; el salto clang 23.1.4->23.1.7 NO movio la firma). Ensayo de produccion con COPIA del libro del sphere (sellado bddd, 666.209 B): linea `[EXP] net file split` correcta, base byte-identico comprobado, sidecars (.errors/.lock) nacen en el hermano; el hermano .exp se crea con el primer aprendizaje real (depth >= 14), demostrado por el caso net_file_split | HISTORICO: aplicado y verificado el 09-dic (motor 8e389082..., arnes 4/4 con net_file_split, bench 2.469.520 intacto), luego RETIRADO el 09-d por decision del dueno (ver fila anterior) |
| 08-dic | **commits-upstream-08dic** (8 commits, los 8 integrados; PENDIENTE de compilar por el dueno). FUNCIONALES (2, con bench upstream): **a37ad9c unificar la clave del capture history** (3231254, autor cDurham): `CapturePieceToHistory` pasa de `Stats<i16,...>` a `MultiArray<CaptureHistoryEntry(=StatsEntry<i16,10692>), PIECE_NB, SQUARE_NB, 2, PIECE_TYPE_NB>` + helper libre `capture_entry(history,pos,m,threats)` (history.h) — los 7 usos pasan por el helper y `Stack` cambia `captureToAttacked(bool)` por `captureEntry(CaptureHistoryEntry*)` enlazado en do_move (con capture) — LMR/statScore/malus/updates usan `*captureEntry`;el update_all_stats también simplificado (sin movedPiece/capturedPiece locales). **a0eb0b7 red por defecto -> nn-6abd563d6cfa.nnue** (2429098): evaluate.h + kDefaultNet de book.cpp actualizados; red descargada a src/ (138.360.528 B, sha256 6abd563d6cfa... = autentica; la cffaa previa ya no estaba en src, el dueno la limpio). NO FUNCIONALES (6): **feb944e revert #7379**: el else-if del nulo casi-fallado vuelve a `nullValue < beta && nullValue >= beta - 57 && depth >= 2` (revert del 15ee71a del 6-dic, era insuficiente). **8ba621c esperar stop/ponderhit sin movimientos legales** (search.cpp start_searching): tras onUpdateNoMoves, `while (!threads.stop && (ponder || infinite)) {}` antes de onBestmove — el engine ya no contesta bestmove inmediato en ponder/infinite sin movimientos. **7924889 PV vacio tras stop inmediato**: `RootMove(m)` rellena tambien `previousPV` con el movimiento. **298f83a borrar el workflow de Clang-Format** (.github/workflows/clang-format.yml eliminado del arbol — los demas workflows de CI quedan intactos). **4c3a14e orden de PVs decisivas en MultiPV con TBs** (iterative_deepening): con rootInTB y multiPV, orden por tbRank con comparador tbRank>tbRank si no a<b, y los tbRank de mates/mated se corren al extremo (max/min contra rootMoves[0]/[i]) antes del sort; sin TB sigue el stable_sort simple. **d1579d7 evitar recalcular la acumulacion de threat/pp para cambios de bloque y movimientos de rey** (nnue_accumulator.cpp/h, NFC, ~370 lineas + AUTHOR cDurham): caching/condiciones nuevas para no rehusar? ni recalcular en dirty changes block-adjacent y king moves; se aplico con git apply limpio. VERIFICADO sin compilar: make -n profile-build completo (shell login CLANG64, 0 errores), contratos 28/28 (incluido native_net_identity con la nueva red), perfiles balanceados, cero captureToAttacked restantes. IMPACTO ANCLA: los 2 funcionales (capture key unificado + red) mueven el bench 2.686.236; perft debe seguir exacto 4865609/4085603. TERCERA red en 9 dias (684d->cffaa->6abd): la advertencia del libro de produccion (fingerprint de nn-bddd9d57eb87) sigue igual. | **compilado y VERIFICADO** (binario `src/mythos.exe` del 08-dic 23:19: **140.353.536 B**, sha256 `0dd7a6953b8696fb7bb08445139bb755...`, estatico, **red nn-6abd563d6cfa.nnue**; contratos **28/28**, arnes behavioral **3/3**, perft **exacto** 4.865.609/4.085.603; **bench NUEVO ANCLA 2.469.520** x3 identico, NPS 1.003.054-1.010.855 a 1 hilo; -8,1% nodos frente a 2.686.236 — la red nueva reordena el espacio de busqueda, patron ya visto con cada cambio de red; el capture key unificado no altera el resultado por si solo). Despliegue pendiente (dueno) | compilado+verificado; despliegue pendiente (dueno) || 06-dic | **commits-upstream-06dic** (8 commits; PENDIENTE de compilar por el dueno). FUNCIONALES (2, con bench upstream): **4b89b17 simplificar la condicion de rootDepth del extensor de PVs** (2527516): `if ((rootNode && rootDepth >= 2))` -> `if (rootNode)` en el bloque newDepth de la iteracion raiz. **12e8077 eliminar failHighRecovery** (2838585): fuera la variable y sus tres usos en iterative_deepening (reset `!pvIdx` al inicio de iteracion, ajuste `rootDepth - failedHighCnt - failHighRecovery - 3*(searchAgainCounter+1)/4`, y el "Gradually increase depth after reduced depth search"); el depth ajustado queda `max(1, rootDepth - failedHighCnt - 3*(searchAgainCounter + 1)/4)` — se conserva el comentario TM/MultiPV local adyacente. NO FUNCIONALES (6): **ee88917 assert de Skill Level tras iteracion abortada** (search.cpp, en el bloque de picks suboptimos del 20-nov): si el score del root move es -VALUE_INFINITE (iteracion abortada), se restaura `previousScore/previousPV` como valor mostrado con `inexactLower=true` si `previousScore` es perdida y `previousScore < bestScore`; si hay score real, el comportamiento de antes pero tambien fijando `inexactUpper=false` (RootMove ya tenia previousPV en MYTHOS, search.h:167 — la extension TM local lo usa). **c21ee1e eliminar OutputScale** (network.cpp/nnue_architecture.h/nnue_common.h): `positional / OutputScale` -> `positional` y `multiplier = 600 * OutputScale` -> `600` — se cancela exacto (misma escala), `constexpr int OutputScale = 16` fuera. **a810b92 widening de pesos int8 de 16 en 16 en builds SSE2** (nnue_accumulator.cpp: camino plain-SSE2 con signos via `_mm_cmpgt_epi8` y unpack con signos; muerto en AVX2, se porta por integridad). **15ee71a condicion redundante fuera**: `else if (nullValue >= beta - 57 && depth >= 2)` (el `nullValue < beta` ya lo da el else del NMP). **28dd41c fuera la declaracion adelantada de scale_evaluation** (evaluate.cpp): `static Value scale_evaluation(...)` definida ANTES, y `Eval::evaluate` movida DESPUES de ella; DIVERGENCIA CONSCIENTE PRESERVADA: `Eval::evaluate` sigue envolviendo con `apply_ambition(...)` (feature Ambition r3 local; la fwd decl de apply_ambition se conserva porque su definicion va mas abajo). **86b3f20 eliminar -lrt** (Makefile): todo el bloque add_lrt y el `-lrt` de UNIVERSAL_FINAL_FLAGS (Linux) fuera; en windows el add_lrt ya era no, cambio sin efecto para el build del dueno. VERIFICADO sin compilar: make -n profile-build completo en shell login CLANG64 (0 errores), contratos 28/28, condicionales make 195/195, perfiles balanceados. | **compilado y VERIFICADO** (binario `src/mythos.exe` del 08-dic 23:12: **140.341.760 B**, sha256 `0a0e089361a99c606d7d0b5ef2167d5...`, estatico, red nn-cffaa7088d7d.nnue; contratos **28/28**, arnes behavioral **3/3**, perft **exacto** 4.865.609/4.085.603; **bench NUEVO ANCLA 2.686.236** x3 identico, NPS 1.022.159-1.031.580 a 1 hilo — primera vez que se supera el millon de nodos por segundo en nuestra medicion estandar; +43,6% nodos frente a 1.908.596, dominado por la eliminacion de failHighRecovery y la simplificacion del extensor de raiz). Despliegue pendiente (dueno) | compilado+verificado; despliegue pendiente (dueno) || 29/30-nov | **commits-upstream-29-30nov** (7 commits; PENDIENTE de compilar por el dueno). FUNCIONALES (5, con bench upstream): **eb0403f subdividir capture history por atacado-a** (1519946): `CapturePieceToHistory` gana dimension `[piece][to][atacado-a][piezaCapturada]` (history.h, +2 en Stats), indexada por `bool(pos.threats_by(ALL_PIECES) & to)` — contiene la casilla de destino tras el movimiento entre las amenazas del rival; movepick.cpp genera `threats` para CAPTURES y usa el indice, `for (const Move move : ml)`; search.cpp: `Stack::captureToAttacked` nuevo (bool, search.h) llenado en `do_move` (con capture) y a false en `do_null_move`; usos en LMR (captHist con `toAttacked` recalculado), statScore de capturas (`ss->captureToAttacked`), malus previo (`(ss - 1)->captureToAttacked`) y update_all_stats (threats local, bonus 1423/1024 y malus 1380/1024 con el indice nuevo). **cc5e425 bump de la profundidad del historial cuando el eval estatico no previo el mejor valor** (1537832): `update_all_stats(..., depth + (!ss->inCheck && ss->staticEval <= bestValue), ttData.move)`. **96b1f64 reducir profundidad tras un nulo casi fallado** (1473344, nuevo autor AnvilFx): en el NMP, `else if (nullValue < beta && nullValue >= beta - 57 && depth >= 2) depth--;` mas el ajuste del umbral NMP a `- 14 * depth - ... + 368`. **39a2bc7 omitir ajustes LMR a profundidad 1 en nodos no-PV** (autor Penne_Ponne; sin bench — el patch lo declara como mejora de claridad con cambio funcional`: el bloque LMR entero queda envuelto en `if (PvNode || depth > 1) {}` — a depth 1 no-PV r queda base). **6808f78 red por defecto -> nn-cffaa7088d7d.nnue** (1436418): `EvalFileDefaultName` en evaluate.h + kDefaultNet de native/common/book.cpp actualizados (contrato native_net_identity verde); red descargada a src/ (138.360.528 B, sha256 cffaa7088d7d... = autentica; la nn-684d0e60e71d previa ya no esta en src, el dueno la elimino). NO FUNCIONALES (2): **14708a2 fuera condicion implicita en update_all_stats**: `if ((ss - 1)->moveCount == 1 + (ss - 1)->ttHit && !pos.captured_piece())` (se quita `&& prevSq != SQ_NONE` — implicita porque moveCount==1 +ttHit ya la exige); **acfa0bb simplificar partial_insertion_sort() y MoveSorter** (movepick.cpp, AVX-512: fuera splat_extmove, sortedValues/sortedMoves estaticos, insercion via below/_mm512_min_* en vez de expand/masks). ADVERTENCIA BOOK ACTUALIZADA: tercera red nueva en 8 dias — el sidecar del libro sigue leyendose de otra red si el dueno despliegue esta compilacion; mismo analisis que la fila 26-nov. VERIFICADO sin compilar: make -n profile-build completo (shell login CLANG64, 0 errores — rutas relativas post-fix del 27/28-nov), contratos 28/28, perfiles balanceados. IMPACTO ANCLA: los 5 funcionales mueven el bench 1.908.596; perft debe seguir exacto 4865609/4085603 | compilado pendiente; re-anchor de bench previsto || 27/28-nov | **commits-upstream-27-28nov** (porte de 9 commits: 8 integrados + 1 saltado con causa; PENDIENTE de compilar por el dueno). FUNCIONALES (3, con bench upstream): **5bdfd3e no tratar valor TT faltante como > alpha en el LMR de ttPv** (1291032): `r -= 3023 + PvNode * 1004 + (is_valid(ttData.value) && ttData.value > alpha) * 885...`; **ef09b98 evitar PVs de un solo movimiento en iteraciones completadas** (1664096): la extension `newDepth = max(newDepth,1)` tambien dispara con `(rootNode && rootDepth >= 2)`; **7a41728 ajuste de parametros VVLTC** (1627791): ~30 constantes de search.cpp (lmr_divisor 2989+6*(d-9)*(d-8), pesos de correccion 14120/9650/12401, nonPawnWeight 179, continuation 124/32, lowPlyHistory.fill(105), mainHistory *720/1024, delta /11172 y +49, captureHistory.fill(-731), pawnHistory -1292, ttMoveHistory=-40, bonusScale -235//109/431, futilityMult 87, NMP 390, qsearch 702/322, continuationCorr 8335/8337/6237 y base 76511, statScore capturas (973+124*)/128, r 1057/257/1061/1154/1909, 429/4096, 268/(256d+286), doDeeper +58, 1305, 1244, umbrales 5114/5309, 948/-786, evalDiff -191..177 *10, pawn_entry *14, allNode 339, -553, etc.). NOTA: el resultado final de la linea ttPv LMR queda `r -= 3188 + PvNode * 986 + (is_valid(ttData.value) && ttData.value > alpha) * 889 + (ttData.depth >= depth) * (834 + cutNode * 933)` — 3188/986/889/834/933 son los valores VVLTC upstream del 28-nov (coinciden con lo que quedo tras el tweak; no es tune local). NO FUNCIONALES (5, aplicados con git apply limpio): **6d8ba95 shrink de tablas deslizantes** — DualMagic reducido a {maskDiag,maskAntidiag,maskFile,square} (fuera maskNone/r/rr/rankAttacksLookup/shift como campos; RankAttacks reindexada [occ6][file]), both_attacks_bb pasa a funcion libre `Attacks::both_attacks_bb(s,occ)` (AVX2: bswap por lane con shuffle reordenado, bishop=OR de las 2 diagonales del lane 0, file=lane 1 | rankAttacks; wasm igual en 2 lanes; escalar: rr=byteswap_bb(m.square), la hiperbola resta square no 2*square porque las mascaras de rayo excluyen el origen), DiagBB/AntiDiagBB ELIMINADOS y diag_bb/antidiag_bb renombrados a diag_mask_bb/antidiag_mask_bb (devuelven DualMagics[s].maskDiag/maskAntidiag; movegen.cpp actualizado; los 5 usos de both_attacks_bb en position.cpp siguen validos con la firma nueva); **480f76f pawn_single_push_bb unificado con pawn_push** (bitboard.h, 1 linea); **8f523c5 fuera el check de en-passant muerto en evasiones** (movegen.cpp: el ep no puede resolver un ja descubierto, la condicion `(target & (epSq + Up))` sobraba); **1af972e pares NNUE cero omitidos en SSE2** (affine_transform_sparse_input.h: ChunkSize=2 y camino SSE2 propio con packs_epi16/movemask/madd, +AUTHORS Luis Josue Cortes Anzurez; en builds AVX2 de MYTHOS no se compila, se porta por integridad); **e24209a ficheros de compilacion a src/temp_builds** — scratch_prefix=temp_builds/: PGOBENCH.out, MYTHOS.profdata y los .cmd de .o/enlace viven en temp_builds (cmd_file con scratch_prefix, mkdir del directorio en build_and_record, link_scratch mueve .ltrans/.lto/.res tras enlazar — solo comp=mingw, la via clang del dueno no dispara, objclean/profileclean actualizados, $(TEMP_DIR) reubicada junto al enlace, regla conjunta clang-profile-use icx-profile-use con prerequisito del dir). SALTADO CON CAUSA: **2e01e79 remove leftover temporary build files** — upstream BORRA src/.build_*.txt porque su repo SI es git; en MYTHOS esos ficheros son el relevo del GIT_* (arbol sin git, adaptacion documentada en la fila 25-nov) y se CONSERVAN. VERIFICADO sin compilar: make -n misc.o y make -n MythOs (dry-run) con record=temp_builds/.<obj>.o.cmd y enlace completo con exp_io.o. CORRECCION DEPORTES del dueno (29-nov... 08-dic): el dueno intento compilar y make fallo con `/c/msys64/home/Antonio: Is a directory` — CAUSA raiz encontrada y corregida: la adaptacion del 25-nov ponia TEMP_DIR/UNIVERSAL_EXE con $(CURDIR) ABSOLUTO (tema espacios en ln -s), pero la linea `-include` de los ficheros .cmd del 29->29-nov (29f9cb7) NO SOPORTA ESPACIOS en la ruta — con CURDIR=`.../Antonio Calzada/...` make partia el include en el espacio y tomaba /c/msys64/home/Antonio como objetivo (es un directorio). FIX: TEMP_DIR/UNIVERSAL_EXE/UNIVERSAL_SRC_DIR vuelven a RELATIVOS (temp_builds, universal, $(EXE)) como el upstream; el ln -s del slice y el cd "$(CURDIR)" de net.sh conservan la forma absoluta entre comillas (solo usos que pasan por shell, no por make). | **compilado y VERIFICADO** (binario `src/mythos.exe` del 08-dic 23:00: **140.350.464 B**, sha256 `60c21cac987f6329f69722affc00bfb5...`, estatico, red nn-684d0e60e71d.nnue; contratos **28/28**, arnes behavioral **3/3**, perft **exacto** 4.865.609/4.085.603; **bench NUEVO ANCLA 1.908.596** x3 identico, NPS 918.035-971.295 a 1 hilo). El salto (+35.4% frente a 1.409.532) es el agregado de los tres commits funcionales — sobre todo el extensor de PVs de iteraciones completadas y los pesos VVLTC. Busqueda `go depth 20` de humo da bestmove. Despliegue pendiente (dueno) | compilado+verificado; despliegue pendiente (dueno) |; contratos 28/28; perfiles balanceados. IMPACTO ANCLA: los 3 funcionales mueven el bench 1.409.532 (los VVLTC y el PV extensor son grandes); perft debe seguir exacto 4865609/4085603 | compilado pendiente; re-anchor de bench previsto || 25-nov | **commits-upstream-25nov** (porte de los 6 commits del upstream del 25-nov, sobre el arbol 20+21+22+26-nov + back-port 17-novT; PENDIENTE de compilar por el dueno). (1) **54845c3 futility para promociones en qsearch** (FUNCIONAL, bench upstream 1380383, PR #7350): se quita `&& move.type_of() != PROMOTION` del bloque de poda futility/moveCount en qsearch — las promociones ya no estan exentas; el resto de la condicion no cambia. (2) **d0401bd cache de repeticiones look-behind** (NO funcional upstream; PR #7347): `StateInfo::pliesFromNull` (int) se sustituye por `u16 repWindow`, que vale `min(repWindow+1, MAX_HIST-1)` en do_move, se pone a 0 en las dos ramas de reseteo de rule50 Y en do_null_move — es decir, ya incorpora de fabrica la cota `min(rule50, pliesFromNull, MAX_HIST-1)` que el 21-nov (`aa6a767`) ponia a mano en los tres walks; los walks (`do_move` repeticion, `has_repeated`, `upcoming_repetition`) pasan a iterar sobre `repWindow` directo; `plies_from_null()` -> `rep_window()`; `is_shuffling` en search.cpp usa `rep_window()`. MYTHOS conserva su comentario local del piecePlacement dentro del walk (upstream lo quito en su version; texto sin efecto). (3) **65a6fa7 ramas nulas muertas en Worker::do_move** (NO funcional, PR #7348): `Stack* ss` -> `Stack& ss` en `do_move` (search.cpp y search.h), se eliminan los `if (ss != nullptr)` (el llamador root garantiza ss valido); los 3 call sites pasan `*ss` (probcut, search, qsearch); el cuerpo usa `&ss` para los prefetches a -1/-3/-5 y `ss.continuationHistory` con `pc`/`to` ya calculados. (4) **81c8651 comentarios obsoletos e includes sin uso** (NO funcional, PR #7346): AUTHORS +"Shreeyans Dodda (ShreeyansD)"; numa.h sin `<atomic>` ni `<sstream>`; shm.h sin `<iomanip>` ni `<sstream>` (verificado: sin usos reales en MYTHOS); search.cpp: 3 comentarios (Step 23 "best move and history stats", "Bonus for the prior quiet move", "Bonus for the prior capture"). (5) **d911805 tablas constexpr** (NO funcional, PR #7339): LineBB/BetweenBB/inverse_RayPassBB/DiagBB/AntiDiagBB dejan de ser arrays rellenados por `Attacks::init()` y pasan a `extern constexpr` (SquarePairBB/SquareBB = std::array; BetweenBB por formula sobre LineBB, inverse_RayPassBB por mascara de rango) — `init()` desaparece junto con su llamada/include en main.cpp; `attacks_bb(pt,s,c)` ahora `constexpr`; full_threats.cpp usa `attacks_bb(pt,from,BLACK/WHITE)` en vez de PseudoAttacks por color; position.cpp: generate_repetition_table usa `attacks_bb(type_of(pc),s1)` y update_piece_threats usa `attacks_bb(pt,s,color_of(pc))`/`attacks_bb(KNIGHT,s)`; tbprobe.cpp idem KING + fuera `<array>`; Makefile SIN `-fconstexpr-steps/-fconstexpr-ops-limit` en las 5 marcas (clang incluida — la via del dueno). Aplicado con git apply (excepcion main.cpp, portado a mano por include list local distinta). (6) **29f9cb7 reconstruir cuando cambian los comandos de compilacion/enlace** (NO funcional, PR #7349): Makefile reestructurado — `VPATH` -> `SOURCE_DIRS`; fuera `DEPENDFLAGS`/`.depend` (dependencias implicitas via `-MMD -MP -MF .<obj>.o.cmd.tmp -MQ`); maquina de ficheros `.cmd` (escape_cmd/cmd_file/cmd_record/check_force/make_short_flags/make_inspection/build_and_record) + `.DELETE_ON_ERROR` + `.SECONDEXPANSION`: cada .o y el enlace guardan su comando completo (+compilador+version) y si cambia se reconstruye aunque el .o exista; misc.o lleva `git_metadata`/`compile_date` por target-specific; red por `network_file` leido de evaluate.h (network.o/nnue/network.o deps); objclean limpia .o/.cmd (MYTHOS/MYTHOS.exe conservados); analyze con ANALYZE_ONLY=yes; SAVE_TEMPS clang no-Windows via `-Wl,-plugin-opt=obj-path`; seccion universal adaptada (arch-defmain -> arch-ldflags + SLICE_MAIN_SHIM, OBJCOPY junto al compilador, NET_SENTINEL con sufijo EMBED_DIR_SUPPORTED, slice/embed/entry/universal-link via build_and_record). ADAPTACION MYTHOS (documentada): arbol SIN git -> GIT_SHA/GIT_DATE/GIT_DIFFINDEX toman su valor de los .build_*.txt estaticos (sha=20261125, fecha=20261125) para que los comandos guardados en .cmd no cambien a diario (si no, COMPILER_DATE diario forzaria recompilacion total); TEMP_DIR/UNIVERSAL_EXE/ln -s conservan la forma $(CURDIR) local (ruta con espacios); slice pasa NNUE_EMBED_OBJ como variable; exe MYTHOS/MYTHOS.exe en objclean. VERIFICADO sin compilar: `make -n misc.o` y `make -n MythOs` (dry-run) producen el comando completo con -DGIT_SHA=20261125 -DGIT_DATE=20261125, record de .cmd y enlace con exp_io.o; contratos 28/28; perfiles balanceados en 13 ficheros. IMPACTO ANCLA: solo (1) es funcional — el bench 1.277.709 del 22-nov se moverA levemente; perft debe seguir exacto 4865609/4085603 | **compilado y VERIFICADO** (el mismo binario del 08-dic 22:31, 140.352.000 B, sha256 `01b854864c...`: esta tanda y la del 26-nov compilan juntas; contratos 28/28, arnes 3/3, perft exacto, bench ancla 1.409.532 x3 identico; el aporte del futility-promo queda dentro del salto agregado del arbol) | compilado+verificado || 26-nov | **commits-upstream-26nov** (porte de los 5 commits del upstream del 26-nov sobre el arbol 20+21+22-nov + back-port 17-novT; PENDIENTE de compilar por el dueno). (1) **7f531dc Split pawn correction history based on Queen(s)** (FUNCIONAL, bench upstream 1546769, PR #7351): `CorrectionBundle::pawn` pasa a `pawn[2]` "indexed by queen exists" (history.h; `fill` inicializa ambos), y search.cpp indexa con `pawn[bool(pos.pieces(QUEEN))]` en `correction_value` (pcv) y en `update_correction_history` — la correccion de peones aprende dos historiales: con y sin damas en el tablero. (2) **8833740 Remove correlation term from evaluation scaling** (FUNCIONAL, bench upstream 1128273, PR #7355): `scale_evaluation` pierde el termino de correlacion con `simple_eval` — `int v = nnue;` + escala material + regla 50 + clamp TB; `simple_eval()` (helper estatico) eliminada; MYTHOS divergencia consciente: se CONSERVA `#include <cstdlib>` (upstream la quita) porque el `apply_ambition` local usa `std::abs(int)`; `<cmath>` si se quito. (3) **8d4320f Simplify castling rights verification in Position::set** (NO funcional, PR #7345): el bloque de enroques de `Position::set` (position.cpp ~462) se reescribe con `between_bb`: valida `upper` en KQ/A-H, rey obligado en fila de origen entre columnas B-G (si no, `continue` sin error), rook = interseccion con el segmento rey-borde para K/Q o la casilla nombrada por letra (msb para K, lsb para Q); se porta tambien la nota de que es equivalente en comportamiento. (4) **6ae0e8f Skip array size header for trivially destructible types** (PR #7354): `memory.h` anade `array_header_size<T>` (0 si trivialmente destruible, `max(sizeof(usize), alignof(T))` si no) + `#include <iterator>`, y `memory_deleter_array` usa `array_header_size<T>` en vez del offset constante — ahorra 8 bytes por array de tipos triviales y no destruye en bucle cuando no hace falta. (5) **d60859c Update default net to nn-684d0e60e71d.nnue** (FUNCIONAL, bench upstream 1649746, PR #7353): `EvalFileDefaultName` -> "nn-684d0e60e71d.nnue" y el mismo literal en `native/common/book.cpp::kDefaultNet` (contrato `native_net_identity` compara ambos y sigue en verde 28/28). REPERCUSION MYTHOS: (a) el Makefile lee el nombre de evaluate.h, la red ya esta descargada en src/ (138.360.528 B, sha256 684d0e60e71d... = nombre estandar = autentica); (b) **el Experience graba `netFingerprint = fnv1a64(EvalFileDefaultName)`** — el libro de produccion (fingerprint de nn-bddd9d57eb87) pasara a leerse como "escrito para otra red": veto de escritura y aprendida congelados para ese sidecar (diseno un-fichero-una-red); el dueno decide si renueva el libro o mantiene la red vieja en produccion con `Experience File` intacto. ANCLA: (1)+(2)+(5) son funcionales — el bench 1.277.709 del 22-nov SE MOVERA; re-anchor con la medicion del binario nuevo (perft debe seguir exacto 4865609/4085603) | **compilado y VERIFICADO** (binario `src/mythos.exe` del 08-dic 22:31: **140.352.000 B**, sha256 `01b854864c25605010f61232db519744...`, estatico, **red nn-684d0e60e71d.nnue** dentro; contratos **28/28**, arnes behavioral **3/3**, perft **exacto** 4.865.609/4.085.603; **bench NUEVO ANCLA 1.409.532** x3 identico, NPS ~926k a 1 hilo en la corrida despejada; el resto de corridas 440-543k por carga de la maquina). El salto de nodos (+10.3% frente a 1.277.709) lo explican los tres cambios funcionales del 26-nov — sobre todo la red nueva —, no el futility del 25-nov, que mueve poco. ADVERTENCIA BOOK: al ser esta la primera compilacion con la red nueva, el sidecar del libro de produccion (netFingerprint de nn-bddd9d57eb87) pasara a leerse como de otra red: escritura y aprendida congeladas para ese fichero (diseno un-fichero-una-red); el dueno decide si renueva el libro. Despliegue pendiente (dueno) ||| 22-nov | **commits-upstream-22nov** (porte de 3 commits del upstream del 22-nov sobre el arbol con las tandas 20+21-nov y el back-port 17-novT ya dentro; PENDIENTE de compilar por el dueno). (1) **3e8fde7 clamp a la contribucion static-eval en la reduccion NMP** (`search.cpp`, FUNCIONAL, bench upstream 1210779): `Depth R = 7 + depth / 3 + std::clamp((ss->staticEval - beta) / 256, 0, ss->ply / 2) - int(threadIdx & 1)` — reemplaza el `std::max(...,0)` sin techo; upstream: arregla matetrack (mate -2 que tardaba 30 min ahora en segundos). (2) **aa49a24 remove optimism** (FUNCIONAL, bench upstream 1138730): `Eval::evaluate` pierde el parametro `optimism` (evaluate.cpp/h), `scale_evaluation` queda `nnue + nnue * correl / 65536` (sin el termino optimism) y su comentario ahora dice material+rule50; `search.cpp` borra `Color us = rootPos.side_to_move()` (quedo sin otro uso) y el bloque `optimism[us]/[~us]` de iterative_deepening, y `Worker::evaluate` llama sin optimism; `search.h` borra `Value optimism[COLOR_NB];`. DIVERGENCIA CONSCIENTE/PRESERVADA: MYTHOS conserva `apply_ambition(...)` envolviendo `scale_evaluation` (feature Ambition r3 propia, independiente del optimism upstream; `trace` llama `scale_evaluation(nnue, pos)` a secas como upstream). (3) **82d83dc SIMD128 en wasm para sliders** (attacks.h, NO funcional en x86; aplicado con `git apply` limpio): bandera `__wasm_simd128__` junto a la AVX2 en both_attacks_bb (byteswap por lane con wasm_i8x16_shuffle; bishop en 2 lanes [diag,antidiag], rook con load64_zero). En builds AVX2 como el de MYTHOS es codigo muerto, se porta por integridad del arbol. IMPACTO ANCLA: los (1)+(2) son funcionales — el bench local 1.336.179 SE MOVERA; se re-ancla con la medicion del binario nuevo (perft debe seguir exacto: 4865609/4085603) | **compilado y verificado** (binario `src/mythos.exe`: 140.256.256 B, sha256 `5488c489e350134b8312d3a6e9a2e5...`, build 18:2x del 07-dic, estatico, red nn-bddd9d57eb87): contratos **28/28**, arnes behavioral **3/3** (protocol + accented_path + re_sesion), perft **exacto** en ambas anclas (4.865.609 / 4.085.603); **bench NUEVO ANCLA 1.277.709** (x3 identico) — movimiento esperado por los dos commits funcionales (clamp NMP + remove optimism): -4.4% nodos frente al 1.336.179 del arbol anterior, NPS 884.227-908.108 a 1 hilo | compilado+verificado; despliegue pendiente (dueno) || 21-nov | **back-port-lote-17novT** (re-aplicado: la copia fuente de la tarde del 17-nov se perdio con el arbol borrado, así que el lote se re-implementa desde la especificación documentada sobre el arbol con las tandas del 20+21-nov ya dentro). (1) **exp_io split**: `src/exp_io.h` (declaraciones, contratos grabados) + `src/exp_io.cpp` (impl); `namespace ExpIo`; Makefile `SRCS` +`exp_io.cpp`; `experience.cpp` incluye `exp_io.h` y `using namespace ExpIo` dentro de `namespace Experience` — SIN cambios en los call-sites existentes. Migrados: process_temp_dir/lock_fallback_path/lock_open_and_hold/book_lock_acquire/book_lock_release/fsync_file/replace_file_atomic/FileFingerprint/file_fingerprint/read_u16_le/read_u32_le/ReplaceAttempts*; se quedan en experience.cpp el registro de sesion (g_lockReg) y el trio CRC (remove_valid_crc/file_size_matches/truncate_verified_trailer), ahora con aperturas utf8. (2) **rutas no-ASCII**: helpers en misc.h/misc.cpp (`Mythos::path_from_utf8` via MultiByteToWideChar estricto, `utf8_from_path`, `utf8_from_wstring`, `os_open`=_wopen); todas las aperturas del subsistema (loader, fstream de append, sidecar x2+temp, evidence, viewer tail, fingerprints, file_size/remove/exists, _sopen_s->os_open x4, backup_book fs::path) pasan por `path_from_utf8(...)`; **GetTempPathW** en exp_io (nadie queda con la version A); MoveFileExW ya de la etapa B1 reusa path_from_utf8. (3) **durabilidad**: `fsync_parent_dir()` tras el rename POSIX (Windows lo cubre MOVEFILE_WRITE_THROUGH); fsync_file Windows RDWR (FlushFileBuffers lo exige) / POSIX O_RDONLY; rename()->fsync_parent_dir(destPath). (4) **tope de .evidence** (punto 4): MaxEvidenceBytes=4 MiB con sonda de tama
o UNA VEZ por flush, aviso unico una vez; nota de fila SOLO formatea y encola en RAM (MaxEvidencePendingBytes=64 KiB, desborde descartado y contado, evidence_drop_overflow_locked); `evidence_flush_pending()` al FINAL de reset_game FUERA del experienceMutex (cuerpo dentro de un ambito interior); `evidence_flush_pending_locked()` para el cambio de libro (unico I/O bajo cerrojo, cotas documentadas); epoch-refusal temprano no abandona filas (cola acotada, siguiente boundary limpia). (5) **tests**: exp_contracts.py lee `IO_SUBSYS` = experience.cpp+exp_io.cpp+exp_io.h y llega a **28/28** con `evidence_outside_lock` y `durable_replace` nuevos; exp_integration.py re-creado como micro-arnes v2 de 3 casos (protocol//accented_path/re_sesion con served>=1 usando `Experience Book Min Depth 0` y `stop` antes de exp_addmove). VERIFICADO sin build: contratos 28/28, llaves balanceadas, 0 referencias huerfanas (_sopen_s=0 fuera de comentarios, GetTempPathA=0). El `mythos.exe` actual (sha 2c7a894d...) es PRE-back-port y FALLA en ruta acentuada (errores y lock en el dir por defecto) como se esperaba; **el dueno debe recompilar** y re-correr ambos arneses (protocol puede correr ya; acento/re_sesion validan el fix contra el binario nuevo) | **compilado y VERIFICADO** (binario nuevo `src/mythos.exe`: 140.258.304 B, sha256 `993754c4e4e17333af51bb880db1...`, build 17:44:15, estatico, red `nn-bddd9d57eb87.nnue`): contratos **28/28**, arnes behavioral **3/3** (protocol, accented_path con libro creado y SERVIDO en `nñ\libro de análisis\` — dos niveles no-ASCII, `served_pct=100` — y re_sesion), perft **exacto** en ambas anclas (4.865.609 / 4.085.603), bench **1.336.179** (x3 identico, NPS 959.209-946.302 a 1 hilo), `Experience::inject_move` refusals y save-on-quit correctos; nota de calibracion del arnes: `exp_addmove` exige el motor INACTIVO (esperar bestmove) y depth >= MinDepthSave=14 para sobrevivir al piso de persistencia al guardar; el corazon del fix (lock+sidecar+libro+aprendizaje en rutas no-ASCII) demostrado end-to-end. Sin desplegar | compilado+verificado; despliegue pendiente (dueno) || 21-nov | **commits-upstream-21nov** (porte manual de 11 commits del upstream del 21-nov sobre el MISMO arbol del 17-nov que ya lleva la tanda del 20-nov; **PENDIENTE de compilar/desplegar por el dueno**). El grande: **436a73c ring buffer de StateInfo** — `Position` posee `stateInfos[MAX_HIST]` (MAX_HIST=512, nuevo en types.h) y `stateIdx` u16; `do_move/undo_move/do_null_move/undo_null_move` recorren el anillo con modulo `(stateIdx ± 1) & (MAX_HIST-1)`, `set()` ya no toma `StateInfo*` (memset propio del Position) y desaparece `StateListPtr`/`std::deque<StateInfo>`/`rootState` de engine/thread; los caminos de repeticion se indexan al anillo (y `aa6a767` acota `end = min(rule50, pliesFromNull, MAX_HIST-1)` en los tres walks para no leer estados envueltos); `copy_state_infos()` copia el anillo completo a `rootPos` de cada hilo (thread.cpp) y `syzygy_extend_pv` camina sobre un `unique_ptr<Position>` propio que nunca se deshace (el PV puede superar MAX_HIST). Callers adaptados: search.cpp/h (Worker::do_move/do_null_move sin `StateInfo&`, probe singular, nulos, PV), engine.cpp (trace_eval con unique_ptr), uci.cpp (7 comandos EXP + legal), perft.h, syzygy/tbprobe.cpp (TBTable con unique_ptr, `StateInfo st` reducido al radio de cada lazo), experience.cpp (rollout de calidad sin array de estados; `densify_qsearch/densify_mate` pierden el parametro `StateInfo*` y llaman por anillo). NO funcional upstream (bench firma intacta): **libro y Experience NO se ven afectados** (el espacio de `pos.key()` no cambia). Resto de la tanda: `aa6a767` acotacion de walks (incluye el walker de syzygy), `e345d96` bestValue sin inicializador redundante en iterative_deepening, `821e096` **quintessence hiperbolica en todas las plataformas** (aplicado con `git apply`: retire los magic blandos, `byteswap_bb`, DualMagic escalable bajo AVX2, `sparse_rand` fuera de misc.h), `059f9b7` static_assert de Zobrist sin pares identicos (`b=a`, `f2=f1`), `d2f1069` clamp inalcanzable de nombre shm fuera (`SF_MAX_SEM_NAME_LEN` eliminado), `06a13f3` shm: `WAIT_ABANDONED` tambien da propiedad en Windows y socket unix con id de secuencia por proceso (`next_socket_id`), `a14e8ec` **comandos mutantes solo en idle**: `apply_idle` con `save_network`; setoption conserva el drenaje acotado YALIDO local (medido contra el cuelgue real, ver fila 17-nov fuzz-fronteras). Saltados con nota: `44d571f`/`1c6f497` par revert (deteccion de arch universal) y `ac1437d` CI yaml — sin equivalente en este arbol. (correccion de build: 4 llamadas do_move(x, st) en syzygy/tbprobe.cpp pasadas a la forma de anillo). **Compilado y verificado por el dueno**: `mythos.exe` en `src`, 140.255.744 B, sha256 `2c7a894d45aadff7c267f2ddae17514c...`, estatico (KERNEL32/SHELL32/UCRT api-ms, sin libstdc++/libgcc), red `nn-bddd9d57eb87.nnue`; perft **exacto** en las dos anclas (startpos d5 4.865.609, kiwipete d4 4.085.603) y tambien correctos los canonicos un nivel mas profundos (119.060.324 / 193.690.690); **bench NUEVO ANCLA 1.336.179** (x3 identico, determinista) frente a **1.328.961** anterior (+0.54% nodos: el cambio funcional del bit-stm de la tanda 20-nov mueve la firma, como el upstream con su bench 1488683); NPS 1 hilo **946.302** (antes 901.601) coherente con anillo+RobinHood+quintessence. Humo UCI en directorio esteril con `Experience File` explicito: inicializa libro nuevo (sidecar empty-valid, served=0 esperado), drenaje de salida al `quit` limpio. ADVERTENCIA DEPLOY: este arbol es la copia del 17-nov temprano, **NO incluye las correcciones de la tarde del 17-nov** (rutas no-ASCII via os_open/path_from_utf8, exp_io split, tope de .evidence, fsync) que SI tiene el binario desplegado de las 16:28 (sha 522c8df6...); deploy tal cual regresa a el manejo de rutas acentuadas) | compilado; bench+perft verificados; luego **back-port 17-novT aplicado sobre este arbol** (ver fila siguiente) |
| 20-nov | **commits-upstream-20nov** (porte manual de 6 commits del upstream del 20-nov sobre el arbol del 17-nov; **PENDIENTE de compilar/desplegar por el dueno**): (1) **Robin Hood hashing** sustituye al cuckoo en la deteccion de repeticiones proximas: una sola tabla `RepetitionTable` (keys/moves/distances u8) con reubicacion del pseudorandom mas pobre, asserts de validez y `count==3668`; sin cambio de bench upstream (+1.15% NPS por localidad de cache). (2) **bit menos significativo de las claves guarda stm**: `Zobrist::side` pasa a la constante `1ULL`, psq/ep/castling se generan pares (`next() << 1`), `set_state` deja `st->key = sideToMove`, `pawn_key/minor_piece_key/non_pawn_key` XORean `sideToMove`, `adjust_key50` desplaza `<< 1`, `Zobrist::noPawns` desaparece; FUNCI-onal (bench `1488683` upstream). (3) **TM con MultiPV > 1**: `totalEffort` acumula solo los nodos de la PRIMERA linea raiz y `fallingEval`/`iterValue` usan `rootMoves[0].score` en lugar de `bestValue`; sin cambio de functional upstream. (4) **mate corto con Skill**: si el pick suboptimo anuncia mate mas corto que el mejor, `inexactLower = true` para que el GUI reciba el valor fiable; sin cambio de functional upstream. (5) **futilidad**: se cae `!is_decisive(bestValue)` del guard de la poda del padre (subsumido por `!is_win(futilityValue)`); bench firma intacta upstream. (6) **Makefile**: `"$(SHELL)"` entre comillas (mingw32-make + sh.exe en ruta con espacios). IMPACTO OWNERSHIP IMPORTANTE: el (2) cambia el espacio de claves de `pos.key()`, y la experiencia indexa por `pos.key()` (`probe_locked`, libro, aprendizaje) — el libro existente se conserva en disco pero sus registros quedan sin correspondencia (aprende de nuevo desde cero) | PENDIENTE || 17-nov | **nps-escalado-17nov** (medicion sobre COPIA del binario desplegado, `MYTHOS_SPHERE` intacta; `bench 16 N 13`, directorios esteriles, mediana de 3): 1 hilo **1.328.961 nodos / 901.601 NPS** (897.340-915.893), 8 hilos **4.317.843**, 16 hilos **4.775.703**; con el libro de produccion en copia y `Readonly` (inyecciones 113-217 a 1 hilo): 899.509 / 4.244.198 / 4.652.794. Reconciliado el 563.529 previo: **valor atipico con el MISMO numero de nodos** y ~+1,1 s de reloj (reproducidos 515.700-521.570 NPS), no un coste de cerrojo. Verificado que `bench` sin argumentos ignora `Threads`; bench ancla intacto en 1.328.961 | VIGENTE (medicion, sin build) |
| 17-nov | **concurrencia-libro-17nov** (documentacion + contratos, sin build ni cambios en el motor): nueva seccion 3.6.2 con el modelo real (1 escritor / N lectores, quien toma que cerrojo y con que coste), tres frases corregidas (un `load(acquire)` por nodo, lectores ociosos si toman `experienceMutex`, escritores con `try_lock` que no esperan), nota de telemetria sobre `epoch_refusals` en Learning, y `tests/exp_contracts.py` **26/26** con tres checks nuevos: `read_session_no_lock_in_search`, `epoch_writer_nonblocking`, `concurrency_doc` | VIGENTE (solo documentacion y arnes) |
| 17-nov | **estados-derivados-17nov** (build de validacion, NO desplegado): `VetoPolicy` y `RewriteMode` sustituyen a los dos pares de flags; comando `merge` retirado de UCI (un fichero, una red) — verificado: `merge` responde `Unknown command` y el libro queda byte-identico; freeze del sidecar verificado de punta a punta (aviso unico), vuelta completa del libro (16.788 -> 16.789 movimientos, `invariant=OK`), fuzzing 59 casos 0 problemas, `tests/exp_contracts.py` **23/23**, identidad de red de las herramientas nativas corregida (`nn-bddd9d57eb87.nnue`), bench **1.328.961** y perft 4.865.609 intactos | pendiente de compilar/desplegar por el dueno |
| 17-nov | **fuzz-fronteras-16nov** (compilado por el dueno 00:39, `MythOs 1.0.exe` 140.255.232 B, sha256 `da35b51d4a6fe41f...`, desplegado 17-nov): fuzzing de loaders (246 casos, 0 caidas/0 cuelgues; 64 casos de humo sobre el binario compilado, 0 problemas), drenaje en `quit`, reset aparcado en `ucinewgame`, cambio de libro diferido (3.6.0) y `setoption` con espera acotada (fin del cuelgue preexistente); `tests/exp_contracts.py` **20/20**, bench **1.328.961** y perft 4.865.609/4.085.603 en CWD limpio; libro de produccion cargado en copia (`invariant=OK`, `served=3/4`) | VIGENTE (desplegado; bench 1.328.961 sobre copia byte-identica del desplegado) |
| 16-nov | **epoch-lectura-16nov** (compilado por el dueno 23:48, `mythos.exe` 140.255.232 B, sha256 `231c1a3e0681687a...`): `BookReadEpoch` + rechazo contado de escritores (3.6.1); bench **1.328.961** identico, perft **4.865.609 / 4.085.603**, `tests/exp_contracts.py` **18/18**, stress 8 hilos `epoch_refusals=0` / 10 rechazos deliberados sin cuelgue, libro escrito y recargado (invariante OK) | VIGENTE (desplegado 16-nov 23:48; bench 1.328.961 medido sobre copia byte-identica del desplegado) |
| 16-nov | **deploy-16nov** (binario nuevo con skip de sidecar; libro y sidecar de produccion conservados: cabecera V5 valida, `netFingerprint` = `fnv1a64(nn-bddd9d57eb87)`, sidecar `empty-valid`; 17.627 movimientos en 14.372 posiciones) | VIGENTE (bench 1.328.961 nodos / 914.003 NPS en copia esteril) |
| 10-nov | **libro-cero-r2** (libro reiniciado de cero tras el cambio de Zobrist) | VIGENTE |
| 10-nov | **aprender-por-fen-r1** (Learn From Fen, Fase 1.5); bench **1.785.842** | VIGENTE |
| 10-nov | **aviso-red-silencio-r1**: bajo politica `log` el aviso de red pasa a auditoria (`Experience Verbose`); `degrade`/`strict` lo imprimen siempre; el refresco de red exige depth >= 20 (NetRefreshMinDepth) y se reporta como `net_refreshed=N` | VIGENTE (medido: 0 avisos por defecto; 1 con Verbose; bench 1.785.842 x2) |
| 28-oct | **sfnnv19-r1** (SFNNv19 + red nn-d1ee674a62ca; visor con ventana de inspeccion 100) | VIGENTE (visor desplegado) |
| 25-oct | **contempt-cero** (Contempt default 0; bench 2.341.233) | VIGENTE |
| 25-oct | **ancla-bench-25oct** (ancla 2.359.280 por `7347cc2` + `ff3a6c5`) | SUPERADO (2.341.233 con Contempt 0) |

Cadena vigente de bench: 1.442.545 (14-nov) -> 1.328.961 (16-nov).
Ver seccion 2.3 completa.

---

## 6. Limites declarados

- Esta bitacora describe el codigo y las cifras MEDIDAS; no afirma fuerza de
  juego (los lotes de 250 partidas sin control old-net ni SPRT son senal, no
  prueba).
- Lo marcado [INFERIDO] es inferencia con su grado declarado; todo lo demas
  esta medido.
- El bench no es fuerza: es huella de busqueda.
- El codigo del motor lo toca el dueno. El 16-nov-2026 hubo dos tandas:
  (a) correccion de comentarios obsoletos (NFC, sin compilar) y (b) tres
  cambios funcionales por orden explicita — `TrailerState` (3.4), agrupacion
  del estado de sesion (3.4) y skip del sidecar de vetos (3.5) — validados con
  build, bench, perft y `tests/exp_contracts.py` (17/17) antes de desplegar.
  Una tercera tanda (misma orden: "la concurrencia no debe existir") anadio el
  epoch de lectura (3.6.1); se valido igual (bench 1.328.961, perft, 18/18,
  stress de 8 hilos) pero **no se desplego**: el `.exe` con epoch lo genera y
  lo despliega el dueno con la receta 4.1.
- Prueba dinamica de carreras: **imposible en esta maquina**. TSan no existe
  para el target `x86_64-w64-windows-gnu` (`unsupported option
  '-fsanitize=thread'`) y no hay WSL. ASan compila pero el enlace revienta con
  un bug de lld (`Associative COMDAT symbol '.str.56' is not a key for its
  COMDAT`), tambien con `-g0` y sin LTO. Por eso el fuzzing se hizo con
  deteccion de caida/cuelgue + validacion CRC32 del propio motor, no con
  sanitizer: cubre el fallo que mata una partida (proceso muerto), no la
  lectura fuera de rango silenciosa.
- La esfera de produccion `MYTHOS_SPHERE` no se toca sin orden explicita. El
  16-nov-2026 se desplego alli con orden explicita del dueno; la validacion
  (bench, perft, carga del libro, sonda de claves) se hizo sobre copias.
