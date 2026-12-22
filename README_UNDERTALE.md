# Undertale companion (010080B00AD66000, update 1.11)

Módulo nativo + paquete `.dsmod` para la pantalla inferior de Eden Duo. No incluye nada del juego:
todos los dibujos, la fuente y los textos salen de tu `romfs/game.win` y tu partida guardada.

## Cómo se usa
1. Copia estas carpetas a la raíz de tu repo (fork de eden-duo-companions): `native/`, `packages/`,
   `tools/`, `.github/`. No pisan nada existente.
2. En GitHub: Actions → "Undertale companion" → Run workflow. Descarga el artefacto
   `undertale-dsmod` (`010080B00AD66000.dsmod.zip`).
3. Build ID fijado en el paquete: `24DB41FCD513D080` (exefs/main de tu update 1.11).
   Para otra versión del juego cambia `UNDERTALE_BUILD_ID` en `.github/workflows/undertale.yml`.

## Pantallas (como tus capturas)
- **Logo**: al iniciar. Un toque, o ~15 s, pasa al panel Continue.
- **Continue**: marco blanco con el mapa de la room guardada atenuado, nombre / LV / tiempo,
  ubicación, Frisk (LV 1–9 caminando, 10–18 quieto, 19+ Chara), oro y barra de HP. Un toque entra
  al juego. Sin partida legible muestra "NO FILE --:--".
- **Options** (el menú X/Y): cuadro nombre/LV/HP/G, ITEM / STAT / CELL (se cambian tocando) y el
  panel con objetos, estadísticas o celular.
- **Map**: la room guardada enmarcada. Botones Map / Options abajo; la esquina superior izquierda
  vuelve al panel Continue.
- Línea gris pequeña abajo: qué archivos de guardado pudo leer (`file0 ok | ini ok`...). Si dice
  "no encontrado", el host no está dando esos archivos y hay que averiguar el nombre real.

## Límites conocidos
- Lee el guardado, no la memoria del juego: se actualiza cuando el juego guarda. El HP actual no
  se guarda, se muestra el máximo.
- No sabe en vivo en qué pantalla del juego estás (título, Continue, menú abierto, dónde está el
  alma). Por eso el cambio de pantalla es por toque/tiempo y el Map muestra la room del último
  guardado, sin alma. Hacerlo en vivo requiere ingeniería inversa del runner de Switch.

## Prueba en escritorio (con tu game.win)
    g++ -std=c++20 -O1 -Inative/undertale/sdk -Inative/undertale/third_party -Inative/modules \
        native/modules/010080B00AD66000_test.cpp native/modules/010080B00AD66000.cpp -o undertale_test
    UT_ROMFS=/ruta/a/romfs UT_OUT=/tmp/ut ./undertale_test
Escribe PNG (logo, Frisk, rooms, atlas de fuente, texto de prueba) y comprueba los valores.

## Estructura
- `native/modules/010080B00AD66000.cpp` módulo; `undertale_gm_reader.h` lector de game.win
  (derivado de va11_gm_reader.h, sin audio); `010080B00AD66000_test.cpp` prueba.
- `native/undertale/` CMake independiente, cabeceras del SDK de Eden (copia) y stb_image.
- `packages/Undertale/` package.json y manifest (generado por `tools/undertale/gen_manifest.py`).
- `tools/build_dualscreen_package.py` empaquetador del repo de companions (copia).
