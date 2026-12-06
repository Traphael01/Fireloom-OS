"""Impostazioni FireLoom (flwm, modulo frozen) - stile Plasma.

Sidebar con sezioni + pagina. Aspetto: accento live, angoli, effetti,
sfondo (gradienti + BMP). Schermo: modo attuale + FPS compositore
(la risoluzione a caldo richiede il driver modesetting: solo lettura
onesta). Sistema/Disco: sola lettura. Energia: timeout schermo +
riavvia/spegni con doppia conferma. Tutto in config/settings.cfg.
"""

import flwm
import fireloom as disp

SECTIONS = ["Aspetto", "Schermo", "Sistema", "Disco", "Energia"]
ACCENTS = ["#3daee9", "#27ae60", "#9b59b6", "#f67400", "#da4453",
           "#ffd75e"]
CORNERS = [("Arrotondati", 10), ("Leggeri", 4), ("Quadri", 0)]
PRESETS = [("Breeze", "#1b2547", "#0a0d13"),
           ("Tramonto", "#3d1e44", "#0d0a12"),
           ("Oceano", "#0f2f4a", "#080d14"),
           ("Foresta", "#123324", "#070d0a"),
           ("Notte", "#26292e", "#101214")]
WALLMODES = [("Riempi", 0), ("Centra", 1), ("Affianca", 2)]
FPSOPTS = [60, 45, 30]
BLANKOPTS = [("Mai", 0), ("2 min", 2), ("5 min", 5), ("10 min", 10)]
# Modi BGA (il driver accetta quasi tutto, ma proponiamo standard):
# filtrati per VRAM a runtime. Gli Hz del display non sono interrogati.
MODES = [(640, 480), (800, 600), (1024, 768), (1280, 720),
         (1280, 800), (1366, 768), (1440, 900), (1600, 900),
         (1920, 1080)]
CFG = "config/settings.cfg"
BMP_DIRS = ["programs", "program", "/"]


def _darken(hexcolor):
    # Accent_dark derivato: canali x0.72, solo interi.
    try:
        h = hexcolor.strip().lstrip("#")
        r = int(h[0:2], 16) * 72 // 100
        g = int(h[2:4], 16) * 72 // 100
        b = int(h[4:6], 16) * 72 // 100
        return "#%02x%02x%02x" % (r, g, b)
    except Exception:
        return "#1d99d6"


def _cfg():
    try:
        return {"accent": str(flwm.THEME.get("accent", "#3daee9")),
                "corners": str(int(flwm.CORNER_R)),
                "wall": str(flwm.WALL[0]) if isinstance(flwm.WALL, list)
                        else "preset:0",
                "wallmode": str(int(flwm.WALLMODE[0])),
                "fps": str(int(flwm.MAX_FPS)),
                "blank": str(int(flwm.BLANK_MIN)),
                "mode": cur_mode_str(),
                "shadow": "1" if flwm.EFFECTS.get("shadow") else "0",
                "glow": "1" if flwm.EFFECTS.get("glow") else "0"}
    except Exception:
        return {}


def cur_mode_str():
    try:
        sw, sh = disp.size()
        return "%dx%d" % (sw, sh)
    except Exception:
        return "auto"


def cur_wall():
    try:
        return str(flwm.WALL[0])
    except Exception:
        return "preset:0"


def vbe_modes():
    # (trovato, vram, [(w,h)...]) modi proponibili per la VRAM.
    try:
        found, vram, lfb = disp.vbe_info()
    except Exception:
        return False, 0, []
    if not found:
        return False, 0, []
    try:
        return True, vram, [(w, h) for (w, h) in MODES
                            if w * h * 4 <= int(vram)]
    except Exception:
        return True, vram, []


