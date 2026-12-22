#!/usr/bin/env python3
"""Generates packages/Undertale/dualscreen/manifest.json.

The package ships no game art or text of its own: every picture and the font come from the
player's own romfs/game.win through the module (module:gm:..., module:room:..., module:font) and
every number and name comes from the player's own save through the module's points (ut.*).

Screens (canvas 1240x1080, black), switched by the module through the ut.v_* gates:
  logo      ut.v_logo     title logo; a tap (or ~15 s) goes to the Continue panel
  continue  ut.v_cont     framed panel like the game's Continue screen: name, LV, time, location,
                          Frisk (walking / standing / Chara), HP bar, gold, saved room behind
  no file   ut.v_nofile   "NO FILE --:--" panel when no save is readable
  options   ut.v_opts     the Y/X field menu: name box, ITEM/STAT/CELL box, panel on the right
  map       ut.v_map      framed map of the saved room
  Map / Options buttons at the bottom while in the game (ut.v_game).
"""
import json
import pathlib

OUT = pathlib.Path(__file__).resolve().parents[2] / "packages" / "Undertale" / "dualscreen" / "manifest.json"
WHITE, BLACK, YELLOW, GRAY = "#FFFFFFFF", "#FF000000", "#FFFFFF00", "#FF808080"
SCALE, LINE = 2, 64  # fnt_main is ~32 px tall: a line at text_scale 2 is 64 px on this canvas

w = []


def rect(x, y, ww, hh, color, gate, **kw):
    d = {"type": "rect", "rect": [x, y, ww, hh], "color": color, "need_bind": gate}
    d.update(kw)
    w.append(d)


def label(x, y, ww, bind, gate, align="left", color=WHITE, scale=SCALE, text="", hh=LINE):
    d = {"type": "label", "rect": [x, y, ww, hh], "text": text, "text_scale": scale, "align": align,
         "color": color, "need_bind": gate}
    if bind:
        d["bind_text"] = bind
    w.append(d)


def box(x, y, ww, hh, gate, border=8):
    rect(x, y, ww, hh, WHITE, gate)
    rect(x + border, y + border, ww - 2 * border, hh - 2 * border, BLACK, gate)


def tap(x, y, ww, hh, gate, action):
    w.append({"type": "rect", "rect": [x, y, ww, hh], "color": "#00000000", "need_bind": gate, "on_tap": action})


def heart(x, y, size, gate, id_):
    w.append({"type": "image", "id": id_, "rect": [x, y, size, size], "src": "module:gm:spr_heart:0:1",
              "need_bind": gate})


# ---- logo -------------------------------------------------------------------------------
w.append({"type": "image", "id": "logo", "rect": [0, 60, 1240, 930], "src": "module:gm:spr_undertaletitle:0:2",
          "need_bind": "ut.v_logo"})
tap(0, 0, 1240, 1080, "ut.v_logo", "go_cont")

# ---- Continue panel ---------------------------------------------------------------------
C = "ut.v_cont"
box(60, 60, 1120, 840, C)
w.append({"type": "image", "id": "cont_room", "rect": [68, 68, 1104, 828], "src_bind": "ut.room_src",
          "tint": "#8CFFFFFF", "need_bind": C})
label(100, 88, 420, "ut.c_name", C)
label(520, 88, 200, "ut.c_lv", C, align="center")
label(820, 88, 320, "ut.t_time", C, align="right")
label(100, 168, 1040, "ut.loc", C)
label(700, 330, 440, "ut.c_gold", C, align="right")
w.append({"type": "image", "id": "frisk", "rect": [560, 400, 120, 180], "src_bind": "ut.walk_src", "need_bind": C})
label(380, 720, 100, None, C, text="HP")
rect(490, 736, 120, 36, YELLOW, C)
label(640, 720, 340, "ut.c_hp", C)
tap(60, 60, 1120, 840, C, "go_opts")

# ---- NO FILE ----------------------------------------------------------------------------
N = "ut.v_nofile"
box(60, 60, 1120, 840, N)
label(100, 100, 600, None, N, text="NO FILE")
label(820, 100, 320, None, N, text="--:--", align="right")
label(100, 220, 1040, None, N, text="Human has not fallen... for now.")
heart(570, 560, 100, N, "nofile_heart")
tap(60, 60, 1120, 840, N, "refresh")

