#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Writes MCUboot's boot picture bitmaps and layout from bitmaps.json.

bitmaps.json holds the three pictures of the approved boot animation preview
(its 1.5x set), drawn from the
application's artwork at that size: the icon (69 x 69), the wordmark
(189 x 36) and the tagline "Your Helping Hand" (142 x 15), as rows of '#'
(ink) and '.' (no ink).

Writes:
- boot_splash_bitmaps.h: the layout of the finished logo (the
  preview's layout(): the block centred on (191, 74), the icon-wordmark gap
  round(icon width x 14 / 46), the wordmark-tagline gap
  round(wordmark height x 5 / 24), the icon centred on the block's height,
  the tagline centred under the wordmark), and each bitmap coded for
  boot_splash_anim.c: every row XORed with the row above (the first with
  nothing), the bits of all rows in one stream, its runs of 0s and of 1s
  (alternating, from a run of 0s, which may be empty) as Rice codes with one
  parameter for the 0-runs and one for the 1-runs (the pair that gives the
  fewest bits), bits most significant first;
- tests/boot_splash/preview_bitmaps.h: the rows as text, for the host test's
  reference renderer, which does its own layout.

  python3 tests/boot_splash/gen_bitmaps.py
"""

import json
import math
import pathlib

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent.parent
NAMES = (("icon", "ICON"), ("word", "WORD"), ("tag", "TAG"))
SCREEN_W, SCREEN_H = 384, 128
CENTRE_X, CENTRE_Y = 191, 74


def js_round(v):
    """JavaScript's Math.round: half up."""
    return math.floor(v + 0.5)


def layout(bm):
    iw, ih = len(bm["icon"][0]), len(bm["icon"])
    ww, wh = len(bm["word"][0]), len(bm["word"])
    tw, th = len(bm["tag"][0]), len(bm["tag"])
    gap = js_round(iw * 14 / 46)
    tgap = js_round(wh * 5 / 24)
    total = iw + gap + ww
    x0 = js_round(CENTRE_X - total / 2)
    block_h = max(ih, wh + tgap + th)
    y0 = max(8, min(SCREEN_H - block_h - 1, js_round(CENTRE_Y - block_h / 2)))
    wy = y0 + js_round((block_h - (wh + tgap + th)) / 2)
    return {
        "ICON": (x0, y0 + js_round((block_h - ih) / 2)),
        "WORD": (x0 + iw + gap, wy),
        "TAG": (x0 + iw + gap + js_round((ww - tw) / 2), wy + wh + tgap),
        "ICON_CX": js_round((SCREEN_W - iw) / 2),
        "CURSOR_W": max(5, js_round(iw / 9)),
        "CURSOR_H": max(1, js_round(ih / 46)),
    }


def xor_bits(rows):
    prev = [0] * len(rows[0])
    bits = []
    for row in rows:
        cur = [1 if c == "#" else 0 for c in row]
        bits += [a ^ b for a, b in zip(cur, prev)]
        prev = cur
    return bits


def runs_of(bits):
    runs, val, n = [], 0, 0
    for b in bits:
        if b == val:
            n += 1
        else:
            runs.append(n)
            val, n = b, 1
    runs.append(n)
    return runs


def rice(value, k):
    return [1] * (value >> k) + [0] + [(value >> i) & 1 for i in range(k - 1, -1, -1)]


def encode(rows):
    runs = runs_of(xor_bits(rows))
    best = None
    for k0 in range(8):
        for k1 in range(8):
            out = []
            for i, r in enumerate(runs):
                out += rice(r, k1 if i % 2 else k0)
            if best is None or len(out) < len(best[2]):
                best = (k0, k1, out)
    k0, k1, out = best
    out += [0] * (-len(out) % 8)
    data = [sum(b << (7 - i) for i, b in enumerate(out[n:n + 8])) for n in range(0, len(out), 8)]
    return k0, k1, data


def main():
    data = json.loads((HERE / "bitmaps.json").read_text())
    pos = layout(data)
    head = ["/*",
            " * MCUboot's boot picture: the icon, the wordmark and the tagline at 1.5x, and",
            " * the finished logo's layout. Written by tests/boot_splash/gen_bitmaps.py from",
            " * tests/boot_splash/bitmaps.json; do not edit. The coding is described there:",
            " * rows XORed with the row above, then Rice-coded runs of 0s and 1s.",
            " *",
            " * SPDX-License-Identifier: Apache-2.0",
            " */",
            "",
            "#ifndef TOHANDS_MCUBOOT_BOOT_SPLASH_BITMAPS_H_",
            "#define TOHANDS_MCUBOOT_BOOT_SPLASH_BITMAPS_H_",
            "",
            "#include <stdint.h>",
            "",
            "/* Top-left corners in the finished logo; the icon's place while its quadrants appear. */"]
    for name in ("ICON", "WORD", "TAG"):
        head += [f"#define SPLASH_{name}_X {pos[name][0]}", f"#define SPLASH_{name}_Y {pos[name][1]}"]
    head += [f"#define SPLASH_ICON_CX {pos['ICON_CX']}",
             "/* The tagline's cursor: width and height. */",
             f"#define SPLASH_CURSOR_W {pos['CURSOR_W']}",
             f"#define SPLASH_CURSOR_H {pos['CURSOR_H']}",
             ""]
    total = 0
    for key, name in NAMES:
        rows = data[key]
        width, height = len(rows[0]), len(rows)
        assert all(len(r) == width for r in rows), key
        k0, k1, code = encode(rows)
        total += len(code)
        head += [f"#define SPLASH_{name}_W  {width}U",
                 f"#define SPLASH_{name}_H  {height}U",
                 f"#define SPLASH_{name}_K0 {k0}U /* Rice parameter of the 0-runs */",
                 f"#define SPLASH_{name}_K1 {k1}U /* Rice parameter of the 1-runs */",
                 "",
                 f"static const uint8_t splash_{key}_code[{len(code)}] = {{"]
        head += ["\t" + " ".join(f"0x{b:02x}," for b in code[i:i + 12]) for i in range(0, len(code), 12)]
        head += ["};", ""]
    head += [f"/* {total} bytes of code in all. */", "",
             "#endif /* TOHANDS_MCUBOOT_BOOT_SPLASH_BITMAPS_H_ */", ""]
    (ROOT / "boot_splash_bitmaps.h").write_text("\n".join(head))
    ref = ["/*",
           " * The boot picture's bitmaps as text rows ('#' = ink), for the reference",
           " * renderer. Written by gen_bitmaps.py from bitmaps.json; do not edit.",
           " *",
           " * SPDX-License-Identifier: Apache-2.0",
           " */",
           ""]
    for key, _ in NAMES:
        ref += [f"static const char *const ref_{key}[] = {{"]
        ref += [f'\t"{r}",' for r in data[key]]
        ref += ["};", ""]
    (HERE / "preview_bitmaps.h").write_text("\n".join(ref))
    print(f"layout {pos}; {total} bytes of code")


if __name__ == "__main__":
    main()