def apply_mode(w, h, save=True):
    # Cambio risoluzione live: driver -> resync -> relayout desktop ->
    # wallpaper ricaricato. Ritorna False se il modo non regge.
    try:
        ok = bool(disp.set_mode(int(w), int(h)))
    except Exception:
        ok = False
    if not ok:
        return False
    try:
        flwm.resync()
    except Exception:
        pass
    try:
        import desktop
        try:
            desktop.relayout()
        except Exception:
            pass
    except Exception:
        pass
    try:
        cw = cur_wall()
        if cw.startswith("file:"):
            try:
                wm = int(flwm.WALLMODE[0]) % 3
            except Exception:
                wm = 0
            set_wall_file(cw[5:], wm, save=False)
    except Exception:
        pass
    if save:
        save_cfg()
    return True


def save_cfg():
    try:
        disp.mkdir("config")
    except Exception:
        pass
    try:
        c = _cfg()
        txt = "".join(k + "=" + c[k] + "\n" for k in
                       ("accent", "corners", "wall", "wallmode", "fps",
                        "blank", "mode", "shadow", "glow"))
        return bool(disp.writefile(CFG, txt))
    except Exception:
        return False


def set_accent(hexcolor, save=True):
    try:
        flwm.THEME["accent"] = hexcolor
        flwm.THEME["accent_dark"] = _darken(hexcolor)
    except Exception:
        return False
    if save:
        save_cfg()
    return True


def set_corners(r, save=True):
    try:
        flwm.CORNER_R = max(0, min(14, int(r)))
    except Exception:
        return False
    if save:
        save_cfg()
    return True


def set_wall_preset(idx, save=True):
    try:
        p = PRESETS[int(idx) % len(PRESETS)]
        flwm.WALL_GRAD[0] = p[1]
        flwm.WALL_GRAD[1] = p[2]
        flwm.WALL = ["preset:%d" % (int(idx) % len(PRESETS))]
        try:
            disp.wallpaper_clear()
        except Exception:
            pass
    except Exception:
        return False
    if save:
        save_cfg()
    return True


def set_wall_file(path, mode, save=True):
    try:
        ok = bool(disp.wallpaper_bmp(path, int(mode)))
    except Exception:
        ok = False
    if not ok:
        return False
    try:
        flwm.WALLMODE[0] = int(mode)
        flwm.WALL = ["file:" + path]
    except Exception:
        pass
    if save:
        save_cfg()
    return True


def apply_saved():
    # Riapplica tutto (chiamata dal desktop al boot).
    try:
        raw = disp.readfile(CFG)
    except Exception:
        return False
    try:
        if isinstance(raw, str):
            txt = raw
        else:
            txt = "".join(chr(b) if isinstance(b, int) else str(b)
                           for b in raw)
    except Exception:
        return False
    kv = {}
    for line in txt.split("\n"):
        if "=" in line:
            k, _, v = line.partition("=")
            kv[k.strip()] = v.strip()
    if "accent" in kv and len(kv["accent"]) == 7:
        set_accent(kv["accent"], save=False)
    if "corners" in kv:
        try:
            set_corners(int(kv["corners"]), save=False)
        except Exception:
            pass
    if "fps" in kv:
        try:
            flwm.MAX_FPS = max(10, min(60, int(kv["fps"])))
        except Exception:
            pass
    if "blank" in kv:
        try:
            flwm.BLANK_MIN = max(0, min(60, int(kv["blank"])))
        except Exception:
            pass
    for key in ("shadow", "glow"):
        if key in kv:
            try:
                flwm.EFFECTS[key] = kv[key] not in ("0", "no", "off")
            except Exception:
                pass
    if "wallmode" in kv:
        try:
            flwm.WALLMODE[0] = int(kv["wallmode"]) % 3
        except Exception:
            pass
    if "mode" in kv:
        # Risoluzione salvata: prima il modo, poi il resto (wallpaper
        # ricaricato a nuova risoluzione dentro apply_mode).
        try:
            ms = kv["mode"].lower().replace(" ", "")
            if "x" in ms:
                mw, mh = ms.split("x", 1)
                apply_mode(int(mw), int(mh), save=False)
        except Exception:
            pass
    if "wall" in kv:
        wv = kv["wall"]
        if wv.startswith("preset:"):
            try:
                set_wall_preset(int(wv[7:]), save=False)
            except Exception:
                pass
        elif wv.startswith("file:"):
            try:
                set_wall_file(wv[5:], flwm.WALLMODE[0], save=False)
            except Exception:
                pass
    return True


