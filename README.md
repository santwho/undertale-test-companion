# Undertale (Switch) companion para Eden Duo — v0.2

Pantalla inferior del AYN Thor con el menú de Undertale. Basado en el companion de VA-11 Hall-A (también GameMaker).
Solo lee la memoria del juego; no escribe nada. Build soportado: `4FCC0B0A5B4C63F5…`, Title ID `010080B00AD66000`.

## v0.3.1 — se quedaba en el logo (arreglado)

**Causa:** después de la primera pasada de búsqueda sin resultado, la espera entre pasadas se volvía a armar en cada tick,
así que **nunca escaneaba otra vez**. La primera pasada ocurre en el título, cuando el juego todavía no tiene las
variables, y por eso se quedaba en `searching pass 1` con el logo para siempre (v0.2 y v0.3). Ahora reescanea cada ~2 s
y se engancha en cuanto cargas una partida (hay una prueba nueva que arranca "en el título" y planta las variables después).

**Además** (por si la disposición de memoria del runner no es la supuesta): las pasadas impares son "loose" y prueban
huecos de 16/24/32/40/48 bytes por variable sin exigir el campo `kind`; busca también en la región del ejecutable.

**Línea gris de abajo** (`scan p<N> strict|loose <MB> rd<%> lv<N> best<S>@<hueco>`), para saber dónde falla:
- `<MB>`: memoria que se escanea; `rd`: % de páginas legibles (si es 0%, el módulo no puede leer la memoria del juego).
- `lv`: coincidencias de "LV 1..20"; si es 0 con `rd` alto, el nivel no está guardado como número normal.
- `best<S>@<hueco>`: cuántas comprobaciones de stats pasó el mejor candidato (de 8) y con qué hueco. Si `lv` es grande pero
  `best` se queda en 0–1, la disposición no es la supuesta: mándame esos números.
- Al engancharse dice `ok … s16` (o `s24L`, etc.).

## Qué cambió en v0.3 (sobre v0.2)

- **El menú del juego (Y/X) ahora está en la pantalla de abajo**, en el cuadro de abajo a la izquierda, con las mismas
  líneas y el mismo formato que el juego: `"Nombre"`, LV, HP, AT 0 (0) / EXP, DF 0 (0) / NEXT, WEAPON, ARMOR, GOLD.
  Los formatos y los nombres (armas, armaduras, objetos, contactos del celular) se leen del propio `game.win`
  (script `textdata_en`), así el paquete sigue sin llevar nada del juego.
- **ITEM** (hasta 8 objetos) y **CELL** (contactos) listan lo que tienes, con los nombres del juego.
- **Ubicación arriba a la derecha**: "* Ruins" y "- Mouse Hole", sacada de la sala actual con la misma regla que usa
  el juego para sus nombres de sala. Si la sala no tiene nombre en el juego, el cuadro queda vacío.
- Sin menú abierto sigue el personaje por LV (1–9 Frisk caminando, 10–18 quieto, 19–20 Chara). Sin partida: solo el logo.
- v0.2: el texto lo dibuja el módulo con la `fnt_main` del juego (letras del tamaño del preview) y el workflow de GitHub.

## 1. Compilarlo (GitHub, sin instalar nada)

1. Haz un **fork** de tu copia del repo `eden-duo-companions` (o sube esta carpeta encima de ella): este paquete añade
   `native/undertale/`, `packages/Undertale/` y `.github/workflows/build-undertale.yml`. El workflow usa
   `tools/build_dualscreen_package.py`, que ya viene en ese repo.
2. En GitHub: **Actions → Build Undertale companion → Run workflow**.
3. Al terminar (unos minutos), descarga el artefacto **undertale-dsmod**: es `010080B00AD66000.dsmod.zip`.

El workflow baja las cabeceras del SDK de `igawa6/eden-duo` (rama `main`; puedes poner otra rama o tag al lanzarlo)
y `stb_image.h`, y compila para `android-arm64-v8a` con el NDK del runner.

## 2. Instalar y probar

1. Instala el `.dsmod.zip` en Eden Duo como el de VA-11. Abre Undertale **con tu propia copia**.
2. Entra a una partida (en el título aún no hay datos). En la pantalla inferior aparece arriba a la izquierda tu nombre/LV/HP/oro.
3. Abre el menú de pausa (botón X en el juego) y baja y sube el cursor: debe aparecer el corazón en ITEM/STAT/CELL/MAP/SETTINGS.
4. En el cuadro del mapa (vacío por ahora) hay una línea pequeña de diagnóstico (`ut_status`):
   - `searching pass N cand M` : aún busca las variables en el heap (puede tardar unos segundos por pasada).
   - `ok int<A> menu<B> bat<C> cur<D>` : las encontró. `int` es `global.interact`, `menu` es `global.menuno`,
     `bat` es `global.inbattle`, `cur` es la fila del cursor.

## 3. Qué NO está verificado (no pude correr el emulador ni el juego)

- Verificado en PC contra tu `game.win` real: lectura de fuente/sprites, texto, tabla de texto del juego, nombres de sala,
  sprites por LV, animación, páginas STAT/ITEM/CELL y ubicación (con memoria simulada). Se corre con
  `native/undertale/tests/run_tests.sh <game.win>` (usa un SDK de prueba, no el real).
- **Que el arreglo de globales esté donde se supone** (ver `ut_scan.h`). Si ves `searching…` para siempre en partida,
  esa hipótesis es la que falla; y entonces no habrá corazón, stats ni nada.
- **Hipótesis de memoria sin confirmar:** `interact == 5` = menú abierto; `menuno` 1 = ITEM, 2 = STAT, 3 = CELL;
  `global.currentroom` = sala actual (y que se actualiza al cambiar de sala); `global.item[]` y `global.phone[]` se leen
  como el cursor del menú. La línea gris de abajo (`ut_status`) muestra `int`/`menu`/`cur` y `R<sala>`: dime qué números
  salen al abrir cada pantalla y en cada sala y lo ajusto.
- Cómo pinta el host real las imágenes del módulo.

## Pendiente (no hecho)

- **Pantalla de cargar partida** (Frisk + stats + mapa guardado de fondo): no hay forma segura de detectarla aún, y
  dibujar salas desde `game.win` es otro trabajo aparte. Hoy solo hay "título" (logo) y "partida cargada".
- Detalles del menú del juego que no copié: la página 2 de ITEM, USE/INFO/DROP, y el cursor dentro de las listas.

## 4. Si algo falla, mándame

La línea de `ut_status` (o una foto) en tres momentos: en el título, en el overworld y con el menú abierto,
y las líneas `UT …` del log de Eden si puedes sacarlas. Con eso ajusto las constantes.

## Contenido

- `native/undertale/` módulo C++ (`ut_gm.h` lee sprites y fuente de `game.win`, `ut_scan.h` encuentra las variables).
- `native/undertale/tests/` pruebas opcionales en Linux (`run_tests.sh <ruta a game.win>`).
- `packages/Undertale/` manifest y métricas de la fuente (`fnt_main.vafn`, solo rectángulos de glifos; el arte sale de tu `game.win`).
- `research/` variables, tabla de salas (`rooms.json`), vista previa del diseño.
