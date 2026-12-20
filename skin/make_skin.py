#!/usr/bin/env python3
"""Write TUI.json, Q-Links.json and the pictures for nabraMPC 0.2.0.

SPDX-License-Identifier: AGPL-3.0-or-later

Pages (function keys): MAIN, VOL (VOL 1 / VOL 2), CORDS, PATCH.
  0 Master, 1 Oversample                  -> MAIN: column 1 (Master on top, Q-Link 13; Oversample Q-Link 9)
  2..21 volumes                           -> VOL 1: Trang, Noise, Sine1-4, Sine5-8; VOL 2: Wave
  22..117 the 32 cord slots               -> not on the screen: CORDS edits the selected cord through proxies
  118..201 the 0.1.0 Board/Jack panel     -> no longer on the screen (kept: parameter order is permanent)
  202.. CORDS and PATCH (src/nabraMPC.cpp): the board grid (5-frame film strip per tile, a tap button on top),
  FROM / TO, the jack strip, the cord buttons, ADD / DELETE, and 9 shared list rows (CORDS shows the first 5).
CORDS knobs: 13 From Board, 14 From Jack, 15 To Board, 16 To Jack, 9 Cord, 10 list scroll. PATCH: 10 list scroll.
Usage: make_skin.py [out folder]   (default: ../skins beside this script)
"""
import json
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "third_party"))
import skin_ui as ui   # noqa: E402  (MIT, the blackdingus skin parts: finger-scrolled lists, picture buttons)
# the text in the pictures: DejaVu Sans from the repository (third_party/fonts, free licence), the same on every machine
ui.FONT_PATHS = [os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "third_party", "fonts", "DejaVuSans.ttf")]
assert os.path.exists(ui.FONT_PATHS[0]), ui.FONT_PATHS[0]

MASTER, OVERSAMPLE, VOL0, SLOT0, SLOTS = 0, 1, 2, 22, 32
# 0.2.0 parameters (as the enum in src/nabraMPC.cpp; make_skin checks the count against build/params.json)
CORDS_N, SEL, END, FROM_BOARD, FROM_JACK, TO_BOARD, TO_JACK, CORD_EDIT, SCROLL, BOARD_TAP, JACK_SEL, JACK_COUNT, ACTION = range(202, 215)
JACK_TEXT0, NJ = 215, 8
TILE0, NCELLS = JACK_TEXT0 + NJ, 56
ROWS = 9
ROW_NUM0 = TILE0 + NCELLS
ROW_FROM0, ROW_CORD0, ROW_TO0, ROW_SEL0 = ROW_NUM0 + ROWS, ROW_NUM0 + 2 * ROWS, ROW_NUM0 + 3 * ROWS, ROW_NUM0 + 4 * ROWS
CORDS_TX, PATCH_TX = ROW_SEL0 + ROWS, ROW_SEL0 + ROWS + 2
CORDS_BAR0 = PATCH_TX + 2
PATCH_BAR0 = CORDS_BAR0 + 20
JACK_LIT = PATCH_BAR0 + 20
JACK_USED0 = JACK_LIT + 1
PARAMS = JACK_USED0 + NJ
assert PARAMS == 377
CORDS_ROWS = 5
# the boards in cell order: name, tapestry column, row, reaches the output (a Vol pot, or Out1)
CELLS = [("Kee1", 0, 0, 0),("Duo1", 0, 1, 0),("Wheel1", 0, 2, 0),("Tick1", 0, 3, 0),("Slope1", 1, 0, 0),("Slope2", 1, 1, 0),("Port1", 1, 2, 0),("Port2", 1, 3, 0),("Slope3", 2, 0, 0),("Slope4", 2, 1, 0),("Slope5", 2, 2, 0),("Slope6", 2, 3, 0),("Shot1", 3, 0, 0),("Shot2", 3, 1, 0),("Shot3", 3, 2, 0),("Shot4", 3, 3, 0),("Dust1", 4, 0, 0),("Dust2", 4, 1, 0),("Stair1", 4, 2, 0),("Stair2", 4, 3, 0),("Rand1", 5, 0, 0),("Rand2", 5, 1, 0),("Trand1", 5, 2, 0),("Trand2", 5, 3, 0),("Swoop1", 6, 0, 0),("Swoop2", 6, 1, 0),("Swoop3", 6, 2, 0),("Swoop4", 6, 3, 0),("Pulse1", 7, 0, 0),("Pulse2", 7, 1, 0),("Pulse3", 7, 2, 0),("Pulse4", 7, 3, 0),("Trang1", 8, 0, 1),("Trang2", 8, 1, 1),("Trang3", 8, 2, 1),("Trang4", 8, 3, 1),("Noise1", 9, 0, 1),("Noise2", 9, 1, 1),("Noise3", 9, 2, 1),("Noise4", 9, 3, 1),("Sine1", 10, 0, 1),("Sine2", 10, 1, 1),("Sine3", 10, 2, 1),("Sine4", 10, 3, 1),("Sine5", 11, 0, 1),("Sine6", 11, 1, 1),("Sine7", 11, 2, 1),("Sine8", 11, 3, 1),("Wave1", 12, 0, 1),("Wave2", 12, 1, 1),("Wave3", 12, 2, 1),("Wave4", 12, 3, 1),("Pow1", 13, 0, 0),("Pow2", 13, 1, 0),("Pow3", 13, 2, 0),("Out1", 13, 3, 1),]
CORD_NAMES = ["Wire", "1k", "10k", "100k", "Cap", "Diode"]

