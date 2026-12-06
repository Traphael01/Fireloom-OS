#!/usr/bin/env python3
"""Converte il logo FireLoom PNG in header C (RGB888 raw) per lo splash boot.

Uso:  python3 tools/png2c.py loghi/logo_1080_PNG.png build/splash_logo.h
Riduce a max 960px di larghezza (basta per lo splash, il kernel scala in blit).
Salta se l'output e' piu' nuovo dell'input.
"""
import os
import sys

MAX_W = 960


def main():
    if len(sys.argv) != 3:
        print("uso: png2c.py <input.png> <output.h>")
        return 1
    src, dst = sys.argv[1], sys.argv[2]
    if os.path.exists(dst) and os.path.getmtime(dst) >= os.path.getmtime(src):
        print("splash_logo.h aggiornato, salto.")
        return 0
    from PIL import Image
    im = Image.open(src).convert("RGB")
    if im.width > MAX_W:
        im = im.resize((MAX_W, im.height * MAX_W // im.width), Image.LANCZOS)
    w, h = im.size
    px = im.tobytes()
    os.makedirs(os.path.dirname(dst) or ".", exist_ok=True)
    with open(dst, "w") as f:
        f.write("#pragma once\n")
        f.write("// Generato da tools/png2c.py da %s (%dx%d)\n" % (src, w, h))
        f.write("#define SPLASH_W %d\n#define SPLASH_H %d\n" % (w, h))
        f.write("static const unsigned char splash_logo[%d] = {\n" % (w * h * 3))
        for i in range(0, len(px), 12):
            chunk = px[i:i + 12]
            f.write(",".join(str(b) for b in chunk) + ",\n")
        f.write("};\n")
    print("splash_logo.h: %dx%d (%d byte)" % (w, h, w * h * 3))
    return 0


if __name__ == "__main__":
    sys.exit(main())
