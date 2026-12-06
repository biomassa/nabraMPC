#!/usr/bin/env python3
"""Write TUI.json and Q-Links.json for nabraMPC (generic MPC slot on every control).

SPDX-License-Identifier: AGPL-3.0-or-later

Layout (parameter indices, as src/nabraMPC.cpp):
  0 Master, 1 Oversample                  -> key 1 "MAIN": column 1 (Master on top, Q-Link 13; Oversample Q-Link 9)
  2..21 volumes (Trang1-4, Noise1-4, Sine1-8, Wave1-4)
                                          -> key 2 "VOL 1": columns Trang, Noise, Sine1-4, Sine5-8; "VOL 2": Wave
  22..117 slots 1-32 (From, To, Cord)     -> key 3 "1-4" .. "29-32": one slot per column (From, To, Cord, 4th empty)
  118 Pick (0 = closed, 1..64), 119 Panel title, 120 Boards knob, 121 Jacks knob, 122.. the two lists
      -> the Board -> Jack panel over the PATCH sub-pages; Q-Link 1 = Boards, Q-Link 2 = Jacks on every one.
A tap on a From/To control (a clear button on top of it) sets Pick to 2 * slot + end + 1 and opens the panel.
Usage: make_skin.py [out folder]   (default: ../skins beside this script)
"""
import json
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "third_party"))
import skin_ui as ui   # noqa: E402  (MIT, the blackdingus skin parts: finger-scrolled lists, picture buttons)

MASTER, OVERSAMPLE, VOL0, SLOT0, SLOTS = 0, 1, 2, 22, 32
PICK, TITLE, BOARDS, JACKS = 118, 119, 120, 121
ROWS, BAR = 9, 10
BD_ROW0 = 122
BD_SEL0, BD_TX, BD_BAR0 = BD_ROW0 + ROWS, BD_ROW0 + 2 * ROWS, BD_ROW0 + 2 * ROWS + 2
JK_ROW0 = BD_BAR0 + 2 * BAR
JK_SEL0, JK_TX, JK_BAR0 = JK_ROW0 + ROWS, JK_ROW0 + 2 * ROWS, JK_ROW0 + 2 * ROWS + 2
PARAMS = JK_BAR0 + 2 * BAR
PICKS = 2 * SLOTS                     # Pick 1..64; 65 steps with 0
assert PARAMS == 202

MAIN = {(0, 0): MASTER, (0, 1): OVERSAMPLE}
VOL1 = {(c, r): VOL0 + 4 * c + r for c in range(4) for r in range(4)}
VOL2 = {(0, r): VOL0 + 16 + r for r in range(4)}
# list geometry (as the H8000 browser): title row, headers, 9 rows of 56 px from y 100; Boards 1/3, Jacks 2/3
BD_X, BD_W, JK_X, JK_W, HEAD_Y, ROW_Y = 40, 380, 470, 740, 56, 100
XS, YS = (23, 343, 663, 983), (45, 196, 346, 497)
QX = (13, 333, 653, 973)


def patch_page(page):
    """The 4 slots of a PATCH sub-page: {(col, row): param}; Q-Link 1 / 2 (row 3 of columns 1 / 2) scroll the lists."""
    cells = {}
    for c in range(4):
        s = 4 * page + c
        for r in range(3):
            cells[(c, r)] = SLOT0 + 3 * s + r
    return cells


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


class Panel:
    """The Board -> Jack panel parts (pictures written to the skin folder)."""

    def __init__(self, out):
        self.out = out
        self.parts = ui.Lists(out, "nb", PICK, PICKS + 1)
        self.none, self.bars = ui.bar_pictures(out, "nb")
        self.vis = "RangedEnabling/1/%d/%d/Parameter %d" % (PICKS, PICKS + 1, PICK)   # open while Pick is 1..64
        self.clear = self.parts._img("clear", 278, 107, "", None, (0, 0, 0))

    def lists(self):
        top, under = [], []
        for tag, header, row0, sel0, tx, bar0, x, w in (("bd", "Boards", BD_ROW0, BD_SEL0, BD_TX, BD_BAR0, BD_X, BD_W),
                                                        ("jk", "Jacks", JK_ROW0, JK_SEL0, JK_TX, JK_BAR0, JK_X, JK_W)):
            t, u = ui.finger_list(tag, header, row0, sel0, tx, bar0, x, HEAD_Y, ROW_Y, w, ROWS, self.none, self.bars)
            top += t
            under += u
        return under + top

    def opener(self, param, col, row):
        """A clear button over a From / To control: a tap sets Pick (opens the panel for it)."""
        s, end = (param - SLOT0) // 3, (param - SLOT0) % 3
        return ui._button("open%d" % param, "Parameter %d" % PICK, self.clear, self.clear, 2 * s + end + 1, PICKS + 1,
                          "%d %d 278 107" % (XS[col], YS[row]))

    def panel(self):
        """Over the whole page: the amber title ("FROM 12"), the lists, X (closes: Pick = 0).
        The background is a button on the title parameter (no effect), so taps do not reach the controls under it."""
        bg = self.parts._img("panel_bg", 1280, 628, "", ui.PANEL_C, (0, 0, 0), border=(0x6a, 0x6a, 0x6c))
        x_img = self.parts._img("close", 44, 44, "X", ui.OFF_C, (0xe4, 0xe4, 0xe6), 24)
        out = [ui._button("panel", "Parameter %d" % TITLE, bg, bg, 0, 2, "0 0 1280 628")]
        out += self.lists()
        # the title as H8000's BROWSE title: dark text on an amber 170 x 44 box (a value label: "FROM 12", "TO 3")
        out.append(ui._entry("title_box", "Image", {"version": 2, "imageType": "Regular", "colour": "ffd9a64d", "image": ""},
                             "16 6 170 44"))
        out.append(ui._label("title", "Parameter %d" % TITLE, "Value", "16 6 170 44", ui.TITLE_PX, "ff1e1d1e",
                             "horizontallyCentred verticallyCentred"))
        out.append(ui._button("x", "Parameter %d" % PICK, x_img, x_img, 0, PICKS + 1, "%d 6 44 44" % (1280 - 52)))   # last: on top
        return self.parts._container("nb_panel", out, "0 0 1280 628", self.vis, hide_qlink=True)