MAIN = {(0, 0): MASTER, (0, 1): OVERSAMPLE}
VOL1 = {(c, r): VOL0 + 4 * c + r for c in range(4) for r in range(4)}
VOL2 = {(0, r): VOL0 + 16 + r for r in range(4)}
XS, YS = (23, 343, 663, 983), (45, 196, 346, 497)
QX = (13, 333, 653, 973)


def fitted_bounds(cells):
    """One rectangle per filled column, 10 px around its rows (generator grid: rows 107 high, 43 apart)."""
    rects = []
    for col in range(4):
        rows = sorted(r for (c, r) in cells if c == col)
        if not rows:
            continue
        top, bottom = YS[rows[0]] - 10, YS[rows[-1]] + 107 + 10
        rects.append('"%d %d 298 %d"' % (QX[col], top, bottom - top))
    return "[" + ", ".join(rects) + "]"


BG = '{"version": 1, "focussed": {"version": 1, "colour": "%s", "image": ""}, "unfocussed": {"version": 1, "colour": "%s", "image": ""}}'

SLOT = '''{"key": "slot", "value": {"version": 2,
  "actions": [
    {"version": 1, "onAction": "Mouse Down", "handler": "Q-Link", "handleName": "Data", "additionalData": ""},
    {"version": 1, "onAction": "Double Click", "handler": "Show Overlay", "handleName": "Data", "additionalData": "knob overlay"},
    {"version": 1, "onAction": "Enter Pressed", "handler": "Show Overlay", "handleName": "Data", "additionalData": "knob overlay"}],
  "backgroundData": ''' + BG % ("0", "0") + ''',
  "ignoreMousePresses": false, "disableCoarseDataWheel": false,
  "componentsData": [
    {"version": 2, "componentData": {"version": 1, "name": "focus", "type": "Focus", "data": {"version": 1, "backgroundColour": "19ffffff", "outlineColour": "ffe81f40", "backgroundInset": 4.0, "outlineThickness": 1.0}},
     "handle remapping": {"version": 1, "map": []},
     "bounds": {"version": 1, "acceptsHWFocus": "No", "showWhenDataModelInvalid": "Show", "whenVisible": "WhenFocussed", "boundsType": "Absolute", "bounds": "0 0 278 107"}},
    {"version": 2, "componentData": {"version": 1, "name": "slider", "type": "Slider", "data": {"version": 1, "handleName": "Data"}},
     "handle remapping": {"version": 1, "map": []},
     "bounds": {"version": 1, "acceptsHWFocus": "No", "showWhenDataModelInvalid": "Show", "whenVisible": "Always", "boundsType": "Absolute", "bounds": "15 15 248 77"}}]}}'''

