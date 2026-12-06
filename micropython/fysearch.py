"""FySearch v2 - explorer moderno (flwm).

Layout:
  barra in alto: [<-] [->] poi breadcrumb "/" + cartelle (click = vai),
      click su zona libera = modifica percorso a mano (Invio=vai, Esc=esci).
  sinistra: tree SAV alle cartelle con ">" chiusa / "v" aperta
      (click su freccia o nome = apri/chiudi; file mostrati con estensione).
  centro: griglia icone (colonne in base alla larghezza finestra).
  divisore trascinabile tra tree e griglia.
Tutti i file si aprono dentro flwm: .py/.fly eseguiti in finestra,
.flz installati in programs/, testi in visore, resto provato come testo.
"""

import flwm
import fireloom as disp
import flyloom

BAR_H = 30
# Top del contenuto: 0 = DENTRO (il framework aggiunge la titlebar).
BTOP = 0
TREE_W0 = 190
TREE_MIN = 110
DIV_W = 6
CELL_W = 108
CELL_H = 92
TREE_ROW_H = 20
GRID_TOP = BTOP + 44
TREETOP = BTOP + BAR_H + 6

TEXT_EXTS = ("txt", "md", "log", "cfg", "ini", "csv", "text", "nfo",
             "json", "xml", "html", "htm", "css", "js", "py", "c", "h",
             "asm", "sh", "bat", "doc")


def _parent(cur):
    p = cur.rfind("/")
    if p < 0:
        return ""
    return cur[:p]


def _join(cur, name):
    if not cur:
        return name
    return cur + "/" + name


def _norm(path):
    out = []
    for part in str(path).replace("\\", "/").split("/"):
        if part in ("", "."):
            continue
        if part == "..":
            if out:
                out.pop()
            continue
        out.append(part)
    return "/".join(out)


def _list(cur):
    try:
        items = disp.listdir(cur)
    except Exception:
        return [], []
    if not items:
        return [], []
    dirs = []
    files = []
    for name, is_dir in items:
        if is_dir:
            dirs.append(name)
        else:
            files.append(name)
    return dirs, files


def _exists(path):
    if not path:
        return True
    parent = _parent(path)
    base = path[path.rfind("/") + 1:]
    dirs, files = _list(parent)
    return base in dirs or base in files


def nav(win, path):
    path = _norm(path)
    cur = win.data["cur"]
    if path == cur:
        return
    if path:
        if not _exists(path):
            flwm.alert("FySearch", "Percorso inesistente:\n/" + path)
            return
    win.data["back"].append(cur)
    win.data["fwd"] = []
    win.data["cur"] = path
    win.data["sel"] = None
    win.data["grid_off"] = 0
    win.data["tree_cache"] = None
    win.data["err"] = None


def go_back(win):
    if not win.data["back"]:
        return
    win.data["fwd"].append(win.data["cur"])
    win.data["cur"] = win.data["back"].pop()
    win.data["sel"] = None
    win.data["grid_off"] = 0
    win.data["tree_cache"] = None
    win.data["err"] = None


def go_fwd(win):
    if not win.data["fwd"]:
        return
    win.data["back"].append(win.data["cur"])
    win.data["cur"] = win.data["fwd"].pop()
    win.data["sel"] = None
    win.data["grid_off"] = 0
    win.data["tree_cache"] = None
    win.data["err"] = None


def _tree_rows(win):
    """[(path, name, is_dir, depth)] con cap anti-esplosione."""
    rows = []
    opened = win.data["tree_open"]
    seen = set()

    def add_dir(path, name, depth):
        if path in seen:
            return
        seen.add(path)
        rows.append((path, name, True, depth))
        if len(rows) > 250 or depth >= 4:
            return
        if not opened.get(path):
            return
        dirs, files = _list(path)
        for d in dirs[:60]:
            add_dir(_join(path, d), d, depth + 1)
            if len(rows) > 250:
                return
        for f in files[:60]:
            rows.append((_join(path, f), f, False, depth + 1))
            if len(rows) > 250:
                return

    dirs, files = _list("")
    for d in dirs[:60]:
        add_dir(d, d, 0)
    for f in files[:40]:
        rows.append((f, f, False, 0))
    return rows[:250]


def _grid_items(win):
    dirs, files = _list(win.data["cur"])
    return [("d", d) for d in dirs[:200]] + [("f", f) for f in files[:400]]


