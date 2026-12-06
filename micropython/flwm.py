"""flwm - FireLoom Window Manager (tutto in Python).

Modello stile Wayland semplificato: i programmi disegnano nelle loro
finestre tramite gli helper (testo/rettangoli in coordinate locali),
il compositor ridisegna tutto a 30Hz: sfondo -> finestre -> cursore.

Finestre opache (painter's algorithm, niente buffer per-finestra):
- barra titolo trascinabile, 3 tasti: _ riduci, O ingrandisci, X chiudi
- doppio click sul titolo = ingrandisci/ripristina
- grip in basso a destra per ridimensionare (min 120x80)
- click = focus + porta in primo piano; tasti = alla finestra attiva

Le finestre speciali (sfondo, taskbar, menu) sono finestre normali
con chrome=False e flag dock/top/bottom: stesso codice eventi.

Menu Fire a categorie (desktop.py: CATS, _category, open_menu): sezioni
stile kickoff (Giochi, Grafica, Internet, Multimedia, Sistema, Sviluppo,
Ufficio, Altro) con chip-lettera e conteggio; si mostrano SOLO le
sezioni non vuote. Click sezione = drill-down nelle app + "< indietro";
file utente classificati per nome (doom->Giochi, .py->Sviluppo...).
Impostazioni (settings.py, menu Sistema): sidebar Aspetto/Schermo/
Sistema/Disco/Energia. Aspetto = accento live (6 colori) + angoli +
effetti (ombre/alone) + sfondo (5 gradienti con anteprima + file BMP
24bit: Riempi/Centra/Affianca via `disp.wallpaper_bmp`, buffer C
pre-scalato, costo per-frame come il gradiente). Schermo = modo
firmware attuale + FPS compositore 60/45/30 (gli Hz reali del monitor
non sono rilevati dal driver corrente). Energia = timeout
schermo Mai/2/5/10min (blank in mainloop, wake su input) + Riavvia/
Spegni con doppia conferma (binding `disp.shutdown` aggiunto).
Tutto in config/settings.cfg e riapplicato al boot (apply_saved).
Converti: `convert foto.jpg -resize 1280x720! sfondo.bmp` (solo BMP24).
Driver video BGA (src/kernel/bga.c): cambio risoluzione a caldo via
porte DISPI 0x1CE/0x1CF (QEMU -vga std, VirtualBox VBoxVGA). Detection
via PCI 1234:1111 + ID porte, VRAM da BAR0, solo 32bpp. Binding
`disp.vbe_info()` (trovato, vram, lfb) e `disp.set_mode(w,h)` (ri-punta
e rimappa il framebuffer, mai schermo morto: valida tutto). Gli Hz reali
del monitor non sono rilevati dal driver corrente. Python:
`flwm.resync()`, `desktop.relayout()` (sfondo/taskbar + finestre
ri entrate), `settings.apply_mode()` con persistenza mode=WxH.
"""

import fireloom as disp


TITLE_H = 24
BTN_W = 26
BORDER = 2
GRIP = 14
MIN_W = 120
MIN_H = 80
CORNER_R = 10  # raggio angoli finestre (tema Breeze)

# ─── Tema Breeze (stile Plasma 6, dark) ───────────────────────────────
# Fondi blu-grigi, accento azzurro #3daee9, testo quasi-bianco.
THEME = {
    'win_bg':      '#232629',  # corpo finestra
    'win_alt':     '#2d3136',  # pannelli alternati
    'title_top':   '#3d4450',  # gradiente titlebar attiva (alto)
    'title_bot':   '#2a2f3a',  # gradiente titlebar attiva (basso)
    'title_idle':  '#2b3038',  # titlebar inattiva piatta
    'title_txt':   '#eff0f1',  # testo titolo attiva
    'title_dim':   '#9aa0a8',  # testo titolo inattiva
    'accent':      '#3daee9',  # sottolineatura attiva, focus, pill
    'accent_dark': '#1d99d6',
    'border':      '#121417',  # bordo esterno finestre
    'btn':         '#41474f',  # bottoni titolo
    'btn_txt':     '#eff0f1',
    'close':       '#da4453',  # X (rosso Breeze)
    'close_dark':  '#a93a46',
    'taskbar':     '#16181c',  # taskbar (con alpha in desktop.py)
    'task_btn':    '#2e333b',  # bottone finestra in taskbar
    'task_active': '#3daee9',  # pill finestra attiva
    'app_bg':      '#232629',  # sfondo app (disegno)
    'app_panel':   '#2d3136',  # pannelli/header nelle app
    'app_field':   '#1a1e24',  # campi input/testo
    'app_line':    '#3a4048',  # separatori
    'app_txt':     '#eff0f1',
    'app_dim':     '#9aa0a8',
    'ok':          '#27ae60',
    'warn':        '#f67400',
    'err':         '#da4453',
}