OVERLAY = '''{"key": "knob overlay", "value": {"version": 2, "actions": [],
  "backgroundData": ''' + BG % ("0", "0") + ''',
  "ignoreMousePresses": true, "disableCoarseDataWheel": false,
  "componentsData": [
    {"version": 2, "componentData": {"version": 1, "name": "overlay", "type": "KnobOverlay", "data": {
      "version": 2,
      "version": 1,
      "actions": [{"version": 1, "onAction": "Focus Lost", "handler": "Focus Lost", "handleName": "Focus Lost", "additionalData": ""}],
      "overlayType": "Knob With Header", "scaleType": "Linear", "polarityType": "Unipolar", "showMinusSign": true, "handleName": "Data"}},
     "handle remapping": {"version": 1, "map": []},
     "bounds": {"version": 1, "acceptsHWFocus": "Yes", "showWhenDataModelInvalid": "Show", "whenVisible": "Always", "boundsType": "Absolute", "bounds": "0 0 1280 800"}}]}}'''



# ----- colours (mockups cords_columns.png / patch_columns_shared.png) -----
BGC = (0x1e, 0x1d, 0x1e)
AMBER, CYAN, OFF = (0xd9, 0xa6, 0x4d), (0x4d, 0xc4, 0xd9), (0x3a, 0x3a, 0x3c)
DARK, DIM = (0x2c, 0x2c, 0x2e), (0x23, 0x23, 0x24)
INK, WHITE, GREY, DIMTXT = (0x1e, 0x1d, 0x1e), (0xe4, 0xe4, 0xe6), (0x8a, 0x8a, 0x8c), (0x55, 0x55, 0x57)
# the role of a board in the whole patch: source only, destination only, both
SRC, DST, BOTH = (0x4f, 0x8a, 0x4c), (0xa8, 0x55, 0x9e), (0x7c, 0x72, 0xc4)
# tile states (src: 0 no cord, 1 source, 2 selected From, 3 selected To, 4 no inputs while TO, 5 destination, 6 both)
TILE_STATES = [(DARK, GREY), (SRC, INK), (AMBER, INK), (CYAN, INK), (DIM, DIMTXT), (DST, INK), (BOTH, INK)]
# a tapped board whose jack is not picked yet: an outline in the active end's colour
# (src: FROM 7 dark, 8 source, 9 destination, 10 both, 11 To cyan; TO 12 .. 15, 16 From amber)
TILE_STATES += [(bg, fg, AMBER) for bg, fg in [TILE_STATES[i] for i in (0, 1, 5, 6, 3)]]
TILE_STATES += [(bg, fg, CYAN) for bg, fg in [TILE_STATES[i] for i in (0, 1, 5, 6, 2)]]
TILE_STATES = [t if len(t) == 3 else t + (None,) for t in TILE_STATES]
TILE_FRAMES = len(TILE_STATES)
assert TILE_FRAMES == 17
OUTLINE = 3
TILE_W, TILE_H = 86, 48


def argb(c):
    return "ff%02x%02x%02x" % c


def font(size):
    return ui._font(size)


