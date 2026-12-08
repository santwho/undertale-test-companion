# Undertale (Switch) companion para Eden Duo — v0.6

El módulo elige la página con `page.show`:

1. **NO FILE**: sin partida (o mientras no encuentra nada). Si Eden Duo no carga el módulo muestra **MODULE OFF**; si el módulo corre pero no lee `game.win`, muestra el motivo.
2. **CONTINUAR** (título con partida guardada): la sala del punto de guardado, Frisk caminando (LOVE 1-9), quieto (10-18) o Chara (19+), y tu nombre, LV, tiempo y lugar.
3. **MAP** (jugando): zona, la sala ajustada al marco, un corazón donde está el jugador, y los botones Map / Options.
4. **OPTIONS** (el menú de la X): stats, ITEM/STAT/CELL con el corazón, y a la derecha la lista de objetos con USE/INFO/DROP, las stats o los contactos. Se abre sola al abrir el menú del juego.
5. **COMBATE** (experimental): la caja, el corazón en el turno enemigo, el enemigo y tu HP.

Todo el arte sale de TU `game.win`. Vista previa: `research/preview_v06.png` (datos de ejemplo como "Pork": en el paquete salen de tu partida).
Build soportado: Build ID `4FCC0B0A5B4C63F5…`, Title ID `010080B00AD66000`.

## Lo que mostraron tus fotos y cómo se corrigió

| Lo que viste | Causa | Corrección |
|---|---|---|
| Letras muy chicas, sin corazón ni mapa | Eden Duo pide la fuente y las imágenes al arrancar, cuando el juego aún no tiene el romfs listo. Si fallan, las reintenta ~20 s y las da por perdidas. | La clave de **cada** imagen y `__font_epoch` cambian cuando `game.win` pasa a ser legible, y Eden las vuelve a pedir. Además `game.win` se reintenta cada 2 s (antes cada 10 s), se prueban varios nombres de archivo y la lectura se trocea por si el host rechaza lecturas grandes. |
| En el menú de continuar salía la página del MAPA, y jugando salía NO FILE (al revés) | Al arrancar, las variables del juego **ya existen con sus valores por defecto** (LV 1, HP 20/20, todo 0) y se daba eso por "partida en juego". | Solo se aceptan las stats si parecen una partida real (algún valor distinto del defecto o un nombre de jugador válido) y la sala actual ya pasó la introducción (salas 0 a 3 = inicio/título). |
| El cambio de página era brusco | No había margen al cambiar de estado. | La página nueva debe mantenerse unos 0,2 s antes de mostrarse. |

## Compilar y probar

1. Sustituye `native/undertale/`, `packages/Undertale/` y `.github/workflows/build-undertale.yml` en tu repo y haz commit.
2. **Actions → Build Undertale companion → Run workflow** (SDK de Eden Duo `v1.4.1`; si esa etiqueta no existe usa la rama principal).
3. Instala `010080B00AD66000.dsmod.zip`.

Con el juego en marcha, en este orden: título (NO FILE, y al llegar al menú de continuar, CONTINUAR), cargar la partida (MAP), abrir el menú con X (OPTIONS), cerrar. La línea pequeña de cada página indica el estado (`ok nodes 48 … room6`, `continue screen: …`, `searching pass N`).

## Qué NO está verificado

- Que alguna de las disposiciones de memoria que se prueban sea la real: la línea de diagnóstico lo dice (`array 16` o `nodes N`); si no encuentra nada en partida muestra `searching…`.
- Que `global.currentroom` sea la sala actual, que `interact == 5` sea el menú abierto, y qué significan `menuno`/`menucoord[]` (OPTIONS usa `menucoord[0]` para la sección, `[1]` para el objeto y `[3]` para el contacto).
- La posición del jugador en el mapa y el corazón del combate (se buscan por el índice de su objeto en memoria).
- Probado con tu `game.win` real y una memoria simulada, con un SDK de prueba; no con el juego en ejecución.

## Si algo falla, mándame

Foto de la línea pequeña de diagnóstico de la página que ves (título, ya jugando, y con el menú abierto).