COLORS = {
    'black': 0x000000, 'white': 0xFFFFFF,
    'red': 0xFF0000, 'green': 0x00FF00, 'blue': 0x0000FF,
    'yellow': 0xFFFF00, 'cyan': 0x00FFFF, 'magenta': 0xFF00FF,
    'gray': 0x808080, 'darkgray': 0x404040, 'lightgray': 0xC0C0C0,
}


def _color(value, alpha=None):
    if value is None:
        return None, 0
    if value == '':
        return None, 0
    a = 255 if alpha is None else max(0, min(255, int(alpha)))
    if isinstance(value, (tuple, list)):
        r, g, b = int(value[0]), int(value[1]), int(value[2])
        return ((r & 255) << 16) | ((g & 255) << 8) | (b & 255), a
    if isinstance(value, str):
        value = value.lower().strip()
        if value in COLORS:
            return COLORS[value], a
        if value.startswith('#'):
            value = value[1:]
            if len(value) == 3:
                value = ''.join((c + c) for c in value)
            if len(value) == 8:
                a = int(value[6:8], 16) * a // 255
                value = value[:6]
            if len(value) == 6:
                return int(value, 16), a
        raise ValueError('colore non valido: ' + str(value))
    return int(value) & 0xFFFFFF, a


SW = 1280
SH = 720
TASKBAR_H = 36

# ─── Settaggi live (da Impostazioni, persistono in config) ────────────
MAX_FPS = 60       # tetto redraw compositore (60/45/30)
BLANK_MIN = 0      # spegni schermo dopo N minuti idle (0 = mai)
EFFECTS = {"shadow": True, "glow": True}  # ombre finestre, alone wallpaper
LAST_INPUT = [0]   # ticks_ms ultimo input (per il blank)
WALL_GRAD = ['#1b2547', '#0a0d13']  # gradiente wallpaper (preset)
WALL = ["preset:0"]  # preset:N | file:<path> (da Impostazioni)
WALLMODE = [0]       # 0=riempi 1=centra 2=affianca (solo file)

_windows = []
_next_id = [1]
_active = [None]
_running = [False]
_quit_to_shell = [False]


class Win:
    def __init__(self, title, x, y, w, h, chrome=True):
        global _next_id
        self.id = _next_id[0]
        _next_id[0] += 1
        self.title = str(title)
        self.x = int(x)
        self.y = int(y)
        self.w = max(MIN_W, int(w))
        self.h = max(MIN_H, int(h))
        self.chrome = chrome
        self.visible = True
        self.maximized = False
        self.saved = None
        self.dock = None
        self.top = False
        self.bottom = False
        self.no_focus = False
        # translucent: salta il fondo opaco (taskbar/menu: vetro vero,
        # angoli arrotondati che mostrano cio' che sta dietro).
        self.translucent = False
        self.on_draw = None
        self.on_key = None
        self.on_click = None
        self.on_close = None
        self.on_throttled = None
        self.pid = None
        self.fps = 0
        self.fps_t = 0
        self.fps_n = 0
        self.fps_last_tick = 0
        self.fps_limit = 0
        self.overlay = False
        self.data = {}


