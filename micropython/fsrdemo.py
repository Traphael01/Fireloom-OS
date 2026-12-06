"""FSR Demo FireLoom (flwm, modulo frozen) - EASU+RCAS veri (AMD, MIT).

Renderizza il cubo a bassa risoluzione (160x100), poi mostra fianco a
fianco: sinistra upscale bilineare, destra FSR1 (EASU+RCAS), con i tempi
in ms. Prova del guadagno: renderizzare piccolo + upscalare.
"""

import flwm
import fireloom as disp

S = 90
DIST = 450
FOC = 110
CX = 80
CY = 50
LW = 160
LH = 100

V = ((-S, -S, -S), (S, -S, -S), (S, S, -S), (-S, S, -S),
     (-S, -S, S), (S, -S, S), (S, S, S), (-S, S, S))
FACES = (((0, 1, 2, 3), 255), ((4, 5, 6, 7), 16711680),
         ((0, 3, 7, 4), 65280), ((1, 2, 6, 5), 16776960),
         ((3, 2, 6, 7), 65535), ((0, 1, 5, 4), 16711935))

SIN = None
COS = None


def _tables():
    global SIN, COS
    if SIN is not None:
        return
    SIN = [0] * 360
    COS = [0] * 360
    for d in range(360):
        x = d % 360
        neg = False
        if x >= 180:
            neg = True
            x -= 180
        s = (4 * x * (180 - x) * 1024) // (40500 - x * (180 - x)) if x else 0
        SIN[d] = -s if neg else s
    for d in range(360):
        COS[d] = SIN[(d + 90) % 360]


def _frame(gid, ang):
    cy, sy = COS[ang], SIN[ang]
    cx, sx = COS[25], SIN[25]
    disp.gl_clear(gid, 8, 10, 24)
    disp.gl_clear_depth(gid)
    pts = []
    for (x, y, z) in V:
        x1 = (x * cy - z * sy) >> 10
        z1 = (x * sy + z * cy) >> 10
        y2 = (y * cx - z1 * sx) >> 10
        z2 = (y * sx + z1 * cx) >> 10
        div = DIST + z2
        if div < 1:
            div = 1
        pts.append((CX + (x1 * FOC) // div,
                    CY + (y2 * FOC) // div, div))
    for (quad, col) in FACES:
        a, b, c, d = quad
        p0, p1, p2, p3 = pts[a], pts[b], pts[c], pts[d]
        disp.gl_tri3(gid, p0[0], p0[1], p0[2],
                     p1[0], p1[1], p1[2], p2[0], p2[1], p2[2], col)
        disp.gl_tri3(gid, p0[0], p0[1], p0[2],
                     p2[0], p2[1], p2[2], p3[0], p3[1], p3[2], col)


def main():
    _tables()
    win = flwm.create("FSR Demo", 648, 300)
    lo = disp.gl_create(LW, LH)
    dstB = disp.gl_create(320, 200)
    dstF = disp.gl_create(320, 200)
    if lo is None or dstB is None or dstF is None:
        flwm.alert("FSR Demo", "Niente contesti GL.")
        flwm.close(win)
        return None
    win.data["ids"] = (lo, dstB, dstF)
    t0 = disp.ticks_ms()
    _frame(lo, 30)
    t_render = disp.ticks_ms() - t0
    t0 = disp.ticks_ms()
    okB = disp.gl_bilinear(lo, dstB)
    t_bil = disp.ticks_ms() - t0
    t0 = disp.ticks_ms()
    okF = disp.gl_fsr(lo, dstF)
    t_easu = disp.ticks_ms() - t0
    t0 = disp.ticks_ms()
    okR = disp.gl_rcas(dstF, 5)
    t_rcas = disp.ticks_ms() - t0
    win.data["ms"] = (t_render, t_bil, t_easu, t_rcas,
                      okB and okF and okR)

    def draw(w):
        lo, dstB, dstF = w.data["ids"]
        disp.gl_present(dstB, w.x + 2, w.y + 24)
        disp.gl_present(dstF, w.x + 322, w.y + 24)
        flwm.text(w, 120, 228, "BILINEARE", "#9dd9ff")
        flwm.text(w, 440, 228, "FSR1 EASU+RCAS", "#9dd9ff")
        tr, tb, te, trc, ok = w.data["ms"]
        flwm.text(w, 14, 248,
                  "cubo160 %dms  bil %dms  easu %dms  rcas %dms  %s" % (
                      tr, tb, te, trc, "OK" if ok else "FALLITO"),
                  "#dfe6f2" if ok else "#ffb0b0")

    def closed(w):
        try:
            for i in w.data["ids"]:
                disp.gl_destroy(i)
        except Exception:
            pass

    win.on_draw = draw
    win.on_close = closed
    return win
