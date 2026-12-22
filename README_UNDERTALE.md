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

## Qué muestra
- Al iniciar: el logo (`spr_undertaletitle`). Pasados ~20 s (o al tocarlo) y si hay partida
  legible, pasa al panel principal. Sin partida guardada se queda el logo.
- Panel principal: mapa de la room guardada (de los tiles del juego) atenuado de fondo, ubicación
  arriba a la derecha (p. ej. "Ruins - Mouse Hole"), cuadro nombre/LV/HP/oro, menú ITEM/STAT/CELL
  (el corazón marca la pestaña; se cambia tocando), panel derecho con STAT (nombre, LV, HP, AT,
  DF, EXP, NEXT, WEAPON, ARMOR, GOLD), lista de objetos o de celular, tiempo de juego y Frisk.
- Personaje por LV: 1–9 Frisk caminando, 10–18 Frisk quieto, 19–20 Chara (LV 10 queda quieto).

## Límites conocidos
- Lee el archivo de guardado, no la memoria: se actualiza cuando el juego guarda. El HP actual no
  se guarda (el juego lo rellena al cargar), se muestra el máximo.
- No detecta en vivo el título, la pantalla Continue ni el menú Y/X abiertos; eso requiere
  ingeniería inversa del runner. Por eso el logo es por tiempo/toque.
- Nombre del archivo de guardado en Switch: prueba `file0` y algunas rutas; el log (`UT ...`) dice
  cuál encontró o que no encontró ninguna.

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
