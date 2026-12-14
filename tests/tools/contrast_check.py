#!/usr/bin/env python3
"""add-operator-console 4.4: WCAG contrast of every text colour pair the
console uses, read from the colour tokens in tools/se_bridge_page.html, in
light and dark appearance. Text needs 4.5:1 (3:1 for the 24 px+ titles and
figures); white symbols on coloured circles are non-text graphics (3:1).
Run from the repo root: python3 tests/tools/contrast_check.py
"""
import re
import sys
from pathlib import Path

PAGE = Path(__file__).resolve().parents[2] / "tools" / "se_bridge_page.html"

# (foreground, background, minimum, where it is used)
PAIRS = [
    ("label", "bg", 4.5, "header title, page text"),
    ("label2", "bg", 4.5, "subtitle, section headers, footnotes"),
    ("label", "card", 4.5, "row labels, figures"),
    ("label2", "card", 4.5, "row values, captions, event times"),
    ("label", "fill", 4.5, "input text, stepper glyphs, cancel button"),
    ("green", "bg", 4.5, "result: applied"),
    ("orange", "bg", 4.5, "result: running"),
    ("red", "bg", 4.5, "result: error / not sent"),
    ("red", "card", 3.0, "tripped title 28 px, negative margin 28 px"),
    ("blue", "card", 3.0, "focus outline, chart line (non-text)"),
    ("WHITE", "btn", 4.5, "Apply button text"),
    ("WHITE", "ired", 4.5, "Tighten and Trip button text"),
    ("WHITE", "igreen", 3.0, "status symbol on green (graphic)"),
    ("WHITE", "ired", 3.0, "status symbol on red (graphic)"),
    ("WHITE", "igray", 3.0, "status symbol on grey (graphic)"),
    # zone map panel (add-az-el-zone-inhibit 5.2)
    ("green", "fill", 4.5, "zone box: ALLOWED"),
    ("red", "fill", 4.5, "zone box: INHIBIT; hash mismatch warning text"),
    ("label2", "fill", 4.5, "zone box: caption, cause, stale"),
    ("red", "card", 3.0, "zone polygon outline (graphic)"),
    ("blue", "card", 3.0, "pointing cursor (graphic)"),
    ("WHITE", "iorange", 3.0, "alert / refused symbol (graphic)"),
    ("WHITE", "iblue", 3.0, "event symbol (graphic)"),
    ("label", "alert", 4.5, "alert text"),
    # manual elevation test build (add-manual-elevation-test-input 5.2)
    ("WHITE", "iorange", 4.5, "TEST: manual elevation badge text (13 px bold)"),
    ("label2", "fill", 4.5, "test build note next to the badge"),
    ("orange", "card", 3.0, "test elevation target line on the map (graphic)"),
    ("green", "card", 4.5, "test elevation result: applied"),
    ("red", "card", 4.5, "test elevation result: refused / not sent"),
    # elevation drag handle (add-elevation-drag-handle 2.3)
    ("orange", "card", 3.0, "drag handle pill outline on the map (graphic)"),
    ("WHITE", "iorange", 3.0, "drag handle grip lines (graphic)"),
    ("WHITE", "iorange", 4.5, "drag handle readout text (12 px bold)"),
    ("blue", "card", 3.0, "drag handle keyboard focus ring (graphic)"),
    # switchable external encoder (add-switchable-ext-source 3.2)
    ("WHITE", "btn", 4.5, "encoder switch: selected source (15 px bold)"),
    ("label", "fill", 4.5, "encoder switch: other source"),
    ("label2", "fill", 4.5, "encoder switch: other source while disabled"),
    ("blue", "fill", 3.0, "encoder switch keyboard focus ring (graphic)"),
]


def tokens(block):
    return {k: v for k, v in re.findall(r"--([a-z0-9]+):\s*(#[0-9A-Fa-f]{6})", block)}


def lum(hexc):
    c = [int(hexc[i:i + 2], 16) / 255 for i in (1, 3, 5)]
    c = [x / 12.92 if x <= 0.03928 else ((x + 0.055) / 1.055) ** 2.4 for x in c]
    return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]


def ratio(a, b):
    la, lb = sorted((lum(a), lum(b)), reverse=True)
    return (la + 0.05) / (lb + 0.05)


def main():
    css = PAGE.read_text()
    light = tokens(css.split("@media (prefers-color-scheme: dark)")[0])
    dark = dict(light)
    dark.update(tokens(css.split("@media (prefers-color-scheme: dark)")[1].split("}")[0]))
    fails = 0
    for name, t in (("light", light), ("dark", dark)):
        t = dict(t, WHITE="#FFFFFF")
        for fg, bg, need, where in PAIRS:
            r = ratio(t[fg], t[bg])
            ok = r >= need
            fails += not ok
            print(f"{'ok  ' if ok else 'FAIL'} {name:5} {fg:6} on {bg:5} {r:5.2f}:1 (need {need}) {where}")
    print("all pairs pass" if not fails else f"{fails} pair(s) fail")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
