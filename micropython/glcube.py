"""Cubo 3D FireLoom (flwm, modulo frozen) - demo sw3d.

Rotazione e proiezione in fixed-point intero (MicroPython non ha i
float): tabelle seno/coseno x1024, profondita' = divisore prospettico
(minore = piu' vicino), z-buffer in C.
"""

import flwm
import fireloom as disp

S = 180
DIST = 900
FOC = 220
CX = 160
CY = 100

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
    # Bhaskara I, gradi, scala x1024: preciso allo 0.1%, solo interi.
    for d in range(360):
        x = d % 360
        neg = False
        if x >= 180:
            neg = True
            x -= 180
        # x in [0,180]: 4x(180-x)/(40500-x(180-x)), zero agli estremi.
        s = (4 * x * (180 - x) * 1024) // (40500 - x * (180 - x)) if x else 0
        SIN[d] = -s if neg else s
    # Coseno = seno spostato (preciso, niente duplicati di logica).
    for d in range(360):
        COS[d] = SIN[(d + 90) % 360]
    for d in range(360):
        if SIN[d] > 1024:
            SIN[d] = 1024
        if SIN[d] < -1024:
            SIN[d] = -1024


def main():
    _tables()
    win = flwm.create("Cubo 3D", 328, 228)
    gid = disp.gl_create(320, 200)
    lo = disp.gl_create(160, 100)
    fs = disp.gl_create(320, 200)
    if gid is None or lo is None or fs is None:
        flwm.alert("Cubo 3D", "Niente contesto GL.")
        flwm.close(win)
        return None
    win.data["gid"] = gid
    win.data["cur"] = gid
    win.data["fsr"] = False
    win.data["ang"] = 0

    def frame(g, t, s, dist, foc, cx, cy):
        cy1, sy = COS[t], SIN[t]
        # Tilt fisso 25 gradi + spin.
        cx1, sx = COS[25], SIN[25]
        disp.gl_clear(g, 8, 10, 24)
        disp.gl_clear_depth(g)
        pts = []
        for (x, y, z) in V:
            x, y, z = x * s // 180, y * s // 180, z * s // 180
            # Spin Y.
            x1 = (x * cy1 - z * sy) >> 10
            z1 = (x * sy + z * cy1) >> 10
            # Tilt X.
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
            disp.gl_tri3(g, p0[0], p0[1], p0[2],
                         p1[0], p1[1], p1[2], p2[0], p2[1], p2[2], col)
            disp.gl_tri3(g, p0[0], p0[1], p0[2],
                         p2[0], p2[1], p2[2], p3[0], p3[1], p3[2], col)

    def draw(w):
        gid = w.data["gid"]
        t = (w.data["ang"] + 3) % 360
        w.data["ang"] = t
        if w.data.get("fsr"):
            lo = w.data["lo"]
            fs = w.data["fs"]
            frame(lo, t, 90, 450, 110, 80, 50)
            disp.gl_fsr(lo, fs)
            disp.gl_rcas(fs, 5)
            disp.gl_present(fs, w.x + 2, w.y + 24)
            w.data["cur"] = fs
        else:
            frame(gid, t, 180, 900, 220, 160, 100)
            disp.gl_present(gid, w.x + 2, w.y + 24)
            w.data["cur"] = gid

    def throttled(w):
        try:
            disp.gl_present(w.data["cur"], w.x + 2, w.y + 24)
        except Exception:
            pass

    def closed(w):
        try:
            disp.gl_destroy(w.data["gid"])
        except Exception:
            pass
        try:
            disp.gl_destroy(w.data["lo"])
        except Exception:
            pass
        try:
            disp.gl_destroy(w.data["fs"])
        except Exception:
            pass

    win.data["lo"] = lo
    win.data["fs"] = fs
    win.on_draw = draw
    win.on_throttled = throttled
    win.on_close = closed
    return win
