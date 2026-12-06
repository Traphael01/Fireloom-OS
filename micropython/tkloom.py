"""TkLoom: a small Tkinter-style GUI for the FireLoom framebuffer."""

import fireloom as _display

_REAL_DISPLAY = _display
_DRAW_ROOT = [None]


class _FlwmDisplayProxy:
    """Disegna il contenuto TkLoom dentro la finestra FlWM attiva."""
    def __getattr__(self, name):
        return getattr(_REAL_DISPLAY, name)

    def _rect(self, x, y, w, h):
        root = _DRAW_ROOT[0]
        if root is None:
            return None
        x, y, w, h = int(x), int(y), int(w), int(h)
        x0, y0 = max(0, x), max(0, y)
        x1 = min(root._actual_width, x + w)
        y1 = min(root._actual_height, y + h)
        if x1 <= x0 or y1 <= y0:
            return None
        win = root._flwm_win
        return (win.x + x0, win.y + root._flwm.TITLE_H + y0,
                x1 - x0, y1 - y0)

    def fill_rect(self, x, y, w, h, color, alpha=255):
        box = self._rect(x, y, w, h)
        if box:
            _REAL_DISPLAY.fill_rect(box[0], box[1], box[2], box[3], color, alpha)

    def outline_rect(self, x, y, w, h, color, alpha=255):
        box = self._rect(x, y, w, h)
        if box:
            _REAL_DISPLAY.outline_rect(box[0], box[1], box[2], box[3], color, alpha)

    def text(self, x, y, value, color, alpha=255):
        root = _DRAW_ROOT[0]
        if root is None:
            return _REAL_DISPLAY.text(x, y, value, color, alpha)
        x, y = int(x), int(y)
        if y < 0 or y + 16 > root._actual_height:
            return
        if x < 0:
            value = str(value)[(-x + 7) // 8:]
            x = 0
        max_chars = max(0, (root._actual_width - x) // 8)
        lines = str(value).split('\n')
        lines = lines[:max(1, (root._actual_height - y) // 16)]
        value = '\n'.join(line[:max_chars] for line in lines)
        if value:
            win = root._flwm_win
            _REAL_DISPLAY.text(win.x + x,
                               win.y + root._flwm.TITLE_H + y,
                               value, color, alpha)

    def line(self, x0, y0, x1, y1, color, width=1, alpha=255):
        root = _DRAW_ROOT[0]
        if root is None:
            return _REAL_DISPLAY.line(x0, y0, x1, y1, color, width, alpha)
        win = root._flwm_win
        ox, oy = win.x, win.y + root._flwm.TITLE_H
        _REAL_DISPLAY.line(ox + x0, oy + y0, ox + x1, oy + y1,
                           color, width, alpha)

    def ellipse(self, x0, y0, x1, y1, fill, outline, width=1,
                fill_alpha=255, outline_alpha=255):
        root = _DRAW_ROOT[0]
        if root is None:
            return _REAL_DISPLAY.ellipse(x0, y0, x1, y1, fill, outline,
                                         width, fill_alpha, outline_alpha)
        win = root._flwm_win
        ox, oy = win.x, win.y + root._flwm.TITLE_H
        _REAL_DISPLAY.ellipse(ox + x0, oy + y0, ox + x1, oy + y1,
                              fill, outline, width, fill_alpha, outline_alpha)

    def begin_frame_full(self):
        if _DRAW_ROOT[0] is None:
            _REAL_DISPLAY.begin_frame_full()

    def present_frame(self):
        if _DRAW_ROOT[0] is None:
            _REAL_DISPLAY.present_frame()

    def clear(self, color):
        root = _DRAW_ROOT[0]
        if root is None:
            return _REAL_DISPLAY.clear(color)
        box = self._rect(0, 0, root._actual_width, root._actual_height)
        if box:
            _REAL_DISPLAY.fill_rect(box[0], box[1], box[2], box[3], color, 255)

    def cursor_hide(self):
        if _DRAW_ROOT[0] is None:
            _REAL_DISPLAY.cursor_hide()


_display = _FlwmDisplayProxy()

TOP = 'top'
BOTTOM = 'bottom'
LEFT = 'left'
RIGHT = 'right'
CENTER = 'center'
BOTH = 'both'
X = 'x'
Y = 'y'
NORMAL = 'normal'
DISABLED = 'disabled'
ACTIVE = 'active'
END = 'end'
N = 'n'
S = 's'
E = 'e'
W = 'w'
NW = 'nw'
NE = 'ne'
SW = 'sw'
SE = 'se'

_COLORS = {
    'black': 0x000000, 'white': 0xFFFFFF, 'red': 0xFF0000,
    'green': 0x00A000, 'blue': 0x0000FF, 'yellow': 0xFFFF00,
    'cyan': 0x00FFFF, 'magenta': 0xFF00FF, 'gray': 0x808080,
    'grey': 0x808080, 'dark gray': 0x404040, 'dark grey': 0x404040,
    'light gray': 0xC0C0C0, 'light grey': 0xC0C0C0,
    'dark red': 0x800000, 'dark green': 0x008000,
    'dark blue': 0x000080, 'orange': 0xFFA500,
    'purple': 0x800080, 'brown': 0xA52A2A, 'pink': 0xFFC0CB,
    'transparent': None,
}


def _color(value, alpha=None):
    if value is None:
        return None, 0
    if value == '':
        return None, 0
    a = 255 if alpha is None else max(0, min(255, int(alpha)))
    if isinstance(value, (tuple, list)):
        if len(value) == 4 and alpha is None:
            a = max(0, min(255, int(value[3])))
        r, g, b = int(value[0]), int(value[1]), int(value[2])
        return ((r & 255) << 16) | ((g & 255) << 8) | (b & 255), a
    if isinstance(value, str):
        value = value.lower().strip()
        if value in _COLORS:
            rgb = _COLORS[value]
            return rgb, (0 if rgb is None else a)
        if value.startswith('#'):
            value = value[1:]
            if len(value) == 3:
                value = ''.join((c + c) for c in value)
            if len(value) == 8 and alpha is None:
                a = int(value[6:8], 16)
                value = value[:6]
            elif len(value) == 8:
                a = int(value[6:8], 16) * a // 255
                value = value[:6]
            if len(value) == 6:
                return int(value, 16), a
        raise ValueError('colore non valido: ' + str(value))
    return int(value) & 0xFFFFFF, a


def _option(options, short, long, default=None):
    if short in options:
        return options[short]
    return options.get(long, default)


class Event:
    def __init__(self, widget=None, char='', keysym='', x=0, y=0):
        self.widget = widget
        self.char = char
        self.keysym = keysym
        self.x = x
        self.y = y
        self.type = '<KeyPress>'


class Variable:
    def __init__(self, value=None, **kwargs):
        self._value = value
        self._traces = []

    def get(self):
        return self._value

    def set(self, value):
        self._value = value
        for callback in self._traces:
            callback()

    def trace_add(self, mode, callback):
        self._traces.append(callback)
        return str(len(self._traces))


class StringVar(Variable):
    def __init__(self, value='', **kwargs):
        super().__init__(str(value), **kwargs)

    def set(self, value):
        super().set(str(value))


class IntVar(Variable):
    def __init__(self, value=0, **kwargs):
        super().__init__(int(value), **kwargs)

    def set(self, value):
        super().set(int(value))


class BooleanVar(Variable):
    def __init__(self, value=False, **kwargs):
        super().__init__(bool(value), **kwargs)

    def set(self, value):
        super().set(bool(value))


class Widget:
    _default_width = 80
    _default_height = 28

    def __init__(self, parent=None, **options):
        self.parent = parent
        self.children = []
        self.options = {}
        self.state = options.pop('state', NORMAL)
        self.text = str(options.pop('text', ''))
        self.textvariable = options.pop('textvariable', None)
        self.bg = _option(options, 'bg', 'background', None)
        self.fg = _option(options, 'fg', 'foreground', 'black')
        self.alpha = int(options.pop('alpha', 255))
        self.width = int(options.pop('width', self._default_width))
        self.height = int(options.pop('height', self._default_height))
        self.relief = options.pop('relief', 'flat')
        self.bd = int(options.pop('bd', options.pop('borderwidth', 0)))
        self.padx = int(options.pop('padx', 4))
        self.pady = int(options.pop('pady', 2))
        self._geometry = None
        self._bindings = {}
        self._visible = True
        self._abs_x = self._abs_y = 0
        self._actual_width = self.width
        self._actual_height = self.height
        self._has_focus = False
        self.options.update(options)
        if parent is not None:
            parent.children.append(self)
        if self.textvariable is not None:
            self.text = str(self.textvariable.get())
            if hasattr(self.textvariable, 'trace_add'):
                self.textvariable.trace_add('write', self._sync_text)

    def _sync_text(self):
        self.text = str(self.textvariable.get())
        self._changed()

    def _root(self):
        node = self
        while node.parent is not None:
            node = node.parent
        return node

    def _changed(self):
        # The Tk mainloop presents every widget change on its 30 Hz frame.
        pass

    def configure(self, cnf=None, **options):
        if cnf:
            options.update(cnf)
        for key, value in options.items():
            key = {'background': 'bg', 'foreground': 'fg', 'borderwidth': 'bd'}.get(key, key)
            if key == 'text':
                self.text = str(value)
            elif key == 'bg':
                self.bg = value
            elif key == 'fg':
                self.fg = value
            elif key in ('width', 'height', 'bd', 'alpha', 'padx', 'pady'):
                setattr(self, key, int(value))
            elif key == 'state':
                self.state = value
            elif key == 'textvariable':
                self.textvariable = value
                self.text = str(value.get())
                value.trace_add('write', self._sync_text)
            else:
                self.options[key] = value
        self._changed()

    config = configure

    def cget(self, key):
        key = {'background': 'bg', 'foreground': 'fg', 'borderwidth': 'bd'}.get(key, key)
        if key == 'text': return self.text
        if key in ('bg', 'fg', 'width', 'height', 'bd', 'state', 'alpha'): return getattr(self, key)
        return self.options.get(key)

    def keys(self):
        return list(self.options.keys()) + ['text', 'bg', 'fg', 'width', 'height', 'state']

    def pack(self, **options):
        self._geometry = ('pack', options)
        self._visible = True
        self._changed()

    def pack_configure(self, **options):
        current = self._geometry[1] if self._geometry and self._geometry[0] == 'pack' else {}
        current.update(options)
        self.pack(**current)

    def pack_forget(self):
        self._visible = False
        self._changed()

    def place(self, **options):
        self._geometry = ('place', options)
        self._visible = True
        self._changed()

    def place_configure(self, **options):
        current = self._geometry[1] if self._geometry and self._geometry[0] == 'place' else {}
        current.update(options)
        self.place(**current)

    def place_forget(self):
        self._visible = False
        self._changed()

    def grid(self, **options):
        self._geometry = ('grid', options)
        self._visible = True
        self._changed()

    def grid_configure(self, **options):
        current = self._geometry[1] if self._geometry and self._geometry[0] == 'grid' else {}
        current.update(options)
        self.grid(**current)

    def grid_forget(self):
        self._visible = False
        self._changed()

    def bind(self, sequence, callback, add=None):
        if add and sequence in self._bindings:
            self._bindings[sequence].append(callback)
        else:
            self._bindings[sequence] = [callback]

    def event_generate(self, sequence):
        self._dispatch(sequence, Event(self))

    def _dispatch(self, sequence, event):
        for callback in self._bindings.get(sequence, ()):
            callback(event)

    def focus_set(self):
        self._root()._set_focus(self)

    focus = focus_set

    def winfo_width(self): return self._actual_width
    def winfo_height(self): return self._actual_height
    def winfo_rootx(self): return self._abs_x
    def winfo_rooty(self): return self._abs_y

    def destroy(self):
        for child in self.children[:]:
            child.destroy()
        if self.parent is not None and self in self.parent.children:
            self.parent.children.remove(self)
        self._visible = False
        self._changed()

    def _requested_size(self):
        text = self.text if self.textvariable is None else str(self.textvariable.get())
        return max(self.width, len(text) * 8 + self.padx * 2 + self.bd * 2), max(self.height, 16 + self.pady * 2 + self.bd * 2)

    def _fill_background(self):
        if self.bg is not None:
            color, alpha = _color(self.bg, self.alpha)
            if color is not None and alpha:
                _display.fill_rect(self._abs_x, self._abs_y, self._actual_width, self._actual_height, color, alpha)
        if self.bd > 0 and self.relief != 'flat':
            color, alpha = _color(self.fg, self.alpha)
            _display.outline_rect(self._abs_x, self._abs_y, self._actual_width, self._actual_height, color, alpha)

    def _draw(self):
        if not self._visible:
            return
        self._fill_background()
        self._render()
        for child in self.children:
            if child._visible:
                child._draw()

    def _render(self):
        pass


class Tk(Widget):
    def __init__(self, width=None, height=None, title='TkLoom', **options):
        screen_w, screen_h = _display.size()
        if not screen_w or not screen_h:
            raise RuntimeError('FireLoom framebuffer non disponibile')
        import flwm
        if not flwm.is_running():
            raise RuntimeError('Le applicazioni GUI si avviano dal desktop FlWM')
        self._flwm = flwm
        self._requested_width = int(width or screen_w)
        self._requested_height = int(height or screen_h)
        content_w = min(self._requested_width, max(240, screen_w - 20))
        content_h = min(self._requested_height,
                        max(160, screen_h - flwm.TASKBAR_H - flwm.TITLE_H - 20))
        super().__init__(None, width=content_w, height=content_h,
                         bg=options.pop('bg', '#20242b'), **options)
        self.title_text = str(title)
        self.running = False
        self._focus = None
        self._after = []
        self._next_after_id = 1
        self._mouse_buttons = 0
        self._mouse_target = None
        self._scale_alpha = int(options.get('alpha', 255))
        self._abs_x = self._abs_y = 0
        self._actual_width = self.width
        self._actual_height = self.height
        launch_win = None
        try:
            import desktop
            launch_win = getattr(desktop, '_launching_win', None)
        except Exception:
            pass
        if launch_win is not None and launch_win in flwm.windows():
            self._flwm_win = launch_win
            self._flwm_win.title = self.title_text
            self._flwm_win.w = self.width
            self._flwm_win.h = self.height + flwm.TITLE_H
        else:
            self._flwm_win = flwm.create(self.title_text, self.width,
                                         self.height + flwm.TITLE_H)
        self._flwm_win.on_draw = self._draw_in_flwm
        self._flwm_win.on_click = self._click_in_flwm
        self._flwm_win.on_key = self._key_in_flwm
        self._flwm_win.on_close = self._closed_in_flwm
        # Una finestra riutilizzata da un'app .py mantiene il PID del suo
        # launcher. Le finestre modali create da app di sistema non lo
        # possiedono: chiudere un dialogo non deve uccidere l'app intera.

    def _sync_flwm_size(self):
        win = self._flwm_win
        self._actual_width = max(1, win.w)
        self._actual_height = max(1, win.h - self._flwm.TITLE_H)
        self.width = self._actual_width
        self.height = self._actual_height

    def _draw_in_flwm(self, win):
        self._sync_flwm_size()
        self._abs_x = self._abs_y = 0
        _DRAW_ROOT[0] = self
        try:
            self._layout()
            self._fill_background()
            for child in self.children:
                if child._visible:
                    child._draw()
        finally:
            _DRAW_ROOT[0] = None

    def _click_in_flwm(self, win, x, y, buttons):
        # FlWM consegna il click alla finestra attiva; TkLoom usa coordinate
        # assolute e distingue pressione/rilascio, quindi adattiamo entrambe.
        self._sync_flwm_size()
        self._mouse((x, y, 1))
        self._mouse((x, y, 0))

    def _key_in_flwm(self, win, key):
        self._key(key)

    def _closed_in_flwm(self, win):
        self.running = False

    def title(self, value=None):
        if value is not None:
            self.title_text = str(value)
        return self.title_text

    def geometry(self, spec=None):
        if spec is not None:
            dims = str(spec).split('+', 1)[0].split('x')
            if len(dims) == 2:
                self.width, self.height = int(dims[0]), int(dims[1])
                self._flwm_win.w = self.width
                self._flwm_win.h = self.height + self._flwm.TITLE_H
                self._sync_flwm_size()
        return '%dx%d' % (self.width, self.height)

    def _set_focus(self, widget):
        if self._focus is not None:
            self._focus._has_focus = False
        self._focus = widget
        if widget is not None:
            widget._has_focus = True

    def _walk(self, node=None):
        if node is None: node = self
        for child in node.children:
            if child._visible:
                yield child
                for desc in self._walk(child):
                    yield desc

    def _focusables(self):
        return [w for w in self._walk() if isinstance(w, (Button, Entry, Text, Checkbutton, Radiobutton, Listbox, Scale)) and w.state != DISABLED]

    def _layout(self):
        self._layout_children(self, self._abs_x, self._abs_y, self._actual_width, self._actual_height)

    def _layout_children(self, parent, x, y, width, height):
        packers = [c for c in parent.children if c._visible and c._geometry and c._geometry[0] == 'pack']
        remaining = [x, y, width, height]
        expand_vertical = sum(1 for c in packers if c._geometry[1].get('expand', False) and c._geometry[1].get('side', TOP) in (TOP, BOTTOM))
        expand_horizontal = sum(1 for c in packers if c._geometry[1].get('expand', False) and c._geometry[1].get('side', TOP) in (LEFT, RIGHT))
        pack_cursor = 0
        for child in parent.children:
            if not child._visible or not child._geometry:
                continue
            kind, opts = child._geometry
            req_w, req_h = child._requested_size()
            if kind == 'place':
                px = x + int(opts.get('x', 0) + opts.get('relx', 0) * width)
                py = y + int(opts.get('y', 0) + opts.get('rely', 0) * height)
                cw = int(opts.get('width', opts.get('relwidth', 0) * width or req_w))
                ch = int(opts.get('height', opts.get('relheight', 0) * height or req_h))
            elif kind == 'grid':
                row, col = int(opts.get('row', 0)), int(opts.get('column', 0))
                rows = max(1, max([int(c._geometry[1].get('row', 0)) for c in parent.children if c._geometry and c._geometry[0] == 'grid'] + [0]) + 1)
                cols = max(1, max([int(c._geometry[1].get('column', 0)) for c in parent.children if c._geometry and c._geometry[0] == 'grid'] + [0]) + 1)
                cell_w, cell_h = width // cols, height // rows
                px, py = x + col * cell_w, y + row * cell_h
                cw, ch = cell_w, cell_h
                sticky = opts.get('sticky', '')
                if 'w' not in sticky and 'e' not in sticky: px += max(0, (cell_w - req_w) // 2); cw = min(req_w, cell_w)
                if 'n' not in sticky and 's' not in sticky: py += max(0, (cell_h - req_h) // 2); ch = min(req_h, cell_h)
            else:
                pack_index = pack_cursor
                pack_cursor += 1
                side = opts.get('side', TOP)
                padx, pady = int(opts.get('padx', 0)), int(opts.get('pady', 0))
                ipadx, ipady = int(opts.get('ipadx', 0)), int(opts.get('ipady', 0))
                rx, ry, rw, rh = remaining
                extra_h = max(0, rh - req_h - 2 * pady)
                extra_w = max(0, rw - req_w - 2 * padx)
                if side in (TOP, BOTTOM):
                    base_h = req_h + 2 * ipady + 2 * pady
                    if opts.get('expand') and expand_vertical:
                        reserve = 0
                        for later in packers[pack_index + 1:]:
                            later_opts = later._geometry[1]
                            if later_opts.get('side', TOP) in (TOP, BOTTOM):
                                reserve += later._requested_size()[1] + 2 * int(later_opts.get('ipady', 0)) + 2 * int(later_opts.get('pady', 0))
                        ch = max(req_h + 2 * ipady, base_h + max(0, rh - base_h - reserve) // expand_vertical - 2 * pady)
                        expand_vertical -= 1
                    else:
                        ch = req_h + 2 * ipady
                    cw = max(1, rw - 2 * padx) if opts.get('fill') in (X, BOTH) else min(req_w + 2 * ipadx, max(1, rw - 2 * padx))
                    anchor = opts.get('anchor', CENTER)
                    px = rx + padx if anchor in (NW, SW, W) else (rx + rw - cw - padx if anchor in (NE, SE, E) else rx + (rw - cw) // 2)
                    py = ry + pady if side == TOP else ry + rh - ch - pady
                    if side == TOP: remaining[1] += ch + 2 * pady; remaining[3] -= ch + 2 * pady
                    else: remaining[3] -= ch + 2 * pady
                else:
                    base_w = req_w + 2 * ipadx + 2 * padx
                    if opts.get('expand') and expand_horizontal:
                        reserve = 0
                        for later in packers[pack_index + 1:]:
                            later_opts = later._geometry[1]
                            if later_opts.get('side', TOP) in (LEFT, RIGHT):
                                reserve += later._requested_size()[0] + 2 * int(later_opts.get('ipadx', 0)) + 2 * int(later_opts.get('padx', 0))
                        cw = max(req_w + 2 * ipadx, base_w + max(0, rw - base_w - reserve) // expand_horizontal - 2 * padx)
                        expand_horizontal -= 1
                    else:
                        cw = req_w + 2 * ipadx
                    ch = max(1, rh - 2 * pady) if opts.get('fill') in (Y, BOTH) else min(req_h + 2 * ipady, max(1, rh - 2 * pady))
                    px = rx + padx if side == LEFT else rx + rw - cw - padx
                    anchor = opts.get('anchor', CENTER)
                    py = ry + pady if anchor in (NW, NE, N) else (ry + rh - ch - pady if anchor in (SW, SE, S) else ry + (rh - ch) // 2)
                    if side == LEFT: remaining[0] += cw + 2 * padx; remaining[2] -= cw + 2 * padx
                    else: remaining[2] -= cw + 2 * padx
            child._abs_x, child._abs_y = px, py
            child._actual_width, child._actual_height = max(1, cw), max(1, ch)
            self._layout_children(child, px, py, child._actual_width, child._actual_height)

    def redraw(self):
        if self._flwm_win is not None:
            self._flwm.redraw()
            return
        _display.begin_frame_full()
        try:
            self._layout()
            self._fill_background()
            for child in self.children:
                child._draw()
        finally:
            _display.present_frame()

    def update(self):
        if self._flwm_win is not None:
            self._run_after()
            self._flwm.redraw()
            return False
        redraw_needed = False
        # Svuota TUTTA la coda tastiera: poll_key ora e' non-bloccante,
        # cosi' il loop non si ferma mai e il mouse continua ad aggiornarsi.
        while True:
            key = _display.poll_key()
            if not key:
                break
            self._key(key)
            redraw_needed = True
        # Svuota tutti i pacchetti mouse in coda (movimenti rapidi PS/2).
        while True:
            mouse = _display.poll_mouse()
            if not mouse:
                break
            buttons_changed = mouse[2] != self._mouse_buttons
            self._mouse(mouse)
            if buttons_changed or ((mouse[2] & 1) and isinstance(self._mouse_target, Scale)):
                redraw_needed = True
        self._run_after()
        return redraw_needed

    update_idletasks = update

    def _key(self, key):
        if key == '\t':
            items = self._focusables()
            if items:
                try: index = items.index(self._focus)
                except ValueError: index = -1
                self._set_focus(items[(index + 1) % len(items)])
            return
        target = self._focus
        if target is not None:
            event = Event(target, char=key, keysym='Return' if key == '\n' else key)
            target._dispatch('<KeyPress>', event)
            target._dispatch('<Key>', event)
            if key == '\n' and hasattr(target, 'invoke'):
                target.invoke()
            elif key == ' ' and isinstance(target, Checkbutton):
                target.toggle()
            elif key == ' ' and isinstance(target, Radiobutton):
                target.invoke()
            elif isinstance(target, Entry):
                if key == '\b': target.delete(max(0, len(target.get()) - 1), END)
                elif key not in ('\n', '\r', '\t'): target.insert(END, key)
            elif isinstance(target, Text):
                if key == '\b': target.delete('end-2c', END)
                elif key == '\t': target.insert(END, '    ')
                else: target.insert(END, key)
            elif isinstance(target, Listbox) and key == '\n':
                target.selection = 0 if target.items else None
        event = Event(target, char=key, keysym=key)
        self._dispatch('<KeyPress>', event)

    def _mouse(self, packet):
        x, y, buttons = packet
        pressed = (buttons & 1) and not (self._mouse_buttons & 1)
        released = not (buttons & 1) and (self._mouse_buttons & 1)
        if pressed:
            target = None
            for widget in reversed(list(self._walk())):
                if isinstance(widget, (Button, Entry, Text, Checkbutton, Radiobutton, Listbox, Scale, Canvas)) and \
                   widget._abs_x <= x < widget._abs_x + widget._actual_width and \
                   widget._abs_y <= y < widget._abs_y + widget._actual_height:
                    target = widget
                    break
            self._mouse_target = target
            if target is not None:
                if isinstance(target, (Button, Entry, Text, Checkbutton, Radiobutton, Listbox, Scale)):
                    self._set_focus(target)
                event = Event(target, x=x - target._abs_x, y=y - target._abs_y)
                target._dispatch('<Button-1>', event)
                if isinstance(target, Button): target.invoke()
                elif isinstance(target, Checkbutton): target.toggle()
                elif isinstance(target, Radiobutton): target.invoke()
                elif isinstance(target, Listbox):
                    target.selection = max(0, min(len(target.items) - 1, event.y // 16)) if target.items else None
                    target._dispatch('<<ListboxSelect>>', event)
                elif isinstance(target, Scale):
                    self._set_scale_from_mouse(target, x)
        elif released and self._mouse_target is not None:
            target = self._mouse_target
            target._dispatch('<ButtonRelease-1>', Event(target, x=x - target._abs_x, y=y - target._abs_y))
            self._mouse_target = None
        elif (buttons & 1) and isinstance(self._mouse_target, Scale):
            self._set_scale_from_mouse(self._mouse_target, x)
        self._mouse_buttons = buttons

    def _set_scale_from_mouse(self, scale, x):
        span = max(1, scale._actual_width - 16)
        pos = max(0, min(span, x - scale._abs_x - 4))
        value_span = scale.maximum - scale.minimum
        scale.set(scale.minimum + (pos * value_span // span))

    def mainloop(self, n=0):
        self.running = True
        self._sync_flwm_size()
        start_ms = _display.ticks_ms()
        frame_number = 1
        next_frame_ms = start_ms + (frame_number * 1000 // 60)
        while self.running and self._flwm_win in self._flwm.windows():
            _REAL_DISPLAY.idle()
            self._flwm.update()
            self._run_after()
            now_ms = _display.ticks_ms()
            if now_ms >= next_frame_ms:
                self._flwm.redraw()
                frame_number += 1
                next_frame_ms = start_ms + (frame_number * 1000 // 60)
                if now_ms >= next_frame_ms:
                    frame_number = ((now_ms - start_ms) * 60 // 1000) + 1
                    next_frame_ms = start_ms + (frame_number * 1000 // 60)
        self.running = False

    def quit(self):
        self.running = False
        try:
            self._flwm.close(self._flwm_win)
        except Exception:
            pass

    def destroy(self):
        self.quit()

    def after(self, ms, callback, *args):
        ident = self._next_after_id
        self._next_after_id += 1
        self._after.append([_display.ticks_ms() + max(0, int(ms)), callback, args, ident])
        return str(ident)

    def after_cancel(self, ident):
        ident = int(ident)
        for index, item in enumerate(self._after):
            if item is not None and item[3] == ident:
                self._after[index] = None

    def _run_after(self):
        now = _display.ticks_ms()
        ran = False
        for index, item in enumerate(self._after):
            if item is None: continue
            if now >= item[0]:
                self._after[index] = None
                item[1](*item[2])
                ran = True
        return ran


class Toplevel(Tk):
    def __init__(self, parent=None, **options):
        self.parent = parent
        super().__init__(**options)


class Frame(Widget):
    _default_width, _default_height = 120, 60


class Label(Widget):
    _default_width, _default_height = 40, 22

    def _requested_size(self):
        text = self.text if self.textvariable is None else str(self.textvariable.get())
        lines = text.split('\n')
        return max(self.width, max([len(line) for line in lines] + [0]) * 8 + self.padx * 2), max(self.height, len(lines) * 16 + self.pady * 2)

    def _render(self):
        text = self.text if self.textvariable is None else str(self.textvariable.get())
        color, alpha = _color(self.fg, self.alpha)
        lines = text.split('\n')
        justify = self.options.get('justify', 'left')
        for i, line in enumerate(lines):
            tw = len(line) * 8
            x = self._abs_x + self.padx
            if justify == 'center': x = self._abs_x + max(0, (self._actual_width - tw) // 2)
            elif justify == 'right': x = self._abs_x + max(0, self._actual_width - tw - self.padx)
            _display.text(x, self._abs_y + self.pady + i * 16, line, color, alpha)


class Button(Label):
    _default_width, _default_height = 96, 32

    def __init__(self, parent=None, text='Button', command=None, **options):
        self.command = command
        super().__init__(parent, text=text, **options)

    def invoke(self):
        if self.state != DISABLED and self.command:
            return self.command()

    def _render(self):
        if self._has_focus:
            _display.outline_rect(self._abs_x + 1, self._abs_y + 1, self._actual_width - 2, self._actual_height - 2, 0xFFD166, 255)
        super()._render()


class Entry(Widget):
    _default_width, _default_height = 180, 30

    def __init__(self, parent=None, **options):
        self.value = str(options.pop('text', ''))
        self.show = options.pop('show', '')
        self.validatecommand = options.pop('validatecommand', None)
        super().__init__(parent, **options)

    def get(self): return self.value

    def set(self, value):
        self.value = str(value)
        self._changed()

    def insert(self, index, text):
        at = len(self.value) if index in ('end', END) else max(0, min(len(self.value), int(index)))
        text = str(text)
        if self.validatecommand and not self.validatecommand(text): return
        self.value = self.value[:at] + text + self.value[at:]
        self._changed()

    def delete(self, first, last=None):
        start = max(0, min(len(self.value), int(first)))
        end = len(self.value) if last in ('end', END, None) else max(start, min(len(self.value), int(last)))
        self.value = self.value[:start] + self.value[end:]
        self._changed()

    def _render(self):
        _display.outline_rect(self._abs_x, self._abs_y, self._actual_width, self._actual_height,
                              0xFFD166 if self._has_focus else 0x727986, self.alpha)
        text = ('*' * len(self.value)) if self.show else self.value
        color, alpha = _color(self.fg, self.alpha)
        _display.text(self._abs_x + 5, self._abs_y + max(2, (self._actual_height - 16) // 2), text, color, alpha)


class Text(Widget):
    _default_width, _default_height = 320, 160

    def __init__(self, parent=None, **options):
        super().__init__(parent, **options)
        self.value = str(options.get('text', ''))
        self.cursor = len(self.value)

    def insert(self, index, text):
        at = len(self.value) if index in ('end', END, 'insert') else self._index(index)
        self.value = self.value[:at] + str(text) + self.value[at:]
        self.cursor = at + len(str(text))
        self._changed()

    def get(self, start='1.0', end=END):
        a = self._index(start)
        b = len(self.value) if end in ('end', END) else self._index(end)
        return self.value[a:b]

    def delete(self, start, end=None):
        a = self._index(start)
        b = len(self.value) if end in ('end', END, None) else self._index(end)
        self.value = self.value[:a] + self.value[b:]
        self.cursor = a
        self._changed()

    def _index(self, index):
        if isinstance(index, int): return max(0, min(len(self.value), index))
        if index == 'insert': return self.cursor
        if index in ('end', END): return len(self.value)
        if str(index).startswith('end-') and str(index).endswith('c'):
            try: return max(0, len(self.value) - int(str(index)[4:-1]))
            except Exception: return len(self.value)
        if str(index).startswith('insert-') and str(index).endswith('c'):
            try: return max(0, self.cursor - int(str(index)[7:-1]))
            except Exception: return self.cursor
        try:
            line, col = str(index).split('.', 1)
            lines = self.value.split('\n')
            pos = sum(len(lines[i]) + 1 for i in range(max(0, int(line) - 1)))
            return min(len(self.value), pos + int(col))
        except Exception:
            return len(self.value)

    def _render(self):
        color, alpha = _color(self.fg, self.alpha)
        lines = self.value.split('\n')
        max_lines = max(1, self._actual_height // 16)
        for row, line in enumerate(lines[-max_lines:]):
            _display.text(self._abs_x + 4, self._abs_y + 3 + row * 16, line, color, alpha)


class Canvas(Widget):
    _default_width, _default_height = 300, 200

    def __init__(self, parent=None, width=300, height=200, **options):
        super().__init__(parent, width=width, height=height, **options)
        self._items = []
        self._next_id = 1

    def _create(self, kind, coords, options):
        ident = self._next_id
        self._next_id += 1
        self._items.append({'id': ident, 'kind': kind, 'coords': tuple(coords), 'options': dict(options)})
        self._changed()
        return ident

    def create_line(self, *coords, **options): return self._create('line', coords, options)
    def create_rectangle(self, *coords, **options): return self._create('rectangle', coords, options)
    def create_oval(self, *coords, **options): return self._create('oval', coords, options)
    def create_text(self, x, y, **options): return self._create('text', (x, y), options)

    def delete(self, target):
        if target in ('all', 'ALL'):
            self._items = []
        else:
            self._items = [item for item in self._items if item['id'] != target and item['options'].get('tag') != target]
        self._changed()

    def coords(self, ident, *coords):
        for item in self._items:
            if item['id'] == ident:
                if coords: item['coords'] = tuple(coords); self._changed()
                return item['coords']
        return ()

    def itemconfigure(self, ident, **options):
        for item in self._items:
            if item['id'] == ident:
                item['options'].update(options)
                self._changed()
                return
    itemconfig = itemconfigure

    def _render(self):
        ox, oy = self._abs_x, self._abs_y
        for item in self._items:
            kind, coords, opts = item['kind'], item['coords'], item['options']
            alpha = int(opts.get('alpha', self.alpha))
            if kind == 'line' and len(coords) >= 4:
                color, a = _color(opts.get('fill', 'black'), alpha)
                _display.line(ox + int(coords[0]), oy + int(coords[1]), ox + int(coords[2]), oy + int(coords[3]), color, int(opts.get('width', 1)), a)
            elif kind in ('rectangle', 'oval') and len(coords) >= 4:
                x0, y0, x1, y1 = [int(v) for v in coords[:4]]
                fill, fa = _color(opts.get('fill'), alpha)
                outline, oa = _color(opts.get('outline', 'black'), alpha)
                if kind == 'rectangle':
                    if fill is not None: _display.fill_rect(ox + min(x0, x1), oy + min(y0, y1), abs(x1-x0) + 1, abs(y1-y0) + 1, fill, fa)
                    if outline is not None: _display.outline_rect(ox + min(x0, x1), oy + min(y0, y1), abs(x1-x0) + 1, abs(y1-y0) + 1, outline, oa)
                else:
                    _display.ellipse(ox+x0, oy+y0, ox+x1, oy+y1, fill, outline, int(opts.get('width', 1)), fa, oa)
            elif kind == 'text' and len(coords) >= 2:
                color, a = _color(opts.get('fill', 'black'), alpha)
                _display.text(ox + int(coords[0]), oy + int(coords[1]), str(opts.get('text', '')), color, a)


class Listbox(Widget):
    _default_width, _default_height = 180, 120

    def __init__(self, parent=None, **options):
        super().__init__(parent, **options)
        self.items = []
        self.selection = None

    def insert(self, index, *values):
        at = len(self.items) if index in ('end', END) else max(0, int(index))
        for offset, value in enumerate(values): self.items.insert(at + offset, str(value))
        self._changed()

    def delete(self, first, last=None):
        a = max(0, int(first))
        b = len(self.items) if last in ('end', END, None) else min(len(self.items), int(last) + 1)
        del self.items[a:b]
        if self.selection is not None and self.selection >= len(self.items): self.selection = len(self.items) - 1 if self.items else None
        self._changed()

    def get(self, first, last=None):
        if last is None: return self.items[int(first)]
        end = len(self.items) if last in ('end', END) else int(last) + 1
        return tuple(self.items[int(first):end])

    def curselection(self): return () if self.selection is None else (self.selection,)
    def activate(self, index): self.selection = int(index); self._changed()

    def _render(self):
        color, alpha = _color(self.fg, self.alpha)
        rows = max(1, self._actual_height // 16)
        for row, value in enumerate(self.items[:rows]):
            y = self._abs_y + row * 16
            if row == self.selection:
                _display.fill_rect(self._abs_x, y, self._actual_width, 16, 0x315A83, self.alpha)
            _display.text(self._abs_x + 3, y, value, color, alpha)


class Checkbutton(Button):
    def __init__(self, parent=None, text='', variable=None, command=None, **options):
        self.variable = variable or BooleanVar(False)
        self.onvalue = options.pop('onvalue', True)
        self.offvalue = options.pop('offvalue', False)
        super().__init__(parent, text=text, command=command, **options)

    def select(self): self.variable.set(self.onvalue); self._changed()
    def deselect(self): self.variable.set(self.offvalue); self._changed()
    def toggle(self):
        self.variable.set(self.offvalue if self.variable.get() == self.onvalue else self.onvalue)
        if self.command: self.command()
        self._changed()

    def invoke(self): self.toggle()

    def _render(self):
        color, alpha = _color(self.fg, self.alpha)
        mark = '[x] ' if self.variable.get() == self.onvalue else '[ ] '
        _display.text(self._abs_x + self.padx, self._abs_y + self.pady, mark + self.text, color, alpha)


class Radiobutton(Checkbutton):
    def __init__(self, parent=None, text='', variable=None, value=None, command=None, **options):
        self.variable = variable or StringVar('')
        self.value = value
        self.command = command
        Widget.__init__(self, parent, text=text, **options)

    def invoke(self):
        self.variable.set(self.value)
        if self.command: self.command()
        self._changed()

    def _render(self):
        color, alpha = _color(self.fg, self.alpha)
        mark = '(o) ' if self.variable.get() == self.value else '( ) '
        _display.text(self._abs_x + self.padx, self._abs_y + self.pady, mark + self.text, color, alpha)


class Scale(Widget):
    _default_width, _default_height = 180, 28

    def __init__(self, parent=None, from_=0, to=100, orient='horizontal', variable=None, command=None, **options):
        self.minimum, self.maximum = from_, to
        self.orient, self.variable, self.command = orient, variable or IntVar(from_), command
        super().__init__(parent, **options)

    def get(self): return self.variable.get()
    def set(self, value):
        value = max(min(self.minimum, self.maximum), min(max(self.minimum, self.maximum), value))
        self.variable.set(value)
        if self.command: self.command(value)
        self._changed()

    def _render(self):
        horizontal = self.orient in ('horizontal', 'horizontal')
        if horizontal:
            y = self._abs_y + self._actual_height // 2
            _display.fill_rect(self._abs_x + 6, y - 2, self._actual_width - 12, 4, 0x727986, self.alpha)
            span = max(1, self.maximum - self.minimum)
            pos = int((self.get() - self.minimum) * (self._actual_width - 16) // span)
            _display.fill_rect(self._abs_x + 4 + pos, y - 7, 12, 14, 0xFFD166, self.alpha)


class _MessageBox:
    def showinfo(self, title, message): print('[%s] %s' % (title, message)); return 'ok'
    showwarning = showinfo
    showerror = showinfo
    def askyesno(self, title, message): print('[%s] %s (y/n)' % (title, message)); return True
    askokcancel = askyesno


class _FileDialog:
    def askopenfilename(self, **kwargs): return ''
    asksaveasfilename = askopenfilename


messagebox = _MessageBox()
filedialog = _FileDialog()