def tile_strip(path, name, mix):
    """One board tile as a 17-frame vertical film strip; a dot in the top right corner marks a board that reaches the output."""
    from PIL import Image, ImageDraw
    im = Image.new("RGBA", (TILE_W, TILE_H * TILE_FRAMES), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    f = font(19)
    for k, (bg, fg, ring) in enumerate(TILE_STATES):
        y = k * TILE_H
        d.rectangle([0, y, TILE_W - 1, y + TILE_H - 1], fill=bg + (255,))
        if ring:
            d.rectangle([0, y, TILE_W - 1, y + TILE_H - 1], outline=ring + (255,), width=OUTLINE)
        b = d.textbbox((0, 0), name, font=f)
        d.text(((TILE_W - (b[2] - b[0])) / 2 - b[0], y + (TILE_H - (b[3] - b[1])) / 2 - b[1]), name, font=f, fill=fg + (255,))
        if mix:
            d.ellipse([TILE_W - 12, y + 4, TILE_W - 5, y + 11], fill=fg + (255,))
    im.save(path)


def row_picture(path, w, arrow_x, fg, bg=None):
    """A list row: the "->" between Cord and To (a picture: Text labels do not draw on the G2)."""
    from PIL import Image, ImageDraw
    im = Image.new("RGBA", (w, 52), (0, 0, 0, 0) if bg is None else bg + (255,))
    d = ImageDraw.Draw(im)
    f = font(30)
    b = d.textbbox((0, 0), "->", font=f)
    d.text((arrow_x, (52 - (b[3] - b[1])) / 2 - b[1]), "->", font=f, fill=fg + (255,))
    im.save(path)


class Pages:
    def __init__(self, out):
        self.out = out
        self.parts = ui.Lists(out, "nb", ACTION, 3)   # pictures and component definitions
        self.none, self.bars = ui.bar_pictures(out, "nb")
        self.extra = []   # pictures written here (not through parts)

    def img(self, key, w, h, text, bg, fg, size=22):
        return self.parts._img(key, w, h, text, bg, fg, size)

    def button(self, name, pidx, on, off, bid, n, rect, vis=None):
        return ui._button(name, "Parameter %d" % pidx, on, off, bid, n, rect, vis)

    def image(self, name, colour, image, rect, vis=None):
        return ui._entry(name, "Image", {"version": 2, "imageType": "Regular", "colour": colour, "image": (image or "Invalid")}, rect, vis)

    def label(self, name, pidx, rect, px, colour, just="left verticallyCentred", vis=None):
        return ui._label(name, "Parameter %d" % pidx, "Value", rect, px, colour, just, vis)

    # ----- CORDS -----
    def grid(self):
        out = []
        clear = self.img("tileclear", TILE_W, TILE_H, "", None, (0, 0, 0))
        for i, (name, col, row, mix) in enumerate(CELLS):
            strip = "nb_tile%d.png" % (i + 1)
            tile_strip(os.path.join(self.out, strip), name, mix)
            x, y = 12 + col * 90, 6 + row * 52
            out.append(ui._entry("tile%d" % i, "Image", {"version": 2, "imageType": "FilmStrip", "colour": "0", "image": strip,
                                                         "numFrames": TILE_FRAMES, "handleName": "Parameter %d" % (TILE0 + i)},
                                 "%d %d %d %d" % (x, y, TILE_W, TILE_H)))
            out.append(self.button("tap%d" % i, BOARD_TAP, clear, clear, i + 1, NCELLS + 1, "%d %d %d %d" % (x, y, TILE_W, TILE_H)))
        return out

    def strip(self):
        out = []
        some = "RangedEnabling/1/%d/%d/Parameter %d" % (SLOTS, SLOTS + 1, CORDS_N)   # no cords: both unlit, no taps
        for k, t in enumerate(("FROM", "TO")):
            on = self.img("end%d_on" % k, 100, 52, t, AMBER, INK, 24)
            off = self.img("end%d_off" % k, 100, 52, t, OFF, WHITE, 24)
            rect = "%d 222 100 52" % (12 + 104 * k)
            out.append(self.image("endoff%d" % k, "0", off, rect))
            out.append(self.button("end%d" % k, END, on, off, k, 2, rect, [some]))
        clear = self.img("jackclear", 126, 52, "", None, (0, 0, 0))
        for i in range(NJ):
            k = i + 1
            x = 232 + i * 130
            rect = "%d 222 126 52" % x
            shown = "RangedEnabling/%d/%d/%d/Parameter %d" % (k, NJ, NJ + 1, JACK_COUNT)
            lit = "IndexedEnabling/%d/%d/Parameter %d" % (k, NJ + 1, JACK_LIT)
            used = "IndexedEnabling/1/2/Parameter %d" % (JACK_USED0 + i)
            mid = "horizontallyCentred verticallyCentred"
            out.append(self.image("jbg%d" % i, "ff3a3a3c", "", rect, [shown]))
            out.append(self.label("jtx%d" % i, JACK_TEXT0 + i, rect, 22, "ffe4e4e6", mid, [shown]))
            # a jack with a cord: the source hue on FROM, the destination hue on TO; the selected cord's jack: amber / cyan
            for layer, cond, cols in (("ju", used, (SRC, DST)), ("jhi", lit, (AMBER, CYAN))):
                for e, c in enumerate(cols):
                    end = "IndexedEnabling/%d/2/Parameter %d" % (e, END)
                    out.append(self.image("%s%d_%d" % (layer, e, i), argb(c), "", rect, [shown, cond, end]))
                    out.append(self.label("%st%d_%d" % (layer, e, i), JACK_TEXT0 + i, rect, 22, argb(INK), mid, [shown, cond, end]))
            out.append(self.button("jack%d" % i, JACK_SEL, clear, clear, k, NJ + 1, rect, [shown]))
        return out

    def cord_buttons(self):
        out = []
        some = "RangedEnabling/1/%d/%d/Parameter %d" % (SLOTS, SLOTS + 1, CORDS_N)   # U33: nothing lit without cords
        for i, t in enumerate(CORD_NAMES):
            rect = "%d 286 110 48" % (12 + i * 114)
            on = self.img("cord%d_on" % i, 110, 48, t, AMBER, INK, 22)
            off = self.img("cord%d_off" % i, 110, 48, t, OFF, WHITE, 22)
            out.append(self.image("cordoff%d" % i, "0", off, rect))
            out.append(self.button("cord%d" % i, CORD_EDIT, on, off, i, len(CORD_NAMES), rect, [some]))
        add = self.img("add", 128, 48, "ADD", OFF, WHITE, 24)
        dele = self.img("delete", 130, 48, "DELETE", OFF, WHITE, 24)
        out.append(self.button("add", ACTION, add, add, 1, 3, "1006 286 128 48"))
        out.append(self.button("delete", ACTION, dele, dele, 2, 3, "1138 286 130 48"))
        return out

    def rows(self, tag, n, x, y0, w, px, tx, bar0):
        """n of the 9 shared rows, aligned columns (#, From, Cord, ->, To); 0.5 = cord, 1 = selected (3-step flag)."""
        top, under = [], []
        arrow = "nb_arrow_%s.png" % tag
        arrow_d = "nb_arrowd_%s.png" % tag
        row_picture(os.path.join(self.out, arrow), w, 528, WHITE)
        row_picture(os.path.join(self.out, arrow_d), w, 528, INK, AMBER)
        cols = ((ROW_NUM0, 14, 44), (ROW_FROM0, 64, 350), (ROW_CORD0, 420, 100), (ROW_TO0, 590, w - 600))
        for r in range(n):
            y = y0 + r * 56
            rect = "%d %d %d 52" % (x, y, w)
            cord = "IndexedEnabling/1/3/Parameter %d" % (ROW_SEL0 + r)
            sel = "IndexedEnabling/2/3/Parameter %d" % (ROW_SEL0 + r)
            top.append(self.image("%s_ar%d" % (tag, r), "0", arrow, rect, [cord]))
            for c, (p0, cx, cw) in enumerate(cols):   # From names in the source hue, To names in the destination hue
                colour = argb(SRC) if c == 1 else argb(DST) if c == 3 else "ffe4e4e6"
                top.append(self.label("%s_c%d_%d" % (tag, c, r), p0 + r, "%d %d %d 52" % (x + cx, y, cw), px, colour, vis=[cord]))
            top.append(self.image("%s_hi%d" % (tag, r), "0", arrow_d, rect, [sel]))
            for c, (p0, cx, cw) in enumerate(cols):
                top.append(self.label("%s_d%d_%d" % (tag, c, r), p0 + r, "%d %d %d 52" % (x + cx, y, cw), px, "ff1e1d1e", vis=[sel]))
        h = n * 56 - 4
        top.append(ui.xypad("%s_touch" % tag, "ResetOnGestureEnd/Parameter %d" % tx, "ResetOnGestureEnd/Parameter %d" % (tx + 1), self.none,
                            "%d %d %d %d" % (x - 16, y0, w + 16, h + 16)))
        bx = x + w + 4
        for k in range(10):
            under.append(ui.xypad("%s_bar%d" % (tag, k), "Parameter %d" % (bar0 + 2 * k), "Parameter %d" % (bar0 + 2 * k + 1), self.bars[k],
                                  "%d %d %d %d" % (-30, y0, bx + 30 + 6, h + (1 << k))))
        return top, under

    def cords_page(self):
        top, under = self.rows("cr", CORDS_ROWS, 12, 346, 1240, 30, CORDS_TX, CORDS_BAR0)
        return under + self.grid() + self.strip() + self.cord_buttons() + top

    def patch_page(self):
        top, under = self.rows("pt", ROWS, 16, 62, 1236, 32, PATCH_TX, PATCH_BAR0)
        count = self.label("count", CORDS_N, "24 6 400 44", 26, "ff8a8a8c")
        return under + [count] + top


def entry(param, col, row):
    return ('{"version": 2, "componentData": {"version": 1, "name": "p%d", "type": "slot", "data": {"version": 1, "handleName": "Data"}}, '
            '"handle remapping": {"version": 1, "map": [{"key": "Data", "value": "Parameter %d"}]}, '
            '"bounds": {"version": 1, "acceptsHWFocus": "Yes", "showWhenDataModelInvalid": "HideOnInvalidName", "whenVisible": "Always", '
            '"boundsType": "Absolute", "bounds": "%d %d 278 107"}}' % (param, param, XS[col], YS[row]))



def tabs():
    """[(name, fn key, sub index, {(col,row): param}, qlink map {n: param})] in function-key order."""
    return [("MAIN", 0, 0, MAIN, None), ("VOL 1", 1, 0, VOL1, None), ("VOL 2", 1, 1, VOL2, None),
            ("CORDS", 2, 0, {}, {13: FROM_BOARD, 14: FROM_JACK, 15: TO_BOARD, 16: TO_JACK, 9: CORD_EDIT, 10: SCROLL}),
            ("PATCH", 3, 0, {}, {10: SCROLL})]


def tui(pages):
    parts = []
    for name, key, sub, cells, _ in tabs():
        if name == "CORDS":
            children = [json.dumps(e) for e in pages.cords_page()]
            qbounds = "[]"   # U24: no Q-Link frame
        elif name == "PATCH":
            children = [json.dumps(e) for e in pages.patch_page()]
            qbounds = "[]"
        else:
            children = [entry(p, c, r) for (c, r), p in sorted(cells.items())]
            qbounds = fitted_bounds(cells)
        parts.append('''{"version": 1, "tabName": "%s", "fnKeyIndex": %d, "fnKeySubIndex": %d,
  "componentDefinition": {"version": 2, "actions": [], "backgroundData": %s,
    "ignoreMousePresses": false, "disableCoarseDataWheel": false,
    "componentsData": [
      %s]},
  "qlinkBoundsData": %s}''' % (name, key, sub, BG % ("ff1e1d1e", "ff1e1d1e"), ",\n      ".join(children), qbounds))
    defs = pages.parts.definitions_json()
    return ('{"pageData": {"version": 1,\n "componentDefinitions": {"version": 2, "importFiles": [], "localComponentDefinitions": [\n'
            + SLOT + ",\n" + OVERLAY + (",\n" + defs if defs else "") + ']},\n "replacementStrings": [],\n "info": {"version": 1, "type": "CompleteDescription"},\n "tabs": [\n'
            + ",\n".join(parts) + "]}}\n")


def qlinks(cells):
    q = {}
    for n in range(1, 17):
        col, row = (n - 1) % 4, 3 - (n - 1) // 4      # Q-Link n = 13 + col - 4 * row
        q[n] = cells.get((col, row), -1)
    return ", ".join('"Q-Link %d": %d' % (n, q[n]) for n in range(1, 17))


def qlinks_json():
    entries = []
    for name, key, s, cells, qmap in tabs():
        if qmap is not None:
            body = ", ".join('"Q-Link %d": %d' % (n, qmap.get(n, -1)) for n in range(1, 17))
        else:
            body = qlinks(cells)
        entries.append('{"Tab": %d, "SubTab": %d, "Bank Direction": "Column", "Q-Links": {%s}}' % (key + 1, s + 1, body))
    program = qlinks(VOL1)   # Program Mode: the 16 volumes of VOL 1
    return ('{"version": 4, "info": {"version": 1, "type": "CompleteDescription"},\n "Screen Mode Q-Links": {"version": 4, "map": [\n  '
            + ",\n  ".join(entries) + ']},\n "Program Mode Q-Links": {' + program + "}}\n")


if __name__ == "__main__":
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "skins")
    os.makedirs(out, exist_ok=True)
    for f in os.listdir(out):   # only what this script writes stays (the 0.1.0 panel pictures go)
        if f.endswith(".png") or f in ("TUI.json", "Q-Links.json"):
            os.remove(os.path.join(out, f))
    pages = Pages(out)
    with open(os.path.join(out, "TUI.json"), "w") as f:
        f.write(tui(pages))
    pages.parts.write_images()
    with open(os.path.join(out, "Q-Links.json"), "w") as f:
        f.write(qlinks_json())
    print("wrote", len(tabs()), "tabs to", out)
