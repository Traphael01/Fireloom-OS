"""desktop - Scrivania FireLoom sopra flwm.

ISO (live): sfondo + taskbar, NESSUNA cartella -> niente icone.
Installato: le icone sono i file di user/<nome>/desktop
(single click seleziona, doppio click: .py/.fly avviano, .flz installa).

Menu Fire (in basso a sinistra): FySearch + FlCompiler (sempre) poi le
app da programs/ (o program/ legacy): .py/.fly avviano, .flz installa
in programs/ + Esci (torna a shell).
Le app girano in finestre flwm vere: create qui, codice eseguito con
globals {flwm, win, disp}; se esplodono si chiude solo la loro finestra.
"""

import flwm
import fireloom as disp
import flyloom


FOLDER = [None]
PROGS = [None]
SEL = [None]
SELL_T = [0]
MENU = [None]
BGW = [None]  # finestra sfondo (per relayout dopo cambio risoluzione)
TBW = [None]  # taskbar (idem)
_launching_pid = None
_launching_win = None


def find_desktop():
    try:
        top = disp.listdir("user")
    except Exception:
        return None
    if not top:
        return None
    for name, is_dir in top:
        if is_dir and name != "shared":
            return "user/" + name + "/desktop"
    return None


def find_programs():
    for cand in ("programs", "program"):
        try:
            items = disp.listdir(cand)
        except Exception:
            continue
        if items is not None:
            return cand
    return None


def list_files(folder):
    try:
        items = disp.listdir(folder)
    except Exception:
        return []
    if not items:
        return []
    out = []
    for name, is_dir in items:
        if not is_dir:
            out.append(name)
    return out


def list_dirs(folder):
    try:
        items = disp.listdir(folder)
    except Exception:
        return []
    if not items:
        return []
    return [name for name, is_dir in items if is_dir]


def progs_roots():
    """Radici programmi esistenti (programs/ + program/ legacy)."""
    roots = []
    for cand in ("programs", "program"):
        try:
            items = disp.listdir(cand)
        except Exception:
            items = None
        if items is not None and cand not in roots:
            roots.append(cand)
    return roots


def dir_entry_point(folder, sub):
    """File da avviare per una sottocartella del menu (es. doom/doom.py):
    prima sub/sub.py, poi il primo .py/.fly dentro."""
    files = list_files(folder + "/" + sub)
    for f in files:
        if f == sub + ".py":
            return sub + "/" + f
    for f in files:
        if is_runnable(f):
            return sub + "/" + f
    return None


def is_runnable(name):
    return (len(name) > 3 and name[-3:] == ".py") or \
           (len(name) > 4 and name[-4:] == ".fly")


def is_package(name):
    return len(name) > 4 and name[-4:] == ".flz"


def open_any(path, title):
    """Doppio click: .py/.fly -> esegui, .flz -> installa in programs/."""
    if is_package(title):
        try:
            dest = flyloom.install_flz(disp, path)
        except Exception as ex:
            flwm.alert("Flz", "Install fallita: " + str(ex)[:60])
            return
        flwm.alert("Flz", "Installato in " + dest + " (vedi Start).")
        return
    if not is_runnable(title):
        flwm.alert(title, "Si avviano .py e .fly; .flz si installa.")
        return
    load_app(path, title)


def launch_frozen(kind):
    # FySearch gira nel desktop (niente PID proprio, come su Win).
    # FlCompiler e Task manager hanno un processo proprio per tutta
    # la vita della finestra (killabili dal task manager / X).
    try:
        if kind == "fysearch":
            import fysearch
            fysearch.main()
            return
        if kind == "flcompiler":
            import flcompiler
            _launch_owned("FlCompiler", flcompiler.main)
            return
        if kind == "taskmgr":
            import taskmgr
            _launch_owned("TaskMgr", taskmgr.main)
            return
        if kind == "glcube":
            import glcube
            _launch_owned("Cubo3D", glcube.main)
            return
        if kind == "graphypy":
            import graphypy
            _launch_owned("GraphyPy", graphypy.main)
            return
        if kind == "settings":
            import settings
            _launch_owned("Settings", settings.main)
            return
        if kind == "burndisk":
            import burndisk
            _launch_owned("BurnDisk", burndisk.main)
            return
        if kind == "installer":
            import installer
            _launch_owned("Installer", installer.main)
            return
        flwm.alert("Fire", "App sconosciuta.")
    except Exception as ex:
        flwm.alert("Fire", "Avvio fallito: " + str(ex)[:60])


