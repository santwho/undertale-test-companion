# Undertale (Switch) companion para Eden Duo — v0.4

Pantalla inferior del AYN Thor con pantallas que el módulo elige solo:

1. **NO FILE**: sin partida (o mientras no encuentra nada). Corazón rojo y "Human has not fallen... for now.".
2. **CONTINUAR** (pantalla de título con partida guardada): de fondo la sala del punto de guardado, Frisk caminando en el centro,
   y arriba tu nombre, LV y tiempo, con el nombre del lugar debajo. Frisk anda mientras tu LOVE sea 1 a 9, se queda quieto de LOVE 10 a 18
   y es Chara desde LOVE 19.
3. **EN JUEGO**: el menú de pausa (botón X): stats arriba a la izquierda, lista ITEM/STAT/CELL/MAP/SETTINGS con el corazón, y el cuadro de abajo
   a la izquierda con el detalle de lo seleccionado (STAT ya funciona; ITEM, CELL, MAP y SETTINGS dicen "(pronto)").

4. **COMBATE (experimental)**: cuando `inbattle` está activo muestra la caja de pelea, el corazón moviéndose durante el turno enemigo,
   el nombre y HP del enemigo, de quién es el turno y tu nombre/LV/HP. Es un experimento: ver la sección siguiente.

Todo el arte (fuente, corazón, sala, Frisk, Chara) sale de TU `game.win` en tiempo de ejecución; el paquete solo lleva las medidas de la fuente.
Vista previa de las pantallas: `research/preview_v04.png` (los datos de la imagen, como "Pork", son solo un ejemplo: en el paquete el nombre, LV, HP y oro salen de tu partida).

Build soportado: Build ID `4FCC0B0A5B4C63F5…`, Title ID `010080B00AD66000`.

## Experimento de combate (v0.4)

- **La caja** sale de `global.idealborder` (izquierda, derecha, arriba, abajo; es una suposición sobre el orden). El módulo la dibuja como una imagen
  de pantalla completa que se renueva solo cuando la caja cambia.
- **El corazón** es lo difícil: su posición no es una variable global, sino un campo interno del objeto `obj_heart`. El módulo lo busca durante el turno enemigo
  (`mnfight == 2`, también una suposición) con dos pruebas: (1) un par de coordenadas dentro de la caja con el índice del objeto (752) y del sprite (46)
  guardados cerca, y (2) si eso falla, el par que se mueve en pasos pequeños sin salir de la caja. Tarda como 1 segundo en encontrarlo en cada combate.
- La línea de abajo de la pantalla de combate dice qué pasó: `soul locked: object+sprite signature` (mejor caso), `locked: movement` (plan B),
  `no mover found; move the heart` o `lost`. Si el corazón no aparece, esa línea y una foto de la pantalla bastan para ajustar.
- Probado con memoria simulada (firma, movimiento, pérdida y recuperación entre turnos), no con el juego real.
- Los widgets de nombre/LV/HP/oro del menú en juego ahora dependen de la pantalla "en juego" (antes dependían de "stats encontradas") para que no queden flotando durante un combate.

## Un error importante corregido en la v0.3

Las versiones anteriores **dejaban de buscar tus stats** si la primera pasada por la memoria fallaba (por ejemplo, al arrancar el juego, cuando las
variables aún no existen). El temporizador de espera se reiniciaba cada vez que llegaba a cero y no volvía a empezar. Es muy probable que eso explique que
"no funcionara" en tu Thor. Ahora reintenta cada ~2 segundos hasta encontrarlas. Hay una prueba automática específica para esto.

## 1. Compilar (GitHub Actions, como tu estructura que funciona)

Misma estructura que tu zip: `native/undertale/`, `packages/Undertale/` y `.github/workflows/build-undertale.yml`.
1. Sustituye esos archivos en tu repo y haz commit.
2. **Actions → Build Undertale companion → Run workflow**. Por defecto usa las cabeceras de Eden Duo **`v1.4.1`** (tu versión). Si esa etiqueta no existe con ese
   nombre, el workflow usa la rama principal y lo anota en el resumen del trabajo. También puedes escribir otra rama o etiqueta al lanzarlo.
3. Descarga el artefacto **undertale-dsmod** (`010080B00AD66000.dsmod.zip`) e instálalo en Eden Duo.

## 2. Probar

Abre Undertale con tu copia y mira el Thor en este orden:
- **Antes de entrar a la partida**: en la pantalla de título con partida guardada debe aparecer la pantalla CONTINUAR con tu nombre, LV, tiempo y la sala.
  Abajo hay una línea pequeña de diagnóstico (`continue screen: NOMBRE LV.. m:ss room N`, o `searching pass N cand M`).
- **Ya en partida**: debe cambiar al menú de pausa. Con el menú abierto (X), mueve el cursor: el corazón sigue la fila y el cuadro izquierdo cambia.
  El cuadro de arriba a la derecha es un panel de diagnóstico (MODULE ON, estado de la búsqueda, `game.win`, valores crudos del menú).
- Si ves **MODULE OFF** en la pantalla NO FILE: Eden Duo no cargó el módulo (revisa que `eden_ref` corresponda a tu versión).

## 3. Qué NO está verificado (no pude correr el emulador)

- Que las **variables globales** (stats) y las del **menú de continuar** estén donde las deduje de `game.win` (arreglo de ranuras de 16 bytes indexado por id).
  Están probadas contra tu `game.win` real y una memoria simulada, no contra el juego en ejecución.
- Que `roome` sea el índice de sala del guardado, que `global.interact == 5` signifique menú abierto y que `menucoord[0]` se lea con el formato de arreglo probado.
- El dibujo de la sala **sí** está comprobado: es idéntico píxel a píxel a una referencia independiente en 8 salas, y la vista se centra en el punto de guardado de cada sala.
- Compilé contra un SDK de prueba, no contra el real; la compilación real la hace tu workflow.

## 4. Si algo falla, mándame

Una foto de la línea de diagnóstico (o del panel de arriba a la derecha) en el título, justo después de cargar la partida, y con el menú abierto.

## Contenido

- `native/undertale/` módulo C++: `ut_gm.h` (lee sprites, fuente y salas de `game.win`), `ut_scan.h` (encuentra las variables), `ut_rooms.h` (nombres de lugar del juego), `tests/` (pruebas opcionales en Linux).
- `packages/Undertale/` manifest y métricas de la fuente (`fnt_main.vafn`).
- `research/` variables, tabla de salas, vista previa.
