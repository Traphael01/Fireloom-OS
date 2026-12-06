"""
tkpher widgets - tkinter-compatible widgets for MicroPython
"""

import sys
import time

class Widget:
    def __init__(self, parent=None, **kwargs):
        self.parent = parent
        self._x = kwargs.get('x', 0)
        self._y = kwargs.get('y', 0)
        self._width = kwargs.get('width', 100)
        self._height = kwargs.get('height', 30)
        self._text = kwargs.get('text', '')
        self._bg = kwargs.get('bg', 'white')
        self._fg = kwargs.get('fg', 'black')
        self._visible = True
        self._command = kwargs.get('command', None)
        self._bindings = {}
        self._children = []

        if parent:
            parent._children.append(self)

    @property
    def x(self):
        return self._x

    @x.setter
    def x(self, value):
        self._x = value
        self._update()

    @property
    def y(self):
        return self._y

    @y.setter
    def y(self, value):
        self._y = value
        self._update()

    @property
    def width(self):
        return self._width

    @property
    def height(self):
        return self._height

    @property
    def text(self):
        return self._text

    @text.setter
    def text(self, value):
        self._text = str(value)
        self._update()

    def bind(self, event, callback):
        self._bindings[event] = callback

    def _update(self):
        pass

    def _handle_event(self, event):
        if event in self._bindings:
            self._bindings[event]()

class Window(Widget):
    def __init__(self, title="tkpher", width=800, height=600, **kwargs):
        super().__init__(parent=None, **kwargs)
        self._title = title
        self._width = width
        self._height = height
        self._children = []
        self._running = False
        self._destroyed = False

        self._init_display()

    def _init_display(self):
        if hasattr(sys, 'display'):
            self._display = sys.display
        else:
            raise RuntimeError("No display available. Initialize sys.display first.")

    @property
    def title(self):
        return self._title

    @title.setter
    def title(self, value):
        self._title = value

    def geometry(self, geom):
        """Set window geometry (e.g., '800x600+100+100')"""
        parts = geom.replace('x', '+').split('+')
        if len(parts) >= 2:
            self._width = int(parts[0])
            self._height = int(parts[1])
        if len(parts) >= 4:
            self._x = int(parts[2])
            self._y = int(parts[3])

    def mainloop(self):
        """Start the event loop"""
        self._running = True
        while self._running and not self._destroyed:
            self._process_events()
            time.sleep(0.016)  # ~60fps

    def _process_events(self):
        pass

    def destroy(self):
        """Destroy the window"""
        self._destroyed = True
        self._running = False

    def quit(self):
        """Exit the event loop"""
        self._running = False

class Button(Widget):
    def __init__(self, parent, text="Button", command=None, **kwargs):
        super().__init__(parent, text=text, **kwargs)
        self._command = command
        self._width = kwargs.get('width', len(text) + 2)
        self.bind('<Button-1>', self._on_click)

    def _on_click(self):
        if self._command:
            self._command()

class Label(Widget):
    def __init__(self, parent, text="Label", **kwargs):
        super().__init__(parent, text=text, **kwargs)

class Entry(Widget):
    def __init__(self, parent, text="", **kwargs):
        super().__init__(parent, text=text, **kwargs)
        self._cursor_visible = True
        self._maxlength = kwargs.get('maxlength', 0)

    @property
    def text(self):
        return self._text

    @text.setter
    def text(self, value):
        if self._maxlength > 0 and len(value) > self._maxlength:
            value = value[:self._maxlength]
        self._text = value
        self._update()

    def get(self):
        return self._text

    def set(self, value):
        self.text = value

class Text(Widget):
    def __init__(self, parent, **kwargs):
        super().__init__(parent, **kwargs)
        self._lines = [""]
        self._cursor_x = 0
        self._cursor_y = 0

    def insert(self, index, text):
        """Insert text at index (e.g., '1.0' for line 1, char 0)"""
        self._lines[self._cursor_y] += text
        self._update()

    def get(self, start, end):
        """Get text between start and end indices"""
        return "\n".join(self._lines)

    def delete(self, start, end):
        """Delete text between start and end"""
        self._lines = [""]
        self._update()

