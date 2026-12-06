"""FlCompiler - compilatore FireLoom v0 (flwm).

Prende 1 file .py dal disco e produce:
  .fly = contenitore AppImage (manifest + sorgente, solo FireLoom lo apre)
  .flz = pacchetto stile deb: dentro c'e' gia' il .fly, il doppio click
        lo installa in programs/<nome>.fly (poi appare nello Start).

v0 NON velocizza: stesso MicroPython sotto. Il formato e' pronto per
v1 (CODE:mpy con bytecode mpy-cross precompilato = avvio piu' rapido).
Zip/cartelle multi-file dopo il supporto compressione.
"""

import flwm
import fireloom as disp
import flyloom


SCAN = ["", "programs", "program", "user/shared"]


def _find_desktops():
    out = []
    try:
        top = disp.listdir("user")
    except Exception:
        return out
    if not top:
        return out
    for name, is_dir in top:
        if is_dir and name != "shared":
            out.append("user/" + name + "/desktop")
    return out


def _candidates():
    folders = []
    for s in SCAN:
        folders.append(s)
    for d in _find_desktops():
        folders.append(d)
    out = []
    for folder in folders:
        try:
            items = disp.listdir(folder)
        except Exception:
            continue
        if not items:
            continue
        for name, is_dir in items:
            if is_dir:
                continue
            if len(name) > 3 and name[-3:] == ".py":
                path = name if not folder else folder + "/" + name
                out.append(path)
                if len(out) >= 16:
                    return out
    return out


def _base(path):
    slash = path.rfind("/")
    name = path[slash + 1:] if slash >= 0 else path
    if len(name) > 3 and name[-3:] == ".py":
        return name[:-3]
    return name


def _dir(path):
    slash = path.rfind("/")
    if slash < 0:
        return ""
    return path[:slash]


def main():
    win = flwm.create("FlCompiler", 600, 420)
    win.data["files"] = _candidates()
    win.data["sel"] = None
    win.data["selt"] = 0
    win.data["msg"] = "scegli un .py (doppio click = .fly diretto)"

    def draw(w):
        T = flwm.THEME
        flwm.rfill(w, 0, 0, w.w, 26, 6, T['win_alt'])
        flwm.text(w, 16, 5, "Sorgenti .py trovati:", T['app_txt'])
        y = 58
        for f in w.data["files"][:10]:
            if w.data["sel"] == f:
                flwm.rfill(w, 12, y - 4, w.w - 24, 22, 5, T['accent_dark'])
            flwm.text(w, 20, y, f[:56], T['app_txt'])
            y += 24
        # bottoni (ancorati al fondo del CONTENUTO: y=0 dentro)
        by = w.h - flwm.TITLE_H - 96
        flwm.rfill(w, 24, by, 160, 32, 6, T['accent'])
        flwm.text(w, 44, by + 8, "Crea .fly", '#0b0e11')
        flwm.rfill(w, 200, by, 160, 32, 6, T['ok'])
        flwm.text(w, 220, by + 8, "Crea .flz", '#0b0e11')
        flwm.rfill(w, 376, by, 160, 32, 6, T['win_alt'])
        flwm.text(w, 392, by + 8, "Aggiorna", T['app_txt'])
        flwm.text(w, 16, by + 44, w.data["msg"][:64], T['app_dim'])

    def build(sel, want_flz):
        try:
            src = disp.readfile(sel)
        except Exception:
            return "non leggo " + sel
        if not src:
            return "file vuoto: " + sel
        base = _base(sel)
        d = _dir(sel)
        if want_flz:
            inner = flyloom.create_fly(base, "1.0", "fireloom", src)
            outer = flyloom.create_flz(base, "1.0", "fireloom",
                                       base + ".fly", inner)
            out = (base + ".flz") if not d else d + "/" + base + ".flz"
            ok = disp.writefile(out, outer)
            return ("fatto " + out) if ok else "scrittura fallita"
        fly = flyloom.create_fly(base, "1.0", "fireloom", src)
        out = (base + ".fly") if not d else d + "/" + base + ".fly"
        ok = disp.writefile(out, fly)
        return ("fatto " + out) if ok else "scrittura fallita"

    def click(w, x, y, buttons):
        by = w.h - flwm.TITLE_H - 96
        if by <= y < by + 32:
            if 24 <= x < 184:
                if not w.data["sel"]:
                    w.data["msg"] = "prima scegli un file"
                    return
                w.data["msg"] = build(w.data["sel"], False)
                return
            if 200 <= x < 360:
                if not w.data["sel"]:
                    w.data["msg"] = "prima scegli un file"
                    return
                w.data["msg"] = build(w.data["sel"], True)
                return
            if 376 <= x < 536:
                w.data["files"] = _candidates()
                w.data["msg"] = "lista aggiornata"
                return
        idx = (y - 58) // 24
        files = w.data["files"][:10]
        if idx < 0 or idx >= len(files):
            return
        f = files[idx]
        now = disp.ticks_ms()
        if w.data["sel"] == f and now - w.data["selt"] < 450:
            w.data["msg"] = build(f, False)
        else:
            w.data["sel"] = f
            w.data["selt"] = now

    win.on_draw = draw
    win.on_click = click
    return win