def _is_textual(name, head):
    ext = ""
    dot = name.rfind(".")
    if dot >= 0:
        ext = name[dot + 1:].lower()
    if ext in TEXT_EXTS:
        return True
    if not head:
        return False
    try:
        sample = head[:256]
        if isinstance(sample, str):
            sample = sample.encode("latin1")
        bad = 0
        for b in sample:
            if b < 9 or (13 < b < 32):
                bad += 1
        return bad < len(sample) // 10
    except Exception:
        return False


def _view_text(path, title):
    try:
        content = disp.readfile(path)
    except Exception as ex:
        flwm.alert("FySearch", "Non leggo " + path + ": " + str(ex)[:50])
        return
    if content is None:
        flwm.alert("FySearch", "Non leggo " + path)
        return
    lines = []
    for raw in str(content).split("\n"):
        while len(raw) > 72:
            lines.append(raw[:72])
            raw = raw[72:]
        lines.append(raw)
    lines = lines[:2000]
    win = flwm.create(title, 560, 400)
    win.data["lines"] = lines
    win.data["off"] = 0

    def vis_rows(w):
        return max(1, (w.h - flwm.TITLE_H - 90) // 18)

    def draw(w):
        n = len(w.data["lines"])
        vr = vis_rows(w)
        off = w.data["off"]
        if off > max(0, n - vr):
            off = max(0, n - vr)
            w.data["off"] = off
        y = 34
        for i in range(off, min(n, off + vr)):
            flwm.text(w, 14, y, w.data["lines"][i][:80], flwm.THEME["app_txt"])
            y += 18
        flwm.text(w, 14, w.h - flwm.TITLE_H - 24,
                  "%d/%d righe" % (min(n, off + vr), n), flwm.THEME["app_dim"])
        flwm.rfill(w, w.w - 30, 30, 20, 20, 4, flwm.THEME["btn"])
        flwm.text(w, w.w - 24, 33, "^", flwm.THEME["app_txt"])
        flwm.rfill(w, w.w - 30, w.h - flwm.TITLE_H - 52, 20, 20, 4, flwm.THEME["btn"])
        flwm.text(w, w.w - 24, w.h - flwm.TITLE_H - 49, "v", flwm.THEME["app_txt"])

    def click(w, x, y, buttons):
        if w.w - 30 <= x < w.w - 10 and 30 <= y < 50:
            w.data["off"] = max(0, w.data["off"] - vis_rows(w))
        elif w.w - 30 <= x < w.w - 10 and w.h - flwm.TITLE_H - 52 <= y < w.h - flwm.TITLE_H - 32:
            w.data["off"] = w.data["off"] + vis_rows(w)

    def key(w, k):
        if k == " ":
            w.data["off"] = w.data["off"] + vis_rows(w)

    win.on_draw = draw
    win.on_click = click
    win.on_key = key
    return win


def _run_file(path):
    try:
        man, payload = flyloom.load_source(disp, path)
    except Exception as ex:
        flwm.alert("FySearch", "Non apro " + path + ": " + str(ex)[:60])
        return
    if man.get("TYPE") == "flz":
        try:
            dest = flyloom.install_flz(disp, path)
        except Exception as ex:
            flwm.alert("Flz", "Install fallita: " + str(ex)[:60])
            return
        flwm.alert("Flz", "Installato in " + dest + " (vedi Start).")
        return
    title = path
    slash = path.rfind("/")
    if slash >= 0:
        title = path[slash + 1:]
    err = flyloom.run_guarded(disp, flwm, path, title, payload)
    if err:
        flwm.alert("App caduta", err)


def open_any(path, is_dir):
    if is_dir:
        return "nav"
    low = path.lower()
    if low.endswith(".fly") or low.endswith(".py"):
        _run_file(path)
        return "run"
    if low.endswith(".flz"):
        _run_file(path)
        return "run"
    head = None
    try:
        head = disp.readfile(path)
    except Exception:
        head = None
    if head is None:
        flwm.alert("FySearch", "Non leggo " + path)
        return "err"
    title = path
    slash = path.rfind("/")
    if slash >= 0:
        title = path[slash + 1:]
    if _is_textual(title, head if isinstance(head, str) else str(head)):
        _view_text(path, title)
        return "run"
    flwm.alert("FySearch", "File binario:\n" + title)
    return "err"


def _crumbs(cur):
    parts = [p for p in cur.split("/") if p]
    out = [("/", "")]
    acc = ""
    for p in parts:
        acc = p if not acc else acc + "/" + p
        out.append((p, acc))
    return out


def _draw_folder_glyph(w, x, y, sel):
    flwm.rfill(w, x + 24, y, 18, 9, 2, flwm.THEME["accent_dark"] if not sel else flwm.THEME["accent"])
    flwm.rfill(w, x + 20, y + 7, 58, 34, 3, flwm.THEME["accent_dark"] if not sel else flwm.THEME["accent"])
    flwm.rbar(w, x + 20, y + 7, 58, 34, 3, flwm.THEME["app_line"] if not sel else flwm.THEME["accent"])


def _draw_file_glyph(w, x, y, sel):
    c = flwm.THEME["accent"] if sel else flwm.THEME["app_txt"]
    flwm.rfill(w, x + 28, y, 42, 46, 3, c)
    flwm.fill(w, x + 58, y, 12, 12, flwm.THEME["win_bg"])
    for i in range(3):
        flwm.fill(w, x + 33, y + 12 + i * 9, 32, 3, flwm.THEME["app_dim"])


def main():
    win = flwm.create("FySearch", 700, 460)
    win.data["cur"] = ""
    win.data["back"] = []
    win.data["fwd"] = []
    win.data["tree_open"] = {}
    win.data["tree_w"] = TREE_W0
    win.data["tree_off"] = 0
    win.data["grid_off"] = 0
    win.data["sel"] = None
    win.data["selt"] = 0
    win.data["edit"] = False
    win.data["edit_buf"] = ""
    win.data["crumbs"] = []
    win.data["tree_cache"] = None
    win.data["tree_stamp"] = 0
    win.data["markp"] = None
    win.data["markt"] = 0
    win.data["sugg"] = []
    win.data["sugg_stamp"] = 0
    win.data["sugg_hit"] = []
    win.data["err"] = None

    def tree_dirty(w):
        w.data["tree_cache"] = None

    def tree_reveal_kid(w, path):
        rows2 = tree_rows_cached(w)
        pi = -1
        for i2 in range(len(rows2)):
            if rows2[i2][0] == path:
                pi = i2
                break
        if pi >= 0:
            maxvis = max(1, (w.h - flwm.TITLE_H - BTOP - BAR_H - 30) // TREE_ROW_H)
            if pi + 1 >= w.data["tree_off"] + maxvis:
                w.data["tree_off"] = max(0, pi + 2 - maxvis)

    def sugg_update(w):
        buf = w.data["edit_buf"]
        if buf.startswith("/"):
            rel, abs_mode = buf[1:], True
        else:
            rel, abs_mode = buf, False
        if "/" in rel:
            base_rel, prefix = rel.rsplit("/", 1)
        else:
            base_rel, prefix = "", rel
        if abs_mode:
            base = _norm(base_rel)
        elif base_rel:
            base = _norm(_join(w.data["cur"], base_rel))
        else:
            base = w.data["cur"]
        dirs, files = _list(base)
        out = []
        pl = prefix.lower()
        for d in dirs:
            if d.lower().startswith(pl):
                out.append((d, _join(base, d), True))
                if len(out) >= 8:
                    break
        for f in files:
            if len(out) >= 8:
                break
            if f.lower().startswith(pl):
                out.append((f, _join(base, f), False))
        w.data["sugg"] = out
        w.data["sugg_stamp"] = disp.ticks_ms()
        return out

    def tree_rows_cached(w):
        # Cache: rileggere il disco a ogni frame (30Hz) impalla tutto.
        now = disp.ticks_ms()
        if w.data["tree_cache"] is None or now - w.data["tree_stamp"] > 5000:
            w.data["tree_cache"] = _tree_rows(w)
            w.data["tree_stamp"] = now
        return w.data["tree_cache"]

    def tree_w(w):
        return max(TREE_MIN, min(w.w - 260, w.data["tree_w"]))

    def draw(w):
        wd, ht = w.w, w.h
        tw = tree_w(w)
        flwm.rfill(w, 0, BTOP, wd, BAR_H, 6, flwm.THEME["win_alt"])
        back_on = bool(w.data["back"])
        fwd_on = bool(w.data["fwd"])
        flwm.rfill(w, 8, BTOP + 4, 26, 22, 4, flwm.THEME["accent_dark"] if back_on else flwm.THEME["win_alt"])
        flwm.text(w, 15, BTOP + 7, "<", flwm.THEME["app_txt"] if back_on else flwm.THEME["app_dim"])
        flwm.rfill(w, 38, BTOP + 4, 26, 22, 4, flwm.THEME["accent_dark"] if fwd_on else flwm.THEME["win_alt"])
        flwm.text(w, 45, BTOP + 7, ">", flwm.THEME["app_txt"] if fwd_on else flwm.THEME["app_dim"])
        if w.data["edit"]:
            flwm.rfill(w, 72, BTOP + 4, wd - 80, 22, 4, flwm.THEME["app_field"])
            flwm.rbar(w, 72, BTOP + 4, wd - 80, 22, 4, flwm.THEME["accent"])
            buf = w.data["edit_buf"]
            flwm.text(w, 78, BTOP + 7, ("/" + buf)[-((wd - 100) // 8):], flwm.THEME["app_txt"])
            w.data["crumbs"] = []
            if disp.ticks_ms() - w.data["sugg_stamp"] > 300:
                sugg_update(w)
            sugg = w.data["sugg"]
            if sugg:
                bw = min(420, wd - 80)
                bh = len(sugg) * 20 + 8
                flwm.rfill(w, 72, BTOP + BAR_H, bw, bh, 6, flwm.THEME["app_field"])
                flwm.rbar(w, 72, BTOP + BAR_H, bw, bh, 6, flwm.THEME["accent"])
                hits = []
                sy = BTOP + BAR_H + 4
                for (label, full, is_d) in sugg:
                    mark = "D " if is_d else "F "
                    flwm.text(w, 80, sy, (mark + label)[:44],
                              flwm.THEME["warn"] if is_d else flwm.THEME["app_txt"])
                    hits.append((sy, sy + 20, full, is_d))
                    sy += 20
                w.data["sugg_hit"] = hits
            else:
                w.data["sugg_hit"] = []
        else:
            cx = 76
            crumbs = []
            max_cx = wd - 8
            for label, path in _crumbs(w.data["cur"]):
                t = "/" if label == "/" else label
                tshow = t if len(t) <= 18 else t[:17] + "~"
                flwm.text(w, cx, BTOP + 7, tshow, flwm.THEME["accent"] if path == w.data["cur"] else flwm.THEME["app_dim"])
                crumbs.append((cx, cx + len(tshow) * 8 + 6, path))
                cx += len(tshow) * 8 + 10
                if cx > max_cx:
                    break
            w.data["crumbs"] = crumbs
        flwm.fill(w, 0, BTOP + BAR_H, tw, ht - BTOP - BAR_H, flwm.THEME["win_bg"])
        rows = tree_rows_cached(w)
        toff = w.data["tree_off"]
        max_tvis = max(1, (ht - flwm.TITLE_H - BTOP - BAR_H - 30) // TREE_ROW_H)
        if toff > max(0, len(rows) - max_tvis):
            toff = max(0, len(rows) - max_tvis)
            w.data["tree_off"] = toff
        y = TREETOP
        for (path, name, is_dir, depth) in rows[toff:toff + max_tvis]:
            x = 8 + depth * 14
            if w.data["sel"] == path:
                flwm.rfill(w, 2, y - 2, tw - 4, TREE_ROW_H, 4, flwm.THEME["accent_dark"])
            if is_dir:
                mark = "v" if w.data["tree_open"].get(path) else ">"
                flwm.text(w, x, y, mark, flwm.THEME["warn"])
                flwm.text(w, x + 14, y, name[:max(4, (tw - x - 16) // 8)], flwm.THEME["app_txt"])
            else:
                flwm.text(w, x + 14, y, name[:max(4, (tw - x - 16) // 8)], flwm.THEME["app_dim"])
            y += TREE_ROW_H
        flwm.rfill(w, tw - 22, ht - flwm.TITLE_H - 26, 18, 18, 4, flwm.THEME["btn"])
        flwm.text(w, tw - 17, ht - flwm.TITLE_H - 24, "^", flwm.THEME["app_txt"])
        flwm.rfill(w, tw - 22, ht - flwm.TITLE_H - 48, 18, 18, 4, flwm.THEME["btn"])
        flwm.text(w, tw - 17, ht - flwm.TITLE_H - 46, "v", flwm.THEME["app_txt"])
        flwm.fill(w, tw, BTOP + BAR_H, DIV_W, ht - BTOP - BAR_H, flwm.THEME["win_alt"])
        flwm.rfill(w, tw + 1, ht // 2 - 12 - flwm.TITLE_H, DIV_W - 2, 24, 2, flwm.THEME["app_dim"])
        gx = tw + DIV_W + 8
        gw = wd - gx - 30
        cols = max(1, gw // CELL_W)
        items = _grid_items(w)
        goff = w.data["grid_off"]
        rows_n = max(1, (len(items) + cols - 1) // cols) if items else 1
        max_gvis = max(1, (ht - flwm.TITLE_H - GRID_TOP - 10) // CELL_H)
        if goff > max(0, rows_n - max_gvis):
            goff = max(0, rows_n - max_gvis)
            w.data["grid_off"] = goff
        for idx in range(goff * cols, min(len(items), (goff + max_gvis) * cols)):
            kind, name = items[idx]
            pos = idx - goff * cols
            cx0 = gx + (pos % cols) * CELL_W
            cy0 = GRID_TOP + (pos // cols) * CELL_H
            full = _join(w.data["cur"], name)
            if w.data["sel"] == full:
                flwm.rfill(w, cx0 - 2, cy0 - 2, CELL_W - 4, CELL_H, 6, flwm.THEME["accent_dark"])
            if kind == "d":
                _draw_folder_glyph(w, cx0 + 12, cy0, w.data["sel"] == full)
                flwm.text(w, cx0 + 4, cy0 + 48, name[:13], flwm.THEME["app_txt"])
                if len(name) > 13:
                    flwm.text(w, cx0 + 4, cy0 + 64, name[13:26], flwm.THEME["app_txt"])
            else:
                _draw_file_glyph(w, cx0 + 12, cy0, w.data["sel"] == full)
                flwm.text(w, cx0 + 4, cy0 + 52, name[:13], flwm.THEME["app_txt"])
                if len(name) > 13:
                    flwm.text(w, cx0 + 4, cy0 + 68, name[13:26], flwm.THEME["app_txt"])
        flwm.rfill(w, wd - 26, GRID_TOP, 20, 20, 4, flwm.THEME["btn"])
        flwm.text(w, wd - 20, GRID_TOP + 3, "^", flwm.THEME["app_txt"])
        flwm.rfill(w, wd - 26, ht - flwm.TITLE_H - 30, 20, 20, 4, flwm.THEME["btn"])
        flwm.text(w, wd - 20, ht - flwm.TITLE_H - 27, "v", flwm.THEME["app_txt"])
        if not items:
            flwm.text(w, gx + 10, GRID_TOP + 10, "(vuoto)", flwm.THEME["app_dim"])
        if w.data["err"]:
            flwm.text(w, gx + 10, ht - flwm.TITLE_H - 22, "ERR: " + str(w.data["err"])[:52], flwm.THEME["err"])

    def _click_body(w, x, y, buttons):
        if not (buttons & 1):
            return
        tw0 = tree_w(w)
        if tw0 <= x < tw0 + DIV_W and y >= BTOP + BAR_H:
            w.data["tree_w"] = max(TREE_MIN, min(w.w - 260, x))
            return
        if y < BTOP + BAR_H:
            if 8 <= x < 34:
                if w.data["edit"]:
                    w.data["edit"] = False
                else:
                    go_back(w)
                return
            if 38 <= x < 64:
                if w.data["edit"]:
                    w.data["edit"] = False
                else:
                    go_fwd(w)
                return
            if x >= 72:
                if w.data["edit"]:
                    w.data["edit"] = False
                    return
                for (x0, x1, path) in w.data["crumbs"]:
                    if x0 <= x < x1:
                        nav(w, path)
                        return
                w.data["edit"] = True
                w.data["edit_buf"] = w.data["cur"]
                return
            return
        if w.data["edit"]:
            for (y0, y1, full, is_d) in w.data["sugg_hit"]:
                if 72 <= x < w.w - 8 and y0 <= y < y1:
                    w.data["edit_buf"] = full + ("/" if is_d else "")
                    return
            w.data["edit"] = False
        tw = tree_w(w)
        if x < tw:
            if tw - 22 <= x < tw - 4 and w.h - flwm.TITLE_H - 26 <= y < w.h - flwm.TITLE_H - 8:
                w.data["tree_off"] = max(0, w.data["tree_off"] - 3)
                return
            if tw - 22 <= x < tw - 4 and w.h - flwm.TITLE_H - 48 <= y < w.h - flwm.TITLE_H - 30:
                w.data["tree_off"] = w.data["tree_off"] + 3
                return
            rows = tree_rows_cached(w)
            idx = (y - TREETOP) // TREE_ROW_H + w.data["tree_off"]
            if idx < 0 or idx >= len(rows):
                w.data["sel"] = None
                return
            path, name, is_dir, depth = rows[idx]
            now = disp.ticks_ms()
            if is_dir and x < 8 + depth * 14 + 12:
                # freccia > / v: solo apri/chiudi, mai selezione o naviga.
                # doppio tap sulla freccia = un solo toggle (se no apri+chiudi
                # subito e sembra che "non apre").
                if w.data["markp"] == path and now - w.data["markt"] < 450:
                    return
                w.data["markp"] = path
                w.data["markt"] = now
                opened = w.data["tree_open"]
                was_open = path in opened
                if was_open:
                    del opened[path]
                else:
                    opened[path] = True
                tree_dirty(w)
                if not was_open:
                    tree_reveal_kid(w, path)
                return
            dbl = (w.data["sel"] == path and now - w.data["selt"] < 700)
            w.data["sel"] = path
            w.data["selt"] = now
            if is_dir:
                if dbl:
                    nav(w, path)
                else:
                    opened = w.data["tree_open"]
                    if path in opened:
                        del opened[path]
                    else:
                        opened[path] = True
                        tree_dirty(w)
                        tree_reveal_kid(w, path)
                        return
                    tree_dirty(w)
            else:
                if dbl:
                    r = open_any(path, False)
                    if r == "nav":
                        nav(w, path)
            return
        if tw <= x < tw + DIV_W:
            w.data["tree_w"] = max(TREE_MIN, min(w.w - 260, x))
            return
        if w.w - 26 <= x < w.w - 6 and GRID_TOP <= y < GRID_TOP + 20:
            w.data["grid_off"] = max(0, w.data["grid_off"] - 2)
            return
        if w.w - 26 <= x < w.w - 6 and w.h - flwm.TITLE_H - 30 <= y < w.h - flwm.TITLE_H - 10:
            w.data["grid_off"] = w.data["grid_off"] + 2
            return
        gx = tw + DIV_W + 8
        cols = max(1, (w.w - gx - 30) // CELL_W)
        if x < gx or y < GRID_TOP:
            w.data["sel"] = None
            return
        items = _grid_items(w)
        col = (x - gx) // CELL_W
        row = (y - GRID_TOP) // CELL_H + w.data["grid_off"]
        idx = row * cols + col
        if col < 0 or col >= cols or idx < 0 or idx >= len(items):
            w.data["sel"] = None
            return
        kind, name = items[idx]
        full = _join(w.data["cur"], name)
        now = disp.ticks_ms()
        if w.data["sel"] == full and now - w.data["selt"] < 700:
            w.data["sel"] = None
            if kind == "d":
                nav(w, full)
            else:
                r = open_any(full, False)
                if r == "nav":
                    nav(w, full)
        else:
            w.data["sel"] = full
            w.data["selt"] = now

    def _key_body(w, k):
        if w.data["edit"]:
            if k == "\n":
                w.data["edit"] = False
                nav(w, w.data["edit_buf"])
            elif k == "\x1b":
                w.data["edit"] = False
            elif k == "\b":
                w.data["edit_buf"] = w.data["edit_buf"][:-1]
            elif len(k) == 1 and k >= " ":
                if len(w.data["edit_buf"]) < 120:
                    w.data["edit_buf"] = w.data["edit_buf"] + k
            return
        if k == "\b":
            go_back(w)
        elif k == "\n" and w.data["sel"]:
            sel = w.data["sel"]
            parent = _parent(sel)
            base = sel[sel.rfind("/") + 1:]
            if parent == w.data["cur"] or (not parent and not w.data["cur"]):
                dirs, files = _list(w.data["cur"])
                if base in dirs:
                    nav(w, sel)
                elif base in files:
                    r = open_any(sel, False)
                    if r == "nav":
                        nav(w, sel)

    def click(w, x, y, buttons):
        try:
            _click_body(w, x, y, buttons)
        except Exception as ex:
            w.data["err"] = str(ex)[:70]

    def key(w, k):
        try:
            _key_body(w, k)
        except Exception as ex:
            w.data["err"] = str(ex)[:70]

    win.on_draw = draw
    win.on_click = click
    win.on_key = key
    return win