class Frame(Widget):
    def __init__(self, parent, **kwargs):
        super().__init__(parent, **kwargs)
        self._borderwidth = kwargs.get('borderwidth', 0)
        self._relief = kwargs.get('relief', 'flat')

class Canvas(Widget):
    def __init__(self, parent, width=200, height=200, **kwargs):
        super().__init__(parent, width=width, height=height, **kwargs)
        self._items = []
        self._next_id = 1

    def create_line(self, x1, y1, x2, y2, **kwargs):
        item = {
            'id': self._next_id,
            'type': 'line',
            'coords': (x1, y1, x2, y2),
            'fill': kwargs.get('fill', 'black'),
            'width': kwargs.get('width', 1)
        }
        self._items.append(item)
        self._next_id += 1
        return item['id']

    def create_rectangle(self, x1, y1, x2, y2, **kwargs):
        item = {
            'id': self._next_id,
            'type': 'rectangle',
            'coords': (x1, y1, x2, y2),
            'fill': kwargs.get('fill', ''),
            'outline': kwargs.get('outline', 'black'),
            'width': kwargs.get('width', 1)
        }
        self._items.append(item)
        self._next_id += 1
        return item['id']

    def create_oval(self, x1, y1, x2, y2, **kwargs):
        item = {
            'id': self._next_id,
            'type': 'oval',
            'coords': (x1, y1, x2, y2),
            'fill': kwargs.get('fill', ''),
            'outline': kwargs.get('outline', 'black'),
            'width': kwargs.get('width', 1)
        }
        self._items.append(item)
        self._next_id += 1
        return item['id']

    def create_text(self, x, y, text="", **kwargs):
        item = {
            'id': self._next_id,
            'type': 'text',
            'coords': (x, y),
            'text': text,
            'fill': kwargs.get('fill', 'black'),
            'font': kwargs.get('font', None)
        }
        self._items.append(item)
        self._next_id += 1
        return item['id']

    def create_image(self, x, y, image, **kwargs):
        item = {
            'id': self._next_id,
            'type': 'image',
            'coords': (x, y),
            'image': image
        }
        self._items.append(item)
        self._next_id += 1
        return item['id']

    def delete(self, item_id):
        self._items = [i for i in self._items if i['id'] != item_id]

    def coords(self, item_id, *coords):
        for item in self._items:
            if item['id'] == item_id:
                item['coords'] = coords
                break

    def itemconfig(self, item_id, **kwargs):
        for item in self._items:
            if item['id'] == item_id:
                for key, value in kwargs.items():
                    item[key] = value
                break

class Checkbutton(Widget):
    def __init__(self, parent, text="", variable=None, **kwargs):
        super().__init__(parent, text=text, **kwargs)
        self._variable = variable
        self._onvalue = kwargs.get('onvalue', 1)
        self._offvalue = kwargs.get('offvalue', 0)
        self._selected = kwargs.get('selected', False)

    @property
    def selected(self):
        return self._selected

    @selected.setter
    def selected(self, value):
        self._selected = value
        if self._variable:
            self._variable.set(self._onvalue if value else self._offvalue)

class Radiobutton(Widget):
    def __init__(self, parent, text="", variable=None, value=None, **kwargs):
        super().__init__(parent, text=text, **kwargs)
        self._variable = variable
        self._value = value

class Listbox(Widget):
    def __init__(self, parent, **kwargs):
        super().__init__(parent, **kwargs)
        self._items = []
        self._selection = None

    def insert(self, index, text):
        if index == 'end':
            self._items.append(text)
        else:
            self._items.insert(int(index), text)

    def delete(self, index, end=None):
        if end:
            del self._items[int(index):int(end)+1]
        else:
            del self._items[int(index)]

    def curselection(self):
        return self._selection

    def get(self, index):
        return self._items[int(index)]

class Menu(Widget):
    def __init__(self, parent=None, **kwargs):
        super().__init__(parent, **kwargs)
        self._entries = []

    def add_command(self, label, command=None, **kwargs):
        entry = {'type': 'command', 'label': label, 'command': command}
        self._entries.append(entry)

    def add_separator(self):
        self._entries.append({'type': 'separator'})

    def add_cascade(self, label, menu, **kwargs):
        entry = {'type': 'cascade', 'label': label, 'menu': menu}
        self._entries.append(entry)