def _exit_pid(win):
    # Chiude il processo legato alla finestra (finestra chiusa/X/kill).
    # Mai eccezioni; su kernel vecchi senza proc_exit e' un no-op.
    pid = getattr(win, "pid", None)
    try:
        win.pid = None
    except Exception:
        pass
    if pid is None:
        return
    try:
        disp.proc_exit(pid)
    except Exception:
        pass


def _in_proc(win, fn, *args):
    # Esegue una callback dentro il processo della finestra: arma il
    # watchdog sul suo PID e disarma dopo. Se il PID e' morto/ucciso
    # (kill dal task manager), chiude la finestra senza eseguire.
    # Ritorna True se eseguito, False se finestra chiusa.
    pid = getattr(win, "pid", None)
    if pid is None:
        fn(*args)
        return True
    try:
        armed = disp.proc_enter(pid)
    except Exception:
        armed = False
    if not armed:
        try:
            close(win)
        except Exception:
            pass
        return False
    try:
        fn(*args)
    finally:
        try:
            disp.proc_leave()
        except Exception:
            pass
    try:
        if _pid_dead(pid):
            close(win)
            return False
    except Exception:
        pass
    return True


def _pid_dead(pid):
    # True se il PID non e' piu' RUNNING (ucciso/chiuso): la finestra
    # va chiusa. None se il kernel non espone proc_list.
    try:
        rows = disp.proc_list()
    except Exception:
        return None
    for r in rows:
        try:
            if int(r[0]) == int(pid):
                return str(r[2]) != "run"
        except Exception:
            continue
    return True


def windows():
    return [w for w in _windows]


def active():
    return _active[0]


def size():
    return SW, SH


def ticks():
    return disp.ticks_ms()


def init():
    global SW, SH
    sw, sh = disp.size()
    if sw and sh:
        SW, SH = sw, sh
    _windows[:] = []
    _active[0] = None
    _running[0] = True
    _quit_to_shell[0] = False
    disp.begin_frame()


def resync():
    # Dopo un cambio risoluzione (driver BGA): rileggi le dimensioni
    # reali del framebuffer. Non tocca le finestre (ci pensa relayout).
    global SW, SH
    try:
        sw, sh = disp.size()
        if sw and sh:
            SW, SH = sw, sh
            return True
    except Exception:
        pass
    return False


def shutdown():
    _running[0] = False
    try:
        disp.cursor_hide()
    except Exception:
        pass
    try:
        disp.clear(0)
    except Exception:
        pass


def quit():
    _running[0] = False


def quit_to_shell():
    _quit_to_shell[0] = True
    _running[0] = False


def is_running():
    """True solo dopo flwm.init(): le GUI non devono aprirsi fuori dal WM."""
    return bool(_running[0])


def should_quit_to_shell():
    return _quit_to_shell[0]