def _bmp_files():
    out = []
    for d in BMP_DIRS:
        try:
            rows = disp.listdir(d)
        except Exception:
            continue
        try:
            for (name, isdir) in rows:
                if not isdir and name.lower().endswith(".bmp"):
                    p = (d + "/" + name) if d != "/" else name
                    out.append(p)
                    if len(out) >= 6:
                        return out
        except Exception:
            continue
    return out


def _sys_lines():
    T = flwm.THEME
    out = []
    try:
        brand, cores, mhz = disp.cpu_info()
        u = disp.cpu_usage()
        t = disp.cpu_temp()
        out.append(("CPU: " + str(brand)[:44], T["app_txt"]))
        out.append(("%d core @ %dMHz - uso core FireLoom %s - temp %s" %
                    (cores, mhz,
                     str(u) + "%" if u is not None else "n/d",
                     str(t) + "C" if t is not None else "n/d"),
                    T["app_dim"]))
    except Exception:
        out.append(("CPU: n/d", T["app_dim"]))
    try:
        lt, lf, ht, hf = disp.ram_info()
        used = (int(lt) - int(lf)) + (int(ht) - int(hf))
        total = int(lt) + int(ht)
        out.append(("RAM: %dMiB / %dMiB" % (used // 1048576,
                                            total // 1048576),
                    T["app_txt"]))
    except Exception:
        out.append(("RAM: n/d", T["app_dim"]))
    try:
        gi = disp.gpu_info()
        out.append(("GPU: " + str(gi[0])[:44], T["app_txt"]))
        if int(gi[1]) > 0:
            out.append(("VRAM: %dMiB" % (gi[1] // 1048576), T["app_dim"]))
        else:
            out.append(("VRAM: n/d - driver grafico assente", T["app_dim"]))
    except Exception:
        out.append(("GPU: n/d", T["app_dim"]))
    try:
        sw, sh = disp.size()
        out.append(("Schermo: %dx%d" % (sw, sh), T["app_dim"]))
    except Exception:
        pass
    return out


def _aspect(sw, sh):
    # Rapporto (16:9, 16:10...) con MCD intero.
    try:
        a, b = int(sw), int(sh)
        x, y = a, b
        while y:
            x, y = y, x % y
        return "%d:%d" % (a // x, b // x)
    except Exception:
        return "? "


def main():
    win = flwm.create("Impostazioni", 660, 540)
    win.data["sec"] = "Aspetto"
    win.data["msg"] = ""
    win.data["stamp"] = 0
    win.data["specs"] = []
    win.data["bmps"] = []
    win.data["boxes"] = {}
    win.data["arm"] = None
    win.data["armt"] = 0

    def cur_acc():
        try:
            return str(flwm.THEME.get("accent", "#3daee9"))
        except Exception:
            return "#3daee9"

    def cur_cr():
        try:
            return int(flwm.CORNER_R)
        except Exception:
            return 10

    def refresh(w):
        now = disp.ticks_ms()
        if now - w.data["stamp"] > 2000:
            w.data["specs"] = _sys_lines()
            w.data["bmps"] = _bmp_files()
            w.data["stamp"] = now

    def toggle_box(w, x, y, bw, label, on, key):
        T = flwm.THEME
        flwm.rfill(w, x, y, bw, 26, 5,
                   T["accent"] if on else T["win_alt"])
        flwm.text(w, x + 12, y + 5, label,
                  "#0b0e11" if on else T["app_txt"])
        w.data["boxes"][key] = (x, y, bw, 26)

    def draw(w):
        T = flwm.THEME
        sec = w.data["sec"]
        refresh(w)
        flwm.rfill(w, 0, 0, 150, w.h, 6, T["win_alt"])
        flwm.text(w, 14, 8, "Impostazioni", T["app_txt"])
        y = 44
        for s in SECTIONS:
            if s == sec:
                flwm.rfill(w, 6, y - 4, 138, 30, 5, T["accent_dark"])
            flwm.text(w, 16, y, s, T["app_txt"])
            y += 34
        x0 = 170
        boxes = {}
        w.data["boxes"] = boxes
        if sec == "Aspetto":
            flwm.text(w, x0, 8, "Colore accento", T["app_txt"])
            bx = x0
            for a in ACCENTS:
                flwm.rfill(w, bx, 32, 44, 28, 6, a)
                if a.lower() == cur_acc().lower():
                    flwm.rbar(w, bx - 2, 30, 48, 32, 8, T["app_txt"])
                boxes["acc:" + a] = (bx, 32, 44, 28)
                bx += 54
            flwm.text(w, x0, 76, "Angoli finestre", T["app_txt"])
            bx = x0
            for (label, r) in CORNERS:
                sel = (r == cur_cr())
                flwm.rfill(w, bx, 100, 120, 30, 6,
                           T["accent"] if sel else T["win_alt"])
                flwm.text(w, bx + 12, 106, label,
                          "#0b0e11" if sel else T["app_txt"])
                boxes["cr:%d" % r] = (bx, 100, 120, 30)
                bx += 130
            flwm.text(w, x0, 144, "Effetti desktop", T["app_txt"])
            try:
                sh = bool(flwm.EFFECTS.get("shadow", True))
            except Exception:
                sh = True
            try:
                gl = bool(flwm.EFFECTS.get("glow", True))
            except Exception:
                gl = True
            toggle_box(w, x0, 168, 150, "Ombre", sh, "fx:shadow")
            toggle_box(w, x0 + 160, 168, 150, "Alone", gl, "fx:glow")
            flwm.text(w, x0, 208, "Sfondo (gradiente)", T["app_txt"])
            bx = x0
            for i, (nm, c1, c2) in enumerate(PRESETS):
                flwm.gradient(w, bx, 232, 76, 34, c1, c2)
                if cur_wall() == "preset:%d" % i:
                    flwm.rbar(w, bx - 2, 230, 80, 38, 6, T["app_txt"])
                flwm.text(w, bx + 4, 270, nm, T["app_dim"])
                boxes["pre:%d" % i] = (bx, 232, 76, 34)
                bx += 88
            flwm.text(w, x0, 300, "Sfondo (file .bmp)", T["app_txt"])
            try:
                wm = int(flwm.WALLMODE[0]) % 3
            except Exception:
                wm = 0
            bx = x0
            for (label, m) in WALLMODES:
                sel = (m == wm)
                flwm.rfill(w, bx, 324, 110, 28, 6,
                           T["accent"] if sel else T["win_alt"])
                flwm.text(w, bx + 12, 330, label,
                          "#0b0e11" if sel else T["app_txt"])
                boxes["wm:%d" % m] = (bx, 324, 110, 28)
                bx += 120
            fy = 360
            for p in w.data["bmps"][:3]:
                sel = (cur_wall() == "file:" + p)
                if sel:
                    flwm.rfill(w, x0 - 4, fy - 3, w.w - x0 - 12, 24, 4,
                               T["accent_dark"])
                flwm.text(w, x0, fy, p[:52], T["app_txt"])
                boxes["bmp:" + p] = (x0, fy - 3, w.w - x0 - 16, 24)
                fy += 28
            if not w.data["bmps"]:
                flwm.text(w, x0, fy, "Niente .bmp (converti: convert foto.jpg",
                          T["app_dim"])
                flwm.text(w, x0, fy + 18, " -resize 1280x720! sfondo.bmp,"
                          " solo BMP24)", T["app_dim"])
        elif sec == "Schermo":
            try:
                sw, sh = disp.size()
            except Exception:
                sw, sh = 0, 0
            try:
                bpp = int(disp.depth())
            except Exception:
                bpp = 32
            flwm.text(w, x0, 8, "Risoluzione (driver BGA)", T["app_txt"])
            found, vram, modes = vbe_modes()
            cur = cur_mode_str()
            if not found:
                flwm.text(w, x0, 36, "BGA non rilevato: solo modo",
                          T["app_dim"])
                flwm.text(w, x0, 54, "firmware %dx%d." % (sw, sh),
                          T["app_dim"])
                my = 84
            else:
                mx, my = x0, 36
                col = 0
                for (mw, mh) in modes:
                    sel = ("%dx%d" % (mw, mh)) == cur
                    flwm.rfill(w, mx, my, 140, 28, 6,
                               T["accent"] if sel else T["win_alt"])
                    flwm.text(w, mx + 12, my + 6, "%dx%d" % (mw, mh),
                              "#0b0e11" if sel else T["app_txt"])
                    boxes["mode:%dx%d" % (mw, mh)] = (mx, my, 140, 28)
                    col += 1
                    mx += 150
                    if col >= 3:
                        col, mx = 0, x0
                        my += 36
                if col:
                    my += 36
            flwm.text(w, x0, my, "Hz pannello: non rilevati dal driver",
                      T["app_dim"])
            flwm.text(w, x0, my + 18, "FPS cambia solo gli aggiornamenti desktop.",
                      T["app_dim"])
            flwm.text(w, x0, my + 48, "Fluidita' desktop (FPS compositore)",
                      T["app_txt"])
            try:
                cf = int(flwm.MAX_FPS)
            except Exception:
                cf = 60
            bx = x0
            for f in FPSOPTS:
                sel = (f == cf)
                flwm.rfill(w, bx, my + 74, 90, 30, 6,
                           T["accent"] if sel else T["win_alt"])
                flwm.text(w, bx + 12, my + 80, "%dFPS" % f,
                          "#0b0e11" if sel else T["app_txt"])
                boxes["fps:%d" % f] = (bx, my + 74, 90, 30)
                bx += 100
        elif sec == "Sistema":
            y = 8
            for (ln, col) in w.data["specs"]:
                flwm.text(w, x0, y, ln[:52], col)
                y += 24
        elif sec == "Disco":
            try:
                du = disp.disk_usage()
                total, used = du[0], du[1]
                free = total - used if total > used else 0
                flwm.text(w, x0, 8, "Disco di sistema", T["app_txt"])
                flwm.text(w, x0, 34, "%dMiB usati / %dMiB (%dMiB liberi)" %
                          (used // 1048576, total // 1048576,
                           free // 1048576), T["app_dim"])
                bw = w.w - x0 - 20
                flwm.rfill(w, x0, 62, bw, 22, 6, T["win_alt"])
                if total > 0:
                    flwm.rfill(w, x0, 62,
                               max(10, bw * used // total), 22, 6,
                               T["accent"])
            except Exception:
                flwm.text(w, x0, 8, "Disco: n/d", T["app_dim"])
        elif sec == "Energia":
            flwm.text(w, x0, 8, "Spegni schermo dopo", T["app_txt"])
            try:
                cb = int(flwm.BLANK_MIN)
            except Exception:
                cb = 0
            bx = x0
            for (label, m) in BLANKOPTS:
                sel = (m == cb)
                flwm.rfill(w, bx, 32, 90, 30, 6,
                           T["accent"] if sel else T["win_alt"])
                flwm.text(w, bx + 12, 38, label,
                          "#0b0e11" if sel else T["app_txt"])
                boxes["blk:%d" % m] = (bx, 32, 90, 30)
                bx += 100
            flwm.text(w, x0, 80, "Due click per confermare.", T["app_dim"])
            flwm.rfill(w, x0, 106, 200, 44, 6, T["accent"])
            flwm.text(w, x0 + 60, 118, "Riavvia", "#0b0e11")
            boxes["pw:reboot"] = (x0, 106, 200, 44)
            flwm.rfill(w, x0 + 220, 106, 200, 44, 6, T["err"])
            flwm.text(w, x0 + 288, 118, "Spegni", T["app_txt"])
            boxes["pw:off"] = (x0 + 220, 106, 200, 44)
            if w.data["arm"]:
                flwm.text(w, x0, 162, "Premi di nuovo per confermare.",
                          T["warn"])
        if w.data["msg"]:
            try:
                ch = w.h - flwm.TITLE_H
            except Exception:
                ch = w.h - 24
            flwm.text(w, x0, ch - 24, w.data["msg"][:48], T["warn"])

    def click(w, x, y, buttons):
        if not (buttons & 1):
            return
        yy = 44
        for s in SECTIONS:
            if 0 <= x < 150 and yy - 6 <= y < yy + 24:
                w.data["sec"] = s
                w.data["msg"] = ""
                w.data["arm"] = None
                return
            yy += 34
        try:
            boxes = w.data["boxes"]
        except Exception:
            boxes = {}
        for key, (bx, by, bw, bh) in boxes.items():
            if bx <= x < bx + bw and by <= y < by + bh:
                try:
                    if key.startswith("acc:"):
                        w.data["msg"] = ("Accento applicato."
                                         if set_accent(key[4:])
                                         else "Errore salvataggio.")
                    elif key.startswith("cr:"):
                        w.data["msg"] = ("Angoli applicati."
                                         if set_corners(int(key[3:]))
                                         else "Errore salvataggio.")
                    elif key.startswith("pre:"):
                        w.data["msg"] = ("Sfondo applicato."
                                         if set_wall_preset(int(key[4:]))
                                         else "Errore sfondo.")
                    elif key.startswith("wm:"):
                        try:
                            flwm.WALLMODE[0] = int(key[3:]) % 3
                        except Exception:
                            pass
                        save_cfg()
                        # Riapplica il file corrente col nuovo modo.
                        cw = cur_wall()
                        if cw.startswith("file:"):
                            set_wall_file(cw[5:], int(key[3:]))
                        w.data["msg"] = "Modo salvato."
                    elif key.startswith("bmp:"):
                        try:
                            wm = int(flwm.WALLMODE[0]) % 3
                        except Exception:
                            wm = 0
                        w.data["msg"] = ("Sfondo applicato."
                                         if set_wall_file(key[4:], wm)
                                         else "BMP non valido.")
                    elif key.startswith("mode:"):
                        try:
                            ms = key[5:].lower()
                            mw, mh = ms.split("x", 1)
                            ok = apply_mode(int(mw), int(mh))
                        except Exception:
                            ok = False
                        w.data["msg"] = ("Risoluzione applicata."
                                         if ok else "Modo non riuscito.")
                    elif key.startswith("fps:"):
                        try:
                            flwm.MAX_FPS = max(10, min(60, int(key[4:])))
                        except Exception:
                            pass
                        save_cfg()
                        w.data["msg"] = "FPS applicati."
                    elif key.startswith("blk:"):
                        try:
                            flwm.BLANK_MIN = max(0, min(60, int(key[4:])))
                        except Exception:
                            pass
                        save_cfg()
                        w.data["msg"] = "Timeout applicato."
                    elif key == "fx:shadow":
                        try:
                            flwm.EFFECTS["shadow"] = not flwm.EFFECTS.get(
                                "shadow", True)
                        except Exception:
                            pass
                        save_cfg()
                    elif key == "fx:glow":
                        try:
                            flwm.EFFECTS["glow"] = not flwm.EFFECTS.get(
                                "glow", True)
                        except Exception:
                            pass
                        save_cfg()
                    elif key == "pw:reboot" or key == "pw:off":
                        now = disp.ticks_ms()
                        if w.data["arm"] == key and now - w.data["armt"] < 4000:
                            w.data["arm"] = None
                            if key == "pw:reboot":
                                disp.reboot()
                            else:
                                disp.shutdown()
                        else:
                            w.data["arm"] = key
                            w.data["armt"] = now
                            w.data["msg"] = ""
                except Exception as ex:
                    w.data["msg"] = "Errore: " + str(ex)[:40]
                return

    win.on_draw = draw
    win.on_click = click
    return win
