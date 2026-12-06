"""FSR FPS Demo FireLoom (flwm, modulo frozen) - cubo che gira.

Sopra: cubo renderizzato NATIVO a 320x200. Sotto: STESSO cubo reso a
160x100 e upscalato con FSR1 (EASU+RCAS) a 320x200. Per ognuno: costo
ms misurato live e FPS stimati = 1000/ms. Numeri onesti: su scene
semplici il nativo puo' vincere, FSR paga quando il render costa piu'
dell'upscale.
"""

import flwm
import fireloom as disp

V = ((-1, -1, -1), (1, -1, -1), (1, 1, -1), (-1, 1, -1),
     (-1, -1, 1), (1, -1, 1), (1, 1, 1), (-1, 1, 1))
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


def _frame(gid, ang, s, dist, foc, cx, cy):
    cy1, sy = COS[ang], SIN[ang]
    cx1, sx = COS[25], SIN[25]
    disp.gl_clear(gid, 8, 10, 24)
    disp.gl_clear_depth(gid)
    pts = []
    for (x, y, z) in V:
        x, y, z = x * s, y * s, z * s
        x1 = (x * cy1 - z * sy) >> 10
        z1 = (x * sy + z * cy1) >> 10
        y2 = (y * cx1 - z1 * sx) >> 10
        z2 = (y * sx + z1 * cx1) >> 10
        div = dist + z2
        if div < 1:
            div = 1
        pts.append((cx + (x1 * foc) // div,
                    cy + (y2 * foc) // div, div))
    for (quad, col) in FACES:
        a, b, c, d = quad
        p0, p1, p2, p3 = pts[a], pts[b], pts[c], pts[d]
        disp.gl_tri3(gid, p0[0], p0[1], p0[2],
                     p1[0], p1[1], p1[2], p2[0], p2[1], p2[2], col)
        disp.gl_tri3(gid, p0[0], p0[1], p0[2],
                     p2[0], p2[1], p2[2], p3[0], p3[1], p3[2], col)


def main():
    _tables()
    win = flwm.create("FSR FPS", 648, 500)
    nat = disp.gl_create(320, 200)
    lo = disp.gl_create(160, 100)
    fsr = disp.gl_create(320, 200)
    if nat is None or lo is None or fsr is None:
        flwm.alert("FSR FPS", "Niente contesti GL.")
        flwm.close(win)
        return None
    win.data["ids"] = (nat, lo, fsr)
    win.data["ang"] = 0
    win.data["msN"] = 0
    win.data["msF"] = 0
    win.data["n"] = 0
    win.data["fsr_stamp"] = 0

    def draw(w):
        nat, lo, fsr = w.data["ids"]
        t = (w.data["ang"] + 3) % 360
        w.data["ang"] = t
        # Nativo: ogni frame (costa ~1ms, resta fluido).
        t0 = disp.ticks_us()
        _frame(nat, t, 180, 900, 220, 160, 100)
        disp.gl_present(nat, w.x + 2, w.y + 24)
        usN = disp.ticks_us() - t0
        # FSR: ricalcolo al massimo 2 volte al secondo, se no i suoi
        # ~240ms per frame inchiodano mouse e desktop (tutto gira sullo
        # stesso thread). Il buffer presentato e' sempre l'ultimo buono.
        now = disp.ticks_us()
        usF = 0
        if now - w.data["fsr_stamp"] > 500000 or w.data["n"] == 0:
            w.data["fsr_stamp"] = now
            t0 = disp.ticks_us()
            _frame(lo, t, 90, 450, 110, 80, 50)
            disp.gl_fsr(lo, fsr)
            disp.gl_rcas(fsr, 5)
            usF = disp.ticks_us() - t0
            w.data["msF"] = ((w.data["msF"] * 3 + usF) // 4
                             if w.data["n"] else usF)
        disp.gl_present(fsr, w.x + 2, w.y + 250)
        # Media mobile per numeri stabili (msF solo sui ricalcoli veri).
        w.data["msN"] = (w.data["msN"] * 3 + usN) // 4 if w.data["n"] else usN
        w.data["n"] += 1
        usN = w.data["msN"]
        usF = w.data["msF"]
        fn = 1000000 // usN if usN > 0 else 9999
        ff = 1000000 // usF if usF > 0 else 9999
        flwm.text(w, 14, 228, "NATIVO 320x200: %dus ~%dFPS" % (usN, fn),
                  "#9dd9ff")
        flwm.text(w, 14, 454, "FSR1 160->320: %dus ~%dFPS" % (usF, ff),
                  "#9dd9ff")

    def closed(w):
        try:
            for i in w.data["ids"]:
                disp.gl_destroy(i)
        except Exception:
            pass

    win.on_draw = draw
    win.on_close = closed
    return win
