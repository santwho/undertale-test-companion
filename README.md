# Undertale (Switch) companion para Eden Duo — v0.1

Pantalla inferior del AYN Thor con el menú de Undertale: nombre, LV, HP, oro y el corazón del menú de pausa.
Basado en el companion de VA-11 Hall-A (también GameMaker). Solo lee la memoria del juego; no escribe nada.

Build soportado: Build ID `4FCC0B0A5B4C63F5…` (el `main` de tu exefs), Title ID `010080B00AD66000`.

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

## 3. Qué NO está verificado (no pude correr el emulador)

- **Que el arreglo de globales esté donde supongo.** Lo deduje de `game.win` (4037 ids compartidos, ranuras de 16 bytes).
  Si el módulo no encuentra tus stats (`searching…` para siempre en partida), esa hipótesis es la que falla.
- **`interact == 5` = menú abierto**, y que `menucoord[0]` se lea con el formato de arreglo que probé (hay dos intentos).
  El log del módulo escribe una línea `UT … menu_open=… menucoord_hdr=<hex>` cada vez que abres o cierras el menú.
- Ubicación (cuadro "Ruins / Mouse Hole") y mapa: pendientes. Falta localizar la sala actual en memoria.
- Compilé y probé el módulo contra tu `game.win` real y una memoria simulada, pero con un SDK de prueba, no con el real.

## 4. Si algo falla, mándame

La línea de `ut_status` (o una foto) en tres momentos: en el título, en el overworld y con el menú abierto,
y las líneas `UT …` del log de Eden si puedes sacarlas. Con eso ajusto las constantes.

## Contenido

- `native/undertale/` módulo C++ (`ut_gm.h` lee sprites y fuente de `game.win`, `ut_scan.h` encuentra las variables).
- `native/undertale/tests/` pruebas opcionales en Linux (`run_tests.sh <ruta a game.win>`).
- `packages/Undertale/` manifest y métricas de la fuente (`fnt_main.vafn`, solo rectángulos de glifos; el arte sale de tu `game.win`).
- `research/` variables, tabla de salas (`rooms.json`), vista previa del diseño.
