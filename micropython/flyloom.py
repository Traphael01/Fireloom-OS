"""flyloom - formato proprietario FireLoom v0 (.fly / .flz).

.fly = AppImage FireLoom: contenitore con manifest + sorgente Python.
.flz = pacchetto stile deb: contenitore con manifest + 1 file da
      installare in programs/ (v0: singolo file; multi-file/zip dopo
      il supporto compressione).

Formato v0 (solo testo, solo il nostro OS lo riconosce):
  FLY1
  TYPE:fly
  NAME:<nome>
  VERSION:<ver>
  AUTHOR:<autore>
  PERMS:fs-read
  --PAYLOAD--
  <sorgente python>

  per flz: TYPE:flz + riga FILE:<nome_clusters finale in programs/>

v0 e' un contenitore (stesso MicroPython sotto: NESSUN speedup ancora).
v1 incorporera' bytecode .mpy precompilato (mpy-cross) per avvio piu'
rapido: il loader restera' compatibile (stesso magic, flag CODE:mpy).
"""

MAGIC = "FLY1"
SEP = "--PAYLOAD--"


def _manifest_line(key, val):
    return key + ":" + str(val)


def create_fly(name, version, author, source, perms="fs-read"):
    head = [MAGIC, _manifest_line("TYPE", "fly"),
            _manifest_line("NAME", name),
            _manifest_line("VERSION", version),
            _manifest_line("AUTHOR", author),
            _manifest_line("PERMS", perms), SEP]
    return "\n".join(head) + "\n" + (source if source else "")


def create_flz(name, version, author, filename, source, perms="fs-read"):
    head = [MAGIC, _manifest_line("TYPE", "flz"),
            _manifest_line("NAME", name),
            _manifest_line("VERSION", version),
            _manifest_line("AUTHOR", author),
            _manifest_line("FILE", filename),
            _manifest_line("PERMS", perms), SEP]
    return "\n".join(head) + "\n" + (source if source else "")


def parse(text):
    if not text:
        raise ValueError("vuoto")
    lines = text.split("\n")
    if not lines or lines[0].strip() != MAGIC:
        raise ValueError("non e' un pacchetto FireLoom (magic)")
    man = {}
    i = 1
    while i < len(lines):
        ln = lines[i].strip()
        i += 1
        if ln == SEP:
            break
        if not ln:
            continue
        p = ln.find(":")
        if p < 0:
            continue
        man[ln[:p].strip()] = ln[p + 1:].strip()
    payload = "\n".join(lines[i:]) if i < len(lines) else ""
    if man.get("TYPE") not in ("fly", "flz"):
        raise ValueError("TYPE sconosciuto")
    if not man.get("NAME"):
        raise ValueError("NAME mancante")
    if not payload:
        raise ValueError("payload vuoto")
    return man, payload


def is_fly(path):
    return len(path) > 4 and path[-4:] == ".fly"


def is_flz(path):
    return len(path) > 4 and path[-4:] == ".flz"


def is_py(path):
    return len(path) > 3 and path[-3:] == ".py"


def load_source(disp, path):
    """(manifest, payload). .py -> manifest TYPE:py sintetico."""
    src = disp.readfile(path)
    if not src:
        raise ValueError("non leggo " + path)
    if is_py(path):
        return {"TYPE": "py", "NAME": path}, src
    man, payload = parse(src)
    return man, payload


def run_payload(payload, title, flwm, win, disp):
    env = {"flwm": flwm, "win": win, "disp": disp,
           "__name__": "__fireloom_app__"}
    exec(payload, env)


def run_guarded(disp, flwm, path, title, payload):
    """Esegue un payload .py/.fly come processo proprio in finestra flwm.

    Il PID resta vivo finche' la finestra e' aperta (ogni app ha il suo
    processo: si vede nel task manager e si termina da li' o con la X).
    Se l'app cade in avvio, chiude solo la sua finestra e ritorna
    il messaggio d'errore (None se ok). I comandi shell e FySearch
    restano fuori: girano nel desktop senza PID proprio."""
    try:
        pid = disp.proc_begin(title[:23])
    except Exception:
        pid = None
    try:
        win = flwm.create(title, 560, 380)
    except Exception as ex:
        # create fallita a PID armato: disarma ed esci, se no il PID
        # resta armato e il watchdog spara OSError ovunque dopo ~3s.
        try:
            if pid is not None:
                disp.proc_exit(pid)
        except Exception:
            pass
        try:
            disp.proc_leave()
        except Exception:
            pass
        return str(ex)[:80]
    if pid is not None:
        win.pid = pid
        try:
            disp.proc_leave()
        except Exception:
            pass
    try:
        if pid is not None:
            try:
                disp.proc_enter(pid)
            except Exception:
                pass
        try:
            import desktop
            desktop._launching_pid = pid
            desktop._launching_win = win
        except Exception:
            desktop = None
        run_payload(payload, title, flwm, win, disp)
    except Exception as ex:
        try:
            desktop._launching_pid = None
            desktop._launching_win = None
        except Exception:
            pass
        try:
            flwm.close(win)
        except Exception:
            pass
        try:
            if pid is not None:
                disp.proc_exit(pid)
        except Exception:
            pass
        try:
            disp.proc_leave()
        except Exception:
            pass
        return str(ex)[:80]
    try:
        desktop._launching_pid = None
        desktop._launching_win = None
    except Exception:
        pass
    try:
        disp.proc_leave()
    except Exception:
        pass
    return None


def install_flz(disp, path):
    """Installa un .flz in programs/. Ritorna il percorso installato."""
    man, payload = load_source(disp, path)
    if man.get("TYPE") != "flz":
        raise ValueError("non e' un .flz")
    target = man.get("FILE") or (man.get("NAME", "app") + ".fly")
    # solo nome file semplice, niente percorsi
    clean = ""
    for ch in target:
        if ch in "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.":
            clean += ch
    if not clean:
        raise ValueError("FILE non valido")
    dest = "programs/" + clean
    try:
        items = disp.listdir("programs")
    except Exception:
        items = None
    if items is None:
        # fallback dischi aggiornati da installer vecchio
        dest = "program/" + clean
    ok = disp.writefile(dest, payload)
    if not ok:
        raise ValueError("scrittura fallita: " + dest)
    return dest