def _launch_owned(name, main):
    global _launching_pid
    pid = None
    try:
        # Registra senza armare il watchdog sull'intera app: installer e
        # BurnDisk eseguono operazioni disco sincrone che possono durare
        # oltre il budget. FlWM arma il PID solo nelle callback della finestra.
        pid = disp.proc_reg(name[:23])
    except Exception:
        pass
    try:
        _launching_pid = pid
        win = main()
    except Exception as ex:
        _launching_pid = None
        try:
            if pid is not None:
                disp.proc_exit(pid)
        except Exception:
            pass
        flwm.alert(name, "Avvio fallito: " + str(ex)[:60])
        return
    _launching_pid = None
    if win is not None and pid is not None:
        try:
            win.pid = pid
        except Exception:
            pass
    elif pid is not None:
        # main() senza finestra (o fallito a meta'): niente PID orfano
        # in tabella, se no resta RUNNING per sempre.
        try:
            disp.proc_exit(pid)
        except Exception:
            pass


def load_app(path, title):
    try:
        man, payload = flyloom.load_source(disp, path)
    except Exception:
        flwm.alert("App", "Non leggo " + path)
        return
    if man.get("TYPE") == "flz":
        try:
            dest = flyloom.install_flz(disp, path)
        except Exception as ex:
            flwm.alert("Flz", "Install fallita: " + str(ex)[:60])
            return
        flwm.alert("Flz", "Installato in " + dest + " (vedi Start).")
        return
    err = flyloom.run_guarded(disp, flwm, path, title, payload)
    if err:
        flwm.alert("App caduta", err)


# ─── sfondo + icone ──────────────────────────────────────────────
ICON_W = 104
ICON_H = 92


def icon_at(i):
    col = i % 6
    row = i // 6
    return 24 + col * ICON_W, 24 + row * ICON_H


def draw_bg(win):
    T = flwm.THEME
    # Wallpaper Breeze: gradiente indaco profondo + alone accento in alto.
    v = win
    # Sfondo immagine (da Impostazioni) o gradiente Breeze.
    try:
        has_wall = disp.wallpaper_active()
    except Exception:
        has_wall = False
    if has_wall:
        try:
            disp.wallpaper_draw()
        except Exception:
            has_wall = False
    if not has_wall:
        try:
            wg = flwm.WALL_GRAD
        except Exception:
            wg = None
        if not wg or len(wg) < 2:
            wg = ['#1b2547', '#0a0d13']
        a, _ = flwm._color(wg[0], 255)
        b, _ = flwm._color(wg[1], 255)
        disp.vgradient(v.x, v.y, v.w, v.h, a, b)
        try:
            glow = flwm.EFFECTS.get("glow", True)
        except Exception:
            glow = True
        if glow:
            try:
                gx0 = v.x + v.w // 2 - 360
                gy0 = v.y + 40
                gc, ga = flwm._color(T['accent_dark'], 255)
                disp.ellipse(gx0, gy0, gx0 + 720, gy0 + 340, gc, None, 0, 36)
            except Exception:
                pass
    flwm.text(win, win.w // 2 - 72, win.h // 2 - 60, "FireLoom",
              '#3a4a66')
    flwm.text(win, win.w // 2 - 96, win.h // 2 - 36,
              "trascina le finestre dalla barra", '#2c3850')
    if FOLDER[0] is None:
        flwm.text(win, win.w // 2 - 120, win.h // 2 + 80,
                  "sistema live: niente cartella Desktop", '#2c3850')
        return
    files = list_files(FOLDER[0])
    for i, name in enumerate(files[:24]):
        x, y = icon_at(i)
        if SEL[0] == name:
            flwm.rfill(win, x - 4, y - 4, ICON_W - 8, ICON_H - 4, 8,
                       T['accent'])
        flwm.rfill(win, x + 26, y + 6, 36, 36, 8, T['accent_dark'])
        flwm.text(win, x + 38, y + 16, "*", T['app_txt'])
        label = name if len(name) <= 12 else name[:11]
        flwm.text(win, x, y + 52, label, T['app_txt'])


