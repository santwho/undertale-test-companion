# Undertale (Switch) companion para Eden Duo — v0.2

Pantalla inferior del AYN Thor con el menú de Undertale. Basado en el companion de VA-11 Hall-A (también GameMaker).
Solo lee la memoria del juego; no escribe nada. Build soportado: `4FCC0B0A5B4C63F5…`, Title ID `010080B00AD66000`.

## Qué cambió en v0.2

- **Letras del tamaño del preview.** Todo el texto ahora lo dibuja el módulo con la `fnt_main` de tu `game.win`
  (`module:ut:text:…`) en imágenes de tamaño fijo, así el manifest ya no depende de la fuente del host. Compruebo
  en PC que cada glifo es idéntico al atlas del juego y que ninguna imagen se estira (`research/preview_*.png`).
- **Título:** sin partida cargada (`ut_found = 0`) solo se ve el logo de Undertale (`spr_undertaletitle`).
- **Personaje en el cuadro de abajo a la izquierda, según LV:** 1–9 Frisk caminando (4 frames), 10–18 Frisk quieto,
  19–20 Chara. (Pediste el LV 10 en los dos rangos: lo dejé en "quieto".)
- **STAT:** con el menú abierto en STAT, ese cuadro muestra AT, DF, EXP, NEXT y KILLS en lugar del personaje.
- **Corazón:** igual que antes (`ut_cur0..4`), una fila a la vez.
- **Workflow de GitHub incluido** (`.github/workflows/build-undertale.yml`): el README anterior lo mencionaba pero no venía en el zip.
- El manifest ahora se genera con `tools/gen_manifest.py` (edita el layout ahí y vuelve a correrlo).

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

- Lo verificado en PC contra tu `game.win` real: lectura de fuente/sprites, texto, sprites por LV, animación, páginas.
  Corre con `native/undertale/tests/run_tests.sh <game.win>` (usa un SDK de prueba, no el real).
- **Que el arreglo de globales esté donde se supone** (ver `ut_scan.h`). Si ves `searching…` para siempre en partida,
  esa hipótesis es la que falla; y entonces no habrá corazón, stats ni personaje.
- **`interact == 5` = menú abierto** y **`menuno == 2` = STAT** (0 principal, 1 ITEM, 2 STAT, 3 CELL: de memoria, sin confirmar).
  La línea gris de abajo (`ut_status`) muestra `int`/`menu`/`cur`: dime qué números salen al abrir cada pantalla y lo ajusto.
- El texto con la fuente del juego sí debería verse como el preview, pero no pude confirmar cómo lo pinta el host real.

## Pendiente (no hecho en esta versión)

- **ITEM y CELL** (inventario y celular con nombres): faltan los nombres de objetos/contactos. Las ids están en
  `global.item[]` / `global.phone[]`, pero los nombres salen de scripts del juego y no los he podido extraer todavía.
- **Cuadro de ubicación** (Ruins / Mouse Hole): vacío. `research/rooms.json` ya tiene la tabla; falta confirmar `global.currentroom`.
- **Pantalla de cargar partida** (Frisk + stats + mapa guardado de fondo): no hay forma segura de detectarla aún, y dibujar
  salas desde `game.win` es otro trabajo aparte. Hoy solo hay "título" (logo) y "partida cargada".

## 4. Si algo falla, mándame

La línea de `ut_status` (o una foto) en tres momentos: en el título, en el overworld y con el menú abierto,
y las líneas `UT …` del log de Eden si puedes sacarlas. Con eso ajusto las constantes.

## Contenido

- `native/undertale/` módulo C++ (`ut_gm.h` lee sprites y fuente de `game.win`, `ut_scan.h` encuentra las variables).
- `native/undertale/tests/` pruebas opcionales en Linux (`run_tests.sh <ruta a game.win>`).
- `packages/Undertale/` manifest y métricas de la fuente (`fnt_main.vafn`, solo rectángulos de glifos; el arte sale de tu `game.win`).
- `research/` variables, tabla de salas (`rooms.json`), vista previa del diseño.
