#!/usr/bin/env python3
"""Draws the lower screen of packages/Undertale/dualscreen/manifest.json on a PC with the module's real images.
   compose_preview.py <game.win> <out.png> [lv] [menu_row] [panel]   panel: char | stat | title"""
import json, os, subprocess, sys, pathlib, tempfile
from PIL import Image, ImageDraw
root = pathlib.Path(__file__).resolve().parents[3]
man = json.load(open(root / "packages/Undertale/dualscreen/manifest.json"))
win, out = sys.argv[1], sys.argv[2]
lv = int(sys.argv[3]) if len(sys.argv) > 3 else 1
row = int(sys.argv[4]) if len(sys.argv) > 4 else 3
panel = sys.argv[5] if len(sys.argv) > 5 else "char"
def tk(scale, w, text): return f"module:ut:text:fnt_main:{scale}:{w}x{scale*32}:{text.encode().hex().upper()}"
pub = {"ut_t_name": tk(4, 440, "Pork"), "ut_t_lv": tk(3, 240, str(lv)), "ut_t_hp": tk(3, 280, f"{16+4*lv}/{16+4*lv}"),
       "ut_t_gold": tk(3, 240, "7"), "ut_char_img": f"module:ut:spr:{'spr_charad' if lv>=19 else 'spr_maincharad'}:{1 if lv<10 else 0}:9:180x270",
       "ut_t_status": tk(1, 560, "OK INT5 MENU0 BAT0 CUR%d" % row)}
for i, t in enumerate(["AT 0", "DF 0", "EXP 0", "NEXT 10", "KILLS 0"]): pub[f"ut_t_s{i}"] = tk(3, 460, t)
found = panel != "title"
vals = {"ut_found": int(found), "ut_panel_stat": int(panel == "stat"), "ut_panel_char": int(panel == "char")}
for r in range(5): vals[f"ut_cur{r}"] = int(r == row)
def visible(w):
    nb = w.get("need_bind")
    if not nb: return True
    neg = nb.startswith("!"); v = vals.get(nb.lstrip("!"), 0)
    return (not v) if neg else bool(v)
shown = [w for w in man["pages"][0]["widgets"] if visible(w)]
keys = [pub.get(w["src_bind"], "") if "src_bind" in w else w.get("src", "") for w in shown]
img_idx = [i for i, w in enumerate(shown) if w["type"] == "image" and keys[i]]
d = tempfile.mkdtemp()
binary = os.environ.get("UT_RENDER", "/tmp/ut_render")
run = subprocess.run([binary, win, d], input="\n".join(keys[i] for i in img_idx) + "\n", capture_output=True, text=True, check=True)
info = [l.split() for l in run.stdout.splitlines()]
canvas = Image.new("RGBA", (man["canvas_w"], man["canvas_h"]), (0, 0, 0, 255))
dr = ImageDraw.Draw(canvas)
pos = {i: n for n, i in enumerate(img_idx)}
for i, w in enumerate(shown):
    x, y, ww, hh = w["rect"]
    if w["type"] == "rect":
        f = w.get("frame", 0)
        dr.rectangle([x, y, x + ww - 1, y + hh - 1], fill=(0, 0, 0, 255))
        if f: dr.rectangle([x, y, x + ww - 1, y + hh - 1], outline=(255, 255, 255, 255), width=f)
    elif i in pos:
        n, ok, iw, ih = info[pos[i]][0], info[pos[i]][1], int(info[pos[i]][2]), int(info[pos[i]][3])
        if ok != "1": print("MISSING image:", keys[i][:90]); continue
        if (iw, ih) != (ww, hh): print("SIZE MISMATCH (would stretch):", keys[i][:70], (iw, ih), "vs rect", (ww, hh))
        im = Image.frombytes("RGBA", (iw, ih), open(f"{d}/{n}.rgba", "rb").read())
        tint = w.get("tint")
        if tint:
            t = [int(tint[k:k + 2], 16) for k in (3, 5, 7)]
            im = Image.merge("RGBA", [im.getchannel(c).point(lambda v, m=t[c]: v * m // 255) for c in range(3)] + [im.getchannel("A")])
        canvas.alpha_composite(im, (x, y))
canvas.convert("RGB").save(out)
print("saved", out, "with", len(shown), "widgets")
