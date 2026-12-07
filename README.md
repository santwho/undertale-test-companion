# Undertale (Switch) companion para Eden Duo — v0.5

Pantalla inferior del AYN Thor. El módulo elige la página con `page.show` (como el companion de Deltarune):

1. **NO FILE**: sin partida, o mientras no encuentra nada. Si Eden Duo no carga el módulo muestra **MODULE OFF** en rojo; si el módulo arranca pero no puede leer `game.win`, muestra el motivo.
2. **CONTINUAR** (título con partida guardada): la sala del punto de guardado de fondo, Frisk caminando (LOVE 1-9), quieto (LOVE 10-18) o Chara (LOVE 19+), y arriba tu nombre, LV y tiempo con el lugar debajo.
3. **MAP** (jugando): el nombre de la zona, la sala donde estás ajustada al marco y un corazón que marca dónde está el jugador. Dos botones táctiles abajo: Map y Options.
4. **OPTIONS** (el menú de la X, como tu segunda imagen): cuadro de stats (nombre, LV, HP, G), cuadro ITEM/STAT/CELL con el corazón, y a la derecha el contenido de la sección: la lista de objetos con USE/INFO/DROP, las stats completas o los contactos. Al abrir el menú del juego pasa sola a esta página; el botón Map vuelve al mapa.
5. **COMBATE** (experimental): la caja, el corazón durante el turno enemigo, el enemigo y tu HP.

Todo el arte sale de TU `game.win` en tiempo de ejecución. Vista previa: `research/preview_v05.png` (los datos de la imagen, como "Pork", son de ejemplo: en el paquete salen de tu partida).

Build soportado: Build ID `4FCC0B0A5B4C63F5…`, Title ID `010080B00AD66000`.

## Por qué las versiones anteriores se quedaban fijas, y qué cambió

El módulo tiene que encontrar las variables del juego en la memoria, y suponía una única disposición (un arreglo de ranuras de 16 bytes indexado por el id de la variable). Nadie lo había comprobado. El módulo de VA-11 Hall-A (también GameMaker en Switch) encontró las suyas **separadas 0x30 bytes y en el orden en que el juego las crea**, con el id guardado junto al valor. Ahora el módulo:

- prueba varias disposiciones (arreglo de 16 bytes por id, y nodos de 16 a 80 bytes en orden de creación, usando el orden de `SCR_GAMESTART`);
- en los nodos, aprende dónde guarda cada uno su id y con eso localiza el resto de variables (menú, sala, objetos, batalla);
- la primera línea de diagnóstico dice qué disposición encontró (`array 16` o `nodes 48`, etc.) y cuántas variables resolvió (`id@+32 7/21`).

Además: reintenta la búsqueda cada ~2 segundos (antes dejaba de buscar si la primera pasada fallaba), y la librería se enlaza alineada a 16 KB como la del companion de Deltarune (algunos Android la exigen).

## Compilar (GitHub Actions) y probar

1. Sustituye `native/undertale/`, `packages/Undertale/` y `.github/workflows/build-undertale.yml` en tu repo y haz commit.
2. **Actions → Build Undertale companion → Run workflow**. Usa las cabeceras de Eden Duo `v1.4.1` (si esa etiqueta no existe, usa la rama principal y lo anota en el resumen).
3. Descarga `010080B00AD66000.dsmod.zip` del artefacto e instálalo.

**Qué mirar:** (a) si ves **MODULE OFF**, Eden Duo no cargó el módulo; (b) en NO FILE, la línea de abajo dice `searching pass N cand M`; (c) en el título con partida debe cambiar a CONTINUAR; (d) ya en partida debe pasar a MAP, y al abrir el menú (X) a OPTIONS. La línea pequeña de cada página (`ok nodes 48 int.. room..`) dice qué disposición se usó.

## Qué NO está verificado (no pude correr el emulador)

- Que la disposición real sea alguna de las que se prueban; si ninguna coincide, la línea dice `searching…` en partida.
- Que `global.currentroom` sea la sala actual (el código del juego lo escribe al crear al jugador), que `interact == 5` sea el menú abierto, y qué significan `menuno` y `menucoord[]` (OPTIONS usa `menucoord[0]` para la sección, `[1]` para el objeto y `[3]` para el contacto: es una suposición).
- Que el corazón del mapa se coloque bien: la posición del jugador se busca por el índice del objeto `obj_mainchara` (1584) cerca de un par de coordenadas, la misma idea que el corazón del combate.
- El dibujo de la sala y el mapa **sí** están comprobados contra una referencia independiente, y todo el módulo contra tu `game.win` real y una memoria simulada (no contra el juego en ejecución ni el SDK real).

## Si algo falla, mándame

Una foto de la línea de diagnóstico de la página que ves (y de `MODULE OFF`, si sale), en el título, en el mapa y con el menú abierto.

## Contenido

`native/undertale/` (módulo C++ y pruebas), `packages/Undertale/` (manifest y métricas de fuente), `research/` (variables, tabla de salas, vista previa).