def entry(param, col, row):
    return ('{"version": 2, "componentData": {"version": 1, "name": "p%d", "type": "slot", "data": {"version": 1, "handleName": "Data"}}, '
            '"handle remapping": {"version": 1, "map": [{"key": "Data", "value": "Parameter %d"}]}, '
            '"bounds": {"version": 1, "acceptsHWFocus": "Yes", "showWhenDataModelInvalid": "HideOnInvalidName", "whenVisible": "Always", '
            '"boundsType": "Absolute", "bounds": "%d %d 278 107"}}' % (param, param, XS[col], YS[row]))


def tabs():
    """[(name, fn key, sub index, {(col,row): param}, qlink extras)] in function-key order."""
    out = [("MAIN", 0, 0, MAIN, {}), ("VOL 1", 1, 0, VOL1, {}), ("VOL 2", 1, 1, VOL2, {})]
    for page in range(SLOTS // 4):
        out.append(("%d-%d" % (4 * page + 1, 4 * page + 4), 2, page, patch_page(page), {(0, 3): BOARDS, (1, 3): JACKS}))
    return out


def tui(panel):
    parts = []
    panel_entries = [json.dumps(e) for e in panel.panel()]   # one definition, the same entry on every PATCH sub-page
    for name, key, sub, cells, _ in tabs():
        children = [entry(p, c, r) for (c, r), p in sorted(cells.items())]
        qbounds = fitted_bounds(cells)   # each column's frame fits its controls (PATCH: From, To, Cord)
        if key == 2:
            children += [json.dumps(panel.opener(p, c, r)) for (c, r), p in sorted(cells.items()) if (p - SLOT0) % 3 < 2]
            children += panel_entries
        parts.append('''{"version": 1, "tabName": "%s", "fnKeyIndex": %d, "fnKeySubIndex": %d,
  "componentDefinition": {"version": 2, "actions": [], "backgroundData": %s,
    "ignoreMousePresses": false, "disableCoarseDataWheel": false,
    "componentsData": [
      %s]},
  "qlinkBoundsData": %s}''' % (name, key, sub, BG % ("ff1e1d1e", "ff1e1d1e"), ",\n      ".join(children), qbounds))
    return ('{"pageData": {"version": 1,\n "componentDefinitions": {"version": 2, "importFiles": [], "localComponentDefinitions": [\n'
            + SLOT + ",\n" + OVERLAY + ",\n" + panel.parts.definitions_json() + ']},\n "replacementStrings": [],\n "info": {"version": 1, "type": "CompleteDescription"},\n "tabs": [\n'
            + ",\n".join(parts) + "]}}\n")


def qlinks(cells):
    q = {}
    for n in range(1, 17):
        col, row = (n - 1) % 4, 3 - (n - 1) // 4      # Q-Link n = 13 + col - 4 * row
        q[n] = cells.get((col, row), -1)
    return ", ".join('"Q-Link %d": %d' % (n, q[n]) for n in range(1, 17))


def qlinks_json():
    entries = []
    for name, key, s, cells, extra in tabs():
        entries.append('{"Tab": %d, "SubTab": %d, "Bank Direction": "Column", "Q-Links": {%s}}'
                       % (key + 1, s + 1, qlinks({**cells, **extra})))
    program = qlinks(VOL1)   # Program Mode: the 16 volumes of VOL 1
    return ('{"version": 4, "info": {"version": 1, "type": "CompleteDescription"},\n "Screen Mode Q-Links": {"version": 4, "map": [\n  '
            + ",\n  ".join(entries) + ']},\n "Program Mode Q-Links": {' + program + "}}\n")


if __name__ == "__main__":
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "skins")
    os.makedirs(out, exist_ok=True)
    panel = Panel(out)
    with open(os.path.join(out, "TUI.json"), "w") as f:
        f.write(tui(panel))
    panel.parts.write_images()
    with open(os.path.join(out, "Q-Links.json"), "w") as f:
        f.write(qlinks_json())
    print("wrote", len(tabs()), "tabs to", out)
