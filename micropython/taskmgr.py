"""Task manager FireLoom (flwm, modulo frozen).

Sopra: processi con [X] per terminare (kernel/desktop/mouse protetti).
Sotto: CPU, RAM, disco e GPU (2s di refresh). Uso/temp GPU senza driver
non esistono: mostra n/d (onesto, non inventato).
"""

import flwm
import fireloom as disp

SYS_NAMES = ("kernel", "desktop", "mouse")
ROW_TOP = 52
ROW_H = 20
NROWS = 8


def _procs():
    try:
        rows = disp.proc_list()
    except Exception:
        return []
    out = []
    for r in rows:
        try:
            out.append((int(r[0]), str(r[1]), str(r[2]), str(r[3])))
        except Exception:
            continue
    return out


def _killable(pid, name, state):
    return state == "run" and name not in SYS_NAMES


def _sz(n):
    try:
        n = int(n)
    except Exception:
        return "n/d"
    if n >= 1073741824:
        return "%d.%d GiB" % (n // 1073741824,
                              (n % 1073741824) * 10 // 1073741824)
    return "%d.%d MiB" % (n // 1048576, (n % 1048576) * 10 // 1048576)


def _temp(dt):
    if dt is None:
        return "n/d"
    try:
        dt = int(dt)
    except Exception:
        return "n/d"
    return "%d.%d C" % (dt // 10, dt % 10)


def _specs():
    out = []
    # CPU
    try:
        brand, cores, mhz = disp.cpu_info()
    except Exception:
        brand, cores, mhz = "n/d", 0, 0
    try:
        u = disp.cpu_usage()
    except Exception:
        u = None
    try:
        t = disp.cpu_temp()
    except Exception:
        t = None
    out.append(("CPU: " + str(brand)[:40], flwm.THEME["app_txt"]))
    out.append(("%s core rilevati @ %s MHz - uso core FireLoom %s - %s" % (
        cores, mhz, (str(u) + "%") if u is not None else "n/d",
        _temp(t)), flwm.THEME["accent"]))
    # RAM unificata: usata / totale.
    try:
        lt, lf, ht, hf = disp.ram_info()
        used = (int(lt) - int(lf)) + (int(ht) - int(hf))
        total = int(lt) + int(ht)
        out.append(("RAM: %s / %s" % (_sz(used), _sz(total)), flwm.THEME["accent"]))
    except Exception:
        out.append(("RAM: n/d", flwm.THEME["accent"]))
    # Disco di sistema.
    try:
        du = disp.disk_usage()
    except Exception:
        du = None
    if du:
        try:
            out.append(("Disco: %s / %s" % (_sz(du[1]), _sz(du[0])),
                        flwm.THEME["accent"]))
        except Exception:
            out.append(("Disco: n/d", flwm.THEME["accent"]))
    else:
        out.append(("Disco: n/d", flwm.THEME["accent"]))
    # GPU rilevata sul bus; render e VRAM dedicata non disponibili senza
    # driver del vendor. Non confondere la dimensione dei PCI BAR con VRAM.
    try:
        gi = disp.gpu_info()
    except Exception:
        gi = None
    if gi:
        try:
            out.append(("GPU: " + str(gi[0])[:40], flwm.THEME["app_txt"]))
            if int(gi[1]) > 0:
                out.append(("VRAM %s" % _sz(gi[1]), flwm.THEME["accent"]))
            else:
                out.append(("VRAM n/d - driver grafico non attivo",
                            flwm.THEME["accent"]))
        except Exception:
            out.append(("GPU: n/d", flwm.THEME["accent"]))
    else:
        out.append(("GPU: n/d", flwm.THEME["accent"]))
    try:
        si = disp.display_sync_info()
        if si[0]:
            out.append(("Video: Intel vblank pipe %d - attese %d / timeout %d" %
                        (int(si[1]), int(si[3]), int(si[4])),
                        flwm.THEME["accent"]))
        else:
            out.append(("Video: sincronismo vblank non rilevato",
                        flwm.THEME["accent"]))
    except Exception:
        out.append(("Video: diagnostica n/d", flwm.THEME["accent"]))
    return out


def main():
    win = flwm.create("Task manager", 640, 540)
    win.data["rows"] = []
    win.data["sel"] = None
    win.data["msg"] = ""
    win.data["stamp"] = 0
    win.data["specs"] = [("...", flwm.THEME["app_txt"])]

    def refresh(w):
        now = disp.ticks_ms()
        if now - w.data["stamp"] > 2000:
            w.data["rows"] = _procs()
            w.data["specs"] = _specs()
            w.data["stamp"] = now

    def draw(w):
        refresh(w)
        rows = w.data["rows"]
        T = flwm.THEME
        flwm.rfill(w, 0, 0, w.w, 26, 6, T['win_alt'])
        flwm.text(w, 14, 5, "Processi (%d) - [X] termina" % len(rows),
                  T['app_txt'])
        y = ROW_TOP
        for (pid, name, state, why) in rows[:NROWS]:
            if w.data["sel"] == pid:
                flwm.rfill(w, 8, y - 2, w.w - 16, ROW_H, 5, T['accent_dark'])
            st = state if not why else state + "/" + why
            flwm.text(w, 14, y, "%-4d %-20s %s" % (pid, name[:20], st),
                      T['app_txt'])
            if _killable(pid, name, state):
                flwm.rfill(w, w.w - 46, y - 2, 32, 16, 4, T['err'])
                flwm.text(w, w.w - 36, y, "X", T['app_txt'])
            y += ROW_H
        if w.data["msg"]:
            flwm.text(w, 14, y + 2, w.data["msg"][:70], T['warn'])
        sy = y + 26
        for (ln, col) in w.data["specs"][:10]:
            flwm.text(w, 14, sy, ln[:72], col)
            sy += 18

    def click(w, x, y, buttons):
        if not (buttons & 1):
            return
        try:
            rows = w.data["rows"][:NROWS]
            yy = ROW_TOP
            for (pid, name, state, why) in rows:
                if yy - 4 <= y < yy + ROW_H - 2:
                    if _killable(pid, name, state) and w.w - 46 <= x < w.w - 14:
                        try:
                            ok = disp.proc_kill(pid)
                        except Exception as ex:
                            ok = False
                            w.data["msg"] = "Errore: " + str(ex)[:40]
                        if ok:
                            w.data["msg"] = "Terminato pid %d (%s)" % (pid, name)
                        elif not w.data["msg"]:
                            w.data["msg"] = "Pid %d non terminabile" % pid
                        w.data["stamp"] = 0
                    else:
                        w.data["sel"] = pid
                        w.data["msg"] = ""
                    return
                yy += ROW_H
            w.data["sel"] = None
        except Exception as ex:
            w.data["msg"] = "Errore: " + str(ex)[:40]

    win.on_draw = draw
    win.on_click = click
    return win
