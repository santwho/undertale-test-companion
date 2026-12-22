#!/usr/bin/env python3
"""Generates packages/Undertale/dualscreen/manifest.json.

The package ships no game art or text: every picture and the font come from the player's own
romfs/game.win through the module (module:gm:..., module:room:..., module:font), and every
number and name comes from the player's own save through the module's published points (ut.*).

Layout (canvas 1240x1080, black):
  logo page   ut.on_title   the title logo (tap = go on once a save exists)
  main page   ut.on_main    saved room as a dimmed backdrop, location text top right,
                            the field menu boxes (name/LV/HP/gold, ITEM/STAT/CELL with the heart),
                            the panel of the selected tab, and Frisk (walking / standing / Chara).
"""
import json
import pathlib

OUT = pathlib.Path(__file__).resolve().parents[2] / "packages" / "Undertale" / "dualscreen" / "manifest.json"
WHITE, BLACK = "#FFFFFFFF", "#FF000000"
SCALE = 2  # text_scale: fnt_main is ~32 px tall, so a line is 64 px on the 1240x1080 canvas
LINE = 64

w = []


def rect(x, y, ww, hh, color, gate, **kw):
    d = {"type": "rect", "rect": [x, y, ww, hh], "color": color, "need_bind": gate}
    d.update(kw)
    w.append(d)


def label(x, y, ww, text_bind, gate, align="left", color=WHITE, scale=SCALE, text=""):
    w.append({"type": "label", "rect": [x, y, ww, LINE], "text": text, "bind_text": text_bind,
              "text_scale": scale, "align": align, "color": color, "need_bind": gate})


def box(x, y, ww, hh, gate):
    rect(x, y, ww, hh, WHITE, gate)
    rect(x + 8, y + 8, ww - 16, hh - 16, BLACK, gate)


# ---- logo page ---------------------------------------------------------------------------
w.append({"type": "image", "id": "logo", "rect": [0, 60, 1240, 930], "src": "module:gm:spr_undertaletitle:0:2",
          "need_bind": "ut.on_title"})
w.append({"type": "rect", "rect": [0, 0, 1240, 1080], "color": "#00000000", "need_bind": "ut.on_title",
          "on_tap": "skip_title"})

# ---- main page ---------------------------------------------------------------------------
M = "ut.on_main"
w.append({"type": "image", "id": "room", "rect": [0, 60, 1240, 930], "src_bind": "ut.room_src",
          "tint": "#66FFFFFF", "need_bind": M})
label(40, 4, 1160, "ut.loc", M, align="right")

# field menu: name / LV / HP / gold
box(40, 110, 440, 330, M)
label(76, 126, 380, "ut.t_name", M)
label(76, 190, 380, "ut.b_lv", M)
label(76, 254, 380, "ut.b_hp", M)
label(76, 318, 380, "ut.b_gold", M)

# ITEM / STAT / CELL with the heart on the selected row
box(40, 460, 440, 330, M)
for i, (name, bind, action) in enumerate((("ITEM", "ut.sel_item", "nav_item"),
                                          ("STAT", "ut.sel_stat", "nav_stat"),
                                          ("CELL", "ut.sel_cell", "nav_cell"))):
    y = 496 + i * 88
    w.append({"type": "label", "rect": [150, y, 280, LINE], "text": name, "text_scale": SCALE,
              "align": "left", "color": WHITE, "need_bind": M})
    w.append({"type": "image", "id": f"heart_{name.lower()}", "rect": [78, y + 8, 48, 48],
              "src": "module:gm:spr_heart:0:1", "need_bind": bind})
    w.append({"type": "rect", "rect": [40, y - 12, 440, 88], "color": "#00000000", "need_bind": M,
              "on_tap": action})

# right panel
box(510, 110, 690, 680, M)

# STAT
S = "ut.show_stat"
label(550, 136, 620, "ut.t_name", S)
label(550, 226, 620, "ut.t_lv", S)
label(550, 290, 620, "ut.t_hp", S)
label(550, 394, 330, "ut.t_at", S)
label(550, 458, 330, "ut.t_df", S)
label(880, 394, 300, "ut.t_exp", S)
label(880, 458, 300, "ut.t_next", S)
label(550, 562, 620, "ut.t_weapon", S)
label(550, 626, 620, "ut.t_armor", S)
label(550, 690, 620, "ut.t_gold", S)

# ITEM and CELL: eight rows each
for i in range(8):
    label(580, 136 + i * 72, 580, f"ut.item{i}", "ut.show_item")
    label(580, 136 + i * 72, 580, f"ut.cell{i}", "ut.show_cell")

# play time, bottom right
label(840, 1000, 360, "ut.t_time", M, align="right")

# Frisk (LV 1-9 walking, LV 10-18 standing, LV 19+ Chara: decided by the module)
w.append({"type": "image", "id": "frisk", "rect": [196, 830, 120, 180], "src_bind": "ut.walk_src", "need_bind": M})

manifest = {
    "format": 1,
    "name": "Undertale companion",
    "title_id": "010080B00AD66000",
    "min_runtime": 20,
    "canvas_w": 1240,
    "canvas_h": 1080,
    "background": BLACK,
    "module_tick_hidden": True,
    "font": "module:fontdata",
    "font_atlas": "module:font",
    "actions": {
        "skip_title": {"kind": "module", "action": "skip_title", "argument": 0},
        "nav_item": {"kind": "module", "action": "nav", "argument": 0},
        "nav_stat": {"kind": "module", "action": "nav", "argument": 1},
        "nav_cell": {"kind": "module", "action": "nav", "argument": 2},
    },
    "pages": [{"id": "main", "title": "Undertale", "widgets": w}],
}

OUT.parent.mkdir(parents=True, exist_ok=True)
OUT.write_text(json.dumps(manifest, indent=1) + "\n", encoding="utf-8")
print("wrote", OUT, len(w), "widgets")
