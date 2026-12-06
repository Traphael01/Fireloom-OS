"""GraphyPy FireLoom (flwm, modulo frozen) - profili grafici per processo.

Stile verde NVIDIA su nero: lista dei processi con finestra, FPS live,
e per ognuno: FSR on/off (solo app 3D sw3d), overlay FPS on/off,
limitatore (solo app con tick: dirada i tick e ri-presenta l'ultimo
frame, niente buchi; il gioco rallenta onestamente).
"""

import flwm
import fireloom as disp

GREEN = flwm.THEME["accent"]
DIM = flwm.THEME["app_dim"]
ROW_TOP = 64
ROW_H = 26
NROWS = 6


def _games(me):
    # Finestre con processo proprio = giochi/app reali. `me` (la finestra
    # GraphyPy stessa) e' esclusa: niente overlay su se stessa.
    out = []
    try:
        wins = flwm.windows()
    except Exception:
        return out
    for w in wins:
        if w is me:
            continue
        try:
            pid = w.pid
        except Exception:
            pid = None
        if pid is None:
            continue
        try:
            if not w.visible or not w.on_draw:
                continue
        except Exception:
            continue
        try:
            fps = w.fps
        except Exception:
            fps = 0
        out.append(w)
    return out


def _lim_txt(win):
    try:
        lim = win.fps_limit or 0
    except Exception:
        return "n/d"
    try:
        thr = win.on_throttled
    except Exception:
        thr = None
    if not thr:
        return "n/d"
    if lim == 33:
        return "30FPS"
    if lim == 16:
        return "60FPS"
    return "OFF"


def main():
    win = flwm.create("GraphyPy", 640, 480)
    win.data["rows"] = []
    win.data["sel"] = None
    win.data["msg"] = ""
    win.data["stamp"] = 0
    win.data["boxes"] = {}

    def target():
        sel = win.data["sel"]
        for w in win.data["rows"]:
            try:
                if w.pid == sel:
                    return w
            except Exception:
                continue
        return None

    def refresh(w):
        now = disp.ticks_ms()
        if now - w.data["stamp"] > 2000:
            w.data["rows"] = _games(w)
            w.data["stamp"] = now
            if target() is None:
                w.data["sel"] = None

    def draw(w):
        refresh(w)
        rows = w.data["rows"]
        # y=0 e' DENTRO il contenuto (il framework aggiunge la titlebar).
        flwm.rfill(w, 0, 0, w.w, 28, 6, flwm.THEME["win_alt"])
        flwm.text(w, 14, 6, "GRAPHYPY", GREEN)
        flwm.text(w, 150, 6, "profili grafici (%d)" % len(rows), DIM)
        y = ROW_TOP
        boxes = {}
        for gw in rows[:NROWS]:
            try:
                pid = gw.pid
                fps = gw.fps
                title = str(gw.title)[:24]
            except Exception:
                continue
            if w.data["sel"] == pid:
                flwm.rfill(w, 8, y - 2, w.w - 16, ROW_H, 5,
                           flwm.THEME["accent_dark"])
            flwm.text(w, 14, y, "%-4d %-24s %3dFPS" % (pid, title, fps),
                      flwm.THEME["app_txt"])
            y += ROW_H
        t = target()
        sy = y + 14
        if t is None:
            flwm.text(w, 14, sy, "seleziona un processo", DIM)
        else:
            try:
                nm = str(t.title)[:24]
            except Exception:
                nm = "?"
            flwm.text(w, 14, sy, "> " + nm, GREEN)
            # FSR (solo sw3d).
            try:
                sup = "fsr" in t.data
            except Exception:
                sup = False
            if sup:
                try:
                    on = bool(t.data.get("fsr"))
                except Exception:
                    on = False
                flwm.text(w, 14, sy + 26, "FSR", flwm.THEME["app_txt"])
                flwm.rfill(w, 200, sy + 24, 120, 20, 4,
                         GREEN if on else flwm.THEME["win_alt"])
                flwm.text(w, 232, sy + 26, "ON" if on else "OFF",
                          "#0b0e11" if on else DIM)
                boxes["fsr"] = (200, sy + 24, 120, 20)
            else:
                flwm.text(w, 14, sy + 26, "FSR: n/d (solo app 3D)", DIM)
            # Overlay.
            try:
                ov = bool(t.overlay)
            except Exception:
                ov = False
            flwm.text(w, 14, sy + 52, "Overlay FPS", flwm.THEME["app_txt"])
            flwm.rfill(w, 200, sy + 50, 120, 20, 4,
                        GREEN if ov else flwm.THEME["win_alt"])
            flwm.text(w, 232, sy + 52, "ON" if ov else "OFF",
                      "#0b0e11" if ov else DIM)
            boxes["ov"] = (200, sy + 50, 120, 20)
            # Limite (solo app con tick).
            lt = _lim_txt(t)
            flwm.text(w, 14, sy + 78, "Limite", flwm.THEME["app_txt"])
            if lt == "n/d":
                flwm.text(w, 200, sy + 78, "n/d (solo app con tick)", DIM)
            else:
                flwm.rfill(w, 200, sy + 76, 120, 20, 4,
                           flwm.THEME["win_alt"])
                flwm.text(w, 232, sy + 78, lt, flwm.THEME["app_txt"])
                boxes["lim"] = (200, sy + 76, 120, 20)
        w.data["boxes"] = boxes
        if w.data["msg"]:
            try:
                ch = w.h - flwm.TITLE_H
            except Exception:
                ch = w.h - 24
            flwm.text(w, 14, ch - 24, w.data["msg"][:70], flwm.THEME["warn"])

    def click(w, x, y, buttons):
        if not (buttons & 1):
            return
        # Prima i bottoni dettaglio.
        try:
            boxes = w.data["boxes"]
        except Exception:
            boxes = {}
        for key, (bx, by, bw, bh) in boxes.items():
            if bx <= x < bx + bw and by <= y < by + bh:
                t = target()
                if t is None:
                    return
                try:
                    if key == "fsr":
                        try:
                            cur = bool(t.data.get("fsr"))
                        except Exception:
                            cur = False
                        t.data["fsr"] = not cur
                        w.data["msg"] = "FSR " + ("ON" if not cur else "OFF")
                    elif key == "ov":
                        try:
                            cur = bool(t.overlay)
                        except Exception:
                            cur = False
                        t.overlay = not cur
                        w.data["msg"] = "Overlay " + ("ON" if not cur else "OFF")
                    elif key == "lim":
                        try:
                            lim = t.fps_limit or 0
                        except Exception:
                            lim = 0
                        nxt = 0 if lim == 16 else (16 if lim == 33 else 33)
                        t.fps_limit = nxt
                        w.data["msg"] = "Limite " + _lim_txt(t)
                except Exception as ex:
                    w.data["msg"] = "Errore: " + str(ex)[:40]
                return
        # Poi le righe (frame contenuto: y=0 dentro, come il disegno).
        try:
            rows = w.data["rows"][:NROWS]
            yy = ROW_TOP
            for gw in rows:
                if yy - 4 <= y < yy + ROW_H - 2:
                    try:
                        w.data["sel"] = gw.pid
                    except Exception:
                        pass
                    w.data["msg"] = ""
                    return
                yy += ROW_H
        except Exception as ex:
            w.data["msg"] = "Errore: " + str(ex)[:40]

    win.on_draw = draw
    win.on_click = click
    return win