def click_bg(win, x, y, buttons):
    close_menu()
    if FOLDER[0] is None:
        return
    files = list_files(FOLDER[0])
    for i, name in enumerate(files[:24]):
        ix, iy = icon_at(i)
        if ix - 4 <= x < ix + ICON_W - 8 and iy - 4 <= y < iy + ICON_H - 4:
            now = disp.ticks_ms()
            if SEL[0] == name and now - SELL_T[0] < 450:
                SEL[0] = None
                open_any(FOLDER[0] + "/" + name, name)
            else:
                SEL[0] = name
                SELL_T[0] = now
            return
    SEL[0] = None


# ─── taskbar ─────────────────────────────────────────────────────
def draw_task(win):
    T = flwm.THEME
    # Barra scura traslucida (vede il wallpaper sotto).
    bgc, bga = flwm._color(T['taskbar'], 200)
    disp.fill_rect(win.x, win.y, win.w, win.h, bgc, bga)
    # Bottone Fire in accento.
    flwm.rfill(win, 4, 4, 92, win.h - 8, 6, T['accent'])
    flwm.text(win, 16, 10, "Fire", '#0b0e11')
    x = 104
    for w in flwm.windows():
        if w.bottom or w.top or w is win:
            continue
        if x + 150 > win.w - 220:
            break
        if not w.visible:
            flwm.rfill(win, x, 4, 142, win.h - 8, 6, T['task_btn'])
        else:
            flwm.rfill(win, x, 4, 142, win.h - 8, 6, T['task_btn'])
            if flwm.active() is w:
                # Pill accento sotto la finestra attiva.
                flwm.rfill(win, x + 10, win.h - 8, 122, 3, 1, T['accent'])
        flwm.text(win, x + 8, 10, w.title[:16], T['app_txt'])
        x += 150
    # Orologio uptime a destra (onesto: da boot, non ora reale).
    try:
        s = disp.ticks_ms() // 1000
        clk = "%02d:%02d" % (s // 3600, (s // 60) % 60)
    except Exception:
        clk = "--:--"
    flwm.text(win, win.w - 120, 10, clk, T['app_txt'])


def click_task(win, x, y, buttons):
    if 4 <= x < 96 and 4 <= y < win.h - 4:
        open_menu(win)
        return
    cx = 104
    for w in flwm.windows():
        if w.bottom or w.top or w is win:
            continue
        if cx + 150 > win.w - 120:
            break
        if cx <= x < cx + 142 and 4 <= y < win.h - 4:
            if w.visible:
                flwm.minimize(w)
            else:
                flwm.restore(w)
            return
        cx += 150


# ─── menu Fire a categorie (stile kickoff, solo sezioni con app) ───
CATS = ["Giochi", "Grafica", "Internet", "Multimedia",
        "Sistema", "Sviluppo", "Ufficio", "Altro"]
CAT_COLOR = {"Giochi": "#9b59b6", "Grafica": "#3daee9",
             "Internet": "#27ae60", "Multimedia": "#f67400",
             "Sistema": "#9aa0a8", "Sviluppo": "#ffd75e",
             "Ufficio": "#4a90d9", "Altro": "#5b6b8c"}


def _category(label, kind, target):
    # Mappa app -> sezione. Le sezioni vuote non si mostrano.
    if kind == "frozen":
        return {"fysearch": "Sistema", "flcompiler": "Sviluppo",
                "taskmgr": "Sistema", "glcube": "Giochi",
                "graphypy": "Grafica",
                "settings": "Sistema", "burndisk": "Sistema",
                "installer": "Sistema"}.get(target, "Altro")
    t = (label + " " + target).lower()
    if "doom" in t or "gioc" in t or "game" in t:
        return "Giochi"
    if "office" in t or "uff" in t or "doc" in t or "sheet" in t:
        return "Ufficio"
    if "net" in t or "web" in t or "browser" in t or "mail" in t:
        return "Internet"
    if "music" in t or "video" in t or "media" in t or "audio" in t:
        return "Multimedia"
    if "graf" in t or "paint" in t or "photo" in t or "draw" in t:
        return "Grafica"
    if "sys" in t or "task" in t or "disk" in t or "config" in t:
        return "Sistema"
    if target.endswith(".py") or "compil" in t or "dev" in t:
        return "Sviluppo"
    return "Altro"


def relayout():
    # Dopo un cambio risoluzione: sfondo+taskbar a tutto schermo e
    # finestre normali rientrate nei bounds (niente finestre perse).
    try:
        sw, sh = disp.size()
        if not sw or not sh:
            return False
    except Exception:
        return False
    try:
        if BGW[0] is not None:
            BGW[0].x, BGW[0].y = 0, 0
            BGW[0].w, BGW[0].h = sw, sh
        if TBW[0] is not None:
            TBW[0].x, TBW[0].w = 0, sw
            TBW[0].y = sh - flwm.TASKBAR_H
            TBW[0].h = flwm.TASKBAR_H
    except Exception:
        pass
    try:
        for w in flwm.windows():
            if w.bottom or w.top or not w.visible:
                continue
            if w.x + w.w > sw:
                w.x = max(0, sw - w.w)
            if w.y + w.h > sh - flwm.TASKBAR_H:
                w.y = max(0, sh - flwm.TASKBAR_H - w.h)
    except Exception:
        pass
    return True


def open_menu(anchor):
    close_menu()
    # voci fisse (moduli frozen, sempre disponibili anche su live)
    entries = [("FySearch", "frozen", "fysearch"),
               ("FlCompiler", "frozen", "flcompiler"),
               ("Task manager", "frozen", "taskmgr"),
               ("BurnDisk", "frozen", "burndisk"),
               ("Installer", "frozen", "installer"),
               ("Cubo 3D", "frozen", "glcube"),
               ("GraphyPy", "frozen", "graphypy"),
               ("Impostazioni", "frozen", "settings")]
    # app da programs/ e program/: file + sottocartelle (es. doom/).
    for base in progs_roots():
        for f in list_files(base):
            if is_runnable(f) or is_package(f):
                entries.append((f, "file", base + "/" + f))
        for d in list_dirs(base):
            rel = dir_entry_point(base, d)
            if rel:
                entries.append((d, "dir", base + "/" + rel))
    bycat = {}
    for (label, kind, target) in entries:
        bycat.setdefault(_category(label, kind, target), []).append(
            (label, kind, target))
    cats = [c for c in CATS if bycat.get(c)]
    nrows = max(len(cats) + 1,
                max([len(v) for v in bycat.values()] + [0]) + 1)
    mw, mh = 280, nrows * 28 + 16
    m = flwm.create("Fire", mw, mh,
                    x=4, y=anchor.y - mh - 4, chrome=False)
    m.top = True
    m.no_focus = False
    m.translucent = True  # pannello arrotondato, angoli trasparenti
    m.data["cats"] = cats
    m.data["bycat"] = bycat
    m.data["mode"] = None  # None = sezioni, altrimenti nome categoria

    def _launch(label, kind, target):
        if kind == "frozen":
            launch_frozen(target)
        else:
            # open_any decide da path+titolo: il titolo deve avere
            # l'estensione (.py/.fly/.flz), la label no.
            title = target
            p = title.rfind("/")
            if p >= 0:
                title = title[p + 1:]
            open_any(target, title)

    def draw(mm):
        T = flwm.THEME
        flwm.rfill(mm, 0, 0, mm.w, mm.h, 8, T['win_alt'])
        flwm.rbar(mm, 0, 0, mm.w, mm.h, 8, T['app_line'])
        mode = mm.data["mode"]
        yy = 8
        if mode is None:
            for c in mm.data["cats"]:
                n = len(mm.data["bycat"].get(c, []))
                flwm.rfill(mm, 12, yy - 2, 24, 24, 5,
                           CAT_COLOR.get(c, T['app_dim']))
                flwm.text(mm, 18, yy + 1, c[:1], '#0b0e11')
                flwm.text(mm, 44, yy, c, T['app_txt'])
                flwm.text(mm, mm.w - 40, yy, "(%d)" % n, T['app_dim'])
                yy += 28
            flwm.text(mm, 44, yy, "Esci", T['err'])
        else:
            flwm.text(mm, 12, yy, "< " + mode, T['accent'])
            yy += 28
            for (label, kind, target) in mm.data["bycat"].get(mode, []):
                flwm.text(mm, 44, yy, label[:26], T['app_txt'])
                yy += 28

    def click(mm, x, y, buttons):
        mode = mm.data["mode"]
        yy = 8
        if mode is None:
            for c in mm.data["cats"]:
                if 0 <= x < mm.w and yy - 4 <= y < yy + 20:
                    mm.data["mode"] = c
                    return
                yy += 28
            if 0 <= x < mm.w and yy - 4 <= y < yy + 20:
                flwm.close(mm)
                MENU[0] = None
                flwm.quit_to_shell()
                return
            flwm.close(mm)
            MENU[0] = None
            return
        if 0 <= x < mm.w and yy - 4 <= y < yy + 20:
            mm.data["mode"] = None  # <- indietro alle sezioni
            return
        yy += 28
        for (label, kind, target) in mm.data["bycat"].get(mode, []):
            if 0 <= x < mm.w and yy - 4 <= y < yy + 20:
                flwm.close(mm)
                MENU[0] = None
                _launch(label, kind, target)
                return
            yy += 28
        flwm.close(mm)
        MENU[0] = None

    m.on_draw = draw
    m.on_click = click
    MENU[0] = m


def close_menu():
    if MENU[0] is not None:
        try:
            flwm.close(MENU[0])
        except Exception:
            pass
        MENU[0] = None


# ─── main ────────────────────────────────────────────────────────
def main():
    flwm.init()
    try:
        disp.proc_begin("desktop")
    except Exception:
        pass
    try:
        disp.proc_reg("mouse")
    except Exception:
        pass
    FOLDER[0] = find_desktop()
    PROGS[0] = find_programs()
    SEL[0] = None
    MENU[0] = None
    try:
        import settings
        settings.apply_saved()  # tema salvato (accento/angoli)
    except Exception:
        pass
    try:
        flwm.LAST_INPUT[0] = disp.ticks_ms()  # blank schermo da qui
    except Exception:
        pass
    sw, sh = flwm.size()
    bg = flwm.create("desktop", sw, sh, x=0, y=0, chrome=False)
    bg.bottom = True
    bg.no_focus = True
    bg.on_draw = draw_bg
    bg.on_click = click_bg
    BGW[0] = bg
    tb = flwm.create("taskbar", sw, flwm.TASKBAR_H,
                     x=0, y=sh - flwm.TASKBAR_H, chrome=False)
    tb.top = True
    tb.no_focus = True
    tb.translucent = True  # vetro: si vede il wallpaper sotto
    tb.on_draw = draw_task
    tb.on_click = click_task
    TBW[0] = tb
    try:
        flwm.mainloop()
    finally:
        try:
            disp.proc_end()
        except Exception:
            pass
        FOLDER[0] = None
        PROGS[0] = None
        SEL[0] = None
        MENU[0] = None
        BGW[0] = None
        TBW[0] = None
    return flwm.should_quit_to_shell()
