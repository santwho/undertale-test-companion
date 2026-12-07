# Undertale (Switch, NXTALE) - referencia para el companion

Build ID (main): 4FCC0B0A5B4C63F56419A73EE00DC3C0  | Title ID: 010080B00AD66000
Runner: YoYo Switch Runner (GameMaker 1.4, bytecode 16). game.win en romfs:/game.win.

## Variables globales relevantes (existen en VARI de game.win)
charname, lv, hp, maxhp, gold, xp, kills, weapon, armor, at, df, wstrength, item[], itemname[], phone[], phonename[],
plot, flag[], menuno, menucoord[], choice, interact, inbattle, currentroom, area, bmenuno, bmenucoord, battlegroup, language.

## Hipotesis a verificar con el detective (en el emulador)
- global.interact == 5 mientras el menu de pausa esta abierto (por confirmar).
- global.menuno = pantalla del menu (principal / ITEM / STAT / CELL); global.menucoord[0] = cursor del principal.
- Los valores son doubles de GameMaker (RValue); las direcciones del heap cambian entre arranques.

## Scripts utiles en game.win
scr_roomname, scr_itemname/scr_itemnamelist, scr_phonename, scr_save, scr_hplat
Objetos: obj_mainchara, obj_dialoguer, obj_overworldcontroller, obj_battlecontroller

## Sprites / fuentes
spr_heart (16x16), spr_heartsmall (9x9), spr_border; fuentes: fnt_main, fnt_maintext, fnt_small, fnt_plain, fnt_curs