# ---- Options (Y / X menu) -----------------------------------------------------------------
O = "ut.v_opts"
box(60, 140, 430, 300, O)
label(96, 156, 360, "ut.t_name", O)
label(96, 220, 360, "ut.b_lv", O)
label(96, 284, 360, "ut.b_hp", O)
label(96, 348, 360, "ut.b_gold", O)

box(60, 460, 430, 320, O)
for i, (name, bind, action) in enumerate((("ITEM", "ut.sel_item", "nav_item"),
                                          ("STAT", "ut.sel_stat", "nav_stat"),
                                          ("CELL", "ut.sel_cell", "nav_cell"))):
    y = 496 + i * 88
    label(170, y, 280, None, O, text=name)
    heart(92, y + 8, 48, bind, f"heart_{name.lower()}")
    tap(60, y - 12, 430, 88, O, action)

box(520, 140, 660, 640, O)

S = "ut.show_stat"
label(560, 160, 600, "ut.t_name", S)
label(560, 250, 600, "ut.t_lv", S)
label(560, 314, 600, "ut.t_hp", S)
label(560, 410, 330, "ut.t_at", S)
label(560, 474, 330, "ut.t_df", S)
label(890, 410, 280, "ut.t_exp", S)
label(890, 474, 280, "ut.t_next", S)
label(560, 570, 600, "ut.t_weapon", S)
label(560, 634, 600, "ut.t_armor", S)
label(560, 698, 600, "ut.t_gold", S)

heart(552, 164, 48, "ut.show_item", "item_heart")
for i in range(8):
    label(620, 160 + i * 64, 540, f"ut.item{i}", "ut.show_item")
    label(620, 160 + i * 64, 540, f"ut.cell{i}", "ut.show_cell")
label(560, 700, 200, None, "ut.show_item", text="USE")
label(800, 700, 200, None, "ut.show_item", text="INFO")
label(1010, 700, 160, None, "ut.show_item", text="DROP")

# ---- Map ---------------------------------------------------------------------------------
M = "ut.v_map"
label(40, 4, 1160, "ut.loc", M, align="center")
box(60, 92, 1120, 832, M)
w.append({"type": "image", "id": "map_room", "rect": [68, 100, 1104, 816], "src_bind": "ut.room_src", "need_bind": M})

# ---- Map / Options buttons while in the game ---------------------------------------------
G = "ut.v_game"
for x, name, hl, lo, action in ((60, "Map", "ut.hl_map", "ut.lo_map", "go_map"),
                                (640, "Options", "ut.hl_opts", "ut.lo_opts", "go_opts")):
    box(x, 940, 540, 100, G, border=6)
    label(x, 958, 540, None, hl, align="center", color=YELLOW, text=name)
    label(x, 958, 540, None, lo, align="center", text=name)
    tap(x, 940, 540, 100, G, action)

# back to the Continue panel (top-left corner) while in the game
tap(0, 0, 200, 70, "ut.v_back", "go_cont")

# small diagnostic line: which save files the module could read
label(40, 1046, 1160, "ut.dbg", "ut.ready", color=GRAY, scale=1, hh=32)

manifest = {
    "format": 1,
    "name": "Undertale companion",
    "title_id": "010080B00AD66000",
    "min_runtime": 20,
    "canvas_w": 1240,
    "canvas_h": 1080,
    "background": BLACK,
    "font": "module:fontdata",
    "font_atlas": "module:font",
    "actions": {
        "go_cont": {"kind": "module", "action": "go", "argument": 1},
        "go_opts": {"kind": "module", "action": "go", "argument": 2},
        "go_map": {"kind": "module", "action": "go", "argument": 3},
        "refresh": {"kind": "module", "action": "refresh", "argument": 0},
        "nav_item": {"kind": "module", "action": "nav", "argument": 0},
        "nav_stat": {"kind": "module", "action": "nav", "argument": 1},
        "nav_cell": {"kind": "module", "action": "nav", "argument": 2},
    },
    "pages": [{"id": "main", "title": "Undertale", "widgets": w}],
}

OUT.parent.mkdir(parents=True, exist_ok=True)
OUT.write_text(json.dumps(manifest, indent=1) + "\n", encoding="utf-8")
print("wrote", OUT, len(w), "widgets")