def create(title, w, h, x=None, y=None, chrome=True, app=None):
    # app = nome processo da registrare (ogni app ha il suo PID per
    # tutta la vita della finestra; None = dentro il desktop, come
    # FySearch). La chiusura (X) chiude anche il PID.
    if x is None:
        x = max(0, (SW - w) // 2)
    if y is None:
        y = max(0, (SH - TASKBAR_H - h) // 2)
    win = Win(title, x, y, w, h, chrome)
    if app:
        try:
            win.pid = disp.proc_begin(str(app)[:23])
        except Exception:
            win.pid = None
    _windows.append(win)
    if not win.no_focus:
        focus(win)
    return win


def destroy(win):
    _exit_pid(win)
    if win in _windows:
        _windows.remove(win)
    if _active[0] is win:
        _active[0] = None
        for w in reversed(_windows):
            if w.visible and not w.no_focus and not w.bottom:
                _active[0] = w
                break


def focus(win):
    if win.no_focus:
        return
    _active[0] = win
    if not win.top and not win.bottom:
        if win in _windows:
            _windows.remove(win)
            # reinserisci sopra le normali, sotto le top
            pos = len(_windows)
            for i, w in enumerate(_windows):
                if w.top:
                    pos = i
                    break
            _windows.insert(pos, win)


def minimize(win):
    win.visible = False
    if _active[0] is win:
        _active[0] = None


def restore(win):
    win.visible = True
    focus(win)


def maximize(win):
    if win.maximized:
        return
    win.saved = (win.x, win.y, win.w, win.h)
    win.x = 0
    win.y = 0
    win.w = SW
    win.h = SH - TASKBAR_H
    win.maximized = True


def unmaximize(win):
    if not win.maximized:
        return
    if win.saved:
        win.x, win.y, win.w, win.h = win.saved
        win.saved = None
    win.maximized = False


def toggle_max(win):
    if win.maximized:
        unmaximize(win)
    else:
        maximize(win)


def close(win):
    cb = win.on_close
    destroy(win)
    if cb:
        try:
            cb(win)
        except Exception:
            pass


def _clip_text(s, maxw):
    n = max(0, maxw // 8)
    if len(s) > n:
        return s[:n]
    return s


def _cy(win):
    # Riga 0 delle app = DENTRO il contenuto, sotto la titlebar del WM.
    # Le finestre senza chrome (desktop, taskbar, menu) partono da 0.
    try:
        return TITLE_H if win.chrome else 0
    except Exception:
        return 0


def text(win, x, y, s, fg='white'):
    s = str(s)
    y += _cy(win)
    if y < 0 or y + 16 > win.h:
        return
    if x >= win.w:
        return
    if x < 0:
        s = s[(-x) // 8:]
        x = 0
    s = _clip_text(s, win.w - x)
    if not s:
        return
    color, alpha = _color(fg, 255)
    disp.text(win.x + x, win.y + y, s, color, alpha)


def fill(win, x, y, w, h, color):
    if w <= 0 or h <= 0:
        return
    y += _cy(win)
    if x < 0:
        w += x
        x = 0
    if y < 0:
        h += y
        y = 0
    w = min(w, win.w - x)
    h = min(h, win.h - y)
    if w <= 0 or h <= 0:
        return
    c, a = _color(color, 255)
    disp.fill_rect(win.x + x, win.y + y, w, h, c, a)


def bar(win, x, y, w, h, color):
    if w <= 0 or h <= 0:
        return
    y += _cy(win)
    c, a = _color(color, 255)
    disp.outline_rect(win.x + x, win.y + y, w, h, c, a)


def rfill(win, x, y, w, h, r, color, alpha=255):
    # Rettangolo pieno arrotondato nel frame contenuto (pannelli, bottoni).
    if w <= 0 or h <= 0:
        return
    y += _cy(win)
    c, a = _color(color, alpha)
    disp.round_rect(win.x + x, win.y + y, w, h, r, c, a)


def rbar(win, x, y, w, h, r, color, alpha=255):
    # Cornice arrotondata spessa 1px (trucco: fondale + interno).
    if w <= 2 or h <= 2:
        return
    y += _cy(win)
    c, a = _color(color, alpha)
    bg = win_bg()
    disp.round_rect(win.x + x, win.y + y, w, h, r, c, a)
    bc, ba = _color(bg, 255)
    disp.round_rect(win.x + x + 1, win.y + y + 1, w - 2, h - 2,
                    max(0, r - 1), bc, ba)


def gradient(win, x, y, w, h, c1, c2):
    # Sfumatura verticale nel frame contenuto (header, bottoni).
    if w <= 0 or h <= 0:
        return
    y += _cy(win)
    a, _ = _color(c1, 255)
    b, _ = _color(c2, 255)
    disp.vgradient(win.x + x, win.y + y, w, h, a, b)


def win_bg():
    # Sfondo corpo finestra (tema): le app lo usano per "cancellare".
    return THEME['win_bg']


def _title_btns(win):
    y0 = win.y + 3
    x1 = win.x + win.w - 4
    return [
        ('x', x1 - BTN_W, y0),
        ('o', x1 - 2 * BTN_W, y0),
        ('_', x1 - 3 * BTN_W, y0),
    ]


def _draw_chrome(win, is_active):
    if not win.chrome:
        return
    T = THEME
    # SOLO titlebar + bottoni + grip: bordo/corpo/ombra sono gia' sotto
    # (disegnati in _draw_win PRIMA del contenuto: mai coprirlo!).
    # Titlebar: gradiente con angoli ALTI tondi, fondo piatto sul corpo.
    tx, ty, tw = win.x + 2, win.y + 2, win.w - 4
    if is_active:
        t1, _ = _color(T['title_top'], 255)
        t2, _ = _color(T['title_bot'], 255)
    else:
        t1, _ = _color(T['title_idle'], 255)
        t2, _ = _color(T['title_idle'], 255)
    disp.vgradient_round(tx, ty, tw, TITLE_H - 2, 8, t1, t2, 1)
    if is_active:
        # Sottolineatura accento (firma Breeze).
        ac, aa = _color(T['accent'], 255)
        disp.fill_rect(tx, ty + TITLE_H - 2, tw, 2, ac)
    twd = win.w - 3 * BTN_W - 12
    t = _clip_text(win.title, twd)
    tc, ta = _color(T['title_txt'] if is_active else T['title_dim'], 255)
    disp.text(win.x + 10, win.y + 5, t, tc, ta)
    for name, bx, by in _title_btns(win):
        if name == 'x':
            bg = T['close']
        else:
            bg = T['btn']
        bgc, bga = _color(bg, 255)
        disp.round_rect(bx, by, BTN_W - 4, TITLE_H - 8, 5, bgc, bga)
        fg, fga = _color(T['btn_txt'], 255)
        disp.text(bx + 7, by + 1, name, fg, fga)
    # Grip resize: quadratino arrotondato in basso a destra.
    gc, ga = _color(T['btn'], 255)
    gx = win.x + win.w - GRIP
    gy = win.y + win.h - GRIP
    disp.round_rect(gx, gy, GRIP - 2, GRIP - 2, 3, gc, ga)


def _draw_win(win):
    if not win.visible:
        return
    is_active = (_active[0] is win)
    if win.chrome:
        # Ombra dietro + bordo + fondo arrotondato. Tutto PRIMA del
        # contenuto (il chrome ridisegnato dopo fa solo titlebar/bottoni).
        r = CORNER_R
        try:
            sh = EFFECTS.get("shadow", True)
        except Exception:
            sh = True
        if sh:
            shc, sha = _color('#000000', 90)
            disp.round_rect(win.x + 3, win.y + 5, win.w, win.h, r, shc, sha)
        bc, ba = _color(THEME['border'], 255)
        disp.round_rect(win.x, win.y, win.w, win.h, r, bc, ba)
        bgc, bga = _color(THEME['win_bg'], 255)
        disp.round_rect(win.x + 1, win.y + 1, win.w - 2, win.h - 2,
                        max(0, r - 1), bgc, bga)
    elif getattr(win, 'translucent', False):
        pass  # l'app dipinge tutto (vetro/angoli: si vede cio' che e' dietro)
    else:
        bgc, bga = _color(THEME['win_bg'], 255)
        disp.fill_rect(win.x, win.y, win.w, win.h, bgc, bga)
    # NOTA: il contenuto (on_draw) viene disegnato PRIMA del chrome:
    # qualunque app, anche se dipinge a y=0, non puo' mai coprire la
    # barra del WM. Shell WM garantita dal framework, non dalle app.
    cb = win.on_draw
    if cb:
        # FPS misurati (display rate): media mobile sui redraw.
        try:
            now = disp.ticks_ms()
            last = win.fps_t or 0
            if last and now > last:
                inst = 1000 // (now - last)
                win.fps = (win.fps * 3 + inst) // 4 if win.fps_n else inst
                win.fps_n += 1
            win.fps_t = now
        except Exception:
            pass
        # Limitatore: dirada i tick veri, nei frame saltati ri-presenta
        # l'ultimo (on_throttled) cosi' niente buchi a video.
        lim = 0
        try:
            lim = win.fps_limit or 0
        except Exception:
            lim = 0
        thr = None
        try:
            thr = win.on_throttled
        except Exception:
            thr = None
        last_tick = 0
        try:
            last_tick = win.fps_last_tick or 0
        except Exception:
            last_tick = 0
        try:
            now = disp.ticks_ms()
        except Exception:
            now = 0
        if lim and thr and last_tick and (now - last_tick) < lim:
            try:
                _in_proc(win, thr, win)
            except Exception:
                pass
        else:
            try:
                win.fps_last_tick = now
            except Exception:
                pass
            try:
                _in_proc(win, cb, win)
            except Exception as ex:
                try:
                    ec, ea = _color(THEME['err'], 255)
                    disp.text(win.x + 12, win.y + TITLE_H + 12,
                              'Errore: ' + str(ex)[:40], ec, ea)
                except Exception:
                    pass
    # Chrome SOPRA il contenuto: la barra resta sempre visibile.
    _draw_chrome(win, is_active)
    # Overlay FPS (GraphyPy): piccolino in basso a destra.
    try:
        ov = win.overlay
    except Exception:
        ov = False
    if ov and cb:
        try:
            # Overlay nel frame contenuto (gli helper aggiungono il chrome).
            ch = win.h - _cy(win)
            ox = win.w - 70
            oy = ch - 22
            if ox > 0 and oy > 0:
                rfill(win, ox - 4, oy - 2, 66, 18, 4, THEME['win_alt'])
                text(win, ox, oy, "%dFPS" % (win.fps,), THEME['accent'])
        except Exception:
            pass


def _reap():
    # Chiude le finestre il cui processo non e' piu' RUNNING (kill dal
    # task manager). Serve anche per le finestre senza on_draw/on_click,
    # che _in_proc non vedrebbe mai. Check economico via proc_enter
    # (niente allocazioni): se arma, disarma subito.
    for w in list(_windows):
        pid = getattr(w, "pid", None)
        if pid is None:
            continue
        try:
            ok = disp.proc_enter(pid)
        except Exception:
            ok = False
        if not ok:
            try:
                close(w)
            except Exception:
                pass
        else:
            try:
                disp.proc_leave()
            except Exception:
                pass


def redraw():
    try:
        _reap()
    except Exception:
        pass
    disp.begin_frame_full()
    try:
        bgc, bga = _color('#1b1e24', 255)
        disp.fill_rect(0, 0, SW, SH, bgc, bga)
        for win in _windows:
            if not win.top:
                _draw_win(win)
        for win in _windows:
            if win.top:
                _draw_win(win)
    finally:
        disp.present_frame()


_drag = [None]
_last_click = [None, 0]


def _win_at(x, y):
    for win in reversed(_windows):
        if not win.visible:
            continue
        if win.x <= x < win.x + win.w and win.y <= y < win.y + win.h:
            return win
    return None


def _chrome_hit(win, x, y):
    if not win.chrome:
        return None
    lx = x - win.x
    ly = y - win.y
    if ly < 0 or ly >= TITLE_H:
        if lx >= win.w - GRIP and ly >= win.h - GRIP:
            return 'grip'
        return None
    for name, bx, by in _title_btns(win):
        if bx <= x < bx + BTN_W - 4 and by <= y < by + TITLE_H - 6:
            return name
    return 'title'


def _mouse(packet):
    x, y, buttons = packet
    pressed = (buttons & 1) != 0
    # drag in corso: muovi/ridimensiona, rilascio = fine
    if _drag[0] is not None:
        win, dx, dy, mode = _drag[0]
        if not pressed:
            _drag[0] = None
            return
        if win not in _windows:
            _drag[0] = None
            return
        if not win.maximized:
            if mode == 'move':
                win.x = max(0, min(SW - 40, x - dx))
                win.y = max(0, min(SH - TASKBAR_H - 20, y - dy))
            elif mode == 'resize':
                win.w = max(MIN_W, min(SW - win.x, x - win.x + 7))
                win.h = max(MIN_H, min(SH - TASKBAR_H - win.y, y - win.y + 7))
        return
    if not pressed:
        return
    win = _win_at(x, y)
    if win is None:
        return
    if not win.no_focus:
        focus(win)
    hit = _chrome_hit(win, x, y)
    if hit == 'x':
        # La chiusura non deve mai buttare giu' il desktop: se un PID
        # rimasto armato altrove fa scattare il watchdog qui dentro,
        # disarma e riprova (a mainloop idle niente deve essere armato).
        try:
            close(win)
        except Exception:
            try:
                disp.proc_leave()
            except Exception:
                pass
            try:
                close(win)
            except Exception:
                pass
    elif hit == 'o':
        toggle_max(win)
    elif hit == '_':
        minimize(win)
    elif hit == 'title':
        now = disp.ticks_ms()
        lw, lt = _last_click[0], _last_click[1]
        if lw is win and now - lt < 400:
            toggle_max(win)
            _last_click[0] = None
        else:
            _last_click[0] = win
            _last_click[1] = now
            _drag[0] = (win, x - win.x, y - win.y, 'move')
    elif hit == 'grip':
        _drag[0] = (win, 0, 0, 'resize')
    else:
        cb = win.on_click
        if cb:
            try:
                # Click nel frame contenuto, come il disegno (y=0 dentro).
                _in_proc(win, cb, win, x - win.x, y - win.y - _cy(win),
                         buttons)
            except Exception:
                pass


def _key(key):
    win = _active[0]
    if win is None or not win.visible:
        return
    cb = win.on_key
    if cb:
        try:
            _in_proc(win, cb, win, key)
        except Exception:
            pass


def update():
    while True:
        key = disp.poll_key()
        if not key:
            break
        try:
            LAST_INPUT[0] = disp.ticks_ms()
        except Exception:
            pass
        _key(key)
    while True:
        mouse = disp.poll_mouse()
        if not mouse:
            break
        try:
            LAST_INPUT[0] = disp.ticks_ms()
        except Exception:
            pass
        _mouse(mouse)


def mainloop():
    _running[0] = True
    redraw()
    # MAX_FPS dal settings (default 60): tetto redraw reale.
    try:
        fps = int(MAX_FPS)
    except Exception:
        fps = 60
    if fps < 10:
        fps = 10
    if fps > 60:
        fps = 60
    start = disp.ticks_ms()
    frame = 1
    next_ms = start + 1000 // fps
    while _running[0]:
        disp.idle()
        update()
        now = disp.ticks_ms()
        if now >= next_ms:
            if not _blanked():
                redraw()
            else:
                try:
                    disp.clear(0)
                except Exception:
                    pass
            frame += 1
            next_ms = start + frame * 1000 // fps
            if now >= next_ms:
                frame = ((now - start) * fps // 1000) + 1
                next_ms = start + frame * 1000 // fps
    shutdown()


def _blanked():
    # True se schermo spento per idle (qualunque input risveglia:
    # update() aggiorna LAST_INPUT prima del prossimo redraw).
    try:
        mins = int(BLANK_MIN)
    except Exception:
        return False
    if mins <= 0:
        return False
    try:
        now = disp.ticks_ms()
        return now - (LAST_INPUT[0] or now) > mins * 60000
    except Exception:
        return False


def alert(title, msg):
    win = create(str(title), 420, 150)
    lines = str(msg).split('\n')[:4]

    def draw(w):
        ch = w.h - TITLE_H  # altezza contenuto (sotto la titlebar)
        for i, line in enumerate(lines):
            text(w, 20, 40 + i * 20, line[:48], THEME['err'])
        rfill(w, w.w // 2 - 50, ch - 44, 100, 28, 6, THEME['accent'])
        text(w, w.w // 2 - 12, ch - 38, 'OK', '#0b0e11')

    def click(w, x, y, buttons):
        ch = w.h - TITLE_H
        if w.w // 2 - 50 <= x < w.w // 2 + 50 and ch - 44 <= y < ch - 16:
            close(w)

    win.on_draw = draw
    win.on_click = click
    return win